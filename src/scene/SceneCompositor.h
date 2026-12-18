#pragma once

#include <cellui/BackdropLayer.h>
#include <cellui/CellBorder.h>
#include <cellui/CellBuffer.h>
#include <cellui/PlaneInfo.h>
#include <cellui/scene/Scene.h>

#include <cstdint>
#include <functional>
#include <unordered_map>
#include <vector>

namespace cellui::scene {

// A frame composed from a scene: what the plane compositor makes from a plane tree, except the pictures.
struct SceneFrame {
  struct Hit {
    int row = 0, col = 0, rows = 0, cols = 0;
    uint64_t tag = 0;  // the node's owner tag
  };
  CellBuffer cells{0, 0};
  std::vector<TextRun> text_runs;
  std::vector<BackdropLayer> layers;
  std::vector<ElevatedArea> elevations;
  std::vector<CursorArea> mouse_cursors;
  std::vector<CellBorder> borders;
  std::vector<Hit> hits;
  std::vector<ImagePlacement> placements;
  std::vector<uint64_t> covered;  // the keys of pictures an active backdrop lies over, sorted
  std::vector<uint64_t> slots;    // the keys of the slots' pictures on the nodes that were composed, loaded or not
};

// Composes the nodes of a scene (Owner::describe()) at a display's size into a frame. It reads the nodes and writes
// nothing to them. Planes of one height are drawn in the order of their nodes' `order`, then creation order.
class SceneCompositor {
 public:
  // `load` gives the latest picture of a slot by its key (null for none); it is called once for each slot on a node
  // that is composed, before anything is drawn.
  using Loader = std::function<std::shared_ptr<const Image>(uint64_t key)>;
  SceneFrame compose(const std::vector<NodeInfo> & nodes, const Display & display, const Loader & load = {});

 private:
  struct View {
    const NodeInfo * info = nullptr;
    const CellGrid * grid = nullptr;  // its cells, as the node's content holds them
    const std::vector<TextRun> * texts = nullptr;
    int rows() const { return grid ? grid->rows() : 0; }
    int cols() const { return grid ? grid->cols() : 0; }
    const CellBuffer::Cell & at(int row, int col) const { return grid->at(row, col); }
    CellBuffer buffer() const {
      CellBuffer out(rows(), cols());
      for (int r = 0; r < rows(); r++) {
        for (int c = 0; c < cols(); c++) out.put(r, c, at(r, c));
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
                    int max_rows = -1, int max_cols = -1);
  void coverBorders(int row, int col);
  void addBandBorders(const Band & band, int row, int col, int row_lo, int row_hi, int col_lo, int col_hi);
  int frameRun(const View & view, std::vector<int> & map, int mark);
  static bool blended(const Effects & e) { return e.blend != BlendMode::NORMAL || e.blend_alpha < 1.0f; }

  Display display_;
  SceneFrame frame_;
  std::unordered_map<uint64_t, std::shared_ptr<const Image>> loaded_;  // the slots' pictures of this frame, by key
};

}  // namespace cellui::scene
