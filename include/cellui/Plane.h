#pragma once

#include <cmath>
#include <cellui/DisplayInfo.h>
#include <cellui/Hatch.h>
#include <cellui/UiContext.h>
#include <cellui/scene/Scene.h>
#include <cellui/FrameRequest.h>
#include <cellui/Image.h>

#include <cellui/Backdrop.h>
#include <cellui/BackdropLayer.h>
#include <cellui/Input.h>
#include <cellui/InputEvents.h>
#include <cellui/KeymapProfile.h>
#include <cellui/MouseCursor.h>
#include <cellui/StyleProvider.h>
#include <cellui/TextStyle.h>
#include <cellui/Utf8.h>

#include <algorithm>
#include <climits>
#include <functional>
#include <cstdint>
#include <string>
#include <vector>
#include <utility>
#include <memory>
#include <optional>

namespace cellui {

struct SlotLink;

// A rectangle of character cells that a widget draws into: its own position
// and size under a parent plane, one current style (colours and attributes)
// that putstr() writes with, and visual attributes.
// SurfacePlane implements it over a private CellBuffer, publishing the visual
// result to the scene. The plane itself is a UI-thread drawing facade.
class Graphics;

class Plane {
 public:
  // `styles` is the application's theme, which outlives every plane; a child
  // plane shares its parent's.
  Plane(std::shared_ptr<void> app_context, const StyleProvider & styles) : Plane(styles, std::make_shared<UiContext>(std::move(app_context))) { }
  virtual ~Plane() { }

  const StyleProvider & getStyles() const { return styles_; }

