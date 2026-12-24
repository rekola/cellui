#pragma once

#include <cellui/ControlSkin.h>
#include <cellui/Signal.h>
#include <cellui/Widget.h>

#include <string>

namespace cellui {

// A button that is on or off: a click, Space or Enter turns it. `toggled` says what the user turned it to, never setOn().
class ToggleControl : public Widget {
 public:
  bool on() const { return on_; }
  void setOn(bool on);
  void setSkin(ControlSkin skin);

  Signal<bool> toggled;

  void toggle();
  SemanticInfo semantics() const override;
  ActionResult perform(const ActionRequest & request) override;
  void render();

 protected:
  ToggleControl(ChildOf parent, std::string name);
  ToggleControl(Plane & parent, std::string name);
  virtual void draw(const ControlLook & look) = 0;
  void onResize() override { render(); }
  void enabledChanged() override { render(); }
  bool focused() const { return focused_; }

 private:
  void init(std::string name);

  ControlSkin skin_;
  bool on_ = false, focused_ = false, pressed_ = false;
};

// The on/off button of a unit, with the power symbol, on one row: lit while on, a hollow mark while off. It looks the same
// wherever it is, so what is running can be read at a glance. `name` says what it turns on.
class PowerButton : public ToggleControl {
 public:
  static constexpr int kCols = 3;
  PowerButton(ChildOf parent, std::string name) : ToggleControl(parent, std::move(name)) { resize(1, kCols); }
  PowerButton(Plane & parent, std::string name) : ToggleControl(parent, std::move(name)) { resize(1, kCols); }

 protected:
  void draw(const ControlLook & look) override;
};

// A button with a word on it that stays down and lights while on.
class LatchButton : public ToggleControl {
 public:
  LatchButton(ChildOf parent, std::string label);
  LatchButton(Plane & parent, std::string label);

 protected:
  void draw(const ControlLook & look) override;

 private:
  std::string label_;
};

}  // namespace cellui
