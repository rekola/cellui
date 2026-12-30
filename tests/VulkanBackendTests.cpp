#include "TestFramework.h"
#include "VulkanFixtureSkip.h"

#include "Backend.h"
#include "OffscreenHost.h"

#include <cellui/SurfacePlane.h>
#include <cellui/Gallery.h>

#include <cmath>
#include <cstdlib>
#include <cstring>
#include <set>
#include <chrono>
#include <cstdio>
#include <thread>
#include <utility>

using cellui::CellBuffer;
using cellui::Color;
using namespace cellui::vulkan;

namespace {

struct Fixture {
  std::unique_ptr<Backend> backend;
  OffscreenHost * host = nullptr;
  Fixture(int rows = 4, int cols = 6) {
    HostMetrics m;
    m.rows = rows;
    m.cols = cols;
    m.cell_w = 8;
    m.cell_h = 16;
    auto owned = std::make_unique<OffscreenHost>(m);
    host = owned.get();
    std::string error;
    backend = Backend::create(std::move(owned), true, &error);
    if (!backend) vulkanFixtureUnavailable("no Vulkan device", error.c_str());
  }
  explicit operator bool() const { return backend != nullptr; }
  // The 8-bit pixels last shown, RGBA, row 0 first.
  std::vector<uint8_t> shown() {
    std::vector<uint8_t> bytes;
    std::string error;
    backend->device().download(host->shown(), bytes, &error);
    return bytes;
  }
};

}  // namespace

TEST(vulkan_backend_describes_its_device_and_driver) {
  Fixture f;
  if (!f.backend) return;
  const DeviceInfo & info = f.backend->device().info();
  const std::string text = f.backend->description();
  CHECK(!info.driver.empty());
  CHECK(text.find(info.name) != std::string::npos);
  CHECK(text.find(info.driver) != std::string::npos);
}

TEST(vulkan_backend_says_what_it_can_do) {
  Fixture f;
  if (!f) return;
  const cellui::DisplayInfo & d = f.backend->display();
  CHECK(d.pictures && d.hdr_pictures && d.smooth_scroll && d.proportional_text && d.frosted_popups && d.cell_borders);
  CHECK(d.hdr.has_value());
  CHECK(d.cell_px_width == 8 && d.cell_px_height == 16);
  CHECK(d.keymap_profile == cellui::KeymapProfile::DESKTOP);
  CHECK(f.backend->wantsFrameInfo());
  CHECK(f.backend->rows() == 4 && f.backend->cols() == 6);
}

TEST(vulkan_backend_presents_a_frame_through_the_host_as_srgb) {
  Fixture f;
  if (!f) return;
  CellBuffer frame(4, 6);
  frame.put(1, 2, {.text = " ", .bg = Color(200, 100, 50)});
  f.backend->present(frame);
  CHECK(f.backend->lastError().empty());
  CHECK(f.backend->frameCount() == 1);
  CHECK(f.host->shownCount() == 1);
  const std::vector<uint8_t> bytes = f.shown();
  const size_t at = (static_cast<size_t>(20) * 48 + 20) * 4;  // the middle of cell (1, 2)
  CHECK(bytes.size() == 48 * 64 * 4);
  CHECK(bytes[at] == 200 && bytes[at + 1] == 100 && bytes[at + 2] == 50);
}

TEST(vulkan_backend_freezes_backdrops_for_quality_not_cadence) {
  Fixture f;
  if (!f) return;
  CellBuffer frame(4, 6), below(4, 6);
  cellui::FrameInfo info;
  info.backdrops.push_back({std::move(below), cellui::Backdrop{1, 0.3f}, 0, 0, 4, 6, std::nullopt, 2, 1});
  f.backend->setQualityPin(cellui::QualityLevel::FULL);
  f.backend->setCadencePin(2u);
  f.backend->present(frame, {}, {}, &info);
  CHECK(f.backend->lastError().empty());
  CHECK(f.backend->renderer().frozenBackdropsKept() == 0);
  f.backend->setQualityPin(cellui::QualityLevel::ECONOMY);
  f.backend->present(frame, {}, {}, &info);
  CHECK(f.backend->lastError().empty());
  CHECK(f.backend->renderer().frozenBackdropsKept() == 1);
  f.backend->setQualityPin(cellui::QualityLevel::MINIMAL);
  f.backend->present(frame, {}, {}, &info);
  CHECK(f.backend->lastError().empty());
  CHECK(f.backend->renderer().frozenBackdropsKept() == 1);
  CHECK(f.backend->renderer().frozenBackdropHits() == 1);
  f.backend->setQualityPin(cellui::QualityLevel::FULL);
  f.backend->present(frame, {}, {}, &info);
  CHECK(f.backend->lastError().empty());
  CHECK(f.backend->renderer().frozenBackdropHits() == 1);
}

