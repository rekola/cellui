#pragma once

// A scene tree that any thread may change and none can break: nodes are changed by commands in transactions, which
// one compositor applies in order, rejecting invalid operations; callers hold handles, never pointers into the tree, and read only
// immutable snapshots.

#include <cellui/Hatch.h>
#include <cellui/BackdropLayer.h>
#include <cellui/CellBuffer.h>
#include <cellui/FrameRequester.h>
#include <cellui/Glide.h>
#include <cellui/Image.h>
#include <cellui/Graphics.h>
#include <cellui/SlotGeometry.h>
#include <cellui/MouseCursor.h>
#include <cellui/scene/VisualTypes.h>

#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <climits>
#include <source_location>
#include <string>
#include <utility>
#include <variant>
#include <vector>

namespace cellui {
class StyleProvider;
}

namespace cellui {
struct FrameNotes;
}

namespace cellui::scene {

namespace detail {
struct NodeState;
struct Core;
}  // namespace detail

struct Position {
  int row = 0, col = 0;  // cells, relative to the parent
  bool operator==(const Position &) const = default;
};
struct Size {
  int rows = 0, cols = 0;
  bool operator==(const Size &) const = default;
};

struct Border {
  Color color = Color(255, 255, 255);
  double px = 0;
  float alpha = 1.0f;
};

// A node that shows a picture (its content is an Image or Graphics) in the cells of its parent plane, drawn at the node's own place
// at the picture's own pixel size and cut off at the parent's edge, the `max_*` cells and the parent's rows from
// `clip_top` to `clip_bottom`. A picture is drawn with its parent's cells, so under the parent's other children.
struct PicturePlacement {
  uint64_t key = 0;  // what a backend knows the picture by
  ImageKey shared;   // shared picture key, or recording kind (the renderer supplies its raster version)
  int clip_top = INT_MIN, clip_bottom = INT_MAX;  // the parent's rows it shows in
  int max_rows = INT_MAX, max_cols = INT_MAX;     // the cells it may cover
  // The picture is the latest of a slot, which the compositor asks for when it composes the parent (a writer thread
  // publishes it) and not the node's own content.
  bool slot = false;
  bool operator==(const PicturePlacement &) const = default;
};

// Everything a node can look like besides its content, scroll and caret. Replaced whole; changes rarely.
struct Effects {
  float elevation = 0;  // height above the parent
  double corner_radius_px = 0;
  std::optional<Border> border;
  std::optional<Hatch> hatch;  // lines over the cells nothing was written to
  bool casts_shadow = true;
  bool inset_shadow = false;
  bool covers_borders = true;
  bool elevation_area = true;
  bool scrim = false;
  std::vector<Band> bands;
  BlendMode blend = BlendMode::NORMAL;
  float blend_alpha = 1.0f;
  MouseCursor mouse_cursor = MouseCursor::INHERIT;
  bool hit = false;  // appears in the frame's hit areas
  std::optional<Color> base_bg;  // what the cells nothing was written to show; unset shows what is below
  bool see_through = false;     // has cells with no background of their own (text over glass)
  std::string label;             // a name for logs and elevated areas
  std::optional<PicturePlacement> picture;  // set: the node is a picture on its parent's plane
  // A writer thread publishes this node's content (cells), as it does a slot's picture: the frame that composes it
  // consumes it, and it has an area wherever it has cells to draw in, pictures or not.
  bool writer = false;
  // Producer slot key (zero for a writer without a slot); unrelated to the widget owner tag.
  uint64_t writer_key = 0;
};

struct Scroll {
  double rows = 0, cols = 0;  // a fraction of a cell the node is shifted
  // In place of `rows`: each frame is scrolled to where this is by then, and asks for the next while it moves.
  std::optional<ScrollGlide> glide = std::nullopt;
  bool operator==(const Scroll &) const = default;
};

// HIDDEN is never drawn: it only says where text is taken (CursorRequest::takes_text).
enum class CaretShape { BAR, BLOCK, UNDERLINE, HIDDEN };
struct Caret {
  int row = 0, col = 0;  // in the node's own cells
  CaretShape shape = CaretShape::BAR;
  bool operator==(const Caret &) const = default;
};

// A grid of resolved cells and the proportional text runs they are marked with, as one immutable value. It can only
// be made through make(): negative dimensions become zero, missing cells are padded with blanks, extra cells
// are cut, and a run mark that names no run is cleared. Dimensions and total cells above CellBuffer::kMaxCells
// throw std::length_error before allocating grid cells.
class CellGrid {
 public:
  static std::shared_ptr<const CellGrid> make(int rows, int cols, std::vector<CellBuffer::Cell> cells, std::vector<TextRun> runs = {});
  static std::shared_ptr<const CellGrid> make(const CellBuffer & buffer, std::vector<TextRun> runs = {});

