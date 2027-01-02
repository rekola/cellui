#include "DisplayRequired.h"
#include "TestFramework.h"

#include <cellui/SurfacePlane.h>
#include <cellui/Charts.h>
#include <cellui/Scrim.h>
#include <cellui/FormModal.h>
#include <cellui/ImageSlot.h>
#include <cellui/InputDispatcher.h>
#include <cellui/gtk/GlibEventLoop.h>
#include <cellui/gtk/Window.h>

#include <gtk/gtk.h>

#include <format>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <functional>
#include <future>
#include <thread>
#include <poll.h>
#include <unistd.h>

using namespace cellui;

namespace {

// GTK opens one display per process, so the tests share a window; none
// without a display (the tests then skip, or fail under CELLUI_REQUIRE_DISPLAY).
gtk::Window * theWindow() {
  static std::unique_ptr<gtk::Window> window;
  static bool tried = false;
  if (!tried) {
    tried = true;
    gtk::WindowOptions options;
    options.title = "cellui-test";
    options.rows = std::getenv("CELLUI_GLOW_ROWS") ? std::atoi(std::getenv("CELLUI_GLOW_ROWS")) : 20;
    options.cols = std::getenv("CELLUI_GLOW_COLS") ? std::atoi(std::getenv("CELLUI_GLOW_COLS")) : 60;
    std::string error;
    window = gtk::Window::open(options, &error);
    if (!window) displayUnavailable(error.c_str());
  }
  return window.get();
}

// Turns of the window's loop until `done` or the time is up.
bool pumpUntil(gtk::Window & w, const std::function<bool()> & done, int ms = 3000) {
  auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds(ms);
  while (std::chrono::steady_clock::now() < end) {
    w.eventLoop().iterate(false);
    if (done()) return true;
    std::this_thread::sleep_for(std::chrono::milliseconds(5));
  }
  return done();
}

bool haveXdotool() { return std::system("command -v xdotool > /dev/null 2>&1") == 0; }

void xdotool(const std::string & args) {
  int r = std::system(("xdotool " + args + " > /dev/null 2>&1").c_str());
  (void)r;
}

}  // namespace

// Not a test: CELLUI_GLOW_BENCH=1 times frames of many notes lit and fading, with the window at
// CELLUI_GLOW_ROWS x CELLUI_GLOW_COLS and CELLUI_GLOW_LIT_ROWS rows lit in each of 8 tracks.
// The benchmark goes first so no test has resized the window. For example:
//   CELLUI_GLOW_BENCH=1 CELLUI_GLOW_ROWS=50 CELLUI_GLOW_COLS=150 GSK_RENDERER=gl xvfb-run -a cellui_gtk_tests
TEST(gtk_bench_glow) {
  if (!std::getenv("CELLUI_GLOW_BENCH")) return;
  gtk::Window * w = theWindow();
  if (!w) return;
  StyleProvider styles;
  pumpUntil(*w, [] { return false; }, 800);
  std::fputs(std::format("BENCH window {}x{} cells, frames {}, raster {:.2f}, cell {}x{}\n", w->rows(), w->cols(), w->stats().frames, w->stats().raster_ms_total, w->display().cell_px_width, w->display().cell_px_height).c_str(), stdout);
  const int frames = 150;
  auto run = [&](const char * name, int mode) {
    auto start = std::chrono::steady_clock::now();
    double draw0 = w->stats().draw_ms_total, raster0 = w->stats().raster_ms_total;
    for (int f = 0; f < frames; f++) {
      CellBuffer screen(w->rows(), w->cols());
      SurfacePlane root(screen, styles);
      root.setFgColor(Color::linear(0.25f, 0.25f, 0.25f));
      for (int r = 1; r < w->rows(); r++) root.putstr(r, 0, std::string("00 C-4 28 00 ... ") + std::string(160, '.'));
      for (int t = 0; t < 8; t++) {
        for (int r = 0; r < (std::getenv("CELLUI_GLOW_LIT_ROWS") ? std::atoi(std::getenv("CELLUI_GLOW_LIT_ROWS")) : 16); r++) {
          float flash = 1.0f - static_cast<float>((r * 7 + f) % 40) / 40.0f;
          if (mode == 2) flash = std::round(flash * 8.0f) / 8.0f;
          float gain = mode == 0 ? 1.0f : 1.0f + 1.5f * flash;
          for (int k = 0; k < 4; k++) {
            root.setFgColor(Color::linear(0.5f, 0.8f, 0.5f) * (k == 0 ? gain : 1.0f + 0.9f * (gain - 1.0f)));
            root.putstr(10 + r, 3 + t * 20 + k * 4, k == 0 ? "C-4" : "28 ");
          }
        }
      }
      root.refresh();
      size_t before = w->stats().frames;
      w->present(screen, {}, root.images());
      pumpUntil(*w, [&] { return w->stats().frames > before; });
    }
    double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
    std::fputs(std::format("BENCH {:<22} {:6.2f} ms/frame  (snapshot {:5.2f} ms, raster {:5.2f} ms)\n", name, ms / frames,
                           (w->stats().draw_ms_total - draw0) / frames, (w->stats().raster_ms_total - raster0) / frames).c_str(), stdout);
  };
  run("no glow (control)", 0);
  run("glow, continuous", 1);
  run("glow, 8 steps", 2);
  run("no glow (control)", 0);
}

// A glyph is drawn larger by its cell's zoom, whatever its brightness: a lit glyph with none is not.
TEST(gtk_window_draws_a_glyph_larger_by_its_cell_zoom) {
  gtk::Window * w = theWindow();
  if (!w) return;
  StyleProvider styles;
  auto present = [&](const Color & fg, uint8_t zoom) {
    CellBuffer screen(w->rows(), w->cols());
    SurfacePlane root(screen, styles);
    root.setFgColor(fg);
    TextFace face;
    face.zoom = zoom;
    root.putstr(3, 4, "Q", face);
    root.refresh();
    size_t before = w->stats().frames;
    w->present(screen, {}, root.images());
    CHECK(pumpUntil(*w, [&] { return w->stats().frames > before; }));
  };
  size_t none = w->stats().glyphs_zoomed;
  present(Color::linear(2.5f, 2.5f, 2.5f), 0);  // lit, but no zoom asked for
  CHECK(w->stats().glyphs_zoomed == none);
  present(Color::linear(0.9f, 0.9f, 0.9f), 255);  // not lit, but zoomed
  size_t zoomed = w->stats().glyphs_zoomed;
  CHECK(zoomed > none);
  present(Color::linear(0.9f, 0.9f, 0.9f), 128);  // a different zoom is a new picture
  CHECK(w->stats().glyphs_zoomed > zoomed);
  zoomed = w->stats().glyphs_zoomed;
  present(Color::linear(0.9f, 0.9f, 0.9f), 0);
  CHECK(w->stats().glyphs_zoomed == zoomed);
}

// The cells of a zoomed piece scale about its common centre: text from one call is one piece, and
// text written just after it joins it when it says so; a gap, or text that does not, starts another.
TEST(gtk_window_zooms_the_cells_of_a_piece_as_one) {
  gtk::Window * w = theWindow();
  if (!w) return;
  StyleProvider styles;
  auto present = [&](const std::function<void(SurfacePlane &)> & write) {
    CellBuffer screen(w->rows(), w->cols());
    SurfacePlane root(screen, styles);
    write(root);
    root.refresh();
    size_t before = w->stats().frames;
    w->present(screen, {}, root.images());
    CHECK(pumpUntil(*w, [&] { return w->stats().frames > before; }));
  };
  TextFace zoomed;
  zoomed.zoom = 255;
  TextFace joined = zoomed;
  joined.zoom_joined = true;
  size_t runs = w->stats().zoom_runs, glyphs = w->stats().glyphs_zoomed;
  present([&](SurfacePlane & p) { p.putstr(3, 4, "abc", zoomed); });
  CHECK(w->stats().zoom_runs == runs + 1 && w->stats().glyphs_zoomed == glyphs + 3);
  runs = w->stats().zoom_runs;
  // A note's parts, written one at a time: the first, then two that join it.
  present([&](SurfacePlane & p) {
    p.putstr(3, 4, "C", zoomed);
    p.putstr(3, 5, "d", joined);
    p.putstr(3, 6, "4", joined);
  });
  CHECK(w->stats().zoom_runs == runs + 1);
  runs = w->stats().zoom_runs;
  // Without joining, the same parts are three pieces.
  present([&](SurfacePlane & p) {
    p.putstr(3, 4, "C", zoomed);
    p.putstr(3, 5, "d", zoomed);
    p.putstr(3, 6, "4", zoomed);
  });
  CHECK(w->stats().zoom_runs == runs + 3);
}

TEST(gtk_chart_renderer_keeps_meter_pictures_at_every_quality) {
  gtk::Window * w = theWindow();
  if (!w) return;
  StyleProvider styles;
  CellBuffer b(5, 6);
  SurfacePlane root(b, styles);
  root.setCellPixelSize(w->display().cell_px_height, w->display().cell_px_width);
  for (auto quality : {QualityLevel::FULL, QualityLevel::ECONOMY, QualityLevel::REDUCED,
                       QualityLevel::LOW, QualityLevel::MINIMAL, QualityLevel::FULL}) {
    w->setQualityPin(quality);
    auto charts = w->createCharts();
    root.erase();
    charts->drawSparkline(root, 0, 0, 5, SparklineReading{0.3f, 0.9f},
                          SparklineLook{styles.window_bg_color, std::nullopt}, 0, 5, 1);
    root.refresh();
    CHECK(root.images().size() == 1);
    CHECK(b.at(1, 0).image != 0);
  }
  w->setQualityPin(std::nullopt);
}

