#include "TestFramework.h"

#include <cellui/SurfacePlane.h>
#include <cellui/ImageSlot.h>
#include <cellui/PlatformEventLoop.h>
#include <cellui/StageStats.h>
#include <cellui/TraceImage.h>

#include <atomic>
#include <chrono>
#include <thread>

using namespace cellui;

namespace {

constexpr int kCellH = 16, kCellW = 8;

// A picture of one colour: `value` in every pixel, so a torn one would show two.
Picture solid(int width, int height, uint32_t value) {
  Picture p;
  p.width = width;
  p.height = height;
  p.pixels.assign(static_cast<size_t>(width) * static_cast<size_t>(height), value);
  return p;
}

struct Screen {
  StyleProvider styles;
  CellBuffer cells{ 12, 30 };
  SurfacePlane root{ cells, styles };
  Screen() { root.setCellPixelSize(kCellH, kCellW); }
  size_t imageCells() const {
    size_t n = 0;
    for (int r = 0; r < cells.rows(); r++) {
      for (int c = 0; c < cells.cols(); c++) if (cells.at(r, c).image > 0) n++;
    }
    return n;
  }
};

}  // namespace

TEST(slot_geometry_is_the_rectangle_in_pixels_at_the_displays_scale) {
  Screen s;
  s.root.setDisplayScale(2.0);
  s.root.setHdrPictures(true);
  ImageSlot slot(s.root, 1, 2, 3, 5);
  SlotGeometry g = slot.geometry();
  CHECK(g.width == 5 * kCellW && g.height == 3 * kCellH);
  CHECK(g.scale == 2.0 && g.hdr);
  slot.setRect(1, 2, 2, 4);
  s.root.refresh();
  CHECK(slot.geometry().width == 4 * kCellW && slot.geometry().height == 2 * kCellH);
}

TEST(slot_is_worth_drawing_only_when_open_allowed_and_there_are_pixels) {
  Screen s;
  ImageSlot slot(s.root, 0, 0, 2, 4);
  ImageSlotWriter w = slot.writer();
  CHECK(w.open());
  CHECK(!w.wanted());  // the UI has not said scopes are allowed
  slot.setAllowed(true);
  s.root.refresh();
  CHECK(w.wanted());
  slot.setAllowed(false);
  s.root.refresh();
  CHECK(!w.wanted());
  slot.setAllowed(true);
  s.root.refresh();
  slot.close();
  CHECK(!w.open() && !w.wanted());

  // A display with no pictures: no cell size, so there is nothing to draw however it is allowed.
  Screen none;
  none.root.setCellPixelSize(0, 0);
  ImageSlot flat(none.root, 0, 0, 2, 4);
  ImageSlotWriter fw = flat.writer();
  flat.setAllowed(true);
  none.root.refresh();
  CHECK(fw.open() && !fw.wanted() && fw.snapshot()->geometry.empty());
}

TEST(slot_has_one_writer_and_a_default_writer_is_inert) {
  Screen s;
  ImageSlot slot(s.root, 0, 0, 2, 4);
  ImageSlotWriter first = slot.writer();
  ImageSlotWriter second = slot.writer();
  CHECK(first.open());
  CHECK(!second.open());
  ImageSlotWriter inert;
  CHECK(!inert.open() && !inert.wanted() && inert.snapshot()->geometry.empty() && !inert.snapshot()->style);
  CHECK(!inert.publish(solid(8, 16, 1)));
  ImageSlot none;
  CHECK(!none.open());
  none.setAllowed(true);
  none.clear();
}

