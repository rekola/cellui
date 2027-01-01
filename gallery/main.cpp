// Prints the gallery page: every text style, colour token, sub-cell glyph,
// a Markdown document and a choice list, as a terminal shows them.
//   cellui_gallery            24-bit colour escape sequences
//   cellui_gallery --plain    the text alone
//   cellui_gallery --live     full screen through the terminal backend:
//                             arrows, PgUp/PgDn and the wheel scroll, the
//                             last line shows each event decoded; q quits.
//                             The charts are pictures where the terminal
//                             shows them.
//   cellui_gallery --gtk      the same in a GTK window (when built with it)
//   cellui_gallery --win32    the same in a Win32 window (on Windows)
//   cellui_gallery --vulkan   the same in the Vulkan backend's window (when built with it)
#include <cellui/Backend.h>
#include <cellui/term/CellCharts.h>
#include <cellui/SurfacePlane.h>
#include <cellui/Gallery.h>
#ifdef CELLUI_HAS_GTK
#include <cellui/gtk/Window.h>
#endif
#ifdef CELLUI_HAS_WIN32
#include <cellui/win32/Window.h>
#endif
#ifdef CELLUI_VULKAN_BACKEND
#include <cellui/vulkan/Open.h>
#endif
#ifndef _WIN32
#include <cellui/term/TerminalSession.h>
#endif

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <iostream>
#include <memory>

namespace {

// The gallery on a page of its own, with the backend's chart renderer.
struct Page {
  cellui::Theme theme = cellui::Theme::dark();
  cellui::StyleProvider styles{theme};
  cellui::CellBuffer buffer{120, 72};
  cellui::SurfacePlane plane{buffer, styles};
  std::unique_ptr<cellui::Gallery> gallery;
  // The proportional text a display sets itself; cells mark the run they belong to.
  std::vector<cellui::TextRun> text_runs;
  std::vector<cellui::CellBorder> borders;