TEST(vulkan_backend_hands_out_a_frame_once_however_often_it_is_asked) {
  Fixture f;
  if (!f) return;
  int frames = 0;
  f.backend->setFrameHandler([&](int64_t) { frames++; });
  f.backend->requestFrame();
  f.backend->requestFrame();
  f.backend->eventLoop().iterate(false);
  CHECK(frames == 1);
  f.backend->eventLoop().iterate(false);
  CHECK(frames == 1);  // nothing asked again
  f.backend->requestFrame();
  f.backend->eventLoop().iterate(false);
  CHECK(frames == 2);
}

TEST(vulkan_backend_says_how_many_frames_a_second_it_shows) {
  Fixture f;
  if (!f) return;
  CellBuffer frame(f.backend->rows(), f.backend->cols());
  f.backend->setFrameHandler([&](int64_t) {
    f.backend->requestAutonomousFrame();
    f.backend->present(frame);
  });
  int told = 0;
  f.backend->setLinkHandler([&](const cellui::LinkStatus &) { told++; });
  f.backend->requestFrame();
  const auto end = std::chrono::steady_clock::now() + std::chrono::seconds(10);
  while (told == 0 && std::chrono::steady_clock::now() < end) {
    f.backend->eventLoop().iterate(false);
    std::this_thread::sleep_for(std::chrono::milliseconds(1));
  }
  CHECK(told > 0);
  CHECK(f.backend->linkStatus().description.ends_with(" fps"));
}

TEST(vulkan_backend_follows_the_hosts_size_and_draws_the_new_one) {
  Fixture f;
  if (!f) return;
  f.host->resize(3, 5);
  const auto events = f.backend->poll();
  CHECK(events.size() == 1 && events[0].type == cellui::BackendEvent::Type::RESIZE);
  CHECK(f.backend->rows() == 3 && f.backend->cols() == 5);
  CellBuffer frame(3, 5);
  f.backend->present(frame);
  CHECK(f.backend->lastError().empty());
  CHECK(f.host->shown().width() == 40 && f.host->shown().height() == 48);
}

TEST(vulkan_backend_measures_text_as_its_runs_are_set_in_cells) {
  Fixture f;
  if (!f) return;
  const auto measure = f.backend->makeTextMeasure();
  const double wide = measure->width("MMMM", cellui::kPlainFace);
  const double narrow = measure->width("iiii", cellui::kPlainFace);
  CHECK(narrow > 0.0 && wide > narrow);
  CHECK(measure->width("MMMM", cellui::kBoldFace) >= wide);
}

TEST(vulkan_backend_shows_the_gallery_page_and_draws_it_the_same_every_time) {
  Fixture f(72, 120);
  if (!f) return;
  const cellui::DisplayInfo & display = f.backend->display();
  cellui::Theme theme = cellui::Theme::dark();
  cellui::StyleProvider styles(theme);
  CellBuffer buffer(72, 120);
  cellui::SurfacePlane plane(buffer, styles);
  plane.setProportionalText(display.proportional_text);
  plane.setCellPixelSize(display.cell_px_height, display.cell_px_width);
  plane.setDisplayScale(display.display_scale);
  plane.setHdrPictures(display.hdr_pictures);
  cellui::Gallery gallery(plane, theme, f.backend->createCharts());
  plane.refresh();
  cellui::FrameInfo info;
  info.text_runs = plane.takeTextRuns();
  info.borders = plane.takeBorders();
  f.backend->present(buffer, {}, plane.images(), &info);
  CHECK(f.backend->lastError().empty());
  const std::vector<uint8_t> first = f.shown();
  CHECK(first.size() == 960u * 1152u * 4u);
  if (const char * dir = std::getenv("CELLUI_VULKAN_DUMP")) {
    if (std::FILE * out = std::fopen((std::string(dir) + "/gallery.ppm").c_str(), "wb")) {
      std::fprintf(out, "P6\n960 1152\n255\n");
      for (size_t i = 0; i + 3 < first.size(); i += 4) std::fwrite(&first[i], 1, 3, out);
      std::fclose(out);
    }
  }
  // The page has colour in it: many distinct pixels, not one wash.
  std::set<uint32_t> colours;
  for (size_t i = 0; i + 3 < first.size(); i += 4) {
    uint32_t c;
    std::memcpy(&c, &first[i], 4);
    colours.insert(c);
  }
  CHECK(colours.size() > 50);
  // The scene is finite everywhere (no NaN or infinity from any pass).
  std::vector<uint8_t> raw;
  std::string error;
  CHECK(f.backend->device().download(f.backend->scene(), raw, &error));
  bool finite = true;
  for (size_t i = 0; i + 1 < raw.size(); i += 2) {
    uint16_t h;
    std::memcpy(&h, &raw[i], 2);
    if (((h >> 10) & 0x1f) == 31) finite = false;
  }
  CHECK(finite);
  f.backend->present(buffer, {}, plane.images(), &info);
  CHECK(f.shown() == first);
}

