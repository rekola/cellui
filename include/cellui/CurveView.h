#pragma once

#include <cellui/Charts.h>
#include <cellui/ControlSkin.h>
#include <cellui/Signal.h>
#include <cellui/ValueScale.h>
#include <cellui/Widget.h>

#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace cellui {

// A point of a curve that can be taken hold of. `x` and `y` are values on the view's two scales.
struct CurveHandle {
  std::string label;  // one cell wide where there is more than one handle ("3"); a dot where it is empty
  std::string x_name, y_name;  // what each way changes ("Decay"); empty for a way it does not move
  float x = 0.0f, y = 0.0f;
  bool off = false;  // drawn faint
  float x_from = 0.0f;  // where its x is counted from: a time that starts where another ends
};

// A curve over two scales with handles on it: a response, an envelope, a transfer curve. The curve and the handles are given;
// what moves the one when the other is dragged is the owner's.
//
//   a press on or beside a handle   chooses it; a drag then moves it by as much as the pointer moves, finely with Shift
//   the wheel                       says `wheeled` for the chosen handle (a third value)
//   Up, Down                        a step of its y, Shift+Left and Shift+Right a step of its x
//   Home, End                       the handle before, the one after
//   Enter                           a form with every handle's values
//   Escape in a drag                takes it back
class CurveView : public Widget {
 public:
  CurveView(ChildOf parent, std::string name, const Charts & charts, ValueScale x, ValueScale y);
  CurveView(Plane & parent, std::string name, const Charts & charts, ValueScale x, ValueScale y);

  // The curve: a value of y for each x asked, now, across the width.
  void setCurve(const std::function<float(float)> & curve);
  void setHandles(std::vector<CurveHandle> handles);
  const std::vector<CurveHandle> & handles() const { return handles_; }
  // Words along the bottom row, each under a value of x.
  void setMarks(std::vector<std::pair<float, std::string>> marks);
  void setScales(ValueScale x, ValueScale y);
  void setSkin(ControlSkin skin);

  int selected() const { return selected_; }
  void select(int handle);  // says nothing

  Signal<int> chosen;
  Signal<int, float, float> moved;  // the handle and its new x and y
  Signal<int, int, bool> wheeled;   // the handle, up or down (1, -1), finely
  Signal<int> activated;            // a double-click on a handle
  Signal<> turn_began, turn_ended;

  bool wantsBareEscape() const override { return dragging_; }
  // A part for each way a handle moves, "0.x" and so on: a spin button.
  SemanticInfo semantics() const override;
  std::vector<SemanticPart> semanticParts() const override;
  ActionResult performPart(const std::string & id, const ActionRequest & request) override;
  void render();

 protected:
  void onResize() override { render(); }
  void enabledChanged() override { render(); }

 private:
  void init(std::string name);
  int plotRows() const;
  std::pair<Color, Color> handleColors(const ControlLook & look, int handle) const;
  void choose(int handle);
  void move(int handle, float x, float y);
  void openForm();
  Handled key(const KeyDown & e);
  void endDrag();
  int nearest(float x, float y) const;
  bool hasHandle(int i) const { return i >= 0 && i < static_cast<int>(handles_.size()); }

  const Charts & charts_;
  ValueScale x_, y_;
  ControlSkin skin_;
  std::vector<float> curve_;  // y as fractions, evenly along x
  std::vector<CurveHandle> handles_;
  std::vector<std::unique_ptr<Plane>> markers_;
  std::vector<std::pair<float, std::string>> marks_;
  int selected_ = 0;
  bool focused_ = false, pressed_ = false, dragging_ = false;
  float drag_x_ = 0.0f, drag_y_ = 0.0f;    // where the pointer was
  float drag_fx_ = 0.0f, drag_fy_ = 0.0f;  // where the handle is, as fractions, past what a step rounds
  float start_x_ = 0.0f, start_y_ = 0.0f;
  double last_press_ = -1.0;
};

}  // namespace cellui