TEST(slot_picture_is_placed_as_an_ordinary_image_and_the_latest_wins) {
  Screen s;
  auto child = s.root.createChild();
  child->resize(6, 12);
  child->move(2, 3);
  ImageSlot slot(*child, 1, 2, 2, 4);
  slot.setAllowed(true);
  s.root.refresh();
  ImageSlotWriter w = slot.writer();

  s.root.refresh();
  CHECK(s.root.images().empty());  // nothing published yet

  CHECK(w.publish(solid(4 * kCellW, 2 * kCellH, 7)));
  CHECK(w.publish(solid(4 * kCellW, 2 * kCellH, 9)));  // only the latest is composed
  s.root.refresh();
  CHECK(s.root.images().size() == 1);
  const ImagePlacement & placed = s.root.images()[0];
  CHECK(placed.row == 2 + 1 && placed.col == 3 + 2);
  CHECK(placed.image->pixels.front() == 9);
  CHECK(placed.image->version > 0);
  CHECK(s.imageCells() == 8);
  uint64_t first_version = placed.image->version, first_key = placed.key;

  // The same picture again with no new publish keeps its version and key: it is not sent again.
  s.root.refresh();
  CHECK(s.root.images()[0].image->version == first_version && s.root.images()[0].key == first_key);

  CHECK(w.publish(solid(4 * kCellW, 2 * kCellH, 11)));
  s.root.refresh();
  CHECK(s.root.images()[0].image->version > first_version);
  CHECK(s.root.images()[0].key == first_key);
  CHECK(slot.published() == 3);
}

TEST(slot_picture_is_cut_off_at_its_rectangle_and_a_smaller_one_leaves_the_rest) {
  Screen s;
  ImageSlot slot(s.root, 0, 0, 2, 3);
  slot.setAllowed(true);
  s.root.refresh();
  ImageSlotWriter w = slot.writer();
  // Twice as large as the rectangle, from its corner: only its 2 x 3 cells are marked.
  CHECK(w.publish(solid(6 * kCellW, 4 * kCellH, 5)));
  s.root.refresh();
  CHECK(s.imageCells() == 6);
  // One cell, centred nowhere: from the corner, and the other five cells are the plane's.
  CHECK(w.publish(solid(kCellW, kCellH, 6)));
  s.root.refresh();
  CHECK(s.imageCells() == 1);
  CHECK(s.cells.at(0, 0).image > 0 && s.cells.at(0, 1).image == 0);
}

TEST(slot_shows_nothing_when_cleared_or_when_its_plane_is_hidden) {
  Screen s;
  auto child = s.root.createChild();
  child->resize(4, 8);
  ImageSlot slot(*child, 0, 0, 2, 4);
  slot.setAllowed(true);
  s.root.refresh();
  ImageSlotWriter w = slot.writer();
  CHECK(w.publish(solid(4 * kCellW, 2 * kCellH, 5)));
  s.root.refresh();
  CHECK(s.root.images().size() == 1);
  child->setVisible(false);
  s.root.refresh();
  CHECK(s.root.images().empty());
  child->setVisible(true);
  slot.clear();
  s.root.refresh();
  CHECK(s.root.images().empty());
  CHECK(w.open());
}

TEST(slot_is_not_allowed_while_a_plane_above_it_is_hidden_and_is_again_when_it_is_shown) {
  Screen s;
  auto child = s.root.createChild();
  child->resize(4, 8);
  ImageSlot slot(*child, 0, 0, 2, 4);
  slot.setAllowed(true);
  s.root.refresh();
  ImageSlotWriter w = slot.writer();
  s.root.refresh();
  CHECK(slot.allowed() && w.wanted());
  child->setVisible(false);
  s.root.refresh();  // the scene hears of the plane at a frame
  CHECK(!slot.allowed() && !w.wanted() && !w.accepting());
  CHECK(!w.publish(solid(4 * kCellW, 2 * kCellH, 1)));
  child->setVisible(true);
  s.root.refresh();
  CHECK(slot.allowed() && w.wanted());
  CHECK(w.publish(solid(4 * kCellW, 2 * kCellH, 2)));
  s.root.refresh();
  CHECK(s.root.images().size() == 1);
}

TEST(slot_is_closed_when_its_plane_is_destroyed_and_the_handle_may_outlive_it) {
  Screen s;
  auto child = s.root.createChild();
  child->resize(4, 8);
  ImageSlot slot(*child, 0, 0, 2, 4);
  slot.setAllowed(true);
  s.root.refresh();
  ImageSlotWriter w = slot.writer();
  CHECK(w.publish(solid(8, 16, 1)));
  child.reset();
  CHECK(!w.open() && !w.wanted());
  CHECK(!w.publish(solid(8, 16, 2)));  // does nothing
  CHECK(!slot.open());
  slot.setAllowed(false);  // the plane is gone: none of these may touch it
  slot.setRect(0, 0, 1, 1);
  s.root.refresh();
  slot.clear();
  slot.close();
  s.root.refresh();
  CHECK(s.root.images().empty());
}

