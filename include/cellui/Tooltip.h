#pragma once

#include <cellui/Plane.h>
#include <cellui/TextStyle.h>

#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace cellui {

// How far the quiet ink is from the normal one toward the note: a share, small, since the glass under the note
// is darker than the note itself where the screen below is dark.
inline constexpr float kQuietInk = 0.15f;

// What a tooltip shows: the program's own, a table (`TooltipTable`) or a picture, say. It says how many cells it needs and paints
// them; the `Tooltip` makes the panel round it.
class TooltipContent {
 public:
  virtual ~TooltipContent() = default;
  // The size it needs in cells, {rows, columns}, as `screen`'s display sets it (a proportional face is narrower than the cells).
  virtual std::pair<int, int> size(const Plane & screen) const = 0;
  // Paints the area (row, col, rows, cols) of `plane`, whose cells are already the panel's glass or background: text with
  // `putText()`, a picture with `drawSharedImageFitted()`. The ink is the content's to set (the theme's roles of `plane.getStyles()`).
  virtual void paint(Plane & plane, int row, int col, int rows, int cols) const = 0;
  // Whether `other` paints exactly what this does, so a tooltip shown again as it is draws nothing.
  virtual bool sameAs(const TooltipContent & other) const = 0;
};

// A small panel that opens where the pointer rests (a table's cell, say) and takes no input, so the pointer is still what it was
// over: it floats at the overlay height over everything below, on glass where the display has it (mostly its own colour), under the cell
// it is shown from, or over it where there is no room under, with a cell of margin and another of breathing room round the content.
// Hiding is the owner's: on the pointer leaving the cell, a press, a key.
class Tooltip {
 public:
  explicit Tooltip(Plane & screen) : screen_(screen) {}

  // Shows `content` under the screen cell (row, col): its left edge at `col`, moved left where it would go off the screen. Shown again
  // as it is (the same content in the same place), nothing is redrawn. No content hides it.
  void show(int row, int col, std::unique_ptr<TooltipContent> content);
  void hide();
  // The height it floats at, in cell widths (Theme::elevation); the overlay's where this is not called (a negative height).
  // The tooltip service raises it above a modal dialog, so nothing hides it.
  void setElevation(float elevation) { elevation_ = elevation; }
  bool visible() const { return plane_ != nullptr; }
  const TooltipContent * content() const { return content_.get(); }

  // Where it is on the screen, zeros where it is hidden.
  struct Place {
    int row = 0, col = 0, height = 0, width = 0;
  };
  Place place() const { return place_; }

 private:
  Plane & screen_;
  float elevation_ = -1;
  std::unique_ptr<Plane> plane_;
  std::unique_ptr<TooltipContent> content_;
  Place place_;
};

// The ink of a row of a `TooltipTable`: the text colour, the quiet one, or the theme's emphasis (what counts or is marked).
enum class TooltipInk { Normal, Quiet, Emphasis };

// Rows of cells: each column as wide as the display sets its widest cell, aligned as asked, in the proportional face (a terminal, which
// has none, in its cells). The heading rows are bold and quiet, so they read as a heading and not as data; a row may have an ink of its own.
class TooltipTable : public TooltipContent {
 public:
  using Cells = std::vector<std::vector<std::string>>;
  // `align` is the alignment of each column (left where it says nothing); `ink` the ink of each row (normal where it says nothing).
  TooltipTable(Cells cells, int heading_rows = 0, std::vector<TextAlign> align = {}, std::vector<TooltipInk> ink = {})
      : cells_(std::move(cells)), heading_rows_(heading_rows), align_(std::move(align)), ink_(std::move(ink)) {}

  const Cells & cells() const { return cells_; }
  int headingRows() const { return heading_rows_; }
  TooltipInk inkOf(size_t row) const { return row < ink_.size() ? ink_[row] : TooltipInk::Normal; }

  std::pair<int, int> size(const Plane & screen) const override;
  void paint(Plane & plane, int row, int col, int rows, int cols) const override;
  bool sameAs(const TooltipContent & other) const override;

 private:
  std::vector<int> widths(const Plane & screen) const;
  TextFace faceOf(size_t row) const { return static_cast<int>(row) < heading_rows_ ? kBoldFace : kPlainFace; }
  Cells cells_;
  int heading_rows_ = 0;
  std::vector<TextAlign> align_;
  std::vector<TooltipInk> ink_;
};

}  // namespace cellui
