#pragma once

#include <cellui/CellArea.h>
#include <cellui/Markdown.h>
#include <cellui/Plane.h>
#include <cellui/ScrollBody.h>

#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace cellui {

// A text box on its own raised plane, its content Markdown (Markdown.h), in the
// proportional face where the display lays text out and in cells elsewhere.
// It only draws: what opens and closes it, and where the input goes meanwhile,
// is its owner's. InfoModal is the modal dialog made of it.
class InfoDialog {
 public:
  bool isOpen() const { return plane_ != nullptr; }

  // (Re)draws the box under `parent`, `width` columns wide and at most
  // `max_rows` tall. Call move() after it to place it. Extra text is cut, after headings have been made small for it;
  // with `body` it scrolls there instead, headings as large as they are, and drawText() draws it.
  void show(Plane & parent, const std::string & title, const std::string & source, int width, int max_rows,
            ScrollBody * body = nullptr);
  // Whether the text is longer than the box and scrolls in `body`.
  bool scrolls() const { return plane_ && body_; }
  // Lays a scrolling text out under the title, wherever the box was moved to; nothing for one that fits.
  void drawText(Plane & screen);
  // The cells of the screen the scrollbar is in.
  CellArea scrollbarArea() const { return scrolls() ? CellArea{y_ + kTextRow, x_ + width_ - 1, rows_ - kChromeRows, 1} : CellArea{}; }
  // Screen position of the box's top-left corner.
  void move(int y, int x);
  // Centers the box on a screen of `screen_rows` x `screen_cols`.
  void center(int screen_rows, int screen_cols) {
    move((screen_rows - rows_) / 2, (screen_cols - width_) / 2);
  }
  void close() { plane_.reset(); }
  // How high it floats (Plane::setElevation()): the theme's overlay
  // elevation unless set; a modal dialog is set to the modal one.
  void setElevation(float elevation) {
    elevation_ = elevation;
    if (plane_ && elevation_) plane_->setElevation(*elevation_);
  }
  // Above every plane under the same parent.
  void raise() {
    if (plane_) plane_->moveToTop();
  }

  int rows() const { return rows_; }
  int width() const { return width_; }

 private:
  // A padding row, the title, a gap, the text and a padding row.
  static constexpr int kTextRow = 3, kChromeRows = 4;

  std::unique_ptr<Plane> plane_;
  ScrollBody * body_ = nullptr;  // where the text scrolls, while it does
  std::vector<markdown::Line> lines_;
  int y_ = 0, x_ = 0;
  std::optional<float> elevation_;
  int rows_ = 0, width_ = 0;
};

}  // namespace cellui
