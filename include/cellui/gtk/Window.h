#pragma once

#include <cellui/Backend.h>

#include <memory>
#include <string>

namespace cellui::gtk {

struct WindowOptions {
  std::string title = "cellui";
  // The size of the window in cells at start.
  int rows = 40, cols = 120;
  // Gives the family and size of the font that sets the cell size.
  std::string font = "Monospace 12";
};

// How long frames took to draw, for measuring.
struct FrameStats {
  size_t frames = 0;
  size_t ticks = 0;  // frame-clock ticks that ran the frame handler; none while the UI is static
  size_t late_ticks = 0;  // ticks of a run more than 25 ms after the one before (a missed vsync at 60 Hz)
  double draw_ms_total = 0, draw_ms_max = 0;      // the whole snapshot
  double raster_ms_total = 0, raster_ms_max = 0;  // the cells rasterized into pixels
  size_t paints = 0;  // frames the frame clock painted: the snapshot above and GSK's rendering of it, to the call that hands it to the GPU
  double paint_ms_total = 0, paint_ms_max = 0;
  size_t shadows = 0;  // the last frame's, under raised planes
  size_t stack_hits = 0;  // frames' blurring layers drawn from a kept texture of what lies under and in them
  size_t stacks_kept = 0;  // textures of such a stack made so far
  size_t frozen_backdrop_hits = 0;  // cached backdrop regions reused at reduced temporal quality
  size_t frozen_backdrops_kept = 0;  // full-quality textures of such regions made so far
  size_t blooms = 0;  // pictures' light past white blurred into textures so far, once per picture version and size
  size_t glyphs_shaped = 0;  // glyphs laid out by Pango so far; a glyph in another colour is not
  size_t text_runs_laid_out = 0;  // runs of proportional text laid out by Pango so far; one shown again is kept, not laid out again
  size_t zoom_runs = 0;  // pieces of cells zoomed as one, counted as the band holding them is built
  size_t glyphs_zoomed = 0;  // lit glyphs drawn larger, counted as the band holding them is built
  size_t link_readings = 0;  // frame rates the link class was updated from so far
};

// The GTK 4 backend: a GtkWindow with one custom widget that shows the
// composed frame - cells and the images over them - and turns GTK's key,
// mouse, scroll and paste events into BackendEvents. A frame is rasterized
// into one texture (CellRasterizer) when the widget draws.
//
// Single-threaded: everything belongs to the thread that opened
// the window, which runs eventLoop().
class Window : public Backend {
 public:
  // Opens a window; nullptr (with *error set) when GTK cannot open a
  // display.
  static std::unique_ptr<Window> open(const WindowOptions & options = {}, std::string * error = nullptr);
  ~Window() override;
  Window(const Window &) = delete;
  Window & operator=(const Window &) = delete;

  const DisplayInfo & display() const override;
  int rows() const override;
  int cols() const override;

  EventLoop & eventLoop() override;

  void present(const CellBuffer & frame, const CursorRequest & cursor = {}, const std::vector<ImagePlacement> & images = {},
               const FrameInfo * info = nullptr) override;
  void presentTaking(const CellBuffer & frame, const CursorRequest & cursor, const std::vector<ImagePlacement> & images, FrameInfo && info) override;
  void redraw() override;
  // A frame is rendered in a tick of the window's frame clock, which runs
  // only while one is wanted: a static UI draws and ticks nothing.
  void requestFrame() override;
  void requestAutonomousFrame() override;
  void setFrameHandler(FrameHandler handler) override;
  void recordFramePreparation(double ms) override;
  void recordFramePreparation(RenderingCostSample sample) override;
  void invalidateRenderingCostHistory() override;

  // The class comes from the frame rate the window really gets while frames are asked for one
  // after the other, the description is the monitor's vsync rate and that frame rate ("60 Hz
  // vsync, 58 fps"). Idle, the last class holds.
  LinkStatus linkStatus() const override;
  void setLinkHandler(LinkHandler handler) override;
  void setQualityPin(std::optional<QualityLevel> pin) override;
  void setCadencePin(std::optional<CadenceDivisor> pin) override;

  // The window selects text itself while this is on: a drag with the left button selects, Ctrl+C copies, and
  // the application sees neither the pointer nor the selection (a terminal does the same by itself).
  void setNativeSelection(bool on) override;
  void setSelectionExclusion(const CellArea & area) override;
  void setClipboardText(const std::string & text) override;
  // On X11 clears the server's Caps Lock, after the press has been reported. Elsewhere (Wayland, where a client cannot
  // change the lock) nothing happens.
  void releaseCapsLock() override;
  bool setFullscreen(bool on) override;
  bool fullscreen() const override;
  // The width Pango gives the text in the proportional face, in cells.
  double textWidth(const std::string & text, const TextFace & face) const;
  double textWidthWithoutMargin(const std::string & text, const TextFace & face) const;
  double textMarginCells() const;  // what a width keeps beside its text
  std::unique_ptr<TextMeasure> makeTextMeasure() const override;  // asks textWidth(), so the window has to outlive it

  const FrameStats & stats() const;

  // The window's state, private to the implementation.
  struct Impl;

 protected:
  std::vector<BackendEvent> readEvents() override;
  std::optional<TimePoint> prepareWait(std::vector<Wait> & waits) override;
  bool checkWait(std::span<const Wait> waits) override;

 private:
  Window();
  std::unique_ptr<Impl> impl_;
};

}  // namespace cellui::gtk