namespace {

// A host whose frames end as the test says, and which can ask for a repaint.
class ScriptedHost : public OffscreenHost {
 public:
  using OffscreenHost::OffscreenHost;
  Shown next = Shown::SHOWN;
  bool want_retry = false, repaint = false;
  std::string why = "scripted";
  int shows = 0;
  cellui::HdrInfo output_hdr;
  std::optional<cellui::HdrInfo> requested_hdr;
  bool output_changed = false;
  std::optional<cellui::HdrInfo> hdr() const override { return output_hdr; }
  OutputReady updateOutput(std::string *) override {
    if (requested_hdr && *requested_hdr != output_hdr) {
      output_hdr = *requested_hdr;
      output_changed = repaint = true;
    }
    requested_hdr.reset();
    return OutputReady::READY;
  }
  bool takeOutputChanged() override { return std::exchange(output_changed, false); }
  Shown show(Renderer & renderer, Image & scene, std::string * error, bool * retry) override {
    shows++;
    if (next == Shown::SHOWN) return OffscreenHost::show(renderer, scene, error, retry);
    if (error) *error = why;
    if (retry) *retry = want_retry;
    return next;
  }
  bool takeRepaint() override {
    const bool was = repaint;
    repaint = false;
    return was;
  }
};

struct ScriptedFixture {
  std::unique_ptr<Backend> backend;
  ScriptedHost * host = nullptr;
  ScriptedFixture() {
    HostMetrics m;
    m.rows = 4;
    m.cols = 6;
    auto owned = std::make_unique<ScriptedHost>(m);
    host = owned.get();
    std::string error;
    backend = Backend::create(std::move(owned), true, &error);
    if (!backend) vulkanFixtureUnavailable("no Vulkan device", error.c_str());
  }
  explicit operator bool() const { return backend != nullptr; }
};

// What the backend said of failures since it was last asked.
std::vector<cellui::BackendEvent> failures(Backend & backend) {
  auto events = backend.poll();
  std::erase_if(events, [](const cellui::BackendEvent & e) { return e.type != cellui::BackendEvent::Type::FAILURE; });
  return events;
}

}  // namespace

TEST(vulkan_backend_says_a_failure_once_however_often_it_recurs_and_gives_up_on_a_run_of_them) {
  ScriptedFixture f;
  if (!f) return;
  CellBuffer frame(4, 6);
  f.backend->present(frame);
  CHECK(f.backend->frameCount() == 1 && failures(*f.backend).empty());
  f.host->next = Host::Shown::FAILED;
  for (int i = 0; i < 3; i++) f.backend->present(frame);
  auto said = failures(*f.backend);
  CHECK(said.size() == 1 && !said[0].fatal && said[0].text == "scripted");
  CHECK(!f.backend->dead());
  // A frame that gets through starts the count again.
  f.host->next = Host::Shown::SHOWN;
  f.backend->present(frame);
  CHECK(f.backend->frameCount() == 2);
  f.host->next = Host::Shown::FAILED;
  for (int i = 0; i < 10 && !f.backend->dead(); i++) f.backend->present(frame);
  CHECK(f.backend->dead());
  said = failures(*f.backend);
  CHECK(!said.empty() && said.back().fatal);
  const int shows = f.host->shows;
  f.backend->present(frame);
  CHECK(failures(*f.backend).empty() && f.host->shows == shows);  // nothing more is drawn or said
  CHECK(!f.backend->lastError().empty());
}

TEST(vulkan_backend_a_lost_host_is_fatal_at_once) {
  ScriptedFixture f;
  if (!f) return;
  f.host->next = Host::Shown::LOST;
  f.backend->present(CellBuffer(4, 6));
  CHECK(f.backend->dead());
  const auto said = failures(*f.backend);
  CHECK(said.size() == 1 && said[0].fatal);
}

TEST(vulkan_backend_a_skipped_frame_is_no_failure_and_is_asked_for_again_a_bounded_number_of_times) {
  ScriptedFixture f;
  if (!f) return;
  f.host->next = Host::Shown::SKIPPED;
  f.host->want_retry = true;
  f.backend->present(CellBuffer(4, 6));
  CHECK(failures(*f.backend).empty() && !f.backend->dead() && f.backend->frameCount() == 0);
  CHECK(f.backend->nextDeadline().has_value());
  for (int i = 0; i < 40; i++) {
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
    f.backend->eventLoop().iterate(false);
  }
  // The first try and five more, and then it waits for the next resize, expose or frame.
  CHECK(f.host->shows == 6);
  CHECK(!f.backend->nextDeadline().has_value());
  CHECK(failures(*f.backend).empty() && !f.backend->dead());
  // The surface comes back: the next frame is shown and the count starts again.
  f.host->next = Host::Shown::SHOWN;
  f.backend->present(CellBuffer(4, 6));
  CHECK(f.backend->frameCount() == 1);
}