// A picture's light past white is blurred once, into textures the window keeps, not in every frame that shows it:
// a table of traces redrawn as it scrolls blurs only the pictures that are new.
TEST(gtk_window_blooms_a_lit_picture_once_however_often_it_is_shown) {
  gtk::Window * w = theWindow();
  if (!w) return;
  StyleProvider styles;
  auto charts = w->createCharts();
  const std::vector<float> rising = {0.0f, 0.2f, 0.5f, 0.4f, 1.0f};
  const std::vector<float> falling = {1.0f, 0.6f, 0.7f, 0.2f, 0.0f};
  // One root plane for every frame, as an application keeps: it knows a picture it drew before.
  CellBuffer screen(w->rows(), w->cols());
  SurfacePlane root(screen, styles);
  root.setCellPixelSize(w->display().cell_px_height, w->display().cell_px_width);
  root.setHdrPictures(w->display().hdr_pictures);
  auto drawn = [&](int row, const std::vector<float> & values) {
    root.erase();
    const std::vector<float> light(values.size(), 1.0f);
    TraceLook look{Color::linear(0.01f, 0.01f, 0.01f), Color::linear(0.1f, 0.6f, 0.2f), std::nullopt, 4.0f, light};
    charts->drawTrace(root, row, 2, 2, 20, values, look, 0, w->rows(), 7);
    root.refresh();
    size_t before = w->stats().frames;
    w->present(screen, {}, root.images());
    CHECK(pumpUntil(*w, [&] { return w->stats().frames > before; }));
    return w->stats().blooms;
  };
  size_t first = drawn(2, rising);
  CHECK(first > 0);
  CHECK(drawn(2, rising) == first);
  CHECK(drawn(5, rising) == first);  // moved, as a table's row is when it scrolls
  CHECK(drawn(5, falling) == first + 1);  // a new picture
}

// Raised areas are drawn again over the shadows below them, from the frame's cells laid out
// once: the cells are not walked again for each area (a screen of cards has many).
TEST(gtk_window_lays_the_frame_out_once_however_many_areas_are_raised) {
  gtk::Window * w = theWindow();
  if (!w) return;
  StyleProvider styles;
  CellBuffer screen(w->rows(), w->cols());
  SurfacePlane root(screen, styles);
  for (int i = 0; i < 6; i++) {
    root.setLift(1.0f + static_cast<float>(i % 2), false, true);
    root.putstr(3 + 2 * i, 2, "card");
  }
  root.setLift(0.0f, false, true);
  root.refresh();
  FrameInfo info;
  info.elevations = root.takeElevations();
  CHECK(info.elevations.size() == 6);
  size_t before = w->stats().frames;
  w->present(screen, {}, root.images(), &info);
  CHECK(pumpUntil(*w, [&] { return w->stats().frames > before; }));
  CHECK(w->stats().shadows == 6);
}

TEST(gtk_window_reports_its_display_and_size) {
  gtk::Window * w = theWindow();
  if (!w) return;
  CHECK(w->rows() == 20 && w->cols() == 60);
  const DisplayInfo & d = w->display();
  CHECK(!d.hdr);  // the window is drawn in sRGB
  CHECK(d.pictures);
  CHECK(d.cell_px_height >= 8 && d.cell_px_width >= 4);
  CHECK(d.default_fg && d.default_bg);
  CHECK(d.display_scale == 1.0);
}

TEST(gtk_window_draws_a_presented_frame) {
  gtk::Window * w = theWindow();
  if (!w) return;
  StyleProvider styles;
  CellBuffer screen(w->rows(), w->cols());
  SurfacePlane root(screen, styles);
  root.putstr(1, 2, "hello window");
  root.refresh();
  size_t before = w->stats().frames;
  w->present(screen, { true, 1, 2 }, root.images());
  CHECK(pumpUntil(*w, [&] { return w->stats().frames > before; }));
  CHECK(w->stats().raster_ms_total > 0);
  // No more frames while nothing is presented.
  size_t drawn = w->stats().frames;
  pumpUntil(*w, [] { return false; }, 200);
  CHECK(w->stats().frames == drawn);
}

TEST(gtk_window_shows_a_form_modal_which_takes_its_keys_and_accepts) {
  gtk::Window * w = theWindow();
  if (!w) return;
  StyleProvider styles;
  CellBuffer screen(w->rows(), w->cols());
  SurfacePlane root(screen, styles);
  Widget widgets;
  InputDispatcher dispatcher(widgets);
  EventLoop & loop = w->eventLoop();
  FormModal form(widgets, root, loop, "Buy Nokia", {{"Quantity", FieldKind::NUMBER, "", "", false}, {"Date", FieldKind::DATE, "2026-12-01", "YYYY-MM-DD", false}});
  size_t step = 0, frames_before = w->stats().frames;
  bool drawn = false;
  auto frame = loop.onFrame([&] {
    root.refresh();
    const std::string text = screen.toPlainText();
    switch (step++) {
      case 0:  // the dialog is laid out: show it
        drawn = text.find("Buy Nokia") != std::string::npos && text.find("Quantity") != std::string::npos && text.find("OK") != std::string::npos &&
                text.find("2026-12-01") != std::string::npos;
        w->present(screen, {true, 1, 2}, root.images());
        break;
      case 1:
        dispatcher.offer(keyInput('4', 0, Input::Kind::PRESS));
        dispatcher.offer(keyInput('2', 0, Input::Kind::PRESS));
        break;
      case 2:
        drawn = drawn && screen.toPlainText().find("42") != std::string::npos;
        dispatcher.offer(keyInput(Key::Enter, 0, Input::Kind::PRESS));
        break;
      default: loop.quit();
    }
    loop.wake();
  });
  CHECK(form.showModal() == 0);
  frame.disconnect();
  CHECK(drawn && form.number(0) == 42.0);
  CHECK(pumpUntil(*w, [&] { return w->stats().frames > frames_before; }));  // the window drew what was presented
}

TEST(gtk_window_renders_in_ticks_only_while_a_frame_is_wanted) {
  gtk::Window * w = theWindow();
  if (!w) return;
  StyleProvider styles;
  CellBuffer screen(w->rows(), w->cols());
  SurfacePlane root(screen, styles);
  root.putstr(0, 0, "tick");
  root.refresh();
  int calls = 0, left = 3;
  int64_t last_time = 0;
  w->setFrameHandler([&](int64_t t) {
    calls++;
    last_time = t;
    w->present(screen, {}, root.images());
    if (--left > 0) w->requestFrame();  // animating for three frames
  });
  size_t ticks = w->stats().ticks, frames = w->stats().frames;
  // Requests before the tick are one frame.
  w->requestFrame();
  w->requestFrame();
  CHECK(pumpUntil(*w, [&] { return calls >= 3 && w->stats().frames > frames; }));
  CHECK(calls == 3);
  CHECK(w->stats().ticks - ticks == 3);
  CHECK(last_time > 0);
  // Idle: no tick, no frame, no handler call.
  size_t idle_ticks = w->stats().ticks, idle_frames = w->stats().frames;
  pumpUntil(*w, [] { return false; }, 400);
  CHECK(calls == 3);
  CHECK(w->stats().ticks == idle_ticks);
  CHECK(w->stats().frames == idle_frames);
  // And it starts again on the next request.
  left = 1;
  w->requestFrame();
  CHECK(pumpUntil(*w, [&] { return calls == 4; }));
  w->setFrameHandler(nullptr);
}

TEST(gtk_window_link_status_has_the_refresh_rate_and_follows_frames_asked_for_in_a_row) {
  gtk::Window * w = theWindow();
  if (!w) return;
  StyleProvider styles;
  CellBuffer screen(w->rows(), w->cols());
  SurfacePlane root(screen, styles);
  root.putstr(0, 0, "link");
  root.refresh();
  // Idle: supported full quality and the monitor's refresh.
  LinkStatus idle = w->linkStatus();
  CHECK(idle.quality_level == QualityLevel::FULL && !idle.quality_pinned);
  CHECK(idle.description == refreshRateText(idle.cadence.refresh_hz.value_or(0), idle.cadence.refresh_source == RefreshSource::ESTIMATED));
  // Frames asked for one after the other for a while: the rate achieved is read.
  int calls = 0;
  w->setFrameHandler([&](int64_t) {
    calls++;
    w->present(screen, {}, root.images());
    w->requestFrame();
  });
  w->requestFrame();
  CHECK(pumpUntil(*w, [&] { return w->linkStatus().description.find("fps") != std::string::npos; }, 4000));
  w->setFrameHandler(nullptr);
  // Frames drawn over the refresh, where the refresh is known.
  LinkStatus busy = w->linkStatus();
  CHECK(busy.description.ends_with(" fps"));
  CHECK(busy.cadence.refresh_hz.value_or(0) <= 0 || busy.description.find(" / ") != std::string::npos);
  CHECK(calls >= 8);
  // Independent pins hold and clear.
  int changes = 0;
  w->setLinkHandler([&](const LinkStatus &) { changes++; });
  w->setCadencePin(7);
  CHECK(w->linkStatus().cadence.requested_divisor == 7);
  CHECK(w->linkStatus().quality_level == QualityLevel::FULL);
  w->setQualityPin(QualityLevel::REDUCED);
  CHECK(w->linkStatus().quality_level == QualityLevel::REDUCED && w->linkStatus().quality_pinned && changes == 2);
  w->setQualityPin(std::nullopt);
  CHECK(!w->linkStatus().quality_pinned && w->linkStatus().quality_level == QualityLevel::FULL);
  w->setCadencePin(std::nullopt);
  w->setLinkHandler(nullptr);
  w->setQualityPin(QualityLevel::FULL);
  w->setQualityPin(std::nullopt);
}

