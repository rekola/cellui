#pragma once

#include <cellui/BufferPlane.h>

#include <vector>

namespace cellui {

// Composes a tree of planes into one frame and keeps what that frame holds besides its cells: the layers set aside
// for backdrops and scrolled planes, the raised areas, pointer shapes, band borders, hit areas, the pictures and
// the proportional text runs. It reads planes and writes nothing to them; a plane tree has one, made by its root.
class Compositor {
 public:
  // Composes `top`'s tree into its target cells, replacing the last frame's state.
  void run(BufferPlane & top);

  const std::vector<ImagePlacement> & images() const { return placements_; }
  std::vector<TextRun> takeTextRuns() { return std::move(text_runs_); }
  std::vector<BackdropLayer> takeBackdropLayers() { return std::move(layers_); }
  std::vector<ElevatedArea> takeElevations() { return std::move(elevations_); }
  std::vector<CursorArea> takeMouseCursors() { return std::move(mouse_cursors_); }
  std::vector<CellBorder> takeBorders() { return std::move(borders_); }
  std::vector<HitArea> takeHitAreas() { return std::move(hit_areas_); }

 private:
  friend class SceneShadow;
  friend class BufferPlane;
  // A plane to draw, where, inside which clip, and how high: run() lists the shown tree in order, sorts it by height
  // and composes each.
  struct Paint {
    const BufferPlane * plane;
    int row, col, clip_row, clip_col, clip_rows, clip_cols;
    float elevation;
  };
  // Draws `plane` (not its children) onto `out` with its top-left corner at (row, col), inside the clip rectangle.
  // `height` is the plane's own above the base (its cells' lifts add to it).
  void compose(const BufferPlane & plane, CellBuffer & out, int row, int col, int clip_row, int clip_col, int clip_rows, int clip_cols, float height);
  void collect(const BufferPlane & plane, std::vector<Paint> & paints, int row, int col, int clip_row, int clip_col, int clip_rows, int clip_cols,
               float base) const;
  void collectLifts(const CellBuffer & cells, size_t layer, int row = 0, int col = 0, float base = 0.0f, double shift_row = 0.0, double shift_col = 0.0,
                    int max_rows = -1, int max_cols = -1);
  // Forgets the borders on a cell something was drawn over.
  void coverBorders(int row, int col);
  void addBandBorders(const Band & band, int row, int col, int row_lo, int row_hi, int col_lo, int col_hi);
  // The frame's index + 1 of `plane`'s run `mark`, added to the frame's runs the first time it is asked for.
  int frameRun(const BufferPlane & plane, std::vector<int> & map, int mark);

  std::vector<ImagePlacement> placements_;
  std::vector<TextRun> text_runs_;
  std::vector<BackdropLayer> layers_;
  std::vector<ElevatedArea> elevations_;
  std::vector<CursorArea> mouse_cursors_;
  std::vector<CellBorder> borders_;
  std::vector<HitArea> hit_areas_;
  // The pictures of image slots this frame loaded, with the plane each is on (shadow mode reads them), and the keys of
  // the pictures an active backdrop lies over, sorted.
  struct LoadedSlot {
    const BufferPlane * plane;
    BufferPlane::PlacedImage placed;
  };
  std::vector<LoadedSlot> loaded_slots_;
  std::vector<uint64_t> covered_;
};

}  // namespace cellui