  int rows() const { return rows_; }
  int cols() const { return cols_; }
  const CellBuffer::Cell & at(int row, int col) const { return cells_[static_cast<size_t>(row) * static_cast<size_t>(cols_) + static_cast<size_t>(col)]; }
  const std::vector<CellBuffer::Cell> & cells() const { return cells_; }
  const std::vector<TextRun> & runs() const { return runs_; }

  // Where its cells are not plainly blank, so that nobody has to look at each of them for every frame. Worked out at the
  // first call, on whichever thread that is.
  struct Written {
    struct Span { int begin = 0, end = 0; };
    std::vector<Span> rows;  // outside its row's span every cell is blank and not raised
    bool backdrop = false, lift = false;  // any cell with one
  };
  const Written & written() const;

 private:
  CellGrid() = default;
  mutable std::once_flag written_once_;
  mutable Written written_;
  int rows_ = 0, cols_ = 0;
  std::vector<CellBuffer::Cell> cells_;
  std::vector<TextRun> runs_;
};

// Producer attribution belongs to the published content, not to Graphics:
// the same immutable recording may be shown by essential and optional slots.
struct GraphicsContent {
  std::shared_ptr<const Graphics> recording;
  std::optional<OptionalFeature> optional_feature;
  GraphicsContent(std::shared_ptr<const Graphics> drawing, std::optional<OptionalFeature> feature = {})
      : recording(std::move(drawing)), optional_feature(feature) {}
  bool operator==(const GraphicsContent &) const = default;
};

// Nothing, a grid of cells, pixels, or a recorded drawing.
using Content = std::variant<std::monostate, std::shared_ptr<const CellGrid>, std::shared_ptr<const Image>, GraphicsContent>;

// What a writer draws with: immutable, and allocated only when something in it changes. The generation differs from
// the last whenever anything changed, and when the node comes back to be drawn (resumed after a pause, allowed
// again), so a writer that redraws when it differs from the one it last published redraws what the node lost.
struct NodeSnapshot {
  uint64_t generation = 0;
  Size size;           // the node's own, in cells
  SlotGeometry geometry;
  std::shared_ptr<const StyleProvider> style;
};

// The application's: display settings every node's snapshot is made from, and the size of the root.
struct Display {
  Size size;                // the screen, in cells
  int cell_width = 0, cell_height = 0;  // one cell in pixels, 0 where pictures cannot be shown
  double scale = 1.0;
  bool hdr = false;
  std::shared_ptr<const StyleProvider> style;
  Color default_fg = Color(255, 255, 255), default_bg = Color(0, 0, 0);  // the display's own colours
  bool smooth_scroll = false;  // planes may be shifted by a part of a cell
};

// Why an operation was dropped.
enum class Drop { DEAD_NODE, NOT_CREATED, ROOT, CYCLE, PARENT_DEAD, NODE_LIMIT, FOREIGN, COUNT };
const char * dropName(Drop reason);

// What the scene did with the operations committed, dropped ones by reason.
struct Counters {
  uint64_t applied = 0;
  uint64_t dropped[static_cast<size_t>(Drop::COUNT)] = {};
  uint64_t total_dropped() const {
    uint64_t sum = 0;
    for (uint64_t n : dropped) sum += n;
    return sum;
  }
};

// A dropped operation of a strict transaction (see StrictScope).
struct Failure {
  Drop reason;
  uint64_t node = 0;
  uint64_t sequence = 0;     // of the commit
  size_t operation = 0;      // its index in the commit
  std::string where;         // the begin() that made the transaction, in debug builds
};

// A handle with only what a writer thread needs: the node's snapshot, whether drawing is worth it, and publishing.
class Publisher {
 public:
  Publisher() = default;
  // False once the node is gone. Advisory: it may be gone a moment later.
  bool alive() const;
  // Null until the node's create has been applied.
  std::shared_ptr<const NodeSnapshot> snapshot() const;
  // Whether drawing a picture is worth it: ready, alive, allowed, not paused, an area to draw in, and the last
  // published content has been consumed by a frame. A check, never a wait.
  bool wanted() const;
  // The parts of wanted(), and the counts a test reads.
  bool allowed() const;
  bool paused() const;
  // Open, allowed, not paused and an area to draw in (wanted() without the last content having been consumed).
  bool accepting() const;
  // Content accepted and not yet taken by a frame, or cleared by the application and not yet shown.
  bool fresh() const;
  uint64_t published() const;  // accepted publishes
  uint64_t taken() const;      // pictures or recordings a frame took (FrameSource::consume())
  // Swaps new content in and asks for a frame. False when refused (not ready, gone, not allowed or paused): nothing
  // happens.
  bool publish(Content content);