  Page(const cellui::DisplayInfo & display, std::unique_ptr<cellui::Charts> charts) {
    plane.setProportionalText(display.proportional_text);
    if (display.pictures && display.cell_px_height > 0 && display.cell_px_width > 0) {
      plane.setCellPixelSize(display.cell_px_height, display.cell_px_width);
      plane.setDisplayScale(display.display_scale);
      plane.setHdrPictures(display.hdr_pictures);
    }
    gallery = std::make_unique<cellui::Gallery>(plane, theme, std::move(charts));
    plane.refresh();
    text_runs = plane.takeTextRuns();
    borders = plane.takeBorders();
  }
};

// Shows the page from row `top`, a status bar and a last line under it.
[[maybe_unused]] void showPage(cellui::Backend & backend, const Page & page, int top, const std::string & summary, const std::string & last) {
  int rows = backend.rows(), cols = backend.cols();
  int view = std::max(1, rows - 2);
  cellui::CellBuffer screen(rows, cols);
  for (int r = 0; r < view && top + r < page.buffer.rows(); r++) {
    for (int c = 0; c < std::min(cols, page.buffer.cols()); c++) screen.put(r, c, page.buffer.at(top + r, c));
  }
  cellui::CellBuffer::Style bar;
  bar.fg = cellui::Color(0, 0, 0);
  bar.bg = cellui::Color(0xb0, 0xb0, 0xb0);
  screen.write(rows - 2, 0, std::string(static_cast<size_t>(cols), ' '), bar);
  screen.write(rows - 2, 0, summary, bar);
  screen.write(rows - 1, 0, last, {});
  // The cells carry their picture's index, so the pictures keep their order
  // and only move up with the scroll.
  std::vector<cellui::ImagePlacement> images = page.plane.images();
  for (auto & placement : images) placement.row -= top;
  cellui::FrameInfo info;
  info.text_runs = page.text_runs;
  for (cellui::CellBorder border : page.borders) {
    border.row -= top;
    if (border.row >= 0 && border.row < view) info.borders.push_back(border);
  }
  backend.present(screen, {}, images, &info);
}

#ifndef _WIN32
std::string colorName(cellui::term::ColorDepth d) {
  switch (d) {
    case cellui::term::ColorDepth::NONE: return "mono";
    case cellui::term::ColorDepth::C8: return "8";
    case cellui::term::ColorDepth::C16: return "16";
    case cellui::term::ColorDepth::C256: return "256";
    case cellui::term::ColorDepth::TRUECOLOR: return "24bit";
  }
  return "";
}

std::string pixelName(cellui::term::PixelProtocol p) {
  switch (p) {
    case cellui::term::PixelProtocol::NONE: return "none";
    case cellui::term::PixelProtocol::SIXEL: return "sixel";
    case cellui::term::PixelProtocol::ITERM2: return "iterm2";
    case cellui::term::PixelProtocol::KITTY: return "kitty";
  }
  return "";
}

int live() {
  using namespace cellui::term;
  std::string error;
  auto session = TerminalSession::open(SessionOptions(), &error);
  if (!session) {
    std::fprintf(stderr, "cellui_gallery: %s\n", error.c_str());
    return 1;
  }
  const Capabilities & caps = session->capabilities();
  Page page(caps.display, session->createCharts());
  int page_rows = page.gallery->rows();
  std::string summary = caps.terminal + (caps.version.empty() ? "" : " " + caps.version) +
                        (caps.answered ? "" : " (no reply)") + ", colours " + colorName(caps.colors) +
                        ", images " + pixelName(caps.pixels) + (caps.kitty_keyboard ? ", kitty keys" : "") +
                        (caps.sync != SyncForm::NONE ? ", sync" : "") + ", cell " +
                        std::to_string(caps.display.cell_px_width) + "x" + std::to_string(caps.display.cell_px_height) + " px, scale " +
                        std::to_string(caps.display.display_scale).substr(0, 4);
  std::string last = "q quits";
  int top = 0;
  bool running = true;
  // What the terminal says in full, which the application's events do not.
  struct TermSource final : cellui::EventSource {
    TerminalSession & session;
    std::function<void(const TermEvent &)> handler;
    TermSource(TerminalSession & s, std::function<void(const TermEvent &)> fn) : session(s), handler(std::move(fn)) { }
    std::optional<TimePoint> prepare(std::vector<cellui::Wait> & waits) override { return session.prepareWait(waits); }
    bool check(std::span<const cellui::Wait> waits) override { return session.checkWait(waits); }
    void dispatch() override {
      for (const TermEvent & e : session.pollTerm()) handler(e);
    }
  };
  cellui::EventLoop & loop = session->eventLoop();
  auto source = loop.add(std::make_shared<TermSource>(*session, [&](const TermEvent & e) {
    const int view = std::max(1, session->rows() - 2);
    last = describe(e);
    if (e.type == TermEvent::Type::END) running = false;
    if (e.type == TermEvent::Type::KEY && e.kind != TermEvent::Kind::RELEASE) {
      if (e.key == 'q' && e.mods == 0) running = false;
      if (e.key == cellui::Key::Up) top--;
      if (e.key == cellui::Key::Down) top++;
      if (e.key == cellui::Key::PageUp) top -= view;
      if (e.key == cellui::Key::PageDown) top += view;
    }
    if (e.type == TermEvent::Type::MOUSE && e.key == cellui::Key::Button4) top -= 3;
    if (e.type == TermEvent::Type::MOUSE && e.key == cellui::Key::Button5) top += 3;
  }));
  while (running) {
    int view = std::max(1, session->rows() - 2);
    top = std::max(0, std::min(top, page_rows - view));
    showPage(*session, page, top, summary, last);

    loop.iterate(true);
  }
  return 0;
}
#endif

#if defined(CELLUI_HAS_GTK) || defined(CELLUI_HAS_WIN32) || defined(CELLUI_VULKAN_BACKEND)
int liveWindow(cellui::Backend * window, const char * what) {
  Page page(window->display(), window->createCharts());
  int page_rows = page.gallery->rows();
  std::string summary = std::string(what) + ", cell " + std::to_string(window->display().cell_px_width) + "x" +
                        std::to_string(window->display().cell_px_height) + " px, scale " +
                        std::to_string(window->display().display_scale).substr(0, 4);
  int top = 0;
  auto & loop = window->eventLoop();
  auto draw = [&](int64_t) {
    int view = std::max(1, window->rows() - 2);
    top = std::max(0, std::min(top, page_rows - view));
    showPage(*window, page, top, summary, "q quits");
  };
  window->setFrameHandler(draw);
  int status = 0;
  window->setEventHandler([&](const cellui::BackendEvent & e) {
    if (e.type == cellui::BackendEvent::Type::FAILURE) {
      std::fprintf(stderr, "cellui_gallery: %s%s\n", e.text.c_str(), e.fatal ? " (giving up)" : "");
      if (e.fatal) {
        status = 1;
        loop.quit();
      }
      return;
    }
    if (e.type == cellui::BackendEvent::Type::CLOSE) loop.quit();
    if (e.type == cellui::BackendEvent::Type::INPUT && e.input.getKind() != cellui::Input::Kind::RELEASE) {
      int key = e.input.getId();
      if (key == 'q') loop.quit();
      if (key == cellui::Key::Up) top--;
      if (key == cellui::Key::Down) top++;
      if (key == cellui::Key::PageUp) top -= std::max(1, window->rows() - 2);
      if (key == cellui::Key::PageDown) top += std::max(1, window->rows() - 2);
      if (key == cellui::Key::Button4) top -= 3;
      if (key == cellui::Key::Button5) top += 3;
    }
    window->requestFrame();
  });
  window->requestFrame();
  loop.run();
  return status;
}
#endif

#ifdef CELLUI_HAS_GTK
int liveGtk() {
  std::string error;
  auto window = cellui::gtk::Window::open({}, &error);
  if (!window) {
    std::fprintf(stderr, "cellui_gallery: %s\n", error.c_str());
    return 1;
  }
  return liveWindow(window.get(), "GTK window");
}
#endif

#ifdef CELLUI_VULKAN_BACKEND
int liveVulkan() {
  std::string error;
  auto window = cellui::vulkan::openBackend("cellui gallery", &error);
  if (!window) {
    std::fprintf(stderr, "cellui_gallery: %s\n", error.c_str());
    return 1;
  }
  return liveWindow(window.get(), "Vulkan window");
}
#endif

#ifdef CELLUI_HAS_WIN32
int liveWin32() {
  std::string error;
  auto window = cellui::win32::Window::open({}, &error);
  if (!window) {
    std::fprintf(stderr, "cellui_gallery: %s\n", error.c_str());
    return 1;
  }
  return liveWindow(window.get(), "Win32 window");
}
#endif

}  // namespace

