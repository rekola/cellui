#pragma once

#include <cellui/Backdrop.h>
#include <cellui/Color.h>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <type_traits>
#include <vector>

namespace cellui {

// Where the cursor should be shown after a frame, if anywhere.
struct CursorRequest {
  bool visible = false;
  int y = 0, x = 0;
  // Text is taken at (y, x), for an input method and dead keys, whether or not a cursor is shown there: a field
  // draws a cursor of its own and leaves `visible` off.
  bool takes_text = false;
};

// A grid of character cells, each one grapheme cluster with its colours and
// text style. It is what a plane draws into when nothing is attached to a
// screen, and it renders itself as plain text (for tests) or as ANSI escape
// sequences (for a terminal).
class CellBuffer {
 public:
  struct Cell {
    std::string text = " ";
    std::optional<Color> fg, bg;  // unset = the terminal's own colour
    uint16_t weight = 400;  // 100..900
    bool italic = false;
    bool underline = false;
    bool bold() const { return weight >= 600; }
    // The right half of a double-width cell before it; draws nothing.
    bool continuation = false;
    // When composed over another plane: the background is averaged with
    // what is below, and the foreground leans to white or black against the
    // final background.
    bool bg_blend = false;
    bool fg_contrast = false;
    // A cell an image covers: the placement's index + 1 (see ImagePlacement).
    int image = 0;
    // What lies below shows through blurred and dimmed; with no text or
    // colours of its own the cell is just that.
    Backdrop backdrop = {};
    // How far the cell stands above its plane, in cell widths
    // (Plane::setLift()); once composed, its height above the base.
    float lift = 0.0f;
    // Part of one piece with the lifted cells right above it.
    bool lift_joined = false;
    // A lifted cell that casts no shadow (a cursor): it only stands above
    // the shadows of what is no higher.
    bool lift_shadow = true;
    // A cell a run of text laid out by the display covers (Plane::putText()):
    // the run's index + 1 (see TextRun). The cell keeps its colours.
    int text_run = 0;
    // How much larger the cell's text is drawn, 0 (not at all) to 255 (as much as the display
    // allows): an attribute like the weight, set by whoever writes the text. The display decides
    // what it comes to (the GTK window scales the glyph about its cell's centre; a terminal
    // cannot and ignores it).
    uint8_t zoom = 0;
    // Part of one piece with the cell to its left for the zoom: the piece scales about its own
    // centre, as one, so its characters keep their places in it. Text written in one call is one
    // piece (CellBuffer::write() joins its cells), and Style::zoom_joined joins a call's first cell
    // to the previous call's, so a field of differently coloured parts is one piece too.
    bool zoom_joined = false;
    // The cell's own background is left out where the display shows what is below through it: glass
    // (Plane::setFrosted()), whose text is drawn over the blurred planes. Never set where the display
    // does not blur pixels.
    bool see_through = false;
    bool operator==(const Cell &) const = default;
  };

  struct Style {
    std::optional<Color> fg, bg;
    uint16_t weight = 400;
    bool italic = false;
    bool underline = false;
    bool bold() const { return weight >= 600; }
    bool bg_blend = false;
    bool fg_contrast = false;
    Backdrop backdrop = {};
    float lift = 0.0f;
    bool lift_joined = false;
    bool lift_shadow = true;
    uint8_t zoom = 0;
    // The text continues the piece to its left, written by an earlier call (see Cell::zoom_joined).
    bool zoom_joined = false;
    bool see_through = false;
  };

  // Maximum dimensions and total cells in a dense grid. Negative dimensions become zero.
  // Requests exceeding the limit throw std::length_error before allocating cells.
  static constexpr size_t kMaxCells = 4 * 1024 * 1024;
  CellBuffer(int rows, int cols);

  int rows() const { return rows_; }
  int cols() const { return cols_; }
  const Cell & at(int row, int col) const { return cells_[index(row, col)]; }
  // Replaces one cell (a double-width character is a lead cell followed by
  // its continuation cell; the caller sets both).
  void put(int row, int col, const Cell & cell) {
    if (row >= 0 && row < rows_ && col >= 0 && col < cols_) {
      cells_[index(row, col)] = cell;
      changed_.on = true;
    }
  }
  // One cell, to change in place. It has to be inside the buffer.
  Cell & edit(int row, int col) {
    changed_.on = true;
    return cells_[index(row, col)];
  }
  // Whether anything was written since markUnchanged(), or the buffer was made or copied (a copy has nothing to say
  // of what its reader last saw). Lets a reader of a buffer that mostly stays as it is skip comparing it.
  bool changed() const { return changed_.on; }
  void markUnchanged() const { changed_.on = false; }
  // A cell nothing was written to (or that was erased): transparent when a
  // plane is drawn over another.
  static bool isBlank(const Cell & c) {
    return c.text == " " && !c.fg && !c.bg && c.weight == 400 && !c.italic && !c.underline && !c.continuation &&
           !c.bg_blend && !c.fg_contrast && !c.image && !c.text_run && !c.zoom && !c.zoom_joined && !c.backdrop.active() && !c.see_through;
  }

  // Writes `text` from (row, col) in `style`, clipped to the rectangle
  // [clip_row, clip_row + clip_rows) x [clip_col, clip_col + clip_cols) and
  // to the buffer. A combining mark joins the cell before it, a double-width
  // character takes two cells, and one that does not fit in the clip is left
  // out. Control characters are ignored.
  void write(int row, int col, const std::string & text, const Style & style,
             int clip_row, int clip_col, int clip_rows, int clip_cols);
  void write(int row, int col, const std::string & text, const Style & style) {
    write(row, col, text, style, 0, 0, rows_, cols_);
  }

  // Resets a rectangle to blank cells in the terminal's own colours.
  void clear(int row, int col, int rows, int cols);

  // The text of the grid, one line per row, trailing blanks and trailing
  // empty lines removed.
  std::string toPlainText() const;

  // The grid as ANSI escape sequences: 24-bit colour, one line per row, the
  // style reset at the end of every line.
  std::string toAnsi(int max_rows = -1) const;

 private:
  size_t index(int row, int col) const { return static_cast<size_t>(row) * static_cast<size_t>(cols_) + static_cast<size_t>(col); }

  struct Changed {
    Changed() = default;
    // Not to throw is what lets a vector move a buffer it holds, when it grows, and not copy every cell.
    Changed(const Changed &) noexcept : on(true) { }
    Changed & operator=(const Changed &) noexcept {
      on = true;
      return *this;
    }
    bool on = true;
  };
  int rows_, cols_;
  std::vector<Cell> cells_;
  mutable Changed changed_;
};
static_assert(std::is_nothrow_move_constructible_v<CellBuffer>);

}  // namespace cellui