  virtual void resize(int rows, int cols) {
    setDim(std::pair(rows, cols));
  }
  virtual void move(int y, int x) {
    setPosition(std::pair(y, x));
  }
  // Raises this plane above every sibling under the same parent - default
  // no-op for a backend with no z-order of its own. Two sibling widgets
  // sharing one screen rectangle need this to say which is on top, since a
  // plane resized down to nothing is not reliably hidden everywhere.
  virtual void moveToTop() { }
  // Takes this plane (and its children) out of what gets drawn, or puts it
  // back (above its former siblings). Its contents and state are kept, so
  // a hidden plane can sit anywhere without ever showing, whatever the
  // screen size becomes. Default no-op.
  virtual void setVisible(bool) {}
  // Whether the plane is drawn: it and every plane above it are visible. A plane of a display with no layers always is.
  virtual bool isShown() const { return true; }
  // How far above its parent the plane floats, in cell widths
  // (Theme::elevation's steps), so
  // a child adds to its parent's height; negative sinks it. What is higher
  // is drawn over what is lower wherever it sits in the tree, and planes of
  // one height in tree order. Default no-op for a display with no layers.
  virtual void setElevation(float) {}
  virtual float elevation() const { return 0; }
  // The radius of the plane's outer corners in pixels at 96 dpi (the display
  // multiplies it by displayScale()), where it draws by pixels; 0 is square.
  // Only an elevated plane shows it. Default no-op.
  virtual void setCornerRadius(double) {}
  // A border of `px` pixels at 96 dpi (scaled by displayScale()) drawn inside the plane's rectangle in `color`
  // at `alpha`, on any plane; 0 pixels is none. It follows the corner radius (setCornerRadius()), so an
  // elevated plane, whose corners are cut, is a rounded box, and any other plane has the corner pixels
  // softened. A display that draws by pixels (the GTK window) draws it over what is composed. One that draws
  // by whole cells and has pictures (kitty) draws it opaque as pictures over the rim cells, left out where a
  // plane painted later has written. Others show none. Default no-op.
  virtual void setBorder(const Color &, double, float = 1.0f) { }
  // A shadow just inside the plane's rectangle, deepest along the top, so it reads as sunk into what is around it (a
  // field to type in). Cells lifted off the plane (setLift()) are not shaded. Follows the corner radius. The GTK window draws it; other displays show none. Default no-op.
  virtual void setInsetShadow(bool) { }
  // Diagonal lines in the cells nothing was written to, over the hatch's background; a written cell, the
  // spaces of a text included, is left as written. The lines are pictures (cut to the corner radius), so a
  // display without pictures shows the background alone. Unset removes it. Default no-op.
  virtual void setHatch(const std::optional<Hatch> &) { }
  // Whether an elevated plane casts a shadow and edge shading of its own; one
  // laid over another at the same height (a list on a dialog) does not.
  virtual void setCastsShadow(bool) {}
  // Whether an elevated plane's whole rectangle is an area above the base,
  // with its shadow and edges (the default). Off, the height only orders the
  // plane and lifts the cells it draws (Plane::setLift()): a plane that is
  // larger than its picture or shifted by part of a cell, such as the drag
  // ghost, would otherwise light and shadow its whole rectangle, unshifted.
  virtual void setElevationArea(bool) {}
  // A plane of blank cells that only carries a backdrop (Scrim): nothing of
  // it is drawn again over a lower plane's shadow.
  virtual void setScrim(bool) {}
  // The pointer's shape over the plane's rectangle. A plane that leaves it
  // at INHERIT shows what is below it, so a popup sets DEFAULT to say its
  // area is not what lies under it. Default no-op for a display with no
  // pointer.
  virtual void setMouseCursor(MouseCursor) {}
  virtual MouseCursor mouseCursor() const { return MouseCursor::INHERIT; }
  // A diagnostic label for visual frame inspection, not a widget name.
  virtual void setDebugLabel(const std::string &) {}
  // How much larger than at 96 dpi to draw anything sized in pixels
  // (icons, text, line widths; hairlines stay one pixel). A terminal
  // reports no DPI, so its backend guesses from the cell size.
  virtual double displayScale() const { return 1.0; }
  // Whether the display moves a plane and its band by itself (setScrollGlide(), Band::row_glide): the frames are not made on this thread.
  virtual bool glides() const { return false; }
  // Where the plane may have been on the screen when the event being handled was made, more than one where that is not
  // known better. Unset: as it was drawn last. Empty: it was not there.
  virtual std::optional<std::vector<ShownScroll>> shownScrolls() const { return std::nullopt; }
  // Whether setScrollOffset() shifts a plane here.
  virtual bool smoothScroll() const { return false; }
  virtual CellBlocks cellBlocks() const { return CellBlocks::HALVES; }  // DisplayInfo::cell_blocks
  // How wide `text` comes out in cells when putText() sets it in `face`: the display lays text out in a proportional
  // face itself, so it is not the count of cells it takes as cell text. The application measures nothing else.
  virtual double textWidth(const std::string & text, const TextFace &) const { return utf8::displayWidth(text); }
  // The same for a whole line with its parts, as putEmphasisedText() sets it: parts measured one by one need not add up
  // to it.
  virtual double textWidth(const std::string & text, const TextStyle &, const TextEmphasis & = {}, double /*font_scale*/ = 1.0) const {
    return utf8::displayWidth(text);
  }
  // The largest TextBox::font_scale the display draws (DisplayInfo::max_font_scale), and whether it draws this one. Text
  // at a scale it does not draw is set, and measured, at the normal size.
  virtual double maxFontScale() const { return 1.0; }
  virtual bool wholeFontScales() const { return false; }
  bool scalesText(double font_scale) const {
    return font_scale <= maxFontScale() && (!wholeFontScales() || font_scale == std::floor(font_scale));
  }
  // This plane's top-left corner on the screen: its own position plus its parents'.
  virtual std::pair<int, int> screenPosition() const { return getPosition(); }
  // The size of the plane this one was made on, {0, 0} where there is none.
  virtual std::pair<int, int> parentDim() const { return {0, 0}; }
  // Puts `child`, a plane made from this one (createChild()), at (row, col) in this plane's own cells.
  void placeChild(Plane & child, int row, int col) const { child.move(row, col); }
  // Whether the display draws a band's border (DisplayInfo::cell_borders): the application tints where not.
  virtual bool cellBorders() const { return false; }
  // The plane's size in pixels, when the display can show pixels here;
  // false when it cannot (no image protocol, or the cell size unknown).
  virtual bool pixelSize(int & height, int & width) const {
    (void)height;
    (void)width;
    return false;
  }
  // The size of one cell in pixels, under the same condition.
  virtual bool cellPixelSize(int & height, int & width) const {
    (void)height;
    (void)width;
    return false;
  }
  // Shows `pixels` (width*height, row 0 at the top, bytes R, G, B, A) from
  // the plane's top-left corner in place of its text, until erase(). Only
  // where pixelSize() said yes.
  virtual void drawImage(const std::vector<uint32_t> & pixels, int width, int height, uint64_t id = 0) {
    drawImageAt(0, 0, pixels, width, height, id);
  }
  // Shows what another thread publishes to `slot` (ImageSlot.h) in the rectangle of this plane's cells from
  // (row, col), `rows` x `cols` of them: the latest picture at its own size from the rectangle's corner, cut off at
  // its edges. Says whether the plane can; a plane that draws nothing (the default) cannot, and the slot is closed.
  // Use ImageSlot, which calls these.
  virtual bool attachImageSlot(int row, int col, int rows, int cols, FrameRequester frame, SlotLink & link) {
    (void)row;
    (void)col;
    (void)rows;
    (void)cols;
    (void)frame;
    (void)link;
    return false;
  }
  // The same for cells: a CellSlot (CellSlot.h) shows the grid another thread publishes in this rectangle. Says
  // whether the plane can; use CellSlot, which calls this.
  virtual bool attachCellSlot(int row, int col, int rows, int cols, FrameRequester frame, SlotLink & link) {
    (void)row;
    (void)col;
    (void)rows;
    (void)cols;
    (void)frame;
    (void)link;
    return false;
  }
  // Whether drawHdrImage() shows anything (DisplayInfo::hdr_pictures); a widget asks first and draws
  // with drawImage() when it is false.
  virtual bool hdrPictures() const { return false; }
  // Shows `rgba` (width*height*4 floats, row 0 at the top, linear Rec.2020, 1.0 = SDR white) like
  // drawImage(). Only where hdrPictures() said yes. The colour channels are stored: the light is
  // them times `scale`, and `peak` bounds it (0: not known), as Image::hdr_scale and hdr_peak say.
  virtual void drawHdrImage(const std::vector<float> & rgba, int width, int height, uint64_t id = 0, float scale = 1.0f, float peak = 0.0f) {
    (void)scale;
    (void)peak;
    (void)rgba;
    (void)width;
    (void)height;
    (void)id;
  }
  // drawHdrImage() from cell (row, col), as drawImageAt() does it (the cells it covers, the id, the rows
  // it shows in).
  virtual void drawHdrImageAt(int row, int col, const std::vector<float> & rgba, int width, int height, uint64_t id = 0, int clip_top = INT_MIN,
                              int clip_bottom = INT_MAX, float scale = 1.0f, float peak = 0.0f) {
    (void)scale;
    (void)peak;
    (void)row;
    (void)col;
    (void)rgba;
    (void)width;
    (void)height;
    (void)id;
    (void)clip_top;
    (void)clip_bottom;
  }
  // The same from cell (row, col), covering only the cells the image
  // reaches; the plane's text shows in the others. A plane holds one image
  // per position, each replacing the last drawn there. `id` names the
  // picture: the widget's own id for it, or 0 for a hash of its pixels. The
  // same picture drawn at another position (after erase()) is the same
  // image, moved: a backend places it again and sends no pixels. With an id,
  // new pixels under the same id are the same image changed. The image may
  // reach beyond the plane (row or col negative, or past its edge); only the
  // part inside the plane shows, and inside plane rows clip_top up to
  // clip_bottom, so a picture partly scrolled out of view is still the whole
  // picture.
  virtual void drawImageAt(int row, int col, const std::vector<uint32_t> & pixels, int width, int height, uint64_t id = 0,
                           int clip_top = INT_MIN, int clip_bottom = INT_MAX) {
    (void)clip_top;
    (void)clip_bottom;
    (void)id;
    (void)row;
    (void)col;
    (void)pixels;
    (void)width;
    (void)height;
  }
  // Places an immutable drawing, rasterised by the scene renderer, not here.
  // Same placement, clipping and replacement rules as drawImageAt().
  // For a reused recording, shared_kind (a string literal) permits the backend
  // to share its picture across placements; the raster version identifies it.
  virtual void drawGraphicsAt(int row, int col, std::shared_ptr<const Graphics> graphics, uint64_t id = 0,
                            int clip_top = INT_MIN, int clip_bottom = INT_MAX, const char * shared_kind = nullptr) {
    (void)row; (void)col; (void)graphics; (void)id; (void)clip_top; (void)clip_bottom; (void)shared_kind;
  }

