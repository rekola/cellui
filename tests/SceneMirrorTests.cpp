#include "TestFramework.h"

#include <cellui/SurfacePlane.h>

#include <chrono>
#include <cstdio>
#include <cstdlib>

using namespace cellui;

namespace {
struct Failures {
  std::vector<std::string> messages;
  Failures() { SurfacePlane::setSceneCheckFailure([this](const std::string & m) { messages.push_back(m); }); }
  ~Failures() { SurfacePlane::setSceneCheckFailure(nullptr); }
};
}  // namespace

TEST(scenemirror_is_brought_up_to_a_changing_plane_tree) {
  Failures failures;
  StyleProvider styles;
  CellBuffer b(10, 30);
  SurfacePlane root(b, styles);
  root.enableSceneChecks(true);
  CHECK(root.sceneChecksEnabled());
  root.refresh();
  auto first = root.createChild();
  first->resize(4, 10);
  first->move(1, 2);
  first->putstr(0, 0, "hello");
  auto second = root.createChild();
  second->resize(3, 6);
  second->setElevation(2);
  second->setBorder(Color(255, 0, 0), 1.5);
  second->putText(0, 0, 6, "text");
  auto grandchild = first->createChild();
  grandchild->resize(1, 3);
  grandchild->putstr(0, 0, "g");
  root.refresh();
  first->moveToTop();
  first->setVisible(false);
  second->setScrollOffset(0.25, 0);
  root.refresh();
  grandchild.reset();
  first->setVisible(true);
  first->erase();
  second.reset();
  first->resize(6, 12);
  root.refresh();
  CHECK(root.sceneChecks() == 4);
  CHECK(root.sceneCheckMismatches() == 0);
  CHECK(failures.messages.empty());
}

TEST(scenemirror_checks_can_be_turned_off_and_on) {
  StyleProvider styles;
  CellBuffer b(4, 10);
  SurfacePlane root(b, styles);
  root.enableSceneChecks(false);
  root.refresh();
  CHECK(!root.sceneChecksEnabled());
  CHECK(root.sceneChecks() == 0);
  auto child = root.createChild();
  child->resize(2, 2);
  root.enableSceneChecks(true);
  root.refresh();
  CHECK(root.sceneChecks() == 1);
  CHECK(root.sceneCheckMismatches() == 0);
}

TEST(scenemirror_composes_raised_planes_scrims_bands_and_scrolled_planes) {
  Failures failures;
  StyleProvider styles;
  CellBuffer b(12, 40);
  SurfacePlane root(b, styles);
  root.enableSceneChecks(true);
  root.setSmoothScroll(false);
  root.putstr(0, 0, "background");
  // A raised, bordered plane with rounded corners and a backdrop over it.
  auto dialog = root.createChild();
  dialog->resize(6, 20);
  dialog->move(3, 5);
  dialog->setElevation(2);
  dialog->setBorder(Color(255, 0, 0), 1.0);
  dialog->setCornerRadius(8);
  dialog->setBgColor(Color(10, 20, 30));
  dialog->putstr(1, 1, "dialog text");
  dialog->setLift(0.5f, false, true);
  dialog->putstr(2, 1, "lifted");
  auto scrim = root.createChild();
  scrim->resize(12, 40);
  scrim->setElevation(1);
  scrim->setScrim(true);
  Backdrop blur;
  blur.blur = 2;
  blur.dim = 0.3f;
  scrim->setBackdrop(blur);
  scrim->putstr(0, 0, " ");
  // A plane with a band, a blend and a translucent cell.
  auto strip = root.createChild();
  strip->resize(2, 10);
  strip->move(9, 20);
  Band band;
  band.row = 0;
  band.rows = 1;
  band.cols = 10;
  band.color = Color(255, 255, 0);
  band.alpha = 0.5f;
  strip->setBand(band);
  strip->setBgBlend(true);
  strip->setBgColor(Color(0, 80, 0));
  strip->putstr(0, 0, "strip");
  // A plane shifted by a part of a cell, and a hidden one.
  root.setSmoothScroll(true);
  auto scrolled = root.createChild();
  scrolled->resize(3, 8);
  scrolled->move(7, 1);
  scrolled->setScrollOffset(0.5, 0.25);
  scrolled->putstr(0, 0, "scrolled");
  auto hidden = root.createChild();
  hidden->resize(2, 2);
  hidden->setVisible(false);
  hidden->putstr(0, 0, "xx");
  root.refresh();
  const std::string text = b.toPlainText();
  CHECK(text.find("dialog text") != std::string::npos);
  CHECK(text.find("xx") == std::string::npos);  // the hidden plane
  // Raised areas for the dialog (with its border) and the scrim; layers set aside for the backdrop and the shifted planes.
  CHECK(root.takeElevations().size() >= 2);
  bool blurred = false;
  for (const BackdropLayer & layer : root.takeBackdropLayers()) blurred = blurred || layer.backdrop.active();
  CHECK(blurred);
  dialog->setElevation(3);
  strip->moveToTop();
  root.refresh();
  CHECK(root.sceneChecks() == 2);
  CHECK(root.sceneCheckMismatches() == 0);
  CHECK(failures.messages.empty());
}