// The diagnostic meter still reads drawn ticks with sparse application demand.
TEST(gtk_window_link_reads_the_frame_rate_of_an_application_capping_its_rate) {
  gtk::Window * w = theWindow();
  if (!w) return;
  StyleProvider styles;
  CellBuffer screen(w->rows(), w->cols());
  SurfacePlane root(screen, styles);
  int drawn = 0;
  w->setFrameHandler([&](int64_t) {
    root.putstr(0, 0, "capped " + std::to_string(drawn++));
    root.refresh();
    w->present(screen, {}, root.images());
  });
  // A frame asked for every 50 ms: never two ticks in a row.
  size_t readings = w->stats().link_readings;
  auto last_ask = std::chrono::steady_clock::now() - std::chrono::seconds(1);
  bool read = pumpUntil(*w, [&] {
    if (std::chrono::steady_clock::now() - last_ask >= std::chrono::milliseconds(50)) {
      last_ask = std::chrono::steady_clock::now();
      w->requestFrame();
    }
    return w->stats().link_readings >= readings + 2;
  }, 6000);
  w->setFrameHandler(nullptr);
  CHECK(read);
  CHECK(drawn >= 10);
  CHECK(w->linkStatus().description.find("fps") != std::string::npos);
  CHECK(w->linkStatus().quality_level == QualityLevel::FULL);
}

TEST(gtk_window_draws_a_frame_over_a_backdrop_layer) {
  gtk::Window * w = theWindow();
  if (!w) return;
  StyleProvider styles;
  CellBuffer screen(w->rows(), w->cols());
  SurfacePlane root(screen, styles);
  root.putstr(1, 2, "below the dialog");
  auto scrim = root.createChild();
  scrim->setBackdrop(Backdrop{ 2, 0.3f });
  for (int r = 0; r < w->rows(); r++) scrim->putstr(r, 0, std::string(static_cast<size_t>(w->cols()), ' '));
  auto dialog = root.createChild();
  dialog->resize(3, 20);
  dialog->move(4, 5);
  dialog->setBgColor(40, 40, 60);
  dialog->putstr(1, 2, "dialog");
  root.refresh();
  FrameInfo info;
  info.backdrops = root.takeBackdropLayers();
  CHECK(info.backdrops.size() == 1);
  size_t before = w->stats().frames;
  w->present(screen, {}, root.images(), &info);
  CHECK(pumpUntil(*w, [&] { return w->stats().frames > before; }));
  // The layer's texture is kept: the same frame again draws without
  // rasterizing anything.
  double raster = w->stats().raster_ms_total;
  before = w->stats().frames;
  w->present(screen, {}, root.images(), &info);
  CHECK(pumpUntil(*w, [&] { return w->stats().frames > before; }));
  CHECK(w->stats().raster_ms_total == raster);
  // A frame without layers after it.
  w->present(screen, {}, root.images());
  before = w->stats().frames;
  CHECK(pumpUntil(*w, [&] { return w->stats().frames > before; }));
}

// A plane scrolled by part of a cell is drawn from a texture of its own, kept
// while its cells are unchanged: moving it by another fraction rasterizes
// nothing.
TEST(gtk_window_scrolls_a_plane_without_rasterizing_it_again) {
  gtk::Window * w = theWindow();
  if (!w) return;
  CHECK(w->display().smooth_scroll);
  StyleProvider styles;
  CellBuffer screen(w->rows(), w->cols());
  SurfacePlane root(screen, styles);
  root.setSmoothScroll(true);
  root.putstr(0, 0, "the heading");
  auto list = root.createChild();
  list->resize(5, 20);
  list->move(2, 1);
  list->setBgColor(30, 30, 50);
  for (int r = 0; r < 6; r++) list->putstr(r, 0, "row " + std::to_string(r) + std::string(10, ' '));
  list->setScrollOffset(0.25, 0);
  root.refresh();
  FrameInfo info;
  info.backdrops = root.takeBackdropLayers();
  CHECK(info.backdrops.size() == 1 && info.backdrops[0].scroll);
  size_t before = w->stats().frames;
  w->present(screen, {}, root.images(), &info);
  CHECK(pumpUntil(*w, [&] { return w->stats().frames > before; }));
  double raster = w->stats().raster_ms_total;
  CHECK(raster > 0);
  for (double shift : { 0.5, 0.75 }) {
    list->setScrollOffset(shift, 0);
    root.refresh();
    FrameInfo moved;
    moved.backdrops = root.takeBackdropLayers();
    CHECK(moved.backdrops.size() == 1);
    before = w->stats().frames;
    w->present(screen, {}, root.images(), &moved);
    CHECK(pumpUntil(*w, [&] { return w->stats().frames > before; }));
  }
  CHECK(w->stats().raster_ms_total == raster);
  // Other cells in the plane are a new texture.
  list->erase();
  list->putstr(0, 0, "changed");
  list->setScrollOffset(0.5, 0);
  root.refresh();
  FrameInfo changed;
  changed.backdrops = root.takeBackdropLayers();
  before = w->stats().frames;
  w->present(screen, {}, root.images(), &changed);
  CHECK(pumpUntil(*w, [&] { return w->stats().frames > before; }));
  CHECK(w->stats().raster_ms_total > raster);
}

// A band over a scrolled plane (a playhead) moves without the plane's
// texture being drawn again.
TEST(gtk_window_moves_a_band_without_rasterizing) {
  gtk::Window * w = theWindow();
  if (!w) return;
  StyleProvider styles;
  CellBuffer screen(w->rows(), w->cols());
  SurfacePlane root(screen, styles);
  root.setSmoothScroll(true);
  auto list = root.createChild();
  list->resize(5, 20);
  list->move(2, 1);
  list->setBgColor(30, 30, 50);
  for (int r = 0; r < 5; r++) list->putstr(r, 0, "row " + std::to_string(r) + std::string(10, ' '));
  size_t before = 0;
  double raster = -1;
  for (double y : { 0.5, 1.25, 2.9 }) {
    list->setBand(Band{ y, 0.12, 0, 20, Color(255, 200, 0), 1.0f });
    root.refresh();
    FrameInfo info;
    info.backdrops = root.takeBackdropLayers();
    CHECK(info.backdrops.size() == 1 && info.backdrops[0].scroll && info.backdrops[0].scroll->band);
    before = w->stats().frames;
    w->present(screen, {}, root.images(), &info);
    CHECK(pumpUntil(*w, [&] { return w->stats().frames > before; }));
    if (raster < 0) raster = w->stats().raster_ms_total;
  }
  CHECK(w->stats().raster_ms_total == raster);
}

// A band that blends (an inverting cursor) is drawn too, still without
// rasterizing the plane again.
TEST(gtk_window_draws_a_blended_band) {
  gtk::Window * w = theWindow();
  if (!w) return;
  StyleProvider styles;
  CellBuffer screen(w->rows(), w->cols());
  SurfacePlane root(screen, styles);
  root.setSmoothScroll(true);
  auto list = root.createChild();
  list->resize(5, 20);
  list->move(2, 1);
  list->setBgColor(30, 30, 50);
  for (int r = 0; r < 5; r++) list->putstr(r, 0, "row " + std::to_string(r) + std::string(10, ' '));
  double raster = -1;
  for (BlendMode mode : { BlendMode::DIFFERENCE, BlendMode::MULTIPLY, BlendMode::SCREEN, BlendMode::NORMAL }) {
    list->setBand(Band{ 1.0, 1.0, 2, 8, Color(180, 200, 210), 1.0f, mode });
    root.refresh();
    FrameInfo info;
    info.backdrops = root.takeBackdropLayers();
    CHECK(info.backdrops.size() == 1 && info.backdrops[0].scroll && info.backdrops[0].scroll->band);
    size_t before = w->stats().frames;
    w->present(screen, {}, root.images(), &info);
    CHECK(pumpUntil(*w, [&] { return w->stats().frames > before; }));
    if (raster < 0) raster = w->stats().raster_ms_total;
  }
  CHECK(w->stats().raster_ms_total == raster);
}

// A band's border is drawn too, on a plain and on a blended band.
TEST(gtk_window_draws_a_band_border) {
  gtk::Window * w = theWindow();
  if (!w) return;
  StyleProvider styles;
  CellBuffer screen(w->rows(), w->cols());
  SurfacePlane root(screen, styles);
  root.setSmoothScroll(true);
  auto list = root.createChild();
  list->resize(5, 20);
  list->move(2, 1);
  list->setBgColor(30, 30, 50);
  for (int r = 0; r < 5; r++) list->putstr(r, 0, "row " + std::to_string(r) + std::string(10, ' '));
  double raster = -1;
  // Square and with round corners (a radius, and a span that leaves one side out).
  for (double radius : { 0.0, 3.0 }) {
    for (BlendMode mode : { BlendMode::NORMAL, BlendMode::DIFFERENCE }) {
      list->setBand(Band{ 1.0, 1.0, 2, 8, Color(180, 200, 210), mode == BlendMode::NORMAL ? 0.0f : 1.0f, mode, 0.0f, Color(0, 255, 0), 0.6f, 2.0,
                          radius > 0 ? 6.0 : 0.0, radius > 0 ? 2.0 : 0.0, radius });
      root.refresh();
      FrameInfo info;
      info.backdrops = root.takeBackdropLayers();
      CHECK(info.backdrops.size() == 1 && info.backdrops[0].scroll && info.backdrops[0].scroll->band);
      CHECK(info.backdrops[0].scroll->band->border_radius == radius);
      size_t before = w->stats().frames;
      w->present(screen, {}, root.images(), &info);
      CHECK(pumpUntil(*w, [&] { return w->stats().frames > before; }));
      if (raster < 0) raster = w->stats().raster_ms_total;
    }
  }
  CHECK(w->stats().raster_ms_total == raster);
}

// A whole plane blended over the ones below is drawn by the window too.
TEST(gtk_window_draws_a_blended_plane) {
  gtk::Window * w = theWindow();
  if (!w) return;
  StyleProvider styles;
  CellBuffer screen(w->rows(), w->cols());
  SurfacePlane root(screen, styles);
  root.setSmoothScroll(true);
  auto list = root.createChild();
  list->resize(5, 20);
  list->move(2, 1);
  list->setBgColor(30, 30, 50);
  for (int r = 0; r < 5; r++) list->putstr(r, 0, "row " + std::to_string(r) + std::string(10, ' '));
  auto over = root.createChild();
  over->resize(2, 8);
  over->move(3, 3);
  over->makeTransparent();
  over->setBgColor(180, 200, 210);
  over->putstr(0, 0, std::string(8, ' '));
  over->putstr(1, 0, std::string(8, ' '));
  for (BlendMode mode : { BlendMode::DIFFERENCE, BlendMode::SCREEN, BlendMode::NORMAL }) {
    over->setBlend(mode, 0.8f);
    root.refresh();
    FrameInfo info;
    info.backdrops = root.takeBackdropLayers();
    CHECK(!info.backdrops.empty() && info.backdrops.back().scroll && info.backdrops.back().scroll->blended());
    size_t before = w->stats().frames;
    w->present(screen, {}, root.images(), &info);
    CHECK(pumpUntil(*w, [&] { return w->stats().frames > before; }));
  }
}