  // Shows the picture that drawImageAt() last drew by `id` (not 0) and erase() then took away, from cell (row, col), without its pixels:
  // for a plane that is laid out anew over pictures that have not changed. False when there is none to show.
  virtual bool showErasedImageAt(int row, int col, uint64_t id) {
    (void)row;
    (void)col;
    (void)id;
    return false;
  }
  // A picture whose pixels depend only on `key` (the caller promises it), shown from cell (row, col) like
  // drawImageAt(). The plane tree keeps the pictures it has made by key: `render` runs only for a key no
  // plane has made, so a dial on screen costs no rasterising after its first drawing and nothing is
  // hashed per frame, and a backend that stores pictures (kitty) sends one once however many
  // placements it has. The registry is emptied when the cell size or the display scale changes, and by
  // invalidateSharedImages() (a new theme). Without pixels the default draws nothing.
  virtual void drawSharedImageAt(int row, int col, ImageKey key, int width, int height, const std::function<std::vector<uint32_t>()> & render,
                                 int clip_top = INT_MIN, int clip_bottom = INT_MAX) {
    (void)row;
    (void)col;
    (void)key;
    (void)width;
    (void)height;
    (void)render;
    (void)clip_top;
    (void)clip_bottom;
  }
  // A shared picture shown inside `rows` x `cols` cells from cell (row, col): as large as fits with its proportions
  // kept, centred, the display doing the scaling (its pixel size, scale factor and filter), so the caller knows
  // nothing of pixels. `width` x `height` are the pixels `render` makes, whatever size the caller has them in;
  // the picture is the same for every box. An optional original PNG can replace render() when
  // no padding or processing is needed. Without pixel pictures it draws nothing.
  virtual void drawSharedImageFitted(int row, int col, int rows, int cols, ImageKey key, int width, int height,
                                     const std::function<std::vector<uint32_t>()> & render, int clip_top = INT_MIN, int clip_bottom = INT_MAX,
                                     std::shared_ptr<const std::string> png = {}) {
    (void)png;
    (void)row;
    (void)col;
    (void)rows;
    (void)cols;
    (void)key;
    (void)width;
    (void)height;
    (void)render;
    (void)clip_top;
    (void)clip_bottom;
  }
  // Forget the shared pictures: what they show no longer holds (a new theme).
  virtual void invalidateSharedImages() { }
  // The colours of what is drawn from now on. A colour may be wide (outside
  // sRGB, or above SDR white); a display that cannot show that takes
  // Color::toSrgb8().
  virtual void setFgColor(const Color & color) = 0;
  virtual void setBgColor(const Color & color) = 0;
  // 8-bit sRGB.
  void setFgColor(int r, int g, int b) { setFgColor(Color(r, g, b)); }
  void setBgColor(int r, int g, int b) { setBgColor(Color(r, g, b)); }
  // The terminal's own background for what is drawn from now on, and for
  // what the plane shows where it draws nothing: a row the display cannot
  // always draw to its end (the last cell of the last row) must not differ
  // from the rest of it. Default no-ops for a plane with no display default.
  virtual void setBgDefault() { }
  // The default text colour again, after text drawn in colours of its own.
  virtual void setFgDefault() { }
  virtual void makeTransparent() { }
  virtual void setUnderline(bool b) = 0;
  // What putstr() writes next is drawn over what lies below with its
  // background averaged with that one's (a translucent popup), and its
  // foreground leaning to white or black against the result. Default no-op.
  virtual void setBgBlend(bool) { }
  virtual void setFgContrast(bool) { }
  // What putstr() writes next shows the planes below it through `backdrop`
  // (blurred and dimmed); a space written with no colours is nothing but
  // that. Default no-op: a display that can't, shows them as they are.
  virtual void setBackdrop(const Backdrop &) { }
  // What putstr()/putText() write next has no background of its own where the display draws text over
  // the blurred planes below (DisplayInfo::frosted_popups); only the glass sets it (setFrosted()).
  virtual void setSeeThrough(bool) { }
  // Whether this plane, raised over a bordered plane, hides the border where it lies (default). A plane that is
  // part of the bordered one (a dialog's scrolling body, which starts at the box's edge) says no: the border stays.
  virtual void setCoversBorders(bool) { }
  // Whether menus and popups are glass on this display (DisplayInfo::frosted_popups).
  virtual bool frostedPopups() const { return false; }
  // Whether the display delivers the Caps Lock key (DisplayInfo::caps_lock_key), for a hint that names the key.
  virtual bool displayReportsCapsLock() const { return false; }
  // Makes what is written next glass tinted `tint`: the planes below show through it blurred, text and
  // all, and its own background is left out. A menu or popup calls it for every row it writes, and
  // paints an opaque background itself when it says no (the terminal). Selected rows stay opaque:
  // clearFrosted() before them.
  bool setFrosted(const Color & tint) {
    if (!frostedPopups()) return false;
    setBgDefault();
    setBackdrop(Backdrop{kFrostedBlur, kFrostedDim, tint});
    setSeeThrough(true);
    return true;
  }
  void clearFrosted() {
    setBackdrop(Backdrop{});
    setSeeThrough(false);
  }
  // Text in `fg` on glass tinted `bg` where the display has it, else on `bg` itself.
  void setInkOnGlass(const Color & fg, const Color & bg) {
    setFgColor(fg);
    if (setFrosted(bg)) return;
    clearFrosted();
    setBgColor(bg);
  }
  // The same for a plane laid over a plane that is glass (a list on a box): no background of its own
  // where the display has glass (the box's shows through), else `bg`.
  void setInkOverGlass(const Color & fg, const Color & bg) {
    setFgColor(fg);
    setSeeThrough(frostedPopups());
    if (frostedPopups()) setBgDefault();
    else setBgColor(bg);
  }
  static constexpr int kFrostedBlur = 3;
  static constexpr float kFrostedDim = 0.45f;
  // The one thin outline of a menu, popup or dialog, instead of the edge a raised area otherwise has.
  void setPanelBorder() { setBorder(getStyles().window_fg_color, 1.0, 0.3f); }
  // How far the cells drawn next stand above the plane, in cell widths, like
  // a card on it (0: flat). A run of them in a row is one piece; with
  // `joins_above` it is one with the run of the same height and columns
  // right above it. Without `casts_shadow` they only stand above the shadows
  // of what is no higher (a cursor over raised cards). A display that shows
  // height (shadows) shows them raised; elsewhere nothing changes. Default no-op.
  virtual void setLift(float, bool joins_above = false, bool casts_shadow = true) {
    (void)joins_above;
    (void)casts_shadow;
  }
  // Shows what the plane draws shifted up by `rows` and left by `cols`, each
  // a fraction of a cell (0 up to, not including, 1), clipped to the plane,
  // where DisplayInfo::smooth_scroll says the display can: a view scrolled by
  // less than a cell. The plane then holds one row and one column more than
  // it shows, for the content to shift into view. Images in such a plane
  // are not shifted. Default no-op.
  virtual void setScrollOffset(double rows, double cols) { (void)rows; (void)cols; }
  // Where glides(): scrolls the plane by whole cells and parts of them for as long as the movement goes on. The plane holds `rows` x `cols`
  // cells, more than it shows. PlaneScroll does this for a list.
  virtual void setScrollGlide(const ScrollGlide & glide, int rows, int cols) { (void)glide; (void)rows; (void)cols; }
  // A translucent band over the plane (see Band), where the display scrolls
  // smoothly; it stays until cleared. Default no-op.
  virtual void setBand(const Band & band) { (void)band; }
  virtual void clearBand() { }
  // How the plane combines with the planes below it: instead of replacing
  // their cells, the colours its cells set (backgrounds; its text is not drawn)
  // are laid over what is there with `mode`, `alpha` of the way, text below
  // included. Any plane can; the display draws it blended or the cells are
  // blended where it composes them. Default no-op.
  virtual void setBlend(BlendMode mode, float alpha = 1.0f) { (void)mode; (void)alpha; }
  virtual void erase() = 0;
  virtual void putstr(int y, int x, const std::string & s, const TextFace & face = {}) = 0;
  // Text in a box of `cols` cells from (y, x) (to the plane's right edge when
  // `cols` is negative), set in the plane's current style and the font and
  // overflow of `style`. The display lays it out, so how wide it comes out is
  // its business, never the caller's; what does not fit the box is cut or
  // ellipsized as `style.overflow` says. A display that cannot lay text out
  // itself writes it as cells, cut or ellipsized to the box's width, so the
  // caller need not know which it is.
  virtual void putText(int y, int x, int cols, const std::string & text, const TextStyle & style = {}) {
    if (cols < 0) cols = std::max(0, getDim().second - x);
    // The box is the plane's style across all `cols` cells, as on a display that lays text out.
    putstr(y, x, alignedInCells(cutToCells(text, cols, style.overflow), cols, style.align), style.face);
  }
  // putText() with parts of the text emphasised (TextEmphasis): bold and in the emphasis colour. A plane that cannot
  // draw them gives the plain text.
  virtual void putEmphasisedText(int y, int x, int cols, const std::string & text, const TextStyle & style, const TextEmphasis & emphasis) {
    (void)emphasis;
    putText(y, x, cols, text, style);
  }
  // Text in a box of several rows, at a larger size where the display draws it (scalesText()): the box is cells of this
  // plane like any other, its text centred in it. Writing into one of its cells takes that cell from the box and leaves
  // the rest. Where the display does not draw the scale, the text is written at the normal size on row `rows / 2` of the
  // box and the other rows are blank. The part of a box outside the plane is clipped, and `y` may be negative.
  virtual void putText(int y, int x, const TextBox & box, const std::string & text, const TextStyle & style = {}, const TextEmphasis & emphasis = {}) {
    const int cols = box.cols < 0 ? std::max(0, getDim().second - x) : box.cols;
    const int rows = std::max(1, box.rows), text_row = y + rows / 2;
    for (int r = std::max(y, 0); r < getDim().first && r - y < rows; r++) {
      if (r != text_row) putstr(r, x, std::string(static_cast<size_t>(cols), ' '));
      else if (emphasis.empty()) putText(r, x, cols, text, style);
      else putEmphasisedText(r, x, cols, text, style, emphasis);
    }
  }
  // `text`, already no wider than `cols` cells, padded with spaces to exactly `cols` with the text at `align`.
  static std::string alignedInCells(const std::string & text, int cols, TextAlign align) {
    int gap = std::max(0, cols - utf8::displayWidth(text));
    switch (align) {
      case TextAlign::RIGHT: return std::string(static_cast<size_t>(gap), ' ') + text;
      case TextAlign::CENTER: return std::string(static_cast<size_t>(gap / 2), ' ') + text + std::string(static_cast<size_t>(gap - gap / 2), ' ');
      default: return text + std::string(static_cast<size_t>(gap), ' ');
    }
  }
  // `text` fitted into `cols` cells as `overflow` says.
  static std::string cutToCells(const std::string & text, int cols, TextOverflow overflow) {
    if (cols <= 0) return "";
    if (utf8::displayWidth(text) <= cols) return text;
    if (overflow == TextOverflow::ELLIPSIS) return utf8::truncateToWidth(text, cols - 1) + "…";
    return utf8::truncateToWidth(text, cols);
  }
  virtual std::unique_ptr<Plane> createChild() = 0;
  virtual void drawBorder() = 0;
  virtual void refresh() = 0;
  