#include <cellui/ImageSlot.h>

namespace {
Picture solidPicture(int width, int height, uint32_t value) {
  Picture p;
  p.width = width;
  p.height = height;
  p.pixels.assign(static_cast<size_t>(width) * static_cast<size_t>(height), value);
  return p;
}
}  // namespace

TEST(scenemirror_composes_pictures_and_slots) {
  Failures failures;
  StyleProvider styles;
  CellBuffer b(14, 40);
  SurfacePlane root(b, styles);
  root.enableSceneChecks(true);
  root.setCellPixelSize(16, 8);
  // A plane's own picture, and a shared one fitted into a box.
  auto own = root.createChild();
  own->resize(4, 10);
  own->move(1, 1);
  own->putstr(0, 0, "text");
  own->drawImageAt(1, 2, std::vector<uint32_t>(16 * 32, 0xff00ff00u), 16, 32, 7);
  own->drawSharedImageFitted(0, 5, 3, 4, ImageKey{"icon", 3}, 8, 8, [] { return std::vector<uint32_t>(64, 0xff0000ffu); });
  // Slots: one with a picture, one with none yet, one on a plane that is shifted by part of a cell.
  auto host = root.createChild();
  host->resize(4, 12);
  host->move(6, 20);
  ImageSlot with_picture(*host, 0, 0, 2, 6);
  ImageSlot empty(*host, 2, 0, 1, 3);
  with_picture.setAllowed(true);
  ImageSlotWriter writer = with_picture.writer();
  CHECK(writer.publish(solidPicture(48, 32, 0xff112233u)));
  root.setSmoothScroll(true);
  auto scrolled = root.createChild();
  scrolled->resize(3, 10);
  scrolled->move(9, 2);
  scrolled->setScrollOffset(0.5, 0);
  ImageSlot in_scrolled(*scrolled, 0, 0, 2, 5);
  in_scrolled.setAllowed(true);
  ImageSlotWriter scrolled_writer = in_scrolled.writer();
  CHECK(scrolled_writer.publish(solidPicture(40, 32, 0xff445566u)));
  root.refresh();
  // The own picture, the shared one and the two slots that have one; the empty slot shows nothing.
  CHECK(root.images().size() == 4);
  // The slot is cleared, another picture comes, and a blurred scrim goes over the first slot.
  with_picture.clear();
  CHECK(writer.publish(solidPicture(24, 16, 0xff778899u)));
  with_picture.setPauseUnderBackdrop(true);
  auto scrim = root.createChild();
  scrim->resize(14, 40);
  Backdrop blur;
  blur.blur = 2;
  blur.dim = 0.2f;
  scrim->setBackdrop(blur);
  for (int r = 0; r < 14; r++) scrim->putstr(r, 0, std::string(40, ' '));
  root.refresh();
  own->erase();
  empty.close();
  root.refresh();
  CHECK(root.images().size() == 2);
  CHECK(root.sceneChecks() == 3);
  CHECK(root.sceneCheckMismatches() == 0);
  CHECK(failures.messages.empty());
}

