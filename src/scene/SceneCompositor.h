#pragma once

#include <cellui/BackdropLayer.h>
#include <cellui/CellBorder.h>
#include <cellui/CellBuffer.h>
#include <cellui/scene/VisualTypes.h>
#include <cellui/scene/Scene.h>
#include <cellui/scene/CellGraphicsRenderer.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <functional>
#include <map>
#include <unordered_map>
#include <vector>

namespace cellui::scene {

// A frame composed from a scene: what the plane compositor makes from a plane tree, except the pictures.
struct SceneFrame {
  using Hit = HitArea;
  CellBuffer cells{0, 0};
  std::vector<TextRun> text_runs;
  std::vector<BackdropLayer> layers;
  std::vector<ElevatedArea> elevations;
  std::vector<CursorArea> mouse_cursors;
  std::vector<CellBorder> borders;
  std::vector<Hit> hits;
  std::vector<ShownScroll> scrolls;
  bool moving = false;  // a later frame of the same scene is another
  std::optional<Caret> caret;  // topmost visible, in display cells
  std::vector<ImagePlacement> placements;
  std::vector<uint64_t> covered;  // the keys of pictures an active backdrop lies over, sorted
  std::vector<uint64_t> slots;    // the keys of the slots' pictures on the nodes that were composed (the frame took what they hold)
};

// Composes the nodes of a scene (Owner::state()) at a display's size into a frame. It reads the nodes and writes
// nothing to them. Planes of one height are drawn in the order of their nodes' `order`, then creation order.
class SceneCompositor {
 public:
  explicit SceneCompositor(CellGraphicsRenderer cells = {}) : cell_renderer_(std::move(cells)) {}
  // `now` is the time the frame is for: what moves is where it is by then.
  SceneFrame compose(const std::vector<NodeInfo> & nodes, const Display & display, Glide::TimePoint now = {});

 private:
  struct View {
    const NodeInfo * info = nullptr;
    const CellGrid * grid = nullptr;  // its cells, as the node's content holds them
    const std::vector<TextRun> * texts = nullptr;
    // Scrolled by whole cells, a view is the part of its grid from (first, first_col) on, and a row and a column more than it shows.
    int first = 0, first_col = 0;
    bool glides = false;
    double shift_rows = 0, shift_cols = 0;
    std::optional<Band> band;
    int rows() const {
      if (!grid) return 0;
      return glides ? std::clamp(grid->rows() - first, 0, info->size.rows + 1) : grid->rows();
    }
    int cols() const {
      if (!grid) return 0;
      return glides ? std::clamp(grid->cols() - first_col, 0, info->size.cols + 1) : grid->cols();
    }
    const CellBuffer::Cell & at(int row, int col) const { return grid->at(first + row, first_col + col); }
    // The columns of a row outside of which its cells are blank.
    CellGrid::Written::Span written(int row) const {
      const CellGrid::Written::Span span = grid->written().rows[static_cast<size_t>(first + row)];
      return {span.begin - first_col, span.end - first_col};
    }
    // As many of its cells from (row, col) as there are, up to `up_to_rows` x `up_to_cols`.
    CellBuffer part(int row, int col, int up_to_rows, int up_to_cols) const {
      CellBuffer out(std::min(rows() - row, up_to_rows), std::min(cols() - col, up_to_cols));
      for (int r = 0; r < out.rows(); r++) {
        const CellGrid::Written::Span written = this->written(row + r);
        for (int c = std::max(0, written.begin - col); c < std::min(out.cols(), written.end - col); c++) {
          // A double-width character is drawn whole or not at all.
          if (c > 0 || !at(row + r, col).continuation) out.put(r, c, at(row + r, col + c));
        }
      }
      return out;
    }
    std::vector<const View *> children;  // bottom to top
    std::vector<const View *> pictures;  // the pictures on it, in order
  };
  // A picture on a view, as its node says.
  struct Shown {
    int row, col;
    std::shared_ptr<const Image> image;
    uint64_t key;
    ImageKey shared;
    int clip_top, clip_bottom, max_rows, max_cols;
  };
  struct Paint {
    const View * view;
    int row, col, clip_row, clip_col, clip_rows, clip_cols;
    float elevation;
  };
  void collect(const View & view, std::vector<Paint> & paints, int row, int col, int clip_row, int clip_col, int clip_rows, int clip_cols, float base) const;
  void composeNode(const View & view, CellBuffer & out, int row, int col, int clip_row, int clip_col, int clip_rows, int clip_cols, float height);
  void collectLifts(const CellBuffer & cells, size_t layer, int row = 0, int col = 0, float base = 0.0f, double shift_row = 0.0, double shift_col = 0.0,
                    const std::optional<std::array<int, 4>> & scroll_clip = std::nullopt);
  void coverBorders(int row, int col);
  // The pictures of the hatched cells of a view, one for each run of unwritten cells in a row.
  void hatchPictures(const View & view, std::vector<Shown> & out);
  std::shared_ptr<const Image> hatchImage(const Hatch & hatch, int cells, int phase, bool left, bool right, bool top, bool bottom, double radius);
  void addPlaneBorder(const View & view, int row, int col, int row_lo, int row_hi, int col_lo, int col_hi);
  // The hatch pictures of the last frame and of this one: a picture that stays keeps its version.
  using HatchKey = std::array<int64_t, 12>;
  std::map<HatchKey, std::shared_ptr<const Image>> hatch_images_, hatch_used_;
  std::shared_ptr<const Image> graphicsImage(const GraphicsContent & content);
  std::shared_ptr<const CellGrid> graphicsCells(const GraphicsContent & content);
  CellGraphicsRenderer cell_renderer_;
  void pruneGraphicsCache();
  struct CachedGraphics {
    std::shared_ptr<const Image> image;
    std::shared_ptr<const CellGrid> grid;
    bool used = false;
  };
  struct GraphicsKey {
    std::weak_ptr<const Graphics> recording;
    std::optional<OptionalFeature> feature;
    bool operator<(const GraphicsKey & other) const {
      if (recording.owner_before(other.recording)) return true;
      if (other.recording.owner_before(recording)) return false;
      return feature < other.feature;
    }
  };
  std::map<GraphicsKey, CachedGraphics> graphics_cache_;
  void addBandBorders(const Band & band, int row, int col, int row_lo, int row_hi, int col_lo, int col_hi);
  int frameRun(const View & view, std::vector<int> & map, int mark, int row = 0, int col = 0);
  static bool blended(const Effects & e) { return e.blend != BlendMode::NORMAL || e.blend_alpha < 1.0f; }

  // Only offscreen lift metadata, never an expanded display buffer.
  struct Lift { float height; bool joined, shadow; };
  std::map<std::pair<int, int>, Lift> outside_lifts_;
  int outline_r0_ = 0, outline_c0_ = 0, outline_r1_ = 0, outline_c1_ = 0;
  void extendLifts(std::vector<ElevatedArea> & areas, const CellBuffer & visible);
  Display display_;
  SceneFrame frame_;
  bool raised_ = false;  // a cell of frame_.cells may have a lift
};

}  // namespace cellui::scene