  const std::pair<int, int> & getPosition() const { return plane_pos; }
  const std::pair<int, int> & getDim() const { return plane_dim; }

  // UI-side construction bridge: a drawing parent shares its display context
  // with newly created widgets. The context is never passed to the scene.
  const std::shared_ptr<UiContext> & uiContext() const { return context_; }
  // The display's UI time (UiClock.h): what a widget that eases or waits reads, never the system clock.
  std::chrono::steady_clock::time_point uiNow() const { return context_ ? context_->now() : std::chrono::steady_clock::now(); }
  [[deprecated("Use UiContext::appContext()")]]
  const std::shared_ptr<void> & getAppContext() const { return context_->appContext(); }
  [[deprecated("Use UiContext::setAppContext()")]]
  void setAppContext(std::shared_ptr<void> context) { context_->setAppContext(std::move(context)); }
  [[deprecated("Use UiContext::keymapProfile()")]]
  KeymapProfile keymapProfile() const { return context_->keymapProfile(); }
  [[deprecated("Use UiContext::invokeCommand()")]]
  bool invokeCommand(const Command & command) { return context_->invokeCommand(command); }
  [[deprecated("Use UiContext::bindingFor()")]]
  std::string bindingFor(const Command & command) const { return context_->bindingFor(command); }
  [[deprecated("Use Widget::setName() or setDebugLabel() for visual-only nodes")]]
  void setName(const std::string & name) { setDebugLabel(name); }

