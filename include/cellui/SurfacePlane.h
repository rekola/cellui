#pragma once

#include <cellui/BackdropLayer.h>
#include <cellui/CellBuffer.h>
#include <cellui/Image.h>
#include <cellui/PlaneInfo.h>
#include <cellui/scene/Scene.h>
#include <cellui/Plane.h>

#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

namespace cellui {

// A plane that keeps its own cells in memory instead of drawing on a screen,
// the way a screen's planes do: drawing, moving, resizing, hiding and raising
// a plane work on the plane, and refresh() on any plane of the tree composes
// them into the root's CellBuffer - children over their parent in the order
// they were created or raised, a cell nothing was written to showing what is
// below it, every child clipped to its parent. A translucent cell
// (setBgBlend()) averages its background with what is below, and a backdrop
// cell (setBackdrop()) shows what is below blurred and dimmed, images
// included: an image under one is shown filtered, whole.
//
// It is what the terminal backend draws: the terminal shows the composed
// buffer. Widgets can be laid out, drawn and read back in a test.
struct FrameState;
class Presenter;
class SurfaceScene;
struct Published;
struct FrameNotes;

class SurfacePlane : public Plane {
 public:
  // The root plane covers the whole buffer.
  SurfacePlane(CellBuffer & target, const StyleProvider & styles, std::shared_ptr<void> app_context = nullptr);
  SurfacePlane(CellBuffer & target, std::shared_ptr<UiContext> context, const StyleProvider & styles);
  // A real, publication-only surface tree; refresh flushes its scene without composing.
  SurfacePlane(int rows, int cols, const StyleProvider & styles, std::shared_ptr<UiContext> context = {});
  // Commits what was written since the last call to the scene, whole: a frame step's end. refresh() calls it.
  // It says whether there was anything. `notes`: see SurfaceScene::update().
  bool flushScene(const std::function<std::shared_ptr<const FrameNotes>(bool changed)> & notes = {});
  // Whether a slot on the tree was opened, closed or changed since then, so that its writer waits for a frame step.
  bool slotsChanged() const;
  void setSceneLog(std::function<void(const scene::Commit &)> log);
  ~SurfacePlane() override;
  SurfacePlane(const SurfacePlane &) = delete;
  SurfacePlane & operator=(const SurfacePlane &) = delete;

  void resize(int rows, int cols) override;
  void moveToTop() override;
  void move(int y, int x) override;
  void setVisible(bool visible) override;
  void setElevation(float elevation) override {
    elevation_ = elevation;
    effectsChanged();
  }
  float elevation() const override { return elevation_; }
  void setCornerRadius(double radius) override {
    corner_radius_ = radius;
    effectsChanged();
  }
  void setBorder(const Color & color, double px, float alpha = 1.0f) override {
    border_px_ = px;
    border_color_ = color;
    border_alpha_ = alpha;
    effectsChanged();
  }
  void setInsetShadow(bool inset) override {
    inset_shadow_ = inset;
    effectsChanged();
  }
  void setHatch(const std::optional<Hatch> & hatch) override {
    hatch_ = hatch;
    effectsChanged();
  }
  void setCastsShadow(bool casts) override {
    casts_shadow_ = casts;
    effectsChanged();
  }
  void setScrim(bool scrim) override {
    scrim_ = scrim;
    effectsChanged();
  }
  void setElevationArea(bool area) override {
    elevation_area_ = area;
    effectsChanged();
  }
  void setMouseCursor(MouseCursor cursor) override {
    mouse_cursor_ = cursor;
    effectsChanged();
  }
  MouseCursor mouseCursor() const override { return mouse_cursor_; }
  bool isVisible() const { return visible_; }
  bool isShown() const override { return shown(); }
  void setDebugLabel(const std::string & name) override {
    debug_label_ = name;
    effectsChanged();
  }
  void setOwnerTag(uint64_t tag) override;
  // This plane and the planes on it, as they are now.
  PlaneInfo describe() const;