TEST(vulkan_backend_a_skipped_frame_with_nothing_to_wait_for_is_not_retried) {
  ScriptedFixture f;
  if (!f) return;
  f.host->next = Host::Shown::SKIPPED;
  f.host->want_retry = false;  // a minimised window
  f.backend->present(CellBuffer(4, 6));
  CHECK(!f.backend->nextDeadline().has_value());
}

TEST(vulkan_backend_shows_the_last_scene_again_when_the_host_asks_without_the_application_drawing) {
  ScriptedFixture f;
  if (!f) return;
  // Nothing to show again before a first frame.
  f.host->repaint = true;
  f.backend->poll();
  CHECK(f.host->shows == 0);
  f.backend->present(CellBuffer(4, 6));
  CHECK(f.host->shows == 1);
  f.host->repaint = true;
  f.backend->poll();
  CHECK(f.host->shows == 2);
  f.backend->poll();
  CHECK(f.host->shows == 2);  // asked for once
  // It is the same scene: the application drew nothing.
  CHECK(f.backend->frameCount() == 1);
}

TEST(vulkan_backend_reports_installed_hdr_changes_and_repaints_retained_scene) {
  ScriptedFixture f;
  if (!f) return;
  auto hdr = cellui::HdrInfo{true, 4, 0, cellui::Gamut::UNKNOWN};
  f.host->requested_hdr = hdr;
  // Even before the first scene, the output capability is current.
  auto events = f.backend->poll();
  CHECK(events.size() == 1 && events[0].type == cellui::BackendEvent::Type::DISPLAY);
  CHECK(f.backend->display().hdr == hdr && f.backend->display().hdr_pictures);
  CHECK(f.host->shows == 0);
  f.backend->present(CellBuffer(4, 6));
  CHECK(f.host->shows == 1);
  hdr.peak = 2;
  f.host->requested_hdr = hdr;
  // A monitor's own DISPLAY event and the profile change need one notification.
  f.host->push(cellui::BackendEvent::makeDisplay());
  events = f.backend->poll();
  CHECK(events.size() == 1 && events[0].type == cellui::BackendEvent::Type::DISPLAY);
  CHECK(f.backend->display().hdr == hdr);
  CHECK(f.host->shows == 2 && f.backend->frameCount() == 1);
  f.host->requested_hdr = hdr;
  CHECK(f.backend->poll().empty() && f.host->shows == 2);
  f.host->requested_hdr = cellui::HdrInfo{};
  events = f.backend->poll();
  CHECK(events.size() == 1 && events[0].type == cellui::BackendEvent::Type::DISPLAY);
  CHECK(f.backend->display().hdr && !f.backend->display().hdr->available && f.backend->display().hdr_pictures);
  CHECK(f.host->shows == 3 && f.backend->frameCount() == 1);
}

TEST(vulkan_backend_draws_the_caret_where_text_is_typed_and_not_on_the_next_frame) {
  Fixture f;
  if (!f) return;
  CellBuffer frame(4, 6);
  f.backend->present(frame, {true, 1, 2});
  CHECK(f.backend->lastError().empty());
  auto pixel = [&](const std::vector<uint8_t> & bytes, int x, int y) { return bytes[(static_cast<size_t>(y) * 48 + static_cast<size_t>(x)) * 4]; };
  const std::vector<uint8_t> with = f.shown();
  const int row_mid = 16 + 8;
  // The bar is at the cell's left edge, in the text colour, the full height of the row.
  CHECK(pixel(with, 2 * 8, 16) == 230 && pixel(with, 2 * 8 + 1, row_mid) == 230 && pixel(with, 2 * 8, 16 + 15) == 230);
  // Beside it, above and below, the background.
  CHECK(pixel(with, 2 * 8 + 2, row_mid) == 30 && pixel(with, 2 * 8 - 1, row_mid) == 30 && pixel(with, 2 * 8, 15) == 30 && pixel(with, 2 * 8, 32) == 30);
  f.backend->present(frame);
  const std::vector<uint8_t> without = f.shown();
  CHECK(pixel(without, 2 * 8, row_mid) == 30 && pixel(without, 2 * 8 + 1, row_mid) == 30);
  // A cell the frame does not have shows nothing.
  f.backend->present(frame, {true, 9, 9});
  CHECK(f.backend->lastError().empty());
  CHECK(pixel(f.shown(), 2 * 8, row_mid) == 30);
}