TEST(slot_is_closed_and_detached_when_its_handle_is_destroyed) {
  Screen s;
  ImageSlotWriter w;
  {
    ImageSlot slot(s.root, 0, 0, 2, 4);
    slot.setAllowed(true);
    s.root.refresh();
    w = slot.writer();
    CHECK(w.publish(solid(4 * kCellW, 2 * kCellH, 3)));
    s.root.refresh();
    CHECK(s.root.images().size() == 1);
  }
  CHECK(!w.open());
  CHECK(!w.publish(solid(8, 16, 4)));
  s.root.refresh();
  CHECK(s.root.images().empty());
}

TEST(slot_moved_handle_keeps_the_slot_and_a_plane_that_cannot_show_one_closes_it) {
  Screen s;
  ImageSlot a(s.root, 0, 0, 2, 4);
  ImageSlotWriter w = a.writer();
  ImageSlot b(std::move(a));
  CHECK(!a.open() && b.open() && w.open());
  b = ImageSlot();
  CHECK(!w.open());

  struct Bare : Plane {
    Bare(const StyleProvider & styles) : Plane(nullptr, styles) { }
    void setFgColor(const Color &) override { }
    void setBgColor(const Color &) override { }
    void setUnderline(bool) override { }
    void erase() override { }
    void putstr(int, int, const std::string &, const TextFace &) override { }
    std::unique_ptr<Plane> createChild() override { return nullptr; }
    void drawBorder() override { }
    void refresh() override { }
  };
  Bare bare(s.styles);
  ImageSlot refused(bare, 0, 0, 1, 1);
  CHECK(!refused.open());
  CHECK(!refused.writer().wanted());
}

TEST(slot_publish_asks_for_a_frame_and_coalesces) {
  Screen s;
  PlatformEventLoop loop;
  int wanted = 0;
  FrameRequests requests(loop, [&] { wanted++; });
  ImageSlot slot(s.root, 0, 0, 2, 4, requests.requester());
  ImageSlotWriter w = slot.writer();
  CHECK(!w.publish(solid(8, 16, 1)));  // not allowed: refused, no frame
  loop.iterate(false);
  CHECK(wanted == 1);  // the frame step the new slot waits for
  s.root.refresh();
  slot.setAllowed(true);
  slot.setRect(0, 0, 3, 4);
  loop.iterate(false);
  CHECK(wanted == 2);  // one for both changes
  s.root.refresh();
  slot.setAllowed(true);
  slot.setRect(0, 0, 3, 4);
  loop.iterate(false);
  CHECK(wanted == 2);  // no changes
  for (int i = 0; i < 100; i++) CHECK(w.publish(solid(8, 16, static_cast<uint32_t>(i))));
  loop.iterate(false);
  CHECK(wanted == 3);  // one wake for a hundred publishes
  CHECK(requests.wakes() == 3);
}

TEST(slot_disallowed_is_cleared_and_shows_nothing_until_the_next_publish) {
  Screen s;
  PlatformEventLoop loop;
  int wanted = 0;
  FrameRequests requests(loop, [&] { wanted++; });
  ImageSlot slot(s.root, 0, 0, 2, 4, requests.requester());
  ImageSlotWriter w = slot.writer();
  slot.setAllowed(true);
  s.root.refresh();
  CHECK(w.publish(solid(4 * kCellW, 2 * kCellH, 1)));
  s.root.refresh();
  CHECK(s.root.images().size() == 1);
  loop.iterate(false);
  wanted = 0;
  slot.setAllowed(false);
  loop.iterate(false);
  CHECK(wanted == 1);  // a frame to blank it
  s.root.refresh();
  CHECK(s.root.images().empty());
  CHECK(!w.publish(solid(4 * kCellW, 2 * kCellH, 2)));  // a writer that was late: refused, not kept
  slot.setAllowed(true);
  s.root.refresh();
  CHECK(s.root.images().empty());  // not the stale reading
  CHECK(w.publish(solid(4 * kCellW, 2 * kCellH, 3)));
  s.root.refresh();
  CHECK(s.root.images().size() == 1 && s.root.images()[0].image->pixels.front() == 3);
}