TEST(gtk_loop_runs_ready_sources_and_hooks) {
  if (!theWindow()) return;
  gtk::GlibEventLoop loop;
  int fds[2];
  CHECK(::pipe(fds) == 0);
  int ran = 0;
  std::string order;
  auto source7 = loop.addSource(fds[0], [&] {
    ran++;
    char c;
    CHECK(::read(fds[0], &c, 1) == 1);
  });
  loop.setBefore([&] { order += "b"; return 10; });
  loop.setAfter([&](bool ready) { order += ready ? "R" : "t"; });
  CHECK(!loop.iterate(true));  // the time limit ends the wait
  CHECK(::write(fds[1], "x", 1) == 1);
  CHECK(loop.iterate(true));
  CHECK(ran == 1);
  CHECK(order == "btbR");
  ::close(fds[0]);
  ::close(fds[1]);
}

TEST(gtk_loop_reports_each_source_its_own_entries_beside_the_contexts) {
  if (!theWindow()) return;
  gtk::GlibEventLoop loop;
  int a[2], b[2];
  CHECK(::pipe(a) == 0 && ::pipe(b) == 0);
  std::vector<Ready> got;
  int second = 0;
  auto both = loop.addSource(std::vector<Wait>{ { a[0] }, { b[1], Ready::WRITE }, { b[0] } }, [&](std::span<const Wait> waits) {
    got.clear();
    for (const Wait & w : waits) got.push_back(w.ready);
  });
  auto same = loop.addSource(a[0], [&] { second++; });
  CHECK(::write(a[1], "x", 1) == 1);
  CHECK(loop.iterate(true));
  CHECK((got == std::vector<Ready>{ Ready::READ, Ready::WRITE, Ready::NONE }));
  CHECK(second == 1);
  for (int fd : { a[0], a[1], b[0], b[1] }) ::close(fd);
}

TEST(gtk_loop_dispatches_the_context_once_the_sources_are_checked) {
  if (!theWindow()) return;
  struct Checked : EventSource {
    int prepared = 0, checked = 0;
    bool given = false, ran = false;
    std::optional<TimePoint> prepare(std::vector<Wait> &) override {
      prepared++;
      return std::nullopt;
    }
    bool check(std::span<const Wait>) override {
      checked++;
      return false;
    }
    bool pending() const override { return given; }
    void dispatch() override {
      ran = true;
      given = false;
    }
  };
  gtk::GlibEventLoop loop;
  auto source = std::make_shared<Checked>();
  auto added = loop.add(source);
  g_idle_add_once(+[](void * data) {
    auto & s = *static_cast<Checked *>(data);
    CHECK(s.prepared > 0 && s.prepared == s.checked);
    s.given = true;
  }, source.get());
  loop.setBefore([] { return 100; });
  for (int turn = 0; turn < 10 && !source->ran; turn++) loop.iterate(true);
  CHECK(source->ran);
  CHECK(source->prepared == source->checked);
}

TEST(gtk_loop_idle_wait_sleeps_through_the_time_limit) {
  if (!theWindow()) return;
  gtk::GlibEventLoop loop;
  int turns = 0;
  loop.setBefore([&] { return 100; });
  loop.setAfter([&](bool) { turns++; });
  auto start = std::chrono::steady_clock::now();
  while (std::chrono::steady_clock::now() - start < std::chrono::milliseconds(500)) loop.iterate(true);
  // A wait that signalled its own context would return at once, every time.
  CHECK(turns < 20);
}

TEST(gtk_loop_runs_nest_and_quit_ends_the_innermost) {
  if (!theWindow()) return;
  gtk::GlibEventLoop loop;
  int outer[2], inner[2];
  CHECK(::pipe(outer) == 0 && ::pipe(inner) == 0);
  std::string log;
  int inner_depth = 0;
  auto source8 = loop.addSource(outer[0], [&] {
    char c;
    CHECK(::read(outer[0], &c, 1) == 1);
    log += "o";
    CHECK(::write(inner[1], "x", 1) == 1);
    loop.run();  // a modal wait inside a handler
    log += "O";
    loop.quit();
  });
  auto source9 = loop.addSource(inner[0], [&] {
    char c;
    CHECK(::read(inner[0], &c, 1) == 1);
    log += "i";
    inner_depth = loop.depth();
    loop.quit();
  });
  CHECK(::write(outer[1], "x", 1) == 1);
  loop.run();
  CHECK(log == "oiO");
  CHECK(inner_depth == 2);
  CHECK(loop.depth() == 0);
  for (int fd : { outer[0], outer[1], inner[0], inner[1] }) ::close(fd);
}

TEST(gtk_window_input_from_the_display) {
  gtk::Window * w = theWindow();
  if (!w || !haveXdotool()) return;
  pumpUntil(*w, [] { return false; }, 500);  // mapped
  w->poll();
  xdotool("search --name cellui-test windowfocus");
  pumpUntil(*w, [] { return false; }, 200);

  std::vector<BackendEvent> got;
  // The pointer moving is hover Motion; the checks below that count events
  // leave it out.
  auto gather = [&](size_t count) {
    return pumpUntil(*w, [&] {
      for (auto & e : w->poll()) {
        if (e.type == BackendEvent::Type::INPUT && e.input.getId() == Key::Motion) continue;
        got.push_back(e);
      }
      return got.size() >= count;
    });
  };

  // A key: press, then release.
  xdotool("key a");
  CHECK(gather(2)); 
  if (got.size() >= 2) {
    CHECK(got[0].type == BackendEvent::Type::INPUT && got[0].input.getId() == 'a' && got[0].input.getKind() == Input::Kind::PRESS);
    CHECK(got[1].input.getId() == 'a' && got[1].input.getKind() == Input::Kind::RELEASE);
  }

  // Ctrl and Shift come with the key, and Shift+letter is the letter with Shift. Shift is also a key of its own.
  got.clear();
  xdotool("key ctrl+space shift+a Up");
  CHECK(gather(8));
  if (got.size() >= 8) {
    CHECK(got[0].input.getId() == ' ' && got[0].input.hasCtrl());
    CHECK(isShiftKey(got[2].input.getId()) && got[2].input.hasShift() && got[2].input.getKind() == Input::Kind::PRESS);
    CHECK(got[3].input.getId() == 'a' && got[3].input.hasShift() && got[3].input.getTrueCaseId() == 'A');
    // Which of the two goes up first is xdotool's own business.
    const auto up = std::find_if(got.begin() + 4, got.begin() + 6, [](const auto & e) { return isShiftKey(e.input.getId()); });
    CHECK(up != got.begin() + 6 && !up->input.hasShift() && up->input.getKind() == Input::Kind::RELEASE);
    CHECK(got[6].input.getId() == Key::Up);
  }

  // A dead key joins the next key. On a Finnish layout ~ is AltGr and the dead diaeresis key, so
  // it takes a space after it; the dead key itself is nothing.
  if (std::system("setxkbmap fi > /dev/null 2>&1") == 0) {
    got.clear();
    xdotool("key ISO_Level3_Shift+dead_diaeresis space");
    CHECK(gather(2));
    if (got.size() >= 2) {
      CHECK(got[0].input.getId() == '~' && got[0].input.getKind() == Input::Kind::PRESS);
      CHECK(got[1].input.getId() == '~' && got[1].input.getKind() == Input::Kind::RELEASE);
    }
    // And a dead key with a letter makes the accented letter.
    got.clear();
    xdotool("key dead_diaeresis a");
    CHECK(gather(2));
    if (got.size() >= 2) CHECK(got[0].input.getId() == 0xe4 && got[0].input.getKind() == Input::Kind::PRESS);
    // Keys after it are not held back.
    got.clear();
    xdotool("key a");
    CHECK(gather(2));
    if (got.size() >= 2) CHECK(got[0].input.getId() == 'a' && got[1].input.getKind() == Input::Kind::RELEASE);
    int restored = std::system("setxkbmap us > /dev/null 2>&1");
    (void)restored;
  }

  // Alt comes with the key as the Alt modifier, for the M-x shortcut.
  got.clear();
  xdotool("key alt+x");
  CHECK(gather(2));
  if (got.size() >= 2) {
    bool x_alt = false;
    for (auto & e : got) x_alt |= e.input.getId() == 'x' && e.input.hasAlt();
    CHECK(x_alt);
  }

  // A click: the cell under the pointer, press and release.
  got.clear();
  int cw = w->display().cell_px_width, ch = w->display().cell_px_height;
  const int margin = 2;  // the window's margin round the cells (the test display has scale 1)
  xdotool("search --name cellui-test mousemove --window %1 " + std::to_string(margin + cw * 5 + 2) + " " + std::to_string(margin + ch * 3 + 2) + " click 1");
  CHECK(gather(2));
  if (got.size() >= 2) {
    CHECK(got[0].input.getId() == Key::Button1 && got[0].input.getKind() == Input::Kind::PRESS);
    CHECK(got[0].input.getY() == 3 && got[0].input.getX() == 5);
    CHECK(got[1].input.getKind() == Input::Kind::RELEASE);
  }

  // The wheel is Button4 (up) and Button5 (down) at the pointer.
  got.clear();
  xdotool("click 5 click 4");
  CHECK(gather(2));
  if (got.size() >= 2) {
    CHECK(got[0].input.getId() == Key::Button5 && got[0].input.getY() == 3 && got[0].input.getX() == 5);
    CHECK(got[1].input.getId() == Key::Button4);
  }

  // The wheel goes to where the pointer is now, not to the last cell clicked.
  got.clear();
  xdotool("search --name cellui-test mousemove --window %1 " + std::to_string(margin + cw * 9 + 2) + " " + std::to_string(margin + ch * 6 + 2) + " click 5");
  CHECK(pumpUntil(*w, [&] {
    for (auto & e : w->poll()) got.push_back(e);
    for (auto & e : got) {
      if (e.input.getId() == Key::Button5) return true;
    }
    return false;
  }));
  for (auto & e : got) {
    if (e.input.getId() == Key::Button5) CHECK(e.input.getY() == 6 && e.input.getX() == 9);
  }

  // A move with no button is hover Motion, at the pointer's place within the cell.
  got.clear();
  xdotool("search --name cellui-test mousemove --window %1 " + std::to_string(margin + cw * 7 + cw / 2) + " " + std::to_string(margin + ch * 4 + ch / 2));
  CHECK(pumpUntil(*w, [&] {
    for (auto & e : w->poll()) got.push_back(e);
    for (auto & e : got) {
      if (e.input.getId() == Key::Motion && e.input.getY() == 4 && e.input.getX() == 7) return true;
    }
    return false;
  }));
  for (auto & e : got) {
    if (e.input.getId() == Key::Motion && e.input.getY() == 4 && e.input.getX() == 7) {
      CHECK(e.input.getFx() > 7.2f && e.input.getFx() < 7.8f);
      CHECK(e.input.getFy() > 4.2f && e.input.getFy() < 4.8f);
    }
  }
  CHECK(w->display().precise_mouse && w->display().hover);

  // Move completely outside the view and return to the same cell.
  // Position the window away from the screen origin first.
  xdotool("search --name cellui-test windowmove 60 60");
  const std::string there = "search --name cellui-test mousemove --window %1 " +
      std::to_string(margin + cw * 7 + cw / 2) + " " + std::to_string(margin + ch * 4 + ch / 2);
  xdotool(there);
  pumpUntil(*w, [] { return false; }, 150);
  w->poll();
  xdotool("mousemove 0 0");
  CHECK(pumpUntil(*w, [&] {
    for (const auto & e : w->poll())
      if (e.type == BackendEvent::Type::POINTER_LEAVE) return true;
    return false;
  }));
  xdotool(there);
  CHECK(pumpUntil(*w, [&] {
    for (const auto & e : w->poll())
      if (e.type == BackendEvent::Type::INPUT && e.input.getId() == Key::Motion && e.input.getY() == 4 && e.input.getX() == 7) return true;
    return false;
  }));

  // A new window size is a resize in cells.
  got.clear();
  xdotool("search --name cellui-test windowsize " + std::to_string(cw * 40 + 2 * margin) + " " + std::to_string(ch * 10 + 2 * margin));
  CHECK(pumpUntil(*w, [&] {
    for (auto & e : w->poll()) got.push_back(e);
    return w->cols() == 40 && w->rows() == 10;
  }));
  bool resized = false;
  for (auto & e : got) resized |= e.type == BackendEvent::Type::RESIZE && e.cols == 40 && e.rows == 10;
  CHECK(resized);
}

