#pragma once

#include <cellui/Charts.h>
#include <cellui/ControlSkin.h>
#include <cellui/Signal.h>
#include <cellui/ValueScale.h>
#include <cellui/Widget.h>

#include <string>
#include <vector>

namespace cellui {

// A stretch of a scale: two ends, dragged one at a time, or both together by what lies between them. Over it, where there are
// rows for it, a wave it is a part of.
//
//   Up, Down, the wheel   move both, finely with Shift
//   Shift+Right, Shift+Left   the high end up and down
//   Enter                 a form with both ends
class RangeBar : public Widget {
 public:
  RangeBar(ChildOf parent, std::string name, const Charts & charts, ValueScale scale, std::string low_name, std::string high_name);
  RangeBar(Plane & parent, std::string name, const Charts & charts, ValueScale scale, std::string low_name, std::string high_name);

  void setRange(float low, float high);
  float low() const { return low_; }
  float high() const { return high_; }
  // The wave, 0 to 1 from one end of the scale to the other; empty for none.
  void setWave(std::vector<float> wave);
  void setSkin(ControlSkin skin);

  Signal<float, float> changed;
  Signal<> turn_began, turn_ended;

  SemanticInfo semantics() const override;
  std::vector<SemanticPart> semanticParts() const override;  // "low" and "high"
  ActionResult performPart(const std::string & id, const ActionRequest & request) override;
  void render();

 protected:
  void onResize() override { render(); }
  void enabledChanged() override { render(); }

 private:
  void init(std::string name);
  enum class Grip { NONE, LOW, HIGH, BOTH };
  void user(float low, float high);
  void moveBoth(float by);  // of the whole scale
  void openForm();
  // Where an end is, in cells from the left.
  float cellOf(float value) const;

  const Charts & charts_;
  ValueScale scale_;
  std::string low_name_, high_name_;
  float low_ = 0.0f, high_ = 1.0f;
  std::vector<float> wave_;
  ControlSkin skin_;
  bool focused_ = false, turned_ = false;
  Grip grip_ = Grip::NONE;
  float drag_x_ = 0.0f, drag_low_ = 0.0f, drag_high_ = 0.0f;
};

}  // namespace cellui