TEST(slot_is_fresh_from_a_publish_until_the_compositor_has_shown_it) {
  Screen s;
  ImageSlot slot(s.root, 0, 0, 2, 4);
  ImageSlotWriter w = slot.writer();
  slot.setAllowed(true);
  s.root.refresh();
  CHECK(!slot.fresh());
  CHECK(w.publish(solid(4 * kCellW, 2 * kCellH, 1)));
  CHECK(slot.fresh());
  s.root.refresh();
  CHECK(!slot.fresh());
  slot.setAllowed(false);  // the picture goes, and a frame has to show that
  CHECK(slot.fresh());
}

TEST(slot_paused_keeps_its_picture_and_refuses_publishes_until_resumed) {
  Screen s;
  PlatformEventLoop loop;
  int wanted = 0;
  FrameRequests requests(loop, [&] { wanted++; });
  ImageSlot slot(s.root, 0, 0, 2, 4, requests.requester());
  ImageSlotWriter w = slot.writer();
  slot.setAllowed(true);
  s.root.refresh();
  CHECK(w.wanted());
  CHECK(w.publish(solid(4 * kCellW, 2 * kCellH, 1)));
  slot.setPaused(true);
  CHECK(!w.wanted());
  CHECK(w.open());
  CHECK(!w.publish(solid(4 * kCellW, 2 * kCellH, 2)));  // late: refused
  s.root.refresh();
  CHECK(s.root.images().size() == 1 && s.root.images()[0].image->pixels.front() == 1);  // still the last one
  slot.setPaused(false);
  CHECK(w.wanted());
  CHECK(w.publish(solid(4 * kCellW, 2 * kCellH, 3)));
  s.root.refresh();
  CHECK(s.root.images()[0].image->pixels.front() == 3);
  // Disallowing, unlike pausing, clears.
  slot.setPaused(true);
  slot.setAllowed(false);
  s.root.refresh();
  CHECK(s.root.images().empty());
}

TEST(slot_pauses_under_a_backdrop_when_asked_and_resumes_when_it_goes) {
  Screen s;
  ImageSlot slot(s.root, 0, 0, 2, 4);
  ImageSlotWriter w = slot.writer();
  slot.setAllowed(true);
  s.root.refresh();
  slot.setPauseUnderBackdrop(true);
  CHECK(w.publish(solid(4 * kCellW, 2 * kCellH, 1)));
  auto scrim = s.root.createChild();
  scrim->setBackdrop(Backdrop{ 2, 0.3f });
  for (int r = 0; r < s.root.getDim().first; r++) scrim->putstr(r, 0, std::string(static_cast<size_t>(s.root.getDim().second), ' '));
  s.root.refresh();
  CHECK(slot.paused());
  CHECK(!w.wanted());
  CHECK(!w.publish(solid(4 * kCellW, 2 * kCellH, 2)));
  scrim->setBackdrop(Backdrop{});
  scrim->erase();
  s.root.refresh();
  CHECK(!slot.paused());
  CHECK(w.wanted());
  // A slot that did not ask is left alone under the same backdrop.
  ImageSlot other(s.root, 3, 0, 2, 4);
  other.setAllowed(true);
  s.root.refresh();
  CHECK(other.writer().publish(solid(4 * kCellW, 2 * kCellH, 5)));
  scrim->setBackdrop(Backdrop{ 2, 0.3f });
  for (int r = 0; r < s.root.getDim().first; r++) scrim->putstr(r, 0, std::string(static_cast<size_t>(s.root.getDim().second), ' '));
  s.root.refresh();
  CHECK(slot.paused() && !other.paused());
}