// A plane above the base casts a shadow, unless a backdrop above it blurs it
// away.
TEST(gtk_window_shadows_raised_planes_that_nothing_blurs) {
  gtk::Window * w = theWindow();
  if (!w) return;
  StyleProvider styles;
  CellBuffer screen(w->rows(), w->cols());
  SurfacePlane root(screen, styles);
  root.putstr(1, 2, "below the popup");
  auto popup = root.createChild();
  popup->resize(3, 10);
  popup->move(2, 4);
  popup->setElevation(8);
  popup->setBgColor(40, 40, 60);
  popup->putstr(1, 1, "popup");
  root.refresh();
  FrameInfo info;
  info.elevations = root.takeElevations();
  size_t before = w->stats().frames;
  w->present(screen, {}, root.images(), &info);
  CHECK(pumpUntil(*w, [&] { return w->stats().frames > before; }));
  CHECK(w->stats().shadows == 1);

  auto scrim = root.createChild();
  scrim->setElevation(16);
  scrim->setBackdrop(Backdrop{ 2, 0.3f });
  for (int r = 0; r < w->rows(); r++) scrim->putstr(r, 0, std::string(static_cast<size_t>(w->cols()), ' '));
  root.refresh();
  info.backdrops = root.takeBackdropLayers();
  info.elevations = root.takeElevations();
  before = w->stats().frames;
  w->present(screen, {}, root.images(), &info);
  CHECK(pumpUntil(*w, [&] { return w->stats().frames > before; }));
  // The scrim's own (a shadow around the whole window shows nothing), not
  // the popup's under it.
  CHECK(w->stats().shadows == 1);
}

// A plane scrolling by part of a cell is a layer, but covers nothing: what
// stands above the base below it still casts its shadow.
TEST(gtk_window_keeps_the_shadows_of_planes_below_a_scroll_layer) {
  gtk::Window * w = theWindow();
  if (!w) return;
  StyleProvider styles;
  CellBuffer screen(w->rows(), w->cols());
  SurfacePlane root(screen, styles);
  root.setSmoothScroll(true);
  auto card = root.createChild();
  card->resize(3, 10);
  card->move(1, 2);
  card->setLift(2.0f);
  card->setBgColor(40, 40, 60);
  card->putstr(1, 1, "card");
  card->setLift(0);
  auto list = root.createChild();
  list->resize(3, 6);
  list->move(6, 0);
  list->setScrollOffset(0.25, 0);
  list->putstr(0, 0, "item");
  root.refresh();
  FrameInfo info;
  info.backdrops = root.takeBackdropLayers();
  info.elevations = root.takeElevations();
  CHECK(info.backdrops.size() == 1);
  size_t before = w->stats().frames;
  w->present(screen, {}, root.images(), &info);
  CHECK(pumpUntil(*w, [&] { return w->stats().frames > before; }));
  CHECK(w->stats().shadows == 1);
}

// Text the display lays out is drawn over its marked cells, cut to the box.
TEST(gtk_window_draws_text_runs_in_its_own_face) {
  gtk::Window * w = theWindow();
  if (!w) return;
  CHECK(w->display().proportional_text);
  StyleProvider styles;
  CellBuffer screen(w->rows(), w->cols());
  SurfacePlane root(screen, styles);
  root.setProportionalText(true);
  root.setBgColor(40, 40, 60);
  root.setFgColor(230, 230, 230);
  root.putText(1, 2, 8, "A rather long clip name", TextStyle{ TextFont::PROPORTIONAL, TextOverflow::ELLIPSIS });
  root.putText(2, 2, 8, "Short", TextStyle{ TextFont::PROPORTIONAL, TextOverflow::CLIP });
  root.refresh();
  FrameInfo info;
  info.text_runs = root.takeTextRuns();
  CHECK(info.text_runs.size() == 2);
  size_t before = w->stats().frames;
  w->present(screen, {}, root.images(), &info);
  CHECK(pumpUntil(*w, [&] { return w->stats().frames > before; }));
}

// Emphasised parts of a text run (a search's matched letters) are bold in their own colour.
TEST(gtk_window_draws_the_emphasised_parts_of_a_text_run) {
  gtk::Window * w = theWindow();
  if (!w) return;
  StyleProvider styles;
  CellBuffer screen(w->rows(), w->cols());
  SurfacePlane root(screen, styles);
  root.setProportionalText(true);
  root.setBgColor(40, 40, 60);
  root.setFgColor(230, 230, 230);
  root.putEmphasisedText(1, 2, 12, "toggle-view", TextStyle{ TextFont::PROPORTIONAL, TextOverflow::ELLIPSIS }, TextEmphasis{ { { 0, 1 }, { 7, 8 } }, Color(255, 200, 0) });
  root.refresh();
  FrameInfo info;
  info.text_runs = root.takeTextRuns();
  CHECK(info.text_runs.size() == 1 && info.text_runs[0].emphasis.size() == 2);
  size_t before = w->stats().frames;
  w->present(screen, {}, root.images(), &info);
  CHECK(pumpUntil(*w, [&] { return w->stats().frames > before; }));
}

// The same text with a part in italics is another layout, not the plain one found again.
TEST(gtk_window_lays_a_run_with_an_italic_part_out_apart_from_the_plain_one) {
  gtk::Window * w = theWindow();
  if (!w) return;
  StyleProvider styles;
  auto present = [&](const TextEmphasis & emphasis) {
    CellBuffer screen(w->rows(), w->cols());
    SurfacePlane root(screen, styles);
    root.setProportionalText(true);
    root.putEmphasisedText(1, 2, 20, "slanted in part", TextStyle{}, emphasis);
    root.refresh();
    FrameInfo info;
    info.text_runs = root.takeTextRuns();
    size_t before = w->stats().frames;
    w->present(screen, {}, root.images(), &info);
    CHECK(pumpUntil(*w, [&] { return w->stats().frames > before; }));
  };
  present({});
  const size_t plain = w->stats().text_runs_laid_out;
  TextEmphasis italic;
  italic.italic = { { 0, 7 } };
  present(italic);
  CHECK(w->stats().text_runs_laid_out == plain + 1);
}

// A run of text shown again as it was (a table that redraws, or scrolls by whole rows) is not laid out again; one that
// differs in its text, its colour or its box is.
TEST(gtk_window_lays_a_text_run_out_once_however_often_it_is_shown) {
  gtk::Window * w = theWindow();
  if (!w) return;
  StyleProvider styles;
  auto present = [&](int row, const char * text, const Color & fg, int cols) {
    CellBuffer screen(w->rows(), w->cols());
    SurfacePlane root(screen, styles);
    root.setProportionalText(true);
    root.setFgColor(fg);
    root.putText(row, 2, cols, text, TextStyle{ TextFont::PROPORTIONAL, TextOverflow::ELLIPSIS });
    root.refresh();
    FrameInfo info;
    info.text_runs = root.takeTextRuns();
    size_t before = w->stats().frames;
    w->present(screen, {}, root.images(), &info);
    CHECK(pumpUntil(*w, [&] { return w->stats().frames > before; }));
  };
  const Color white(230, 230, 230);
  present(1, "Cached headline", white, 20);
  const size_t laid = w->stats().text_runs_laid_out;
  present(1, "Cached headline", white, 20);
  present(3, "Cached headline", white, 20);  // another row: the same run at another place
  CHECK(w->stats().text_runs_laid_out == laid);
  present(1, "Another headline", white, 20);
  CHECK(w->stats().text_runs_laid_out == laid + 1);
  present(1, "Cached headline", Color(200, 40, 40), 20);
  CHECK(w->stats().text_runs_laid_out == laid + 2);
  present(1, "Cached headline", white, 9);
  CHECK(w->stats().text_runs_laid_out == laid + 3);
}

