#pragma once

#include <cellui/ControlSkin.h>
#include <cellui/InputEvents.h>
#include <cellui/LineEditor.h>
#include <cellui/Signal.h>
#include <cellui/ValueScale.h>
#include <cellui/Widget.h>

#include <optional>
#include <string>

namespace cellui {

// What every control that holds one number does, whatever it looks like (Knob, Fader, Stepper):
//
//   a drag up or down     turns it, finely with Shift
//   the wheel, Up, Down   a step, a small one with Shift
//   Enter                 types a value over the reading: Enter takes it, Escape leaves it
//   a double-click, Delete, Backspace   back to the default
//   Escape in a drag      takes the drag back
//
// `changed` says each new value the user gives it, never one set with setValue(). A drag is held between `turn_began` and
// `turn_ended`, for an owner that keeps it as one step of undo; a step or a typed value comes with neither. The right button
// says `menu_requested` with the screen cell, for the owner's menu.
class ValueControl : public Widget {
 public:
  ValueControl(ChildOf parent, std::string caption, ValueScale scale);
  ValueControl(Plane & parent, std::string caption, ValueScale scale);

  float value() const { return value_; }
  void setValue(float value);
  void setDefaultValue(float value) { default_value_ = value; }
  float defaultValue() const { return default_value_.value_or(scale_.value(scale_.originFraction())); }
  const ValueScale & scale() const { return scale_; }
  void setScale(ValueScale scale);
  const std::string & caption() const { return caption_; }
  void setCaption(std::string caption);
  void setSkin(ControlSkin skin);

  Signal<float> changed;
  Signal<> turn_began, turn_ended;
  Signal<int, int> menu_requested;

  // The value back to its default, as a double-click does it.
  void reset();
  // Opens the entry, as Enter does.
  void startEntry();
  bool entering() const { return entry_.has_value(); }
  bool turning() const { return dragging_; }
  // In the entry, while it is open.
  std::optional<std::pair<int, int>> textCursor() const override;
  bool composing() const override { return entry_ && entry_->composing(); }

  bool wantsBareEscape() const override { return entering() || dragging_; }
  SemanticInfo semantics() const override;
  ActionResult perform(const ActionRequest & request) override;
  void render();

 protected:
  // Draws the control on its plane, which has been filled with the look's background.
  virtual void draw(const ControlLook & look) = 0;
  // A press at a place of its own (a fader's track): the fraction to go to, none for a control that is only dragged.
  virtual std::optional<float> fractionAt(float /*x*/, float /*y*/) const { return std::nullopt; }
  // How much of the whole a drag of one row is.
  virtual float dragPerRow() const { return 0.12f; }

  void onResize() override { render(); }
  void enabledChanged() override { render(); }

  // The name on a row, centred unless `left`; the highlight's colours with the focus.
  void drawCaption(const ControlLook & look, int row, int col, int cols, bool left = false);
  // The reading, or what is being typed.
  void drawReading(const ControlLook & look, int row, int col, int cols, bool left = false);
  float fraction() const { return scale_.fraction(value_); }
  bool focused() const { return focused_; }
  bool hovered() const { return hovered_; }

 private:
  void init();
  void user(float value);
  void closeEntry(bool take);
  Handled key(const KeyDown & e);
  void endDrag();

  std::string caption_;
  ValueScale scale_;
  ControlSkin skin_;
  float value_ = 0.0f;
  std::optional<float> default_value_;
  std::optional<LineEditor> entry_;
  std::optional<std::pair<int, int>> entry_cursor_;  // as last drawn, in its own cells
  bool focused_ = false, hovered_ = false;
  bool pressed_ = false, dragging_ = false;
  float drag_y_ = 0.0f, drag_x_ = 0.0f, drag_fraction_ = 0.0f, drag_start_ = 0.0f;
  double last_press_ = -1.0;
};

}  // namespace cellui