// The proof of the design: a thread publishes as fast as it can while the UI thread composes frames and the
// plane is destroyed in the middle. Meant to be run under ThreadSanitizer (cmake -DCELLUI_ENABLE_TSAN=ON); it
// also checks what a data race would break: every picture the compositor sees is whole (one colour in all its
// pixels), versions never go back, and the writer stops by itself when the slot closes.
TEST(slot_snapshot_holds_geometry_style_and_a_generation_that_changes_with_either) {
  Screen s;
  ImageSlot slot(s.root, 0, 0, 2, 4);
  ImageSlotWriter w = slot.writer();
  s.root.refresh();
  auto first = w.snapshot();
  CHECK(first->style && first->geometry.width == 4 * kCellW);
  CHECK(w.snapshot()->generation == first->generation);  // nothing changed: the same snapshot
  slot.setRect(0, 0, 2, 4);
  s.root.refresh();
  CHECK(w.snapshot()->generation == first->generation);  // same rectangle: not a change
  slot.setRect(0, 0, 3, 4);
  s.root.refresh();
  auto second = w.snapshot();
  CHECK(second->generation > first->generation && second->geometry.height == 3 * kCellH);
  CHECK(first->geometry.height == 2 * kCellH);  // a snapshot held does not change

  s.styles.window_bg_color = Color("#00ff00");
  s.root.restyleSlots();
  s.root.refresh();
  auto third = w.snapshot();
  CHECK(third->generation > second->generation);
  CHECK(third->style.get() != second->style.get());
  CHECK(third->style->window_bg_color == s.styles.window_bg_color);
  CHECK(second->style->window_bg_color != s.styles.window_bg_color);  // the old one is as it was
}

TEST(slot_geometry_change_keeps_the_picture_until_the_writer_redraws) {
  Screen s;
  ImageSlot slot(s.root, 0, 0, 2, 4);
  slot.setAllowed(true);
  s.root.refresh();
  ImageSlotWriter w = slot.writer();
  CHECK(w.publish(solid(4 * kCellW, 2 * kCellH, 7)));
  s.root.refresh();
  CHECK(s.root.images().size() == 1);
  slot.setRect(0, 0, 3, 5);
  s.root.refresh();
  CHECK(s.root.images().size() == 1);
}

TEST(slot_resume_and_allowing_again_are_new_generations) {
  Screen s;
  ImageSlot slot(s.root, 0, 0, 2, 4);
  ImageSlotWriter w = slot.writer();
  slot.setAllowed(true);
  s.root.refresh();
  uint64_t g = w.snapshot()->generation;
  slot.setPaused(true);
  CHECK(w.snapshot()->generation == g);
  slot.setPaused(false);
  CHECK(w.snapshot()->generation > g);
  g = w.snapshot()->generation;
  slot.setPaused(false);  // not a resume
  CHECK(w.snapshot()->generation == g);
  slot.setAllowed(false);
  slot.setAllowed(true);
  s.root.refresh();
  CHECK(w.snapshot()->generation > g);
}

TEST(slot_a_slot_made_after_a_style_change_gets_the_current_style_and_closed_slots_are_forgotten) {
  Screen s;
  s.styles.window_bg_color = Color("#ff0000");
  ImageSlot a(s.root, 0, 0, 2, 4);
  s.styles.window_bg_color = Color("#00ff00");
  s.root.restyleSlots();
  ImageSlot b(s.root, 0, 0, 2, 4);
  s.root.refresh();
  CHECK(b.writer().snapshot()->style->window_bg_color == s.styles.window_bg_color);
  CHECK(a.writer().snapshot()->style->window_bg_color == s.styles.window_bg_color);
  a.close();
  s.root.restyleSlots();  // prunes
  CHECK(b.open());
}