TEST(scenemirror_place_size_and_shown_reach_the_node_when_set_not_at_the_next_refresh) {
  StyleProvider styles;
  CellBuffer b(20, 40);
  SurfacePlane root(b, styles);
  root.refresh();
  auto child = root.createChild();
  auto & plane = static_cast<SurfacePlane &>(*child);
  plane.resize(5, 8);
  plane.move(3, 4);
  plane.setVisible(false);
  auto look = [&] {
    const_cast<scene::Owner &>(root.sceneOwner()).drain();
    for (const scene::NodeInfo & info : root.sceneOwner().describe()) {
      if (info.id == plane.sceneNode().id()) return info;
    }
    return scene::NodeInfo{};
  };
  scene::NodeInfo info = look();
  CHECK(info.id == plane.sceneNode().id() && info.id != 0);
  CHECK(info.position == scene::Position({3, 4}));
  CHECK(info.size == scene::Size({5, 8}));
  CHECK(!info.shown);
  plane.setVisible(true);
  CHECK(look().shown);
  const uint64_t id = plane.sceneNode().id();
  child.reset();
  const_cast<scene::Owner &>(root.sceneOwner()).drain();
  bool found = false;
  for (const scene::NodeInfo & info2 : root.sceneOwner().describe()) found = found || info2.id == id;
  CHECK(!found);
}

TEST(scenemirror_effects_reach_the_node_when_set_not_at_the_next_refresh) {
  StyleProvider styles;
  CellBuffer b(20, 40);
  SurfacePlane root(b, styles);
  root.refresh();
  auto child = root.createChild();
  auto & plane = static_cast<SurfacePlane &>(*child);
  plane.setElevation(3);
  plane.setBorder(Color(255, 0, 0), 2.0);
  plane.setDebugLabel("panel");
  plane.setMouseCursor(MouseCursor::POINTER);
  auto look = [&] {
    const_cast<scene::Owner &>(root.sceneOwner()).drain();
    for (const scene::NodeInfo & info : root.sceneOwner().describe()) {
      if (info.id == plane.sceneNode().id()) return info;
    }
    return scene::NodeInfo{};
  };
  scene::NodeInfo info = look();
  CHECK(info.effects.elevation == 3);
  CHECK(info.effects.border.has_value());
  CHECK(info.effects.label == "panel");
  CHECK(info.effects.mouse_cursor == MouseCursor::POINTER);
  plane.setBorder(Color(255, 0, 0), 0.0);
  plane.setMouseCursor(MouseCursor::INHERIT);
  info = look();
  CHECK(!info.effects.border.has_value());
  CHECK(info.effects.mouse_cursor == MouseCursor::INHERIT);
}

TEST(scenemirror_scroll_and_raising_reach_the_nodes_when_set_not_at_the_next_refresh) {
  StyleProvider styles;
  CellBuffer b(20, 40);
  SurfacePlane root(b, styles);
  root.setSmoothScroll(true);
  root.refresh();
  auto first = root.createChild();
  auto second = root.createChild();
  auto & a = static_cast<SurfacePlane &>(*first);
  auto & c = static_cast<SurfacePlane &>(*second);
  auto look = [&](const SurfacePlane & plane) {
    const_cast<scene::Owner &>(root.sceneOwner()).drain();
    for (const scene::NodeInfo & info : root.sceneOwner().describe()) {
      if (info.id == plane.sceneNode().id()) return info;
    }
    return scene::NodeInfo{};
  };
  CHECK(look(a).order < look(c).order);
  a.moveToTop();
  CHECK(look(a).order > look(c).order);
  a.setScrollOffset(0.25, 0.5);
  CHECK(look(a).scroll == scene::Scroll({0.25, 0.5}));
  a.setScrollOffset(0, 0);
  CHECK(look(a).scroll == scene::Scroll({0, 0}));
}