  using Plane::setFgColor;
  using Plane::setBgColor;
  void setFgColor(const Color & color) override { style_.fg = color; }
  void setBgColor(const Color & color) override { style_.bg = color; }
  void setBgDefault() override {
    style_.bg.reset();
    base_bg_.reset();
    effectsChanged();
  }
  // Where nothing is written the plane shows what is below it, glyph and
  // colours alike, even with a themed base.
  void makeTransparent() override {
    base_bg_.reset();
    effectsChanged();
  }
  void setFgDefault() override { style_.fg.reset(); }
  void setUnderline(bool b) override { style_.underline = b; }
  void setBgBlend(bool b) override { style_.bg_blend = b; }
  void setFgContrast(bool b) override { style_.fg_contrast = b; }
  void setBackdrop(const Backdrop & b) override { style_.backdrop = b; }
  void setSeeThrough(bool on) override {
    style_.see_through = on;
    if (on) see_through_ = true;
    effectsChanged();
  }
  void setCoversBorders(bool on) override {
    covers_borders_ = on;
    effectsChanged();
  }
  bool frostedPopups() const override { return root().frosted_popups_; }
  // Whether the display draws menus and popups as glass (root only).
  void setFrostedPopups(bool on) { frosted_popups_ = on; }
  bool displayReportsCapsLock() const override { return root().caps_lock_reported_; }
  void setDisplayReportsCapsLock(bool on) { caps_lock_reported_ = on; }
  void setLift(float lift, bool joins_above, bool casts_shadow) override {
    style_.lift = lift;
    style_.lift_joined = joins_above;
    style_.lift_shadow = casts_shadow;
  }
  void setScrollOffset(double rows, double cols) override;
  void setScrollGlide(const ScrollGlide & glide, int rows, int cols) override;
  // Whether what composes the frames does it on its own time (root only).
  void setGlides(bool on) { glides_ = on; }
  bool glides() const override { return root().glides_ && root().smooth_scroll_; }
  // The scrolls of the frames an event may belong to, while it is handled (root only).
  using ShownScrolls = std::vector<std::shared_ptr<const std::vector<ShownScroll>>>;
  void setShownScrolls(std::optional<ShownScrolls> scrolls) { shown_scrolls_ = std::move(scrolls); }
  std::optional<std::vector<ShownScroll>> shownScrolls() const override;
  // Over a plane the display scrolls by parts of a cell it is drawn by the
  // display; otherwise it is laid over the composed cells, on whole ones.
  void setBand(const Band & band) override {
    band_ = band;
    effectsChanged();
  }
  void clearBand() override {
    band_.reset();
    effectsChanged();
  }
  void setBlend(BlendMode mode, float alpha = 1.0f) override {
    blend_ = mode;
    blend_alpha_ = alpha;
    effectsChanged();
  }
  // Whether the display can shift a plane by a fraction of a cell; planes
  // are shown unshifted otherwise (root only).
  void setSmoothScroll(bool smooth) { setDisplayValue(smooth_scroll_, smooth); }
  bool smoothScroll() const override { return root().smooth_scroll_; }
  void setCellBlocks(CellBlocks blocks) { setDisplayValue(cell_blocks_, blocks); }
  CellBlocks cellBlocks() const override { return root().cell_blocks_; }
  // How the display measures text it lays out itself (TextMeasure); unset, cells' own width.
  void setTextMeasure(std::function<double(const std::string &, const TextStyle &, const TextEmphasis &, double)> measure) { text_measure_ = std::move(measure); }
  double textWidth(const std::string & text, const TextFace & face) const override {
    TextStyle style;
    style.face = face;
    return textWidth(text, style, {});
  }
  double textWidth(const std::string & text, const TextStyle & style, const TextEmphasis & emphasis = {}, double font_scale = 1.0) const override {
    // Larger text is a run in every font, as it does not fit the cells.
    const double scale = scalesText(font_scale) ? std::max(font_scale, 1.0) : 1.0;
    const bool laid_out = root().text_measure_ && (scale > 1.0 || (root().proportional_text_ && style.font == TextFont::PROPORTIONAL));
    return laid_out ? root().text_measure_(text, style, emphasis, scale) : Plane::textWidth(text, style, emphasis);
  }
  double maxFontScale() const override { return root().max_font_scale_; }
  void setMaxFontScale(double scale) { max_font_scale_ = scale; }
  bool wholeFontScales() const override { return root().whole_font_scales_; }
  void setWholeFontScales(bool whole) { whole_font_scales_ = whole; }
  void setCellBorders(bool on) { cell_borders_ = on; }
  bool cellBorders() const override { return root().cell_borders_ || root().smooth_scroll_; }
  void erase() override {
    touched();
    local_.clear(0, 0, local_.rows(), local_.cols());
    // Kept, so the same picture drawn again after erase() is not sent again.
    erased_images_ = std::move(images_);
    images_.clear();
    texts_.clear();
    see_through_ = false;
    effectsChanged();
  }
  void putstr(int y, int x, const std::string & s, const TextFace & face = {}) override;
  void putText(int y, int x, int cols, const std::string & text, const TextStyle & style = {}) override;
  void putText(int y, int x, const TextBox & box, const std::string & text, const TextStyle & style = {}, const TextEmphasis & emphasis = {}) override;
  void putEmphasisedText(int y, int x, int cols, const std::string & text, const TextStyle & style, const TextEmphasis & emphasis) override;
  // Whether the display lays proportional text out itself (root only).
  void setProportionalText(bool can) { proportional_text_ = can; }
  // The text runs the frame's marked cells refer to (root only).
  std::vector<TextRun> takeTextRuns();
  std::unique_ptr<Plane> createChild() override;
  void drawBorder() override;
  void clearCells(int row, int col, int rows, int cols) override {
    touched();
    local_.clear(row, col, rows, cols);
  }
  void setCaret(std::optional<scene::Caret> caret) override;
  void refresh() override;