TEST(slot_a_theme_change_while_the_writer_publishes) {
  Screen s;
  ImageSlot slot(s.root, 0, 0, 2, 4);
  slot.setAllowed(true);
  s.root.refresh();
  ImageSlotWriter w = slot.writer();
  std::atomic<bool> stop{ false };
  std::atomic<uint64_t> seen_changes{ 0 };
  std::thread writer([&, w = std::move(w)]() mutable {
    uint64_t last = 0;
    while (!stop.load()) {
      auto snap = w.snapshot();
      // Read the whole snapshot, as a painter does: colours must be those of one theme.
      const Color bg = snap->style->window_bg_color;
      const Color fg = snap->style->window_fg_color;
      if (snap->generation != last) { last = snap->generation; seen_changes++; }
      Picture p = solid(4 * kCellW, 2 * kCellH, 1);
      p.pixels[0] = bg == fg ? 2u : 1u;
      w.publish(std::move(p));
    }
  });
  // For as long as it takes the writer to have drawn with two of them: a busy machine may start it late.
  const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(20);
  for (int i = 0; i < 200 || (seen_changes.load() < 2 && std::chrono::steady_clock::now() < deadline); i++) {
    s.styles.applyTheme(i % 2 ? Theme::dark() : Theme::light());
    s.root.restyleSlots();
    s.root.refresh();
  }
  stop = true;
  writer.join();
  CHECK(seen_changes.load() >= 2);
}

TEST(slot_publishing_thread_and_composing_ui_thread_with_the_plane_destroyed_in_the_middle) {
  Screen s;
  PlatformEventLoop loop;
  std::atomic<int> frames_wanted{ 0 };
  FrameRequests requests(loop, [&] { frames_wanted.fetch_add(1); });
  auto child = s.root.createChild();
  child->resize(6, 12);
  child->move(1, 1);
  ImageSlot slot(*child, 0, 0, 4, 8, requests.requester());
  slot.setAllowed(true);
  s.root.refresh();

  std::atomic<uint64_t> published{ 0 }, refused{ 0 };
  std::atomic<bool> writer_stopped{ false };
  std::thread writer([w = slot.writer(), &published, &refused, &writer_stopped]() mutable {
    const int width = 8 * kCellW, height = 4 * kCellH;
    uint32_t n = 0;
    // Stops by itself, with nothing to join it from the UI thread's teardown.
    while (w.open()) {
      if (!w.wanted()) continue;
      (w.publish(solid(width, height, ++n)) ? published : refused).fetch_add(1);
    }
    // And a publish after the close does nothing.
    if (w.publish(solid(width, height, 0))) published.fetch_add(1);
    writer_stopped = true;
  });

  uint64_t last_version = 0, seen = 0, torn = 0, backwards = 0;
  auto compose = [&] {
    s.root.refresh();
    loop.iterate(false);
    for (const ImagePlacement & p : s.root.images()) {
      seen++;
      if (p.image->version < last_version) backwards++;
      last_version = p.image->version;
      uint32_t first = p.image->pixels.front();
      for (uint32_t px : p.image->pixels) {
        if (px != first) {
          torn++;
          break;
        }
      }
    }
  };
  while (published.load() < 50) compose();
  for (int i = 0; i < 300; i++) compose();
  child.reset();  // the plane goes in the middle; the handle outlives it
  CHECK(!slot.open());
  for (int i = 0; i < 20; i++) compose();
  CHECK(s.root.images().empty());
  auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
  while (!writer_stopped && std::chrono::steady_clock::now() < deadline) std::this_thread::yield();
  writer.join();

  CHECK(writer_stopped);
  CHECK(seen > 0);
  CHECK(torn == 0);
  CHECK(backwards == 0);
  CHECK(published.load() >= 50);
  CHECK(frames_wanted.load() > 0);
  // The writer draws once for each frame composed: coalescing is by consumption now, so no wake is lost to a flood.
  // (And once for the slot opened, once for its plane gone.)
  CHECK(requests.wakes() <= published.load() + 2);
  CHECK(published.load() <= slot.loads() + 2);
}

TEST(slot_wants_another_picture_only_once_the_compositor_has_taken_the_last) {
  Screen s;
  ImageSlot slot(s.root, 0, 0, 2, 4);
  ImageSlotWriter w = slot.writer();
  slot.setAllowed(true);
  s.root.refresh();
  CHECK(w.wanted() && w.accepting());
  CHECK(w.publish(solid(32, 32, 0xff0000ffu)));
  CHECK(!w.wanted() && w.accepting());  // waiting for a frame: keep readings, draw nothing
  s.root.refresh();
  CHECK(w.wanted());  // composed: one picture for the frame
  CHECK(slot.loads() == 1);
  s.root.refresh();  // a frame with nothing new takes nothing and changes nothing
  CHECK(w.wanted());
}