TEST(scenemirror_a_plane_made_where_another_was_destroyed_is_not_taken_for_it) {
  Failures failures;
  StyleProvider styles;
  CellBuffer b(10, 30);
  SurfacePlane root(b, styles);
  root.enableSceneChecks(true);
  for (int i = 0; i < 20; i++) {
    auto plane = root.createChild();
    plane->resize(3, 5);
    root.refresh();
    plane.reset();
    // No refresh between: the next plane may take the address of the one just destroyed.
    auto next = root.createChild();
    next->resize(2, 4);
    next->putstr(0, 0, "x");
    root.refresh();
  }
  CHECK(root.sceneCheckMismatches() == 0);
  CHECK(failures.messages.empty());
}

TEST(scenemirror_only_a_plane_written_to_is_sent_and_a_plane_destroyed_dirty_leaves_nothing_behind) {
  Failures failures;
  StyleProvider styles;
  CellBuffer b(10, 30);
  SurfacePlane root(b, styles);
  root.enableSceneChecks(true);
  auto kept = root.createChild();
  kept->resize(3, 10);
  kept->putstr(0, 0, "a");
  root.refresh();
  // Written to and destroyed before a refresh.
  auto gone = root.createChild();
  gone->resize(2, 4);
  gone->putstr(0, 0, "z");
  gone.reset();
  kept->putstr(1, 0, "b");
  root.refresh();
  kept->erase();
  root.refresh();
  root.refresh();
  CHECK(root.sceneCheckMismatches() == 0);
  CHECK(failures.messages.empty());
}

TEST(scenemirror_a_plane_detached_by_its_parents_destruction_leaves_the_written_list) {
  StyleProvider styles;
  CellBuffer b(10, 30);
  SurfacePlane root(b, styles);
  root.enableSceneChecks(true);
  auto parent = root.createChild();
  auto child = parent->createChild();
  auto grandchild = child->createChild();
  root.refresh();
  child->putstr(0, 0, "x");
  grandchild->putstr(0, 0, "y");
  parent.reset();
  // Both are detached now, and go before the next refresh.
  grandchild.reset();
  child.reset();
  root.refresh();
  CHECK(root.sceneCheckMismatches() == 0);
}

TEST(a_setter_is_applied_as_it_is_made_so_nothing_queues_where_nothing_refreshes) {
  StyleProvider styles;
  CellBuffer b(10, 30);
  SurfacePlane root(b, styles);
  auto child = root.createChild();
  for (int i = 0; i < 100; i++) child->move(i % 2, 0);
  child->setElevation(1);
  child->setVisible(false);
  CHECK(root.sceneOwner().queued() == 0);
}

TEST(a_publication_only_tree_has_no_frame) {
  StyleProvider styles;
  SurfacePlane root(10, 30, styles);
  auto child = root.createChild();
  child->setElevation(1);
  child->putstr(0, 0, "x");
  root.refresh();
  CHECK(root.sceneComposes() == 0);
  CHECK(root.takeElevations().empty());
  CHECK(root.images().empty());
  CHECK(!root.cursorPosition());
}

TEST(a_root_display_setting_reaches_the_scene_at_the_next_refresh) {
  StyleProvider styles;
  CellBuffer b(10, 30);
  SurfacePlane root(b, styles);
  root.refresh();
  auto display = [&] { return root.sceneOwner().display(); };
  root.setDefaultColors(Color(1, 2, 3), Color(4, 5, 6));
  root.refresh();
  CHECK(display().default_fg == Color(1, 2, 3) && display().default_bg == Color(4, 5, 6));
  root.setDisplayScale(2.0);
  root.refresh();
  CHECK(display().scale == 2.0);
  root.setHdrPictures(true);
  root.refresh();
  CHECK(display().hdr);
  root.setSmoothScroll(true);
  root.refresh();
  CHECK(display().smooth_scroll);
  root.setCellPixelSize(16, 8);
  root.refresh();
  CHECK(display().cell_height == 16 && display().cell_width == 8);
  b = CellBuffer(12, 40);
  root.resize(12, 40);
  root.refresh();
  CHECK(display().size == scene::Size({12, 40}));
  // The same values again change nothing, so the frame is reused.
  const size_t composed = root.sceneComposes();
  root.setDefaultColors(Color(1, 2, 3), Color(4, 5, 6));
  root.setDisplayScale(2.0);
  root.setCellPixelSize(16, 8);
  root.refresh();
  CHECK(root.sceneComposes() == composed);
}

