#include <cellui/Button.h>

#include <cellui/Input.h>

namespace cellui {

Button::Button(Plane & parent, ButtonFace face, CommandName command)
    : Widget(parent), face_(std::move(face)), command_(std::move(command.name)) { init(); }

Button::Button(ChildOf parent, ButtonFace face, CommandName command)
    : Widget(parent), face_(std::move(face)), command_(std::move(command.name)) { init(); }

void Button::init() {
  setFocusable(true);
  handle<MouseDown>([this](const MouseDown & e, EventContext &) {
    if (e.button != 1) return Handled::no;
    pressed_ = true;
    render();
    return Handled::yes;
  });
  // The pointer is grabbed from press to release: moving off it shows it released, moving back presses it again.
  handle<MouseMove>([this](const MouseMove & e, EventContext &) {
    if (!(e.buttons & 1)) return Handled::no;
    const bool over = inside(e.row, e.col);
    if (over != pressed_) {
      pressed_ = over;
      render();
    }
    return Handled::yes;
  });
  handle<MouseUp>([this](const MouseUp & e, EventContext &) {
    if (e.button != 1 || !pressed_) return Handled::no;
    pressed_ = false;
    render();
    if (inside(e.row, e.col)) activate();
    return Handled::yes;
  });
  handle<KeyDown>([this](const KeyDown & e, EventContext &) {
    if (e.mods.ctrl || e.mods.alt || e.mods.meta || e.mods.shift) return Handled::no;
    if (e.key != Key::Space && e.key != Key::Enter) return Handled::no;
    if (!e.repeat) activate();
    return Handled::yes;
  });
  handle<FocusIn>([this](const FocusIn &, EventContext &) {
    focused_ = true;
    render();
    return Handled::no;
  });
  handle<StylesChanged>([this](const StylesChanged &, EventContext &) {
    render();
    return Handled::no;
  });
  handle<FocusOut>([this](const FocusOut &, EventContext &) {
    focused_ = false;
    render();
    return Handled::no;
  });
}

void Button::activate() {
  auto alive = life();
  if (!command_.empty()) invokeCommand(command_);
  if (!alive.expired()) clicked.emit();
}

void Button::setFace(ButtonFace face) {
  face_ = std::move(face);
  render();
}

bool Button::inside(int screen_row, int screen_col) const {
  auto [py, px] = screenPosition();
  auto [rows, cols] = getDim();
  return screen_row >= py && screen_row < py + rows && screen_col >= px && screen_col < px + cols;
}

void Button::render() {
  if (!hasPlane()) return;
  auto [rows, cols] = getDim();
  if (rows <= 0 || cols <= 0) return;
  const StyleProvider & styles = getPlane().getStyles();
  getPlane().erase();
  setFgColor(pressed_ ? styles.window_accent_fg_color : focused_ ? styles.highlight_fg_color : styles.window_accent_fg_color);
  setBgColor(pressed_ ? styles.button_pressed_bg_color : focused_ ? styles.highlight_bg_color : styles.window_bg_color);
  fill();
  putstr(rows / 2, 0, face_.glyph);
  invalidate();
}

}  // namespace cellui
