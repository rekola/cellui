#include "TestFramework.h"

#include "Backend.h"
#include "OffscreenHost.h"

#include <cellui/BufferPlane.h>
#include <cellui/Gallery.h>

#include <cmath>
#include <cstdlib>
#include <cstring>
#include <set>
#include <cstdio>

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
    if (!backend) std::printf("SKIP: no Vulkan device (%s)\n", error.c_str());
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

TEST(vulkan_backend_text_width_is_the_renderers_and_in_cells) {
  Fixture f;
  if (!f) return;
  const double wide = f.backend->textWidth("MMMM", cellui::kPlainFace);
  const double narrow = f.backend->textWidth("iiii", cellui::kPlainFace);
  CHECK(narrow > 0.0 && wide > narrow);
  CHECK(f.backend->textWidth("MMMM", cellui::kBoldFace) >= wide);
}

TEST(vulkan_backend_shows_the_gallery_page_and_draws_it_the_same_every_time) {
  Fixture f(72, 120);
  if (!f) return;
  const cellui::DisplayInfo & display = f.backend->display();
  cellui::Theme theme = cellui::Theme::dark();
  cellui::StyleProvider styles(theme);
  CellBuffer buffer(72, 120);
  cellui::BufferPlane plane(buffer, styles);
  plane.setProportionalText(display.proportional_text);
  plane.setCellPixelSize(display.cell_px_height, display.cell_px_width);
  plane.setDisplayScale(display.display_scale);
  plane.setHdrPictures(display.hdr_pictures);
  cellui::Gallery gallery(plane, theme, display);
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
