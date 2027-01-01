#pragma once

#include <cellui/BorderStyle.h>
#include <cellui/Charts.h>
#include <cellui/GraphLayout.h>
#include <cellui/GraphModel.h>
#include <cellui/InputEvents.h>
#include <cellui/Signal.h>
#include <cellui/Viewport.h>
#include <cellui/WheelAcceleration.h>
#include <cellui/Widget.h>

#include <atomic>
#include <cstdint>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <unordered_set>
#include <utility>
#include <vector>

namespace cellui {

// A graph control: the nodes and edges of a GraphModel, placed by a GraphLayout, with a cursor on one node, whose edges
// stand out. It takes the keys as named commands (graph-left, graph-right, graph-up, graph-down: the nearest node that way;
// graph-follow-left ...: the same among the nodes an edge joins to the cursor's; graph-previous, graph-next, graph-first,
// graph-last: the model's order, by which every node is reached; graph-zoom-in, graph-zoom-out, graph-fit;
// graph-activate): the arrows, with Shift, Page Up/Down, Home/End, + - 0 and Enter, and on the terminal keymap Emacs's
// movement keys (C-b, C-f, C-p, C-n, M-v, C-v, M-<, M->). The wheel pans (Shift: sideways) and with
// Ctrl zooms at the pointer; a click on a node, or on its label, puts the cursor there; a drag pans. The node under the
// pointer and one held down are marked.
//
// What changed is drawn once in a frame, however many events changed it, and only where it changed: the marks are drawn in tiles, and a
// node under the pointer or the cursor's move draws those it is in. The marks and the labels are two planes that scroll as one, by parts of a
// cell where the display can; let go, the view settles on a whole cell, or with reduced motion rests where it is. Scrolling lays out no label again: one keeps its place among the nodes until they are laid out or
// zoomed. While the whole graph is fitted in the view every label is kept inside it; once the person has moved the view, one
// that crosses its edge is cut there.
//
// A node is an index into the model's topology, never an object. The layout runs a little in each frame, so no call here
// waits for it: positions are there when `layout_settled` says so. Until the person pans or zooms, the whole graph is kept
// in view. Zooming moves nodes apart and leaves marks and labels the size they are.
//
// Everything is drawn and searched directly, which is right for some thousands of nodes and edges; the interface is made so
// that a graph of a million needs no other (plans/graph.md).
class Graph : public Widget {
 public:
  Graph(Plane & parent, const Charts & charts);
  // In a container widget: drawn, hit and focused through it (Widget(ChildOf)).
  Graph(ChildOf parent, const Charts & charts);
  ~Graph() override = default;

  // The graph to show, in place of the last; null for none. With nodeKey() the items still there keep their places and
  // the cursor its item, else all is laid out anew, in view, and there is no cursor.
  void setModel(std::shared_ptr<const GraphModel> model);
  const std::shared_ptr<const GraphModel> & model() const { return model_; }
  // The model's labels, colours or topology changed. With the same topology() nothing moves.
  void modelChanged();

  // Whether the graph is on a dialog's box and has no background of its own (default no: the window's): the box's glass
  // shows through where the display has it, elsewhere the box's colour is drawn.
  void setOverGlass(bool on);
  // The border round the graph: rounded by default. One under a title bar has square corners to meet it, or no line (`px` 0).
  void setBorder(const BorderStyle & border);

  // How nodes are placed: a SpringLayout by default. The new one starts from where the nodes are.
  void setLayout(std::unique_ptr<GraphLayout> layout);
  // Stops the layout where it is, or goes on with it.
  void stopLayout();
  void resumeLayout();
  bool layoutRunning() const { return running_; }

  // The node under the cursor, none until it is put somewhere.
  std::optional<uint32_t> cursor() const { return cursor_; }
  // Puts the cursor on a node and brings that into view; none, or a node there is not, for no cursor.
  void setCursor(std::optional<uint32_t> node);