// The frame clock's paint, which holds GSK's rendering of the snapshot, is timed: what a slow renderer shows in.
TEST(gtk_window_times_the_paint_of_its_frames) {
  gtk::Window * w = theWindow();
  if (!w) return;
  StyleProvider styles;
  CellBuffer screen(w->rows(), w->cols());
  SurfacePlane root(screen, styles);
  root.putstr(2, 2, "paint");
  root.refresh();
  w->present(screen, {}, root.images());
  CHECK(pumpUntil(*w, [&] { return w->stats().paints > 0; }));
  CHECK(w->stats().paint_ms_total > 0.0 && w->stats().paint_ms_max >= w->stats().paint_ms_total / static_cast<double>(w->stats().paints));
}

// A glyph is shaped once; another colour of it, and its glow in that colour, are made from that.
TEST(gtk_window_makes_another_colour_of_a_glyph_without_shaping_it_again) {
  gtk::Window * w = theWindow();
  if (!w) return;
  StyleProvider styles;
  auto present = [&](const Color & fg) {
    CellBuffer screen(w->rows(), w->cols());
    SurfacePlane root(screen, styles);
    root.setFgColor(fg);
    root.putstr(3, 4, "Q");
    root.refresh();
    size_t before = w->stats().frames;
    w->present(screen, {}, root.images());
    CHECK(pumpUntil(*w, [&] { return w->stats().frames > before; }));
  };
  present(Color::linear(2.5f, 2.5f, 2.5f));
  size_t shaped = w->stats().glyphs_shaped;
  CHECK(shaped >= 1);
  present(Color::linear(2.0f, 1.2f, 1.2f));
  present(Color::linear(1.6f, 2.4f, 1.3f));
  CHECK(w->stats().glyphs_shaped == shaped);  // no glyph shaped again, its glow included
}

// The window's cells as pixels at one pixel to a unit, B, G, R, A.
static std::vector<uint8_t> windowPixels(int width, int height) {
  std::vector<uint8_t> out;
  GListModel * windows = gtk_window_get_toplevels();
  // The newest window is the one under test.
  auto * top = static_cast<GtkWidget *>(g_list_model_get_item(windows, g_list_model_get_n_items(windows) - 1));
  if (!top) return out;
  GtkWidget * view = nullptr;
  std::function<void(GtkWidget *)> find = [&](GtkWidget * w) {
    if (std::string(G_OBJECT_TYPE_NAME(w)) == "CelluiView") view = w;
    for (GtkWidget * c = gtk_widget_get_first_child(w); c && !view; c = gtk_widget_get_next_sibling(c)) find(c);
  };
  find(top);
  if (view) {
    GdkPaintable * paintable = gtk_widget_paintable_new(view);
    GtkSnapshot * snap = gtk_snapshot_new();
    gdk_paintable_snapshot(paintable, snap, gtk_widget_get_width(view), gtk_widget_get_height(view));
    if (GskRenderNode * node = gtk_snapshot_free_to_node(snap)) {
      graphene_rect_t box = GRAPHENE_RECT_INIT(0, 0, static_cast<float>(width), static_cast<float>(height));
      GdkTexture * texture = gsk_renderer_render_texture(gtk_native_get_renderer(GTK_NATIVE(top)), node, &box);
      out.resize(static_cast<size_t>(width) * static_cast<size_t>(height) * 4);
      gdk_texture_download(texture, out.data(), static_cast<gsize>(width) * 4);
      g_object_unref(texture);
      gsk_render_node_unref(node);
    }
    g_object_unref(paintable);
  }
  g_object_unref(top);
  return out;
}

// A character as large as a cell fills it to the pixel: no edge inside a pixel, whatever the size of the font.
TEST(gtk_window_draws_a_glyph_as_large_as_a_cell_with_sharp_edges) {
  if (!theWindow()) return;
  StyleProvider styles;
  for (const char * font : {"Monospace 9", "Monospace 10", "Monospace 11", "Monospace 12", "Monospace 13", "Monospace 14", "Monospace 17"}) {
    gtk::WindowOptions options;
    options.rows = 8, options.cols = 12;
    options.font = font;
    auto w = gtk::Window::open(options);
    CHECK(w != nullptr);
    if (!w) return;
    CellBuffer screen(w->rows(), w->cols());
    SurfacePlane root(screen, styles);
    root.setFgColor(Color(255, 255, 255));
    root.setBgColor(Color(0, 0, 0));
    for (int r = 0; r < screen.rows(); r++) root.putstr(r, 0, std::string(static_cast<size_t>(screen.cols()), ' '));
    for (int r = 2; r < 5; r++) root.putstr(r, 3, "███");
    root.refresh();
    size_t before = w->stats().frames;
    w->present(screen);
    CHECK(pumpUntil(*w, [&] { return w->stats().frames > before; }));
    const int cell_w = w->display().cell_px_width, cell_h = w->display().cell_px_height;
    const int width = 9 * cell_w, height = 7 * cell_h;
    auto pixels = windowPixels(width, height);
    CHECK(!pixels.empty());
    if (pixels.empty()) return;
    int wrong = 0;
    for (int y = 0; y < height; y++) {
      for (int x = 0; x < width; x++) {
        const bool filled = y >= 2 * cell_h && y < 5 * cell_h && x >= 3 * cell_w && x < 6 * cell_w;
        if (std::abs(pixels[static_cast<size_t>((y * width + x) * 4)] - (filled ? 255 : 0)) > 1) wrong++;
      }
    }
    if (wrong) std::printf("%s: %d pixels wrong in cells of %d x %d\n", font, wrong, cell_w, cell_h);
    CHECK(wrong == 0);
  }
}

// Pictures side by side on a plane shown shifted by part of a cell join with nothing of what is under them between.
TEST(gtk_window_shows_no_seam_between_pictures_of_a_shifted_plane) {
  if (!theWindow()) return;
  StyleProvider styles;
  gtk::WindowOptions options;
  options.rows = 12, options.cols = 24;
  auto w = gtk::Window::open(options);
  CHECK(w != nullptr);
  if (!w) return;
  const int cell_w = w->display().cell_px_width, cell_h = w->display().cell_px_height;
  CellBuffer screen(w->rows(), w->cols());
  SurfacePlane root(screen, styles);
  root.setCellPixelSize(cell_h, cell_w);
  root.setSmoothScroll(true);
  root.setBgColor(Color(0, 0, 0));
  root.erase();
  auto plane = root.createChild();
  plane->resize(12, 24);
  plane->setBgColor(Color(0, 0, 0));
  plane->erase();
  const std::vector<uint32_t> white(static_cast<size_t>(4 * cell_h * 8 * cell_w), 0xffffffffu);
  for (int row = 0; row < 12; row += 4) {
    for (int col = 0; col < 24; col += 8) plane->drawImageAt(row, col, white, 8 * cell_w, 4 * cell_h, static_cast<uint64_t>(row * 100 + col + 1));
  }
  for (const auto & [rows, cols] : std::vector<std::pair<double, double>>{{0.0, 0.0}, {0.13, 0.0}, {0.5, 0.31}, {0.77, 0.94}, {0.26, 0.55}}) {
    plane->setScrollOffset(rows, cols);
    root.refresh();
    FrameInfo info;
    info.backdrops = root.takeBackdropLayers();
    const size_t before = w->stats().frames;
    w->present(screen, {}, root.images(), &info);
    CHECK(pumpUntil(*w, [&] { return w->stats().frames > before; }));
    // The tiles reach at least to the last row and column but one.
    const int width = 22 * cell_w, height = 10 * cell_h;
    const auto pixels = windowPixels(width, height);
    CHECK(!pixels.empty());
    int darkest = 255;
    for (size_t i = 0; i < pixels.size(); i++) darkest = std::min<int>(darkest, pixels[i]);
    CHECK(darkest >= 254);
  }
}

// The text the X clipboard holds, read by another process while the window's loop runs (it owns the selection).
static std::string clipboardText(gtk::Window & w) {
  auto reader = std::async(std::launch::async, [] {
    FILE * pipe = popen("xclip -selection clipboard -o 2>/dev/null", "r");
    std::string out;
    char buffer[256];
    while (pipe && std::fgets(buffer, sizeof buffer, pipe)) out += buffer;
    if (pipe) pclose(pipe);
    return out;
  });
  pumpUntil(w, [&] { return reader.wait_for(std::chrono::milliseconds(0)) == std::future_status::ready; }, 4000);
  return reader.get();
}