 private:
  friend class Node;
  explicit Publisher(std::shared_ptr<detail::NodeState> state) : state_(std::move(state)) { }
  std::shared_ptr<detail::NodeState> state_;
};

class Transaction;

// A handle to a node. Copyable, any thread; holds the node's small state block and the scene weakly, so it keeps no
// part of the tree alive and does nothing once the scene is gone.
class Node {
 public:
  Node() = default;
  bool alive() const;
  std::shared_ptr<const NodeSnapshot> snapshot() const;
  Publisher publisher() const { return Publisher(state_); }
  uint64_t id() const;  // never reused; 0 for a handle that names nothing
  explicit operator bool() const { return static_cast<bool>(state_); }
  // A transaction that can name only nodes of this node's scene.
  Transaction begin(std::source_location where = std::source_location::current()) const;
  bool operator==(const Node & other) const { return id() == other.id() && id() != 0; }

 private:
  friend class Transaction;
  friend class Owner;
  friend struct detail::Core;
  explicit Node(std::shared_ptr<detail::NodeState> state) : state_(std::move(state)) { }
  std::shared_ptr<detail::NodeState> state_;
};

// One operation of a commit, as plain data.
struct Op {
  enum class Kind { CREATE, DESTROY, REPARENT, PLACE, RESIZE, SHOW, ORDER, EFFECTS, SCROLL, CARET, TAG, CONTENT, DISPLAY, NOTES };
  Kind kind = Kind::PLACE;
  uint64_t node = 0;    // the node the operation is on (for CREATE the new one)
  uint64_t parent = 0;  // CREATE, REPARENT
  Position position;
  Size size;
  bool flag = false;    // SHOW
  bool renew = false;   // SHOW: hidden and shown again within the transaction, so a writer has to draw again
  int order = 0;
  uint64_t tag = 0;  // opaque owner tag, zero for an unowned node
  Effects effects;
  Scroll scroll;
  std::optional<Caret> caret;
  Content content;
  Display display;
  std::shared_ptr<const FrameNotes> notes;
  std::shared_ptr<detail::NodeState> state;  // the nodes the operation names, for apply (not part of the data)
  std::shared_ptr<detail::NodeState> parent_state;
};

// The changes of one thread, applied in order without interleaving another commit. Invalid operations are
// dropped individually; a commit is not rolled back.
struct Commit {
  uint64_t sequence = 0;
  bool strict = false;
  std::string where;
  std::vector<Op> ops;
};

// Collects changes on one thread and commits them. Move-only. A transaction dropped uncommitted does nothing (the
// nodes it created are dead). It may stay open for long: past some hundred operations it drops those that later ones
// replaced, and nodes both created and destroyed in it.
class Transaction {
 public:
  Transaction(Transaction &&) noexcept;
  Transaction & operator=(Transaction &&) noexcept;
  Transaction(const Transaction &) = delete;
  Transaction & operator=(const Transaction &) = delete;
  ~Transaction();

  Node create(const Node & parent);  // usable at once, in this transaction; its snapshot is empty until applied
  void destroy(const Node &);        // the node and its subtree; a node already gone is no drop
  void reparent(const Node &, const Node & parent);
  void place(const Node &, Position);
  void resize(const Node &, Size);
  void show(const Node &, bool);
  void order(const Node &, int);  // explicit override among siblings of equal height; creation order otherwise
  void effects(const Node &, const Effects &);
  void scroll(const Node &, Scroll);
  void caret(const Node &, std::optional<Caret>);
  void tag(const Node &, uint64_t);
  void content(const Node &, Content);
  // Applies the changes at once, under the scene's lock, which nothing holds while it composes or waits, and asks for a
  // frame. Returns the commit's sequence number, 0 for an empty transaction or a gone scene. `ask_frame` false is for a
  // change that shows nothing new by itself, or made while a frame is being composed.
  uint64_t commit(bool ask_frame = true);
  bool empty() const { return commit_.ops.empty(); }