  // The colours a translucent cell over nothing blends with: the terminal's
  // own (root only).
  void setDefaultColors(Color fg, Color bg) {
    setDisplayValue(default_fg_, fg);
    setDisplayValue(default_bg_, bg);
  }
  bool pixelSize(int & height, int & width) const override;
  bool cellPixelSize(int & height, int & width) const override;
  bool attachImageSlot(int row, int col, int rows, int cols, FrameRequester frame, SlotLink & link) override;
  bool attachCellSlot(int row, int col, int rows, int cols, FrameRequester frame, SlotLink & link) override;
  // The tree's style changed (a theme, reduced motion): makes a new snapshot() of the provider and gives it to every
  // live slot, which gives its writer a new generation. Root only; the UI thread (the application calls it).
  void restyleSlots();
  void drawImage(const std::vector<uint32_t> & pixels, int width, int height, uint64_t id = 0) override;
  bool hdrPictures() const override { return root().hdr_pictures_; }
  void drawHdrImage(const std::vector<float> & rgba, int width, int height, uint64_t id = 0, float scale = 1.0f, float peak = 0.0f) override;
  void drawHdrImageAt(int row, int col, const std::vector<float> & rgba, int width, int height, uint64_t id = 0, int clip_top = INT_MIN,
                      int clip_bottom = INT_MAX, float scale = 1.0f, float peak = 0.0f) override;
  // Whether the display can upload a PNG unchanged (root only).
  void setPngUploads(bool on) {
    if (png_uploads_ != on) invalidateSharedImages();
    setDisplayValue(png_uploads_, on);
  }
  // Whether the display takes float pictures (root only).
  void setHdrPictures(bool on) { setDisplayValue(hdr_pictures_, on); }
  void drawGraphicsAt(int row, int col, std::shared_ptr<const Graphics> graphics, uint64_t id = 0,
                    int clip_top = INT_MIN, int clip_bottom = INT_MAX, const char * shared_kind = nullptr) override;
  bool showErasedImageAt(int row, int col, uint64_t id) override;
  void drawImageAt(int row, int col, const std::vector<uint32_t> & pixels, int width, int height, uint64_t id = 0, int clip_top = INT_MIN,
                   int clip_bottom = INT_MAX) override;
  void drawSharedImageAt(int row, int col, ImageKey key, int width, int height, const std::function<std::vector<uint32_t>()> & render,
                         int clip_top = INT_MIN, int clip_bottom = INT_MAX) override;
  void drawSharedImageFitted(int row, int col, int rows, int cols, ImageKey key, int width, int height,
                             const std::function<std::vector<uint32_t>()> & render, int clip_top = INT_MIN, int clip_bottom = INT_MAX,
                             std::shared_ptr<const std::string> png = {}) override;
  void invalidateSharedImages() override { root().shared_images_.clear(); }
  // The cell size in pixels, 0 when pixels cannot be shown (root only). A new size empties the shared
  // pictures: they were drawn for the old one.
  void setCellPixelSize(int height, int width) {
    if (height == cell_px_h_ && width == cell_px_w_) return;
    shared_images_.clear();
    cell_px_h_ = height;
    cell_px_w_ = width;
    display_dirty_ = true;
    touchTree();  // how many cells a picture covers follows the cell size
  }
  // The images the last refresh() composed, bottom to top (root only).
  const std::vector<ImagePlacement> & images() const;
  // With themed bases, a plane made by createChild() shows the theme's
  // plane base background (under the glyph below) wherever it writes
  // nothing, until makeTransparent() (root only).
  void setThemedBases(bool themed) { themed_bases_ = themed; }
  // The layers the last refresh() set aside, one for each backdrop: what was
  // composed below it. A backdrop is the display's to apply, so the frame
  // holds only what is above it (root only).
  std::vector<BackdropLayer> takeBackdropLayers();
  // The planes above the base the last refresh() drew, lowest first (root
  // only).
  std::vector<ElevatedArea> takeElevations();
  // The areas planes asked a pointer shape for in the last refresh(), lowest
  // first (root only).
  std::vector<CursorArea> takeMouseCursors();
  // The cell borders of the bands the last refresh() laid over whole cells (the display cannot draw a
  // band by parts of a cell), minus the cells a plane above wrote to (root only).
  std::vector<CellBorder> takeBorders();
  // The areas of the planes that have an owner (Plane::ownerTag()) in the last
  // refresh(), lowest first: the last one over a cell is the topmost (root
  // only).
  std::vector<HitArea> takeHitAreas();
  [[deprecated("Use UiContext::setKeymapProfile()")]]
  void setKeymapProfile(KeymapProfile profile) { uiContext()->setKeymapProfile(profile); }
  [[deprecated("Use UiContext::setCommandInvoker()")]]
  void setCommandInvoker(std::function<bool(const Command &)> invoke) { uiContext()->setCommandInvoker(std::move(invoke)); }
  [[deprecated("Use UiContext::setCommandBindingProvider()")]]
  void setCommandBindingProvider(std::function<std::string(const Command &)> binding) { uiContext()->setCommandBindingProvider(std::move(binding)); }