TEST(gtk_window_selects_text_with_the_pointer_and_copies_it_while_the_native_selection_is_on) {
  gtk::Window * w = theWindow();
  if (!w || !haveXdotool() || std::system("command -v xclip > /dev/null 2>&1") != 0) return;
  pumpUntil(*w, [] { return false; }, 500);
  w->poll();
  xdotool("search --name cellui-test windowfocus");
  pumpUntil(*w, [] { return false; }, 200);

  StyleProvider styles;
  CellBuffer screen(w->rows(), w->cols());
  SurfacePlane root(screen, styles);
  // The text is in a raised plane, as a dialog's is: a selection begins only on one.
  auto card = root.createChild();
  card->setElevation(styles.theme.elevation.modal);
  card->resize(5, 30);
  card->move(1, 1);
  card->putstr(1, 2, "alpha beta");
  card->putstr(2, 2, "gamma delta");
  root.refresh();
  FrameInfo info;
  info.elevations = root.takeElevations();
  w->present(screen, {}, root.images(), &info);
  pumpUntil(*w, [] { return false; }, 300);

  const int cw = w->display().cell_px_width, ch = w->display().cell_px_height;
  const int margin = 2;
  auto at = [&](int row, int col) { return std::to_string(margin + cw * col + cw / 2) + " " + std::to_string(margin + ch * row + ch / 2); };
  const std::string window = "search --name cellui-test ";

  // The application sees the drag until the display is asked to select.
  w->poll();
  xdotool(window + "mousemove --window %1 " + at(2, 3) + " mousedown 1 mousemove --window %1 " + at(2, 7) + " mouseup 1");
  pumpUntil(*w, [] { return false; }, 400);
  bool pressed = false;
  for (auto & e : w->poll()) pressed |= e.type == BackendEvent::Type::INPUT && e.input.getId() == Key::Button1;
  CHECK(pressed);

  w->setNativeSelection(true);
  xdotool(window + "mousemove --window %1 " + at(2, 6) + " mousedown 1 mousemove --window %1 " + at(3, 4) + " mouseup 1");
  pumpUntil(*w, [] { return false; }, 400);
  bool told = false;
  for (auto & e : w->poll()) told |= e.type == BackendEvent::Type::INPUT && (e.input.getId() == Key::Button1 || e.input.getId() == Key::Motion);
  CHECK(!told);  // the window took the pointer
  xdotool("key ctrl+c");
  pumpUntil(*w, [] { return false; }, 300);
  // From the 'h' of "alpha" (col 6) to col 4 of the next row.
  const std::string copied = clipboardText(*w);
  CHECK(copied == "ha beta\n  ga");  // reading order, as a terminal selects: the next row from the plane's left edge

  // A drag begun on the cells left to the application reaches it to its release.
  w->setSelectionExclusion({2, 6, 1, 1});
  w->poll();
  xdotool(window + "mousemove --window %1 " + at(2, 6) + " mousedown 1 mousemove --window %1 " + at(3, 4) + " mouseup 1");
  pumpUntil(*w, [] { return false; }, 400);
  int buttons = 0, motions = 0;
  for (auto & e : w->poll()) {
    if (e.type != BackendEvent::Type::INPUT) continue;
    buttons += e.input.getId() == Key::Button1;
    motions += e.input.getId() == Key::Motion;
  }
  CHECK(buttons == 2 && motions >= 1);
  w->setSelectionExclusion({});

  // Turning it off drops the selection, and Ctrl+C is the application's again.
  w->setNativeSelection(false);
  w->poll();
  xdotool("key ctrl+c");
  pumpUntil(*w, [] { return false; }, 300);
  bool key = false;
  for (auto & e : w->poll()) key |= e.type == BackendEvent::Type::INPUT && e.input.getId() == 'c' && e.input.hasCtrl();
  CHECK(key);
}

TEST(gtk_window_keeps_a_selection_inside_the_raised_plane_it_began_in) {
  gtk::Window * w = theWindow();
  if (!w || !haveXdotool() || std::system("command -v xclip > /dev/null 2>&1") != 0) return;
  pumpUntil(*w, [] { return false; }, 500);
  w->poll();
  xdotool("search --name cellui-test windowfocus");
  pumpUntil(*w, [] { return false; }, 200);

  StyleProvider styles;
  CellBuffer screen(w->rows(), w->cols());
  SurfacePlane root(screen, styles);
  root.putstr(1, 0, "outside left");
  auto card = root.createChild();
  card->setElevation(styles.theme.elevation.modal);
  card->resize(4, 12);
  card->move(5, 20);
  card->putstr(0, 1, "first line");
  card->putstr(1, 1, "second line");
  card->putstr(2, 1, "third line");
  root.refresh();
  FrameInfo info;
  info.elevations = root.takeElevations();
  CHECK(!info.elevations.empty());
  w->present(screen, {}, root.images(), &info);
  pumpUntil(*w, [] { return false; }, 300);

  const int cw = w->display().cell_px_width, ch = w->display().cell_px_height;
  const int margin = 2;
  auto at = [&](int row, int col) { return std::to_string(margin + cw * col + cw / 2) + " " + std::to_string(margin + ch * row + ch / 2); };
  w->setNativeSelection(true);
  // What lies behind the card is disabled: a drag over it selects nothing.
  xdotool("search --name cellui-test mousemove --window %1 " + at(1, 0) + " mousedown 1 mousemove --window %1 " + at(1, 10) + " mouseup 1");
  pumpUntil(*w, [] { return false; }, 400);
  xdotool("key ctrl+c");
  pumpUntil(*w, [] { return false; }, 300);
  CHECK(clipboardText(*w).find("outside") == std::string::npos);
  // From the card's first line to well past the card's right edge, two rows down: the rows stop at the card.
  xdotool("search --name cellui-test mousemove --window %1 " + at(5, 22) + " mousedown 1 mousemove --window %1 " + at(7, 50) + " mouseup 1");
  pumpUntil(*w, [] { return false; }, 400);
  xdotool("key ctrl+c");
  pumpUntil(*w, [] { return false; }, 300);
  CHECK(clipboardText(*w) == "irst line\n second line\n third line");
  w->setNativeSelection(false);
}


TEST(gtk_window_measures_text_in_its_proportional_face_in_cells) {
  gtk::Window * w = theWindow();
  if (!w) return;
  CHECK(w->display().proportional_text);
  const double hello = w->textWidth("hello", kPlainFace), longer = w->textWidth("hello world", kPlainFace);
  CHECK(hello > 0);
  CHECK(longer > hello);
  CHECK(w->textWidth("", kPlainFace) == 0);
  // Heavier text is not narrower, and the measure is what putText() lays out, in cells and not whole ones.
  CHECK(w->textWidth("hello world", kBoldFace) >= longer);
  CHECK(w->textWidth("iiiiiiiiii", kPlainFace) < w->textWidth("WWWWWWWWWW", kPlainFace));
}

// A layer's stack under a backdrop is kept as a texture once it has been the same for two frames, so a dialog
// scrolling over it does not blur the screen again each frame; a change under it makes it again.
TEST(gtk_window_keeps_the_blurred_stack_while_only_the_layer_above_changes) {
  gtk::Window * w = theWindow();
  if (!w) return;
  w->setQualityPin(QualityLevel::FULL);
  StyleProvider styles;
  CellBuffer screen(w->rows(), w->cols());
  SurfacePlane root(screen, styles);
  root.putstr(1, 2, "below the dialog");
  auto scrim = root.createChild();
  scrim->setBackdrop(Backdrop{ 2, 0.3f });
  for (int r = 0; r < w->rows(); r++) scrim->putstr(r, 0, std::string(static_cast<size_t>(w->cols()), ' '));
  auto dialog = root.createChild();
  dialog->resize(3, 20);
  dialog->move(4, 5);
  dialog->setBgColor(40, 40, 60);
  auto frame = [&](const char * text) {
    dialog->putstr(1, 2, text);
    root.refresh();
    FrameInfo info;
    info.backdrops = root.takeBackdropLayers();
    size_t before = w->stats().frames;
    w->present(screen, {}, root.images(), &info);
    CHECK(pumpUntil(*w, [&] { return w->stats().frames > before; }));
  };
  // The dialog's text is what changes: above the backdrop, so the stack under the blur stays the same.
  size_t hits = w->stats().stack_hits, kept = w->stats().stacks_kept;
  frame("one");
  frame("two");
  frame("three");
  frame("four");
  CHECK(w->stats().stacks_kept == kept + 1);  // the scrim covers the screen: kept at its first frame
  CHECK(w->stats().stack_hits >= hits + 3);
  // A change under the backdrop makes the stack again in the frame that shows it, and the frames after are drawn from it.
  hits = w->stats().stack_hits;
  root.putstr(1, 2, "changed under it");
  frame("five");
  CHECK(w->stats().stack_hits == hits);
  CHECK(w->stats().stacks_kept == kept + 2);
  frame("six");
  frame("seven");
  CHECK(w->stats().stack_hits == hits + 2);
  w->setQualityPin(std::nullopt);
}