  // Visual drawing primitives used by the UI reader.
  virtual void clearCells(int, int, int, int) {}
  virtual void setCaret(std::optional<scene::Caret>) {}

  // Opaque owner tag, or zero for an unowned visual plane (a root, a scrim).
  // Only UI input routing resolves the number.
  uint64_t ownerTag() const { return owner_tag_; }
  virtual void setOwnerTag(uint64_t tag) { owner_tag_ = tag; }

protected:
  // Legacy PlaneInfo diagnostic; Reader owns all edit state.
  bool readerOpen() const { return reader_open_; }
  Plane(const StyleProvider & styles, std::shared_ptr<UiContext> context) : context_(std::move(context)), styles_(styles) {}
  explicit Plane(Plane & parent) : context_(parent.context_), styles_(parent.styles_) {}
  void setDim(std::pair<int, int> dim) { plane_dim = dim; }
  void setPosition(std::pair<int, int> pos) { plane_pos = pos; }
  
private:
  friend class Reader;
  void setReaderOpen(bool open) { reader_open_ = open; }
  std::shared_ptr<UiContext> context_;
  bool reader_open_ = false;
  uint64_t owner_tag_ = 0;
  const StyleProvider & styles_;
  std::pair<int, int> plane_dim, plane_pos;
};

}  // namespace cellui