  // What displayScale() reports, for the whole tree (root only).
  void setDisplayScale(double scale) {
    if (scale != display_scale_) shared_images_.clear();
    setDisplayValue(display_scale_, scale);
  }
  double displayScale() const override { return root().display_scale_; }
  // The composed frame's caret, a hidden one included, and where it places a visible one (both root only).
  std::optional<scene::Caret> composedCaret() const;
  std::optional<std::pair<int, int>> cursorPosition() const;
  // This plane's top-left corner on the screen.
  std::pair<int, int> screenPosition() const override;
  std::pair<int, int> parentDim() const override { return parent_ ? parent_->getDim() : std::pair<int, int>{0, 0}; }
  // The cells as written, before composition.
  const CellBuffer & cells() const { return local_; }

  // The frame is composed from a scene (cellui/scene/Scene.h) holding a node for each plane, which the setters write
  // and every refresh() freezes what was drawn into.
  // This plane's node, and the scene it is in (the root's; nodes applied so far). A plane's place, size and whether it is
  // shown reach the node at the next refresh(), with the cells.
  const scene::Node & sceneNode() const { return node_; }
  const scene::Owner & sceneOwner() const;
  scene::Owner & sceneOwner();
  // Frames composed from the scene, and refreshes that found nothing applied since the last and reused it.
  // The next refresh composes whatever was applied (for a caller that has written over the cells it was given).
  void composeNextRefresh();
  size_t sceneComposes() const;
  size_t sceneReuses() const;

