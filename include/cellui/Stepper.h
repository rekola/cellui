#pragma once

#include <cellui/ValueControl.h>

namespace cellui {

// A value in a window with an arrow at each side: an arrow, the wheel or Up and Down go to the next of the scale's stops, a
// drag and typing reach what lies between them. The name is over it where there are two rows.
class Stepper : public ValueControl {
 public:
  Stepper(ChildOf parent, std::string caption, ValueScale scale);
  Stepper(Plane & parent, std::string caption, ValueScale scale);

 protected:
  void draw(const ControlLook & look) override;

 private:
  void init();
};

}  // namespace cellui