int main(int argc, char ** argv) {
  bool plain = false, full_screen = false, window = false, vulkan = false;
  for (int i = 1; i < argc; i++) {
    if (std::strcmp(argv[i], "--plain") == 0) plain = true;
#ifndef _WIN32
    else if (std::strcmp(argv[i], "--live") == 0) full_screen = true;
#endif
#ifdef CELLUI_HAS_GTK
    else if (std::strcmp(argv[i], "--gtk") == 0) window = true;
#endif
#ifdef CELLUI_HAS_WIN32
    else if (std::strcmp(argv[i], "--win32") == 0) window = true;
#endif
#ifdef CELLUI_VULKAN_BACKEND
    else if (std::strcmp(argv[i], "--vulkan") == 0) vulkan = true;
#endif
    else {
      std::fprintf(stderr, "usage: %s [--plain | --live | --gtk | --win32 | --vulkan]\n", argv[0]);
      return 2;
    }
  }
#ifdef CELLUI_HAS_GTK
  if (window) return liveGtk();
#endif
#ifdef CELLUI_HAS_WIN32
  if (window) return liveWin32();
#endif
#ifdef CELLUI_VULKAN_BACKEND
  if (vulkan) return liveVulkan();
#endif
  (void)window;
  (void)vulkan;
#ifndef _WIN32
  if (full_screen) return live();
#endif
  (void)full_screen;
  Page page{cellui::DisplayInfo{}, cellui::term::cellCharts()};
  std::cout << (plain ? page.buffer.toPlainText() : page.buffer.toAnsi(page.gallery->rows()));
  return 0;
}