TEST(slot_waiting_picture_is_forgotten_when_cleared_disallowed_or_paused_and_resumed) {
  Screen s;
  ImageSlot slot(s.root, 0, 0, 2, 4);
  ImageSlotWriter w = slot.writer();
  slot.setAllowed(true);
  s.root.refresh();
  w.publish(solid(32, 32, 1));
  slot.clear();
  CHECK(w.wanted());
  w.publish(solid(32, 32, 2));
  slot.setAllowed(false);
  slot.setAllowed(true);
  s.root.refresh();
  CHECK(w.wanted());  // nothing is waiting for a picture that is gone
  // A paused slot still loads each frame, so the picture that waited is taken and resuming leaves nothing stuck.
  w.publish(solid(32, 32, 3));
  slot.setPaused(true);
  CHECK(!w.accepting() && !w.wanted());
  s.root.refresh();
  slot.setPaused(false);
  CHECK(w.wanted());
}

TEST(slot_new_geometry_while_a_picture_waits_is_drawn_after_one_frame_of_the_old) {
  Screen s;
  ImageSlot slot(s.root, 0, 0, 2, 4);
  ImageSlotWriter w = slot.writer();
  slot.setAllowed(true);
  s.root.refresh();
  w.publish(solid(32, 32, 1));
  const uint64_t before = w.snapshot()->generation;
  slot.setRect(0, 0, 3, 5);
  CHECK(!w.wanted());
  s.root.refresh();
  CHECK(w.snapshot()->generation != before);
  CHECK(w.wanted());
}

TEST(optional_producer_tag_follows_published_picture) {
  Screen s;
  ImageSlot scope(s.root, 0, 0, 2, 4), meter(s.root, 3, 0, 2, 4);
  scope.setAllowed(true);
  meter.setAllowed(true);
  s.root.refresh();
  auto scope_writer = scope.writer(OptionalFeature::PREVIEWS);
  auto meter_writer = meter.writer();
  CHECK(scope_writer.publish(solid(4 * kCellW, 2 * kCellH, 5)));
  CHECK(meter_writer.publish(solid(4 * kCellW, 2 * kCellH, 7)));
  s.root.refresh();
  CHECK(s.root.images().size() == 2);
  for (const auto & placed : s.root.images()) {
    if (placed.row == 0) CHECK(placed.image->optional_feature == OptionalFeature::PREVIEWS);
    else CHECK(!placed.image->optional_feature);
  }
}


TEST(slot_publishes_immutable_graphics_and_the_latest_recording_wins) {
  Screen s;
  ImageSlot slot(s.root, 1, 2, 2, 3);
  slot.setAllowed(true);
  s.root.refresh();
  auto writer = slot.writer();
  auto record = [](Color ink) {
    graphics::Context ctx(48, 48);
    ctx.fillStyle = ink;
    ctx.fillRect(0, 0, 48, 48);
    return std::move(ctx).finish(graphics::ColorRange::SDR);
  };
  auto first = record(Color(255, 0, 0)), latest = record(Color(0, 255, 0));
  bool accepted = false;
  std::thread producer([&] {
    accepted = writer.wanted() && writer.publish(first) && !writer.wanted() &&
               writer.accepting() && writer.publish(latest);
  });
  producer.join();
  CHECK(accepted && !writer.wanted() && slot.published() == 2 && slot.loads() == 0);
  bool found = false;
  for (const auto & node : s.root.sceneOwner().describe()) {
    if (const auto * drawing = std::get_if<scene::GraphicsContent>(&node.content)) {
      CHECK(drawing->recording == latest);
      found = true;
    }
  }
  CHECK(found && s.root.images().empty());
  s.root.refresh();
  CHECK(writer.wanted() && slot.loads() == 1 && s.root.images().size() == 1);
  if (s.root.images().size() != 1) return;
  auto image = s.root.images().front().image;
  CHECK(image->width == 48 && image->height == 48 && image->pixels.front() == Image::pack(0, 255, 0));
  CHECK(s.imageCells() == 6);  // the slot clips the larger recording
  // A second publication of the same recording is consumed, but reuses
  // the picture (including its backend upload version).
  CHECK(writer.publish(latest));
  s.root.refresh();
  CHECK(slot.loads() == 2 && writer.wanted());
  CHECK(s.root.images().size() == 1 && s.root.images().front().image == image);
  slot.setPaused(true);
  CHECK(!writer.wanted() && !writer.publish(first));
  s.root.refresh();
  CHECK(s.root.images().size() == 1 && s.root.images().front().image == image);
  slot.setPaused(false);
  CHECK(writer.wanted());
  slot.clear();
  s.root.refresh();
  CHECK(s.root.images().empty() && writer.wanted());
  slot.setAllowed(false);
  s.root.refresh();
  CHECK(!writer.publish(latest));
  slot.close();
  CHECK(!writer.open() && !writer.publish(latest));
  ImageSlotWriter inert;
  CHECK(!inert.publish(latest));
  CHECK(!inert.publish(std::shared_ptr<const Graphics>{}));
}