// A partial scrim at reduced quality retains its full-quality effect even
// while the content beneath it changes; geometry, style and identity do
// invalidate the cache.
TEST(gtk_window_freezes_only_blurred_backdrop_regions_at_reduced_quality) {
  gtk::Window * w = theWindow();
  if (!w) return;
  w->setQualityPin(QualityLevel::ECONOMY);
  StyleProvider styles;
  CellBuffer screen(w->rows(), w->cols());
  SurfacePlane root(screen, styles);
  auto createScrim = [&](Backdrop effect = Backdrop{2, 0.3f}) {
    auto scrim = root.createChild();
    const int rows = w->rows() / 2, cols = w->cols() - 2;
    scrim->resize(rows, cols);
    scrim->move(1, 1);
    scrim->setBackdrop(effect);
    for (int r = 0; r < rows; r++) scrim->putstr(r, 0, std::string(static_cast<size_t>(cols), ' '));
    return scrim;
  };
  auto scrim = createScrim();
  auto frame = [&](const char * value) {
    root.putstr(0, 0, value);
    root.putstr(2, 2, value);
    root.refresh();
    FrameInfo info;
    info.backdrops = root.takeBackdropLayers();
    size_t before = w->stats().frames;
    w->present(screen, {}, root.images(), &info);
    CHECK(pumpUntil(*w, [&] { return w->stats().frames > before; }));
  };
  const size_t kept = w->stats().frozen_backdrops_kept;
  size_t hits = w->stats().frozen_backdrop_hits;
  frame("one");
  CHECK(w->stats().frozen_backdrops_kept == kept + 1);
  frame("two");
  CHECK(w->stats().frozen_backdrops_kept == kept + 1);
  CHECK(w->stats().frozen_backdrop_hits > hits);
  w->setQualityPin(QualityLevel::MINIMAL);
  frame("three");
  CHECK(w->stats().frozen_backdrops_kept == kept + 1);

  scrim->move(2, 1);
  frame("four");
  CHECK(w->stats().frozen_backdrops_kept == kept + 2);
  root.restyleSlots();
  frame("five");
  CHECK(w->stats().frozen_backdrops_kept == kept + 3);
  scrim.reset();
  scrim = createScrim();
  scrim->move(2, 1);
  frame("six");
  CHECK(w->stats().frozen_backdrops_kept == kept + 4);

  w->setQualityPin(QualityLevel::FULL);
  hits = w->stats().frozen_backdrop_hits;
  frame("seven");
  frame("eight");
  CHECK(w->stats().frozen_backdrop_hits == hits);
  CHECK(w->stats().frozen_backdrops_kept == kept + 4);
  w->setQualityPin(QualityLevel::ECONOMY);
  frame("nine");
  CHECK(w->stats().frozen_backdrops_kept == kept + 5);
  scrim.reset();
  frame("ten");
  scrim = createScrim();
  frame("eleven");
  CHECK(w->stats().frozen_backdrops_kept == kept + 6);
  scrim->setBackdrop(Backdrop{2, 0.5f});
  auto [rows, cols] = scrim->getDim();
  for (int r = 0; r < rows; r++) scrim->putstr(r, 0, std::string(static_cast<size_t>(cols), ' '));
  frame("twelve");
  CHECK(w->stats().frozen_backdrops_kept == kept + 7);
  scrim.reset();
  scrim = createScrim(Backdrop{0, 0.3f});
  hits = w->stats().frozen_backdrop_hits;
  frame("thirteen");
  frame("fourteen");
  CHECK(w->stats().frozen_backdrops_kept == kept + 7);
  CHECK(w->stats().frozen_backdrop_hits == hits);  // pure dimming stays live
  w->setQualityPin(std::nullopt);
}

namespace {

// A full-colour picture of `w` x `h` pixels; the colour is what changes between publishes.
Picture slotPicture(int w, int h, uint8_t shade) {
  Picture p;
  p.width = w;
  p.height = h;
  p.pixels.assign(static_cast<size_t>(w) * static_cast<size_t>(h), 0xFF000000u | (static_cast<uint32_t>(shade) << 8));
  return p;
}

}  // namespace

// What a slot that publishes every frame costs the window's kept stack: a picture under a dialog's backdrop changes
// what lies under it, so the stack is made again each frame, as a changing cell under it would. Prints the figures
// (frames drawn from the kept stack, textures made, snapshot time per frame) for a dialog over a live slot and for the
// same dialog over a still one.
TEST(gtk_window_measures_a_slot_publishing_every_frame_under_a_dialog) {
  gtk::Window * w = theWindow();
  if (!w) return;
  StyleProvider styles;
  CellBuffer screen(w->rows(), w->cols());
  SurfacePlane root(screen, styles);
  root.putstr(1, 2, "below the dialog");
  root.setCellPixelSize(w->display().cell_px_height, w->display().cell_px_width);
  ImageSlot slot(root, 2, 2, 5, 18);
  auto writer = slot.writer();
  slot.setAllowed(true);
  auto g = slot.geometry();
  auto scrim = root.createChild();
  scrim->setBackdrop(Backdrop{ 2, 0.3f });
  for (int r = 0; r < w->rows(); r++) scrim->putstr(r, 0, std::string(static_cast<size_t>(w->cols()), ' '));
  auto dialog = root.createChild();
  dialog->resize(3, 20);
  dialog->move(10, 5);
  dialog->setBgColor(40, 40, 60);
  uint8_t shade = 0;
  auto run = [&](int mode, int frames) {
    // 0: nothing changes; 1: the slot publishes each frame; 2: the old path, a widget redrawing its picture with drawImageAt().
    const bool publish = mode == 1 || mode == 3;  // 3: as 1, but a writer that only draws while wanted(), and the slot pauses under the dialog's backdrop
    const size_t hits = w->stats().stack_hits, kept = w->stats().stacks_kept, frames_before = w->stats().frames;
    const double draw_ms = w->stats().draw_ms_total, raster_ms = w->stats().raster_ms_total;
    for (int i = 0; i < frames; i++) {
      dialog->putstr(1, 2, std::to_string(i));
      if (publish && (mode == 1 || writer.wanted())) writer.publish(slotPicture(std::max(1, g.width), std::max(1, g.height), shade += 7));
      if (mode == 2) {
        shade += 7;
        root.drawImageAt(2, 2, std::vector<uint32_t>(static_cast<size_t>(std::max(1, g.width)) * static_cast<size_t>(std::max(1, g.height)), 0xFF000000u | (static_cast<uint32_t>(shade) << 8)),
                         std::max(1, g.width), std::max(1, g.height), 77);
      }
      root.refresh();
      FrameInfo info;
      info.backdrops = root.takeBackdropLayers();
      size_t before = w->stats().frames;
      w->present(screen, {}, root.images(), &info);
      pumpUntil(*w, [&] { return w->stats().frames > before; });
    }
    const double n = static_cast<double>(std::max<size_t>(1, w->stats().frames - frames_before));
    std::fputs(std::format("MEASURE picture {}: {} frames, {} from the kept stack, {} stacks made, snapshot {:.2f} ms/frame, raster {:.2f} ms/frame\n",
                           mode == 1 ? "slot publishing every frame" : mode == 3 ? "slot that pauses under the dialog" : mode == 2 ? "drawImageAt every frame (the old path)" : "still", frames,
                           w->stats().stack_hits - hits, w->stats().stacks_kept - kept, (w->stats().draw_ms_total - draw_ms) / n, (w->stats().raster_ms_total - raster_ms) / n)
                   .c_str(),
               stdout);
  };
  writer.publish(slotPicture(std::max(1, g.width), std::max(1, g.height), 1));
  root.refresh();
  std::fputs(std::format("MEASURE geometry {}x{}, images in the frame {}, backdrop layers {}\n", g.width, g.height, root.images().size(), root.takeBackdropLayers().size()).c_str(), stdout);
  run(0, 60);
  run(1, 60);
  slot.setAllowed(false);  // the old path draws where the slot was
  run(2, 60);
  run(0, 60);
  slot.setAllowed(true);  // the slot again, now pausing under the dialog's backdrop
  slot.setPauseUnderBackdrop(true);
  writer.publish(slotPicture(std::max(1, g.width), std::max(1, g.height), 1));
  run(3, 60);
  CHECK(slot.paused());
}

#ifdef CELLUI_HAS_X11
// The server's own Caps Lock, as xset reports it.
static bool capsLockOn() {
  FILE * p = popen("xset q 2>/dev/null | grep -o 'Caps Lock: *o[nf]*'", "r");
  if (!p) return false;
  char line[64] = {};
  const char * got = std::fgets(line, sizeof line, p);
  pclose(p);
  return got && std::string(line).find("on") != std::string::npos;
}

TEST(gtk_window_release_caps_lock_turns_the_lock_off_on_x11) {
  gtk::Window * w = theWindow();
  if (!w || !haveXdotool() || std::system("command -v xset > /dev/null 2>&1") != 0) return;
  pumpUntil(*w, [] { return false; }, 500);
  w->poll();
  xdotool("search --name cellui-test windowfocus");
  pumpUntil(*w, [] { return false; }, 200);

  // The key as the application sees it: reported (press and release), the lock as the server left it.
  auto pressCapsLock = [&] {
    std::vector<BackendEvent> got;
    xdotool("key Caps_Lock");
    pumpUntil(*w, [&] {
      for (auto & e : w->poll())
        if (e.type == BackendEvent::Type::INPUT && e.input.getId() == Key::CapsLock) got.push_back(e);
      return got.size() >= 2;
    });
    return got;
  };
  auto settle = [&] { pumpUntil(*w, [] { return false; }, 200); };

  CHECK(!capsLockOn());
  auto got = pressCapsLock();
  CHECK(got.size() == 2 && got[0].input.getKind() == Input::Kind::PRESS && got[1].input.getKind() == Input::Kind::RELEASE);
  CHECK(capsLockOn());  // nothing asked for it off: the key is a lock
  w->releaseCapsLock();
  settle();
  CHECK(!capsLockOn());

  // Asked after each press, the lock never stays on, and the letters typed are not capitals.
  pressCapsLock();
  w->releaseCapsLock();
  settle();
  CHECK(!capsLockOn());
  got.clear();
  xdotool("key a");
  pumpUntil(*w, [&] {
    for (auto & e : w->poll())
      if (e.type == BackendEvent::Type::INPUT && e.input.getId() == 'a' && e.input.getKind() == Input::Kind::PRESS) got.push_back(e);
    return !got.empty();
  });
  CHECK(!got.empty() && got[0].input.getTrueCaseId() == 'a');
}
#endif

TEST(gtk_rendering_cost_matches_new_cell_frames_to_snapshot_work) {
  gtk::Window * w = theWindow();
  if (!w) return;
  w->setQualityPin(QualityLevel::FULL);
  w->setCadencePin(1);
  StyleProvider styles;
  CellBuffer screen(w->rows(), w->cols());
  SurfacePlane root(screen, styles);
  int prepared = 0;
  w->setFrameHandler([&](int64_t) {
    root.putstr(0, 0, std::to_string(++prepared));
    root.refresh();
    // Inject known application preparation time; actual snapshot work is
    // measured separately, never the gap between native ticks.
    w->recordFramePreparation(3.0);
    w->present(screen, {}, root.images());
    if (prepared < 10) w->requestFrame();
  });
  w->requestFrame();
  CHECK(pumpUntil(*w, [&] { return w->linkStatus().costs.has_value(); }, 4000));
  const auto costs = w->linkStatus().costs;
  CHECK(costs && costs->ui_p90_ms >= 3.0 && !costs->gpu_p90_ms);
  CHECK(prepared >= 4);
  w->setFrameHandler(nullptr);
  w->setCadencePin(std::nullopt);
  w->setQualityPin(std::nullopt);
}