 protected:
  friend class Node;
  friend class Owner;
  friend struct detail::Core;
  Transaction(std::shared_ptr<detail::Core> core, bool strict, std::string where);
  void add(Op op);
  void compact();
  static constexpr size_t kCompactAt = 256;
  std::shared_ptr<detail::Core> core_;
  Commit commit_;
  std::vector<std::shared_ptr<detail::NodeState>> created_;
  size_t compact_at_ = kCompactAt;
};

// A transaction of the application's: the only one with display() and notes().
class OwnerTransaction : public Transaction {
 public:
  void display(const Display &);
  // What else a frame made from here on needs of the application. The scene hands it on and does not look at it.
  void notes(std::shared_ptr<const FrameNotes>);

 private:
  friend class Owner;
  OwnerTransaction(std::shared_ptr<detail::Core> core, bool strict, std::string where) : Transaction(std::move(core), strict, std::move(where)) { }
};

// A node of the tree as a frame is composed from it: plain data.
struct NodeInfo {
  uint64_t id = 0, parent = 0;
  std::vector<uint64_t> children;  // creation order
  Position position;
  Size size;
  bool shown = true;
  bool allowed = false;  // shown and every ancestor is
  int order = 0;
  uint64_t tag = 0;  // opaque owner tag, zero for an unowned node
  Effects effects;
  Scroll scroll;
  std::optional<Caret> caret;
  Content content;
  uint64_t content_version = 0;  // counts every content the node was given
  bool pauses_under_backdrop = false;
};

// The whole scene at one moment, between two commits: what a frame is made from.
struct SceneState {
  uint64_t sequence = 0;  // of the last commit in it
  Display display;
  std::shared_ptr<const FrameNotes> notes;
  std::vector<NodeInfo> nodes;  // the live ones, by id
};

// Marks the transactions begun on this thread, while it lives, strict: an operation of one that is dropped is a bug
// in the caller, and calls the scene's failure handler, which aborts unless another handler is installed.
// It is called after the commit, whose other operations were applied, on the thread that committed.
class StrictScope {
 public:
  StrictScope();
  ~StrictScope();
  StrictScope(const StrictScope &) = delete;
  StrictScope & operator=(const StrictScope &) = delete;
  static bool active();
 private:
  bool previous_;
};

struct SceneOptions {
  uint64_t max_nodes = 100000;  // a create past it is dropped and counted
  FrameRequester frames;
};

// The compositor's side of a scene: what a frame is composed from, and what taking one means for the writers. A copy is
// another hold on the same scene, for any thread. Once the scene's owner has gone it has no nodes.
class FrameSource {
 public:
  // A copy of the scene (the contents are shared), taken under its lock.
  SceneState state() const;
  // Of the last commit: another than a state's says that the scene has changed since.
  uint64_t sequence() const;
  // A frame showed the node as it was in its copy: the writer may draw again, unless more was published since.
  void consume(const NodeInfo & shown);
  // A paused node keeps its content on screen, is not asked for another, and refuses publishes. The node as it was in a copy.
  void setPaused(const NodeInfo &, bool paused);

 protected:
  explicit FrameSource(std::shared_ptr<detail::Core> core) : core_(std::move(core)) { }
  std::shared_ptr<detail::Core> core_;
};

// The application's end: the root and transactions with display(). A move-only token, made with the scene and held by nobody
// else.
class Owner : public FrameSource {
 public:
  Owner(Owner &&) noexcept;
  Owner & operator=(Owner &&) noexcept;
  ~Owner();  // every node is dead after it

  Node root() const;
  OwnerTransaction begin(std::source_location where = std::source_location::current());

  // The node is about to be destroyed: its handles are dead and its writer is refused from now on, while what it shows
  // stays until the destroy is committed.
  void retire(const Node &);
  // What a publish or a commit asks a frame with; replaces the one given to makeScene() (any time, any thread).
  void setFrameRequester(FrameRequester frames);
  using FrameSource::setPaused;
  void setPaused(const Node &, bool paused);
  void setPauseUnderBackdrop(const Node &, bool on);
  bool pausesUnderBackdrop(const Node &) const;

  Counters counters() const;
  // What the application last said of the display.
  Display display() const;
  size_t nodeCount() const;
  // The live nodes by id.
  std::vector<NodeInfo> describe() const;
  // Every commit, once applied, on the thread that made it (those of several threads may come out of order: see
  // Commit::sequence). None is being logged once this has returned.
  void setLog(std::function<void(const Commit &)> log);
  void setFailureHandler(std::function<void(const Failure &)> handler);

 private:
  friend Owner makeScene(SceneOptions options);
  explicit Owner(std::shared_ptr<detail::Core> core) : FrameSource(std::move(core)) { }
};

Owner makeScene(SceneOptions options = {});

}  // namespace cellui::scene
