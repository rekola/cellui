#pragma once

#include <cellui/ValueControl.h>

namespace cellui {

// A fader: a value along a line, upright or lying, drawn in eighths of a cell with its handle, its name and its reading. A
// press on the line goes there and a drag follows the pointer; with Shift it moves finely from where it is. A level behind it
// (setLevel()) shows as a meter beside the line.
class Fader : public ValueControl {
 public:
  enum class Way { UPRIGHT, LYING };

  Fader(ChildOf parent, std::string caption, ValueScale scale, Way way = Way::UPRIGHT)
      : ValueControl(parent, std::move(caption), std::move(scale)), way_(way) { }
  Fader(Plane & parent, std::string caption, ValueScale scale, Way way = Way::UPRIGHT)
      : ValueControl(parent, std::move(caption), std::move(scale)), way_(way) { }

  // What sounds, 0 to 1; negative for none.
  void setLevel(float level);

 protected:
  void draw(const ControlLook & look) override;
  bool drawPicture(const ControlLook & look, int from, int length);
  std::optional<float> fractionAt(float x, float y) const override;
  float dragPerRow() const override;

 private:
  // The cells of the line: its first and how many.
  std::pair<int, int> line() const;

  Way way_;
  float level_ = -1.0f;
};

}  // namespace cellui
