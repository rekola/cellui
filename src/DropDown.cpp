#include <cellui/DropDown.h>

#include <cellui/Input.h>
#include <cellui/StyleProvider.h>
#include <cellui/Utf8.h>

#include <algorithm>

namespace cellui {

namespace {
constexpr double kCornerRadius = 4.0;
constexpr const char * kArrow = "\xE2\x96\xBE";  // ▾
}

DropDown::DropDown(Plane & parent, std::string name, std::vector<std::string> options)
    : Widget(parent), options_(std::move(options)) { init(std::move(name)); }

DropDown::DropDown(ChildOf parent, std::string name, std::vector<std::string> options)
    : Widget(parent), options_(std::move(options)) { init(std::move(name)); }

void DropDown::init(std::string name) {
  setAccessibleName(std::move(name));
  setFocusable(true);
  handle<FocusIn>([this](const FocusIn &, EventContext &) {
    focused_ = true;
    render();
    return Handled::no;
  });
  handle<FocusOut>([this](const FocusOut &, EventContext &) {
    focused_ = false;
    render();
    return Handled::no;
  });
  handle<StylesChanged>([this](const StylesChanged &, EventContext &) {
    render();
    return Handled::no;
  });
  handle<MouseDown>([this](const MouseDown & e, EventContext &) {
    if (e.button != 1) return Handled::no;
    open();
    return Handled::yes;
  });
  handle<KeyDown>([this](const KeyDown & e, EventContext &) {
    if (e.mods.ctrl || e.mods.alt || e.mods.meta || e.mods.shift) return Handled::no;
    if (e.key == Key::Space || e.key == Key::Enter) {
      if (!e.repeat) open();
    } else if (e.key == Key::Up || e.key == Key::Left) {
      select(selected_ - 1);
    } else if (e.key == Key::Down || e.key == Key::Right) {
      select(selected_ + 1);
    } else if (e.key == Key::Home) {
      select(0);
    } else if (e.key == Key::End) {
      select(static_cast<int>(options_.size()) - 1);
    } else {
      return Handled::no;
    }
    return Handled::yes;
  });
  int widest = 0;
  for (const std::string & option : options_) widest = std::max(widest, utf8::displayWidth(option));
  // A cell of padding at each side, and the arrow with a cell before it.
  resize(1, widest + 4);
}

std::string DropDown::text() const {
  return options_.empty() ? std::string() : options_[static_cast<size_t>(selected_)];
}

void DropDown::select(int index) {
  if (index < 0 || index >= static_cast<int>(options_.size()) || index == selected_) return;
  selected_ = index;
  render();
  semanticsChanged(SemanticChange::Value);
  changed.emit();
}

void DropDown::open() {
  if (!shown() || !enabled() || options_.empty() || !uiContext()) return;
  const auto [row, col] = screenPosition();
  auto alive = life();
  // Runs until the list is closed.
  const int chosen = uiContext()->chooseFromMenu(options_, selected_, row, col + getDim().second - 1);
  if (!alive.expired()) select(chosen);
}

SemanticInfo DropDown::semantics() const {
  auto info = semanticInfo(Role::SpinButton);
  info.value = text();
  info.actions.push_back(Action::SetValue);
  info.actions.push_back(Action::Press);
  return info;
}

ActionResult DropDown::perform(const ActionRequest & request) {
  if (request.action != Action::Press && request.action != Action::SetValue) return Widget::perform(request);
  if (!semanticActionAvailable()) return ActionResult::Unavailable;
  if (request.action == Action::Press) {
    open();
    return ActionResult::Applied;
  }
  const auto * value = std::get_if<std::string>(&request.argument);
  const auto found = value ? std::find(options_.begin(), options_.end(), *value) : options_.end();
  if (found == options_.end()) return ActionResult::InvalidArgument;
  select(static_cast<int>(found - options_.begin()));
  return ActionResult::Applied;
}

void DropDown::render() {
  if (!hasPlane()) return;
  const auto [rows, cols] = getDim();
  if (rows <= 0 || cols <= 0) return;
  const StyleProvider & styles = getPlane().getStyles();
  getPlane().erase();
  const bool on = enabled();
  const bool filled = on && focused_ && !getPlane().cellBorders();
  setFgColor(!on ? styles.theme.text_disabled : filled ? styles.highlight_fg_color : styles.button_fg_color);
  setBgColor(!on ? styles.window_bg_color : filled ? styles.highlight_bg_color : styles.button_bg_color);
  fill();
  putstr(0, 1, utf8::truncateToWidth(text(), std::max(0, cols - 4)));
  if (cols > 2) putstr(0, cols - 2, kArrow);
  getPlane().setCornerRadius(kCornerRadius);
  if (on && focused_) getPlane().setBorder(styles.highlight_bg_color, 2.0);
  else getPlane().setBorder(styles.window_fg_color, 1.0, on ? 0.5f : 0.2f);
  invalidate();
}

}  // namespace cellui