TEST(slot_graphics_attribution_is_part_of_the_raster_cache_identity) {
  Screen s;
  ImageSlot preview(s.root, 0, 0, 2, 4), meter(s.root, 3, 0, 2, 4);
  preview.setAllowed(true);
  meter.setAllowed(true);
  s.root.refresh();
  auto scope_writer = preview.writer(OptionalFeature::PREVIEWS), meter_writer = meter.writer();
  graphics::Context ctx(32, 32);
  ctx.fillStyle = Color(80, 120, 160);
  ctx.fillRect(0, 0, 32, 32);
  auto list = std::move(ctx).finish(graphics::ColorRange::SDR);
  CHECK(scope_writer.publish(list) && meter_writer.publish(list));
  {
    FeatureStageCapture stages;
    s.root.refresh();
    CHECK(stages.costs()[static_cast<size_t>(OptionalFeature::PREVIEWS)].has_value());
  }
  CHECK(s.root.images().size() == 2);
  if (s.root.images().size() != 2) return;
  std::shared_ptr<const Image> scope, essential;
  for (const auto & placed : s.root.images()) {
    if (placed.row == 0) {
      scope = placed.image;
      CHECK(scope->optional_feature == OptionalFeature::PREVIEWS);
    } else {
      essential = placed.image;
      CHECK(!essential->optional_feature);
    }
  }
  CHECK(scope && essential && scope != essential && scope->pixels == essential->pixels);
  CHECK(scope_writer.publish(list) && meter_writer.publish(list));
  {
    FeatureStageCapture stages;
    s.root.refresh();
    CHECK(!stages.costs()[static_cast<size_t>(OptionalFeature::PREVIEWS)].has_value());
  }
  for (const auto & placed : s.root.images()) CHECK(placed.image == (placed.row == 0 ? scope : essential));
}

TEST(slot_graphics_uses_the_current_display_format_without_requiring_a_new_publish) {
  Screen s;
  ImageSlot slot(s.root, 0, 0, 2, 4);
  slot.setAllowed(true);
  s.root.refresh();
  auto writer = slot.writer();
  TraceLook look{Color(10, 10, 10), Color(200, 200, 200), std::nullopt};
  look.light_from = LightFrom::HEIGHT;
  const auto recording = trace_image::record(std::vector<float>{0.0f, 1.0f, 0.3f}, look, 32, 32);
  CHECK(writer.publish(recording));
  s.root.refresh();
  CHECK(slot.loads() == 1 && s.root.images().size() == 1);
  if (s.root.images().size() != 1) return;
  auto sdr = s.root.images().front().image;
  CHECK(!sdr->isHdr());
  s.root.setHdrPictures(true);
  s.root.refresh();
  CHECK(slot.loads() == 1 && writer.wanted() && s.root.images().size() == 1);
  if (s.root.images().size() != 1) return;
  CHECK(s.root.images().front().image->isHdr() && s.root.images().front().image != sdr);
}
