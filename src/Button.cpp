#include <cellui/Button.h>

#include <cellui/Input.h>

namespace cellui {

namespace {
constexpr double kCornerRadius = 4.0;
}

Button::Button(Plane & parent, ButtonFace face, Command command)
    : Widget(parent), face_(std::move(face)), command_(std::move(command)) { init(); }

Button::Button(ChildOf parent, ButtonFace face, Command command)
    : Widget(parent), face_(std::move(face)), command_(std::move(command)) { init(); }

void Button::init() {
  setFocusable(true);
  handle<MouseDown>([this](const MouseDown & e, EventContext &) {
    if (e.button != 1) return Handled::no;
    pressed_ = true;
    semanticsChanged(SemanticChange::State);
    render();
    return Handled::yes;
  });
  // The pointer is grabbed from press to release: moving off it shows it released, moving back presses it again.
  handle<MouseMove>([this](const MouseMove & e, EventContext &) {
    if (!(e.buttons & 1)) return Handled::no;
    const bool over = inside(e.row, e.col);
    if (over != pressed_) {
      pressed_ = over;
      semanticsChanged(SemanticChange::State);
      render();
    }
    return Handled::yes;
  });
  handle<MouseUp>([this](const MouseUp & e, EventContext &) {
    if (e.button != 1 || !pressed_) return Handled::no;
    pressed_ = false;
    semanticsChanged(SemanticChange::State);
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
  fit();
}

void Button::fit() {
  if (sized_) return;
  fitting_ = true;
  resize(1, preferredWidth());
  fitting_ = false;
}

std::string Button::tooltip() const {
  if (uiContext() && !command_.empty()) {
    auto description = uiContext()->commandText(command_).description;
    if (!description.empty()) return description;
  }
  return Widget::tooltip();
}

SemanticInfo Button::semantics() const {
  std::string label = face_.label;
  if (label.empty() && uiContext()) label = uiContext()->commandText(command_).label;
  // A face with a word on it names the button; a lone symbol does not.
  if (label.empty() && face_.worded()) label = face_.glyph;
  auto info = semanticInfo(Role::Button, std::move(label));
  if (!command_.empty()) info.command = command_;
  info.state.pressed = pressed_;
  info.actions.push_back(Action::Press);
  return info;
}

ActionResult Button::perform(const ActionRequest & request) {
  if (request.action != Action::Press) return Widget::perform(request);
  if (!semanticActionAvailable()) return ActionResult::Unavailable;
  activate();
  return ActionResult::Applied;
}

void Button::activate() {
  if (!shown() || !enabled()) return;
  auto alive = life();
  if (!command_.empty()) invokeCommand(command_);
  if (!alive.expired()) clicked.emit();
}

void Button::setFace(ButtonFace face) {
  face_ = std::move(face);
  semanticsChanged(SemanticChange::Properties);
  fit();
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
  const bool worded = face_.worded();
  // The accent border says where the focus is; without borders the fill has to.
  const bool on = enabled();
  const bool filled = on && focused_ && !pressed_ && !(worded && getPlane().cellBorders());
  setFgColor(!on ? styles.theme.text_disabled : filled ? styles.highlight_fg_color : worded ? styles.button_fg_color : styles.window_accent_fg_color);
  setBgColor(pressed_ ? styles.button_pressed_bg_color : filled ? styles.highlight_bg_color : on && worded ? styles.button_bg_color : styles.window_bg_color);
  fill();
  putstr(rows / 2, worded ? 1 : 0, face_.glyph);
  getPlane().setCornerRadius(worded ? kCornerRadius : 0);
  if (!worded) getPlane().setBorder(styles.window_fg_color, 0);
  else if (on && focused_) getPlane().setBorder(styles.highlight_bg_color, 2.0);
  else getPlane().setBorder(styles.window_fg_color, 1.0, on ? 0.5f : 0.2f);
  invalidate();
}

}  // namespace cellui