  // The whole graph in view, and kept so until the person pans or zooms.
  void fitView();
  // Zooms by `factor` about the middle of the view.
  void zoomBy(double factor);

  // The node drawn at a screen cell, or whose label is; where a cell has many, the one with the most edges.
  std::optional<uint32_t> nodeAt(int screen_row, int screen_col) const;
  // The same at a point, in screen cells with fractions, as pointer events have it (a whole number in both is a display that
  // tells only the cell): on the node's mark itself, where the display draws one finer than a cell.
  std::optional<uint32_t> nodeAtPoint(float x, float y) const;
  // The screen cell a node is drawn at; none where it is out of view or not placed yet.
  std::optional<std::pair<int, int>> cellOf(uint32_t node) const;

  // The cursor is on another node, or on none.
  Signal<std::optional<uint32_t>> selection_changed;
  // Enter on the cursor's node.
  Signal<uint32_t> activated;
  // The left button went down on a node or its label, before anything is drawn for it, so that what answers at once (a sound)
  // does. The cursor is not moved yet.
  Signal<uint32_t> pressed;
  // The end of that press, wherever it ends: the button came up (before `clicked`), it became a drag, or the node has gone.
  Signal<> released;
  // A click on a node or its label: pressed and released there, with no drag between. The cursor is on it already.
  Signal<uint32_t> clicked;
  // The node under the resting pointer, once for each change; none when it leaves.
  Signal<std::optional<uint32_t>> node_hovered;
  // The layout is done with the present graph (again after each new one).
  Signal<> layout_settled;

  // Semantics: the graph, its value the number of nodes, with one part, the node under the cursor (its value the number
  // of its edges). A graph may have a million nodes, so the others are not listed; performPart() takes any of them by its
  // id, "k" and its key or, without keys, "n" and its index.
  SemanticInfo semantics() const override;
  std::vector<SemanticPart> semanticParts() const override;
  ActionResult performPart(const std::string & id, const ActionRequest & request) override;

 protected:
  void onResize() override;

 private:
  // A label in the graph's cells: those of the view when it was last fitted, zoomed or laid out, which scrolling does not change.
  struct LabelBox {
    int row, col, cols;
    uint32_t node;
    bool to_right;
    std::string text;
  };
  struct Area {
    int row = 0, col = 0, rows = 0, cols = 0;
    bool contains(const Area & o) const { return o.row >= row && o.col >= col && o.row + o.rows <= row + rows && o.col + o.cols <= col + cols; }
    Area grown(int by_rows, int by_cols) const { return {row - by_rows, col - by_cols, rows + 2 * by_rows, cols + 2 * by_cols}; }
  };
  // What the display is drawn for: nothing where it has no pictures.
  struct Metrics {
    int cell_height = 0, cell_width = 0;
    float scale = 1.0f;
    bool operator==(const Metrics &) const = default;
  };
  // What is drawn otherwise than the rest.
  struct Marks {
    std::optional<uint32_t> cursor, hovered, pressed;
    bool focused = false;
    bool operator==(const Marks &) const = default;
  };
  enum class LabelState : uint8_t { UNTRIED, NO_ROOM, PLACED };
  enum class Way { LEFT, RIGHT, UP, DOWN };

