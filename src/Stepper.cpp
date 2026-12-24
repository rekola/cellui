#include <cellui/Stepper.h>

#include <algorithm>

namespace cellui {

Stepper::Stepper(ChildOf parent, std::string caption, ValueScale scale) : ValueControl(parent, std::move(caption), std::move(scale)) { init(); }
Stepper::Stepper(Plane & parent, std::string caption, ValueScale scale) : ValueControl(parent, std::move(caption), std::move(scale)) { init(); }

void Stepper::init() {
  // Ahead of the drag: an arrow is a button.
  handle<MouseDown>([this](const MouseDown & e, EventContext &) {
    const auto [row, col] = localCell(e.row, e.col);
    const auto [rows, cols] = getDim();
    if (e.button != 1 || row != rows - 1 || (col > 1 && col < cols - 2)) return Handled::no;
    KeyDown step;
    step.key = col <= 1 ? Key::Down : Key::Up;
    post(step);
    return Handled::yes;
  }, Phase::capture);
  resize(2, 14);
}

void Stepper::draw(const ControlLook & look) {
  const auto [rows, cols] = getDim();
  const int row = rows - 1;
  if (rows > 1) drawCaption(look, 0, 0, cols, true);
  const bool lit = rows == 1 && focused();
  setFgColor(look.accent);
  setBgColor(look.screen);
  putstr(row, 0, std::string(static_cast<size_t>(std::max(0, cols)), ' '));
  if (lit) {
    setFgColor(look.focus_ink);
    setBgColor(look.focus);
  }
  putstr(row, 0, "◂");
  putstr(row, cols - 1, "▸");
  setBgColor(look.screen);
  ControlLook window = look;
  window.background = look.screen;
  window.ink = look.accent;
  drawReading(window, row, 2, cols - 4);
  setBgColor(look.background);
}

}  // namespace cellui