TEST(a_new_cell_size_resizes_the_picture_nodes_of_planes_not_written_to) {
  StyleProvider styles;
  CellBuffer b(10, 30);
  SurfacePlane root(b, styles);
  root.setCellPixelSize(16, 8);
  auto child = root.createChild();
  child->resize(8, 20);
  child->drawImageAt(0, 0, std::vector<uint32_t>(32 * 32, 0xffffffffu), 32, 32, 1);
  root.refresh();
  auto pictureSize = [&] {
    for (const scene::NodeInfo & info : root.sceneOwner().describe()) {
      if (info.effects.picture) return info.size;
    }
    return scene::Size{};
  };
  CHECK(pictureSize() == scene::Size({2, 4}));
  root.setCellPixelSize(32, 16);
  root.refresh();
  CHECK(pictureSize() == scene::Size({1, 2}));
}

TEST(a_refresh_with_nothing_applied_reuses_the_last_frame_and_a_change_composes_again) {
  StyleProvider styles;
  CellBuffer b(10, 30);
  SurfacePlane root(b, styles);
  root.enableSceneChecks(true);
  auto child = root.createChild();
  child->resize(3, 10);
  child->putstr(0, 0, "hello");
  child->setElevation(1);
  root.refresh();
  const size_t composed = root.sceneComposes();
  CHECK(composed >= 1);
  (void) root.takeElevations();
  (void) root.takeHitAreas();
  // Nothing was written: the same frame comes out again, without composing.
  root.refresh();
  CHECK(root.sceneComposes() == composed);
  CHECK(root.sceneReuses() == 1);
  CHECK(root.takeElevations().size() == 1);
  root.refresh();
  CHECK(root.sceneReuses() == 2);
  CHECK(root.takeElevations().size() == 1);
  // A write composes again, and shows.
  child->putstr(1, 0, "world");
  root.refresh();
  CHECK(root.sceneComposes() == composed + 1);
  CHECK(b.at(1, 0).text == "w");
}

// Not a test: what a refresh with nothing changed costs, composed and reused (CELLUI_BENCH_IDLE=1).
TEST(scenemirror_idle_refresh_cost_when_asked_for) {
  if (!std::getenv("CELLUI_BENCH_IDLE")) return;
  StyleProvider styles;
  CellBuffer b(60, 200);
  SurfacePlane root(b, styles);
  root.enableSceneChecks(false);
  std::vector<std::unique_ptr<Plane>> planes;
  for (int i = 0; i < 40; i++) {
    auto p = root.createChild();
    p->resize(10, 40);
    p->move(i % 6 * 8, i % 5 * 40);
    p->setElevation(static_cast<float>(i % 3));
    for (int r = 0; r < 10; r++) p->putstr(r, 0, "some text in the plane number " + std::to_string(i));
    planes.push_back(std::move(p));
  }
  root.refresh();
  constexpr int kRounds = 300;
  auto timed = [&](bool compose_each) {
    const auto start = std::chrono::steady_clock::now();
    for (int i = 0; i < kRounds; i++) {
      if (compose_each) root.composeNextRefresh();
      root.refresh();
      (void) root.takeHitAreas();
      (void) root.takeBackdropLayers();
      (void) root.takeElevations();
      (void) root.takeTextRuns();
      (void) root.takeMouseCursors();
      (void) root.takeBorders();
    }
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count() / kRounds;
  };
  const double composed = timed(true), reused = timed(false);
  std::fprintf(stderr, "idle refresh: composed %lld us, reused %lld us\n", static_cast<long long>(composed * 1000), static_cast<long long>(reused * 1000));
}
