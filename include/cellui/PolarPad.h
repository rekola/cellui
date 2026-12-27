#pragma once

#include <cellui/ControlSkin.h>
#include <cellui/Signal.h>
#include <cellui/ValueScale.h>
#include <cellui/Widget.h>

#include <string>
#include <vector>

namespace cellui {

// A place round the listener: an angle in degrees, 0 straight ahead (up) and growing to the right, and how far out, 0 to 1.
struct PolarMark {
  float angle = 0.0f, distance = 1.0f;
  float size = 1.0f;      // of the largest dot
  float strength = 1.0f;  // how plainly it shows
  std::string label;      // written on the dot
};

// A disc seen from above with the listener in the middle: marks that are only shown, and a handle whose angle is one value and
// whose distance is another. With `spread` on, the second value is an angle either side of the first, drawn as a sector.
//
//   a press or a drag     puts the handle there
//   the wheel, Up, Down   a step of the second value, Shift+Left and Shift+Right a step of the angle
//   Enter                 a form with both
class PolarPad : public Widget {
 public:
  PolarPad(ChildOf parent, std::string name);
  PolarPad(Plane & parent, std::string name);

  // Gives it a handle; without one it only shows marks and takes no focus.
  void setHandle(std::string angle_name, std::string second_name, ValueScale second, bool spread);
  void setValues(float angle, float second);
  float angle() const { return angle_; }
  float second() const { return second_; }
  void setMarks(std::vector<PolarMark> marks);
  void setSkin(ControlSkin skin);

  Signal<float, float> changed;  // the angle and the second value
  Signal<> turn_began, turn_ended;

  SemanticInfo semantics() const override;
  std::vector<SemanticPart> semanticParts() const override;
  ActionResult performPart(const std::string & id, const ActionRequest & request) override;
  void render();

 protected:
  void onResize() override { render(); }
  void enabledChanged() override { render(); }

 private:
  void init(std::string name);
  void user(float angle, float second);
  void pointAt(float x, float y);
  void openForm();
  bool drawPicture(const ControlLook & look, int rows, int cols);
  std::string reading() const;

  ValueScale turn_ = ValueScale::number(-180.0f, 180.0f, 0, "°"), scale_;
  std::string angle_name_, second_name_;
  bool has_handle_ = false, spread_ = false;
  float angle_ = 0.0f, second_ = 0.0f;
  std::vector<PolarMark> marks_;
  ControlSkin skin_;
  bool focused_ = false, pressed_ = false, turned_ = false;
};

}  // namespace cellui