  void init();
  void defineCommands();
  void adopt();
  void startLayout();
  void runLayout();
  // All of the graph is drawn again in the next frame, the labels where they are; or what is not as it was (the cursor, the view).
  void render();
  void show();
  // The nodes are elsewhere in the graph's cells: labels are laid out again.
  void placesChanged();
  void findPlaces();
  // The part of the graph's cells that is in view.
  Area view() const;
  Metrics metrics() const;
  std::pair<float, float> markReach() const;
  void draw();
  void findColors();
  void setDrawn(const Area & area);
  // How far the view goes before it is drawn again, as it is moved by the display.
  Area passing(const Area & shown);
  void placePlanes(const Area & shown);
  void advance(double seconds);
  void takeTiles();
  static Area tileArea(const std::pair<int, int> & tile);
  void dropTiles(const Marks & now);
  void drawTiles(const Area & shown, bool ahead);
  void drawPart(const Area & area, uint64_t id, std::optional<std::span<const uint32_t>> nodes, std::optional<std::span<const uint32_t>> edges);
  void layOutLabels(const Area & drawn);
  void paintLabels(const Area & area);
  std::optional<LabelBox> labelOver(uint32_t node) const;
  void foldScroll();
  void followStyles();
  bool pictures(int & cell_height, int & cell_width) const;
  // The node whose mark is at a point of the graph's cells.
  std::optional<uint32_t> markAt(double row, double col, bool whole_cell) const;
  void moveCursor(Way way, bool along_edges);
  void stepCursor(int64_t by);
  void reveal(uint32_t node);
  void activate();
  void zoomAt(double factor, double row, double col);
  // False when a handler destroyed the graph.
  bool hover(std::optional<uint32_t> node);
  bool endPress();
  void fitNow();
  std::string partId(uint32_t node) const;
  std::optional<uint32_t> nodeUnder(double row, double col, bool whole_cell) const;
  std::optional<uint32_t> nodeOf(const std::string & id) const;
  uint32_t nodeCount() const { return topology_ ? topology_->nodeCount() : 0; }
  // What the graph is drawn on, where that is a colour.
  Color background() const;
  // Rows for one column of the same length on the screen.
  double rowsPerCol() const;
  // A layout position in the graph's cells, and in this widget's.
  GraphPoint toGraphCells(const GraphPoint & at) const;
  GraphPoint toCells(const GraphPoint & at) const;

  const Charts & charts_;
  std::unique_ptr<Plane> marks_, labels_, frame_;
  std::shared_ptr<const GraphModel> model_;
  std::shared_ptr<const GraphTopology> topology_;
  std::vector<uint64_t> keys_;       // each node's, empty where the model gives none
  std::vector<uint32_t> by_degree_;  // the nodes, those with the most edges first
  std::vector<GraphPoint> positions_;
  std::unique_ptr<GraphLayout> layout_;
  std::atomic<bool> cancelled_{false};
  bool running_ = false;

  std::optional<uint32_t> cursor_, hovered_;
  bool focused_ = false;
  bool over_glass_ = false;
  BorderStyle border_{.radius = 6.0};

  // The view: the layout position in the middle before any scrolling, and how many columns one of the layout's units takes.
  double middle_x_ = 0, middle_y_ = 0, zoom_ = 1;
  bool fitted_ = true;
  Viewport viewport_;  // scrolled from there, in cells

  bool changed_ = true, all_changed_ = true;  // since the last frame
  Metrics metrics_;                           // that `places_` are for
  std::vector<GraphPoint> places_;  // each node's, in the graph's cells
  std::vector<Color> colors_;
  Area drawn_;                            // the graph's cells that the marks and the labels are drawn for, whole tiles
  std::vector<GraphPoint> drawn_places_;  // `places_` in the planes' cells
  std::set<std::pair<int, int>> tiles_;   // those of them that are drawn and as they should be
  bool tiles_missing_ = false;            // some past the view are still to be drawn
  bool gliding_ = false;                  // the display moves the planes
  uint64_t places_revision_ = 1;          // another when the graph's cells are not the ones they were
  bool whole_ = false;                    // the view is drawn as one picture, not in tiles
  Marks marks_drawn_;

  std::vector<LabelBox> label_boxes_;
  std::vector<LabelState> label_states_;
  std::unordered_set<uint64_t> mark_cells_, label_cells_;  // the graph's cells that marks and labels take
  bool labels_inside_ = true;                              // they were laid out to stay inside the view

  WheelAcceleration wheel_acceleration_;
  bool pressing_ = false, panning_ = false;
  std::optional<uint32_t> pressed_;
  float drag_x_ = 0, drag_y_ = 0;
};

}  // namespace cellui