 private:

  explicit SurfacePlane(SurfacePlane & parent);
  std::unique_ptr<SurfacePlane> makeChild() { return std::unique_ptr<SurfacePlane>(new SurfacePlane(*this)); }

  SurfaceScene * surfaceScene() { return root().scene_.get(); }
  FrameState * frameState() const;
  SurfacePlane & root() { return parent_ ? parent_->root() : *this; }
  const SurfacePlane & root() const { return parent_ ? parent_->root() : *this; }
  friend class SurfaceScene;
  // The scene the tree writes (root only; shared with the slots, which act through it).
  std::shared_ptr<SurfaceScene> scene_;
  // What composes it into target_ (root only; none for a publication-only tree).
  std::unique_ptr<Presenter> presenter_;
  bool shown() const;

  // The plane's cells, runs or pictures were written: the root sends them to the scene at the next refresh.
  void touched() {
    if (dirty_) return;
    dirty_ = true;
    root().dirty_planes_.push_back(this);
  }
  // touched() on this plane and every one on it.
  void touchTree() {
    touched();
    for (SurfacePlane * child : children_) child->touchTree();
  }
  // Writes what was drawn (the cells and runs, and the pictures, a node each) to the scene, leaving out what the last
  // freeze already sent. The cell size is the display's.
  void freeze(scene::Transaction & tx, int cell_height, int cell_width);
  // The scene's open transaction, for a change to this plane's node: it is committed with the next frame step, and asks
  // for none. Null for a plane detached by its parent's destruction, which has no node to change.
  scene::Transaction * changes();
  // A setting of the display's (root only), sent with the next freeze.
  template <class T>
  void setDisplayValue(T & field, const T & value) {
    if (field == value) return;
    field = value;
    display_dirty_ = true;
  }
  bool display_dirty_ = true;  // root only: the scene does not have the display settings yet
  bool dirty_ = false;
  std::vector<SurfacePlane *> dirty_planes_;  // root only: the planes written since the last refresh

  CellBuffer local_;
  CellBuffer * target_ = nullptr;  // the root's output
  SurfacePlane * parent_ = nullptr;
  std::vector<SurfacePlane *> children_;  // bottom to top
  CellBuffer::Style style_;
  // A plane that scrolls by fractions of a cell holds a row and a column
  // more than its size (overscan_), and composes as a scroll layer while
  // shifted.
  double scroll_rows_ = 0, scroll_cols_ = 0;
  std::optional<Band> band_;
  BlendMode blend_ = BlendMode::NORMAL;
  float blend_alpha_ = 1.0f;
  bool blended() const { return blend_ != BlendMode::NORMAL || blend_alpha_ < 1.0f; }
  bool overscan_ = false;
  int extra_rows_ = 0, extra_cols_ = 0;  // the cells past the overscan's
  bool glides_ = false;  // root only
  std::optional<ShownScrolls> shown_scrolls_;  // root only
  bool visible_ = true;
  // What the node's effects are now, from the plane's fields; written to the node when a setter changes it.
  scene::Effects effectsNow() const;
  void effectsChanged();
  scene::Effects effects_sent_;
  scene::Scroll scroll_sent_;
  int next_child_order_ = 0;  // the order the next child, or one raised to the top, is given among its siblings
  std::unique_ptr<Published> published_;  // what this plane last froze into the scene; goes with it
  scene::Node node_;  // this plane's node in the root's scene: made with the plane, its place, size and shown written through
  float elevation_ = 0;
  double corner_radius_ = 0;
  double border_px_ = 0;
  Color border_color_ = Color(255, 255, 255);
  float border_alpha_ = 1.0f;
  bool inset_shadow_ = false;
  std::optional<Hatch> hatch_;
  bool casts_shadow_ = true;
  bool scrim_ = false;
  bool elevation_area_ = true;
  MouseCursor mouse_cursor_ = MouseCursor::INHERIT;
  std::optional<scene::Caret> caret_;
  std::string debug_label_;  // visual diagnostic label

