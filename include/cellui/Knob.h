#pragma once

#include <cellui/ValueControl.h>

namespace cellui {

// A knob: a value turned, its name and its reading under it. The arc round it is filled from where the scale starts, so from
// the top for one that goes both ways. Without pictures, or with one or two rows only, it is a bar with the name and the reading.
class Knob : public ValueControl {
 public:
  enum class Size { SMALL, MEDIUM, LARGE };

  Knob(ChildOf parent, std::string caption, ValueScale scale, Size size = Size::SMALL);
  Knob(Plane & parent, std::string caption, ValueScale scale, Size size = Size::SMALL);

  // The cells a knob of a size takes, its name and its reading included.
  static int rowsOf(Size size) { return size == Size::SMALL ? 4 : size == Size::MEDIUM ? 5 : 7; }
  static int colsOf(Size size) { return size == Size::SMALL ? 9 : size == Size::MEDIUM ? 10 : 14; }

 protected:
  void draw(const ControlLook & look) override;

 private:
  bool drawPicture(const ControlLook & look, int rows, int cols);
};

}  // namespace cellui