  // Root only.
  Color default_fg_ = Color(255, 255, 255), default_bg_ = Color(0, 0, 0);
  double display_scale_ = 1.0;
  bool hdr_pictures_ = false;
  bool png_uploads_ = false;
  bool smooth_scroll_ = false;
  CellBlocks cell_blocks_ = CellBlocks::HALVES;
  std::function<double(const std::string &, const TextStyle &, const TextEmphasis &, double)> text_measure_;
  bool cell_borders_ = false;
  bool proportional_text_ = false;
  bool frosted_popups_ = false;
  bool caps_lock_reported_ = false;
  bool covers_borders_ = true;
  bool see_through_ = false;  // see_through cells were written since the last erase()
  // The runs this plane's cells are marked with, by local index.
  void putRun(int y, int x, int cols, const std::string & text, const TextStyle & style, const TextEmphasis * emphasis);
  // Writes `run` into its box, of which what lies in the plane is blanked and marked.
  void markRun(TextRun run);
  double max_font_scale_ = 1.0;
  bool whole_font_scales_ = false;
  std::vector<TextRun> texts_;
  bool themed_bases_ = false;
  int cell_px_h_ = 0, cell_px_w_ = 0;
  // The background of the cells nothing was written to; unset shows below.
  std::optional<Color> base_bg_;
  // The images shown over the plane's cells, by cell position, each under
  // a key of its own so the backend can tell a moved or redrawn image apart.
  struct PlacedImage {
    int row = 0, col = 0;
    scene::Content content;
    const Image * image() const {
      const auto * p = std::get_if<std::shared_ptr<const Image>>(&content);
      return p ? p->get() : nullptr;
    }
    const Graphics * graphics() const {
      const auto * p = std::get_if<scene::GraphicsContent>(&content);
      return p ? p->recording.get() : nullptr;
    }
    uint64_t key = 0;
    uint64_t identity = 0;  // the caller's id, or a hash of the pixels
    bool explicit_id = false;
    int clip_top = INT_MIN, clip_bottom = INT_MAX;  // plane rows it shows in
    ImageKey shared;  // set for a shared picture or recording
    int max_rows = INT_MAX, max_cols = INT_MAX;  // cells it may cover (an image slot's rectangle)
  };
  // The nodes of the slots of this plane's cells that other threads draw (ImageSlot.h); they go with the plane.
  std::vector<scene::Node> slot_nodes_;
  void retireSlots(SurfaceScene & scene);
  // The style the scene's writers draw with: a snapshot of the provider, made again by restyleSlots() (root only).
  std::shared_ptr<const StyleProvider> style_snapshot_;
  // The pictures of drawSharedImageAt(), by key and size (root only).
  std::map<std::tuple<std::string, uint64_t, int, int, int, int>, std::shared_ptr<Image>> shared_images_;
  // drawSharedImageAt() and drawSharedImageFitted(): `fit_rows` x `fit_cols` cells to fit the picture in, 0 for none.
  void placeShared(int row, int col, int fit_rows, int fit_cols, ImageKey key, int width, int height,
                   const std::function<std::vector<uint32_t>()> & render, int clip_top, int clip_bottom,
                   std::shared_ptr<const std::string> png = {});
  void placeImage(int row, int col, uint64_t identity, bool explicit_id, int clip_top, int clip_bottom,
                  const std::function<bool(const PlacedImage &)> & equal, const std::function<scene::Content()> & fresh, ImageKey shared = {});
  std::vector<PlacedImage> images_;
  std::vector<PlacedImage> erased_images_;  // what erase() last took away
};

}  // namespace cellui
