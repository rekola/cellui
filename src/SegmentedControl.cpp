#include <cellui/SegmentedControl.h>

#include <cellui/Input.h>
#include <cellui/InputEvents.h>
#include <cellui/Utf8.h>

#include <algorithm>

namespace cellui {

SegmentedControl::SegmentedControl(ChildOf parent, std::string name, std::vector<std::string> options) : Widget(parent), options_(std::move(options)) { init(std::move(name)); }
SegmentedControl::SegmentedControl(Plane & parent, std::string name, std::vector<std::string> options) : Widget(parent), options_(std::move(options)) { init(std::move(name)); }

void SegmentedControl::init(std::string name) {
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
    if (!fits()) open();
    else choose(optionAt(localCell(e.row, e.col).second));
    return Handled::yes;
  });
  handle<Wheel>([this](const Wheel & e, EventContext &) {
    if (e.dy == 0) return Handled::no;
    choose(selected_ + (e.dy > 0 ? -1 : 1));
    return Handled::yes;
  });
  handle<KeyDown>([this](const KeyDown & e, EventContext &) {
    if (e.mods.ctrl || e.mods.alt || e.mods.meta || e.mods.shift) return Handled::no;
    if (e.key == Key::Up) choose(selected_ - 1);
    else if (e.key == Key::Down) choose(selected_ + 1);
    else if (e.key == Key::Home) choose(0);
    else if (e.key == Key::End) choose(static_cast<int>(options_.size()) - 1);
    else if (e.key == Key::Enter) open();
    else return Handled::no;
    return Handled::yes;
  });
  resize(1, preferredWidth());
}

int SegmentedControl::preferredWidth() const {
  int width = std::max(0, static_cast<int>(options_.size()) - 1);  // a cell between them
  for (auto & option : options_) width += utf8::displayWidth(option) + 2;
  return width;
}

std::pair<int, int> SegmentedControl::optionPlace(int option) const {
  int col = 0;
  for (int i = 0; i < option; i++) col += utf8::displayWidth(options_[static_cast<size_t>(i)]) + 3;
  return {col, utf8::displayWidth(options_[static_cast<size_t>(option)]) + 2};
}

int SegmentedControl::optionAt(int col) const {
  for (int i = 0; i < static_cast<int>(options_.size()); i++) {
    const auto [from, width] = optionPlace(i);
    if (col >= from && col < from + width) return i;
  }
  return -1;
}

void SegmentedControl::setSelected(int index) {
  if (index < 0 || index >= static_cast<int>(options_.size())) index = -1;
  if (index == selected_) return;
  selected_ = index;
  semanticsChanged(SemanticChange::Value);
  render();
}

void SegmentedControl::setOptions(std::vector<std::string> options) {
  options_ = std::move(options);
  if (selected_ >= static_cast<int>(options_.size())) selected_ = -1;
  render();
}

void SegmentedControl::setSkin(ControlSkin skin) {
  skin_ = std::move(skin);
  render();
}

void SegmentedControl::choose(int index) {
  if (index < 0 || index >= static_cast<int>(options_.size()) || index == selected_ || !enabled()) return;
  setSelected(index);
  changed.emit(index);
}

void SegmentedControl::open() {
  if (!shown() || !enabled() || options_.empty() || !uiContext()) return;
  const auto [row, col] = screenPosition();
  auto alive = life();
  const int chosen = uiContext()->chooseFromMenu(options_, selected_, row, col + getDim().second - 1);
  if (!alive.expired()) choose(chosen);
}

SemanticInfo SegmentedControl::semantics() const {
  auto info = semanticInfo(Role::SpinButton);
  info.value = selected_ >= 0 ? options_[static_cast<size_t>(selected_)] : std::string();
  info.actions.push_back(Action::SetValue);
  return info;
}

ActionResult SegmentedControl::perform(const ActionRequest & request) {
  if (request.action != Action::SetValue) return Widget::perform(request);
  if (!semanticActionAvailable()) return ActionResult::Unavailable;
  const auto * value = std::get_if<std::string>(&request.argument);
  const auto found = value ? std::find(options_.begin(), options_.end(), *value) : options_.end();
  if (found == options_.end()) return ActionResult::InvalidArgument;
  choose(static_cast<int>(found - options_.begin()));
  return ActionResult::Applied;
}

void SegmentedControl::render() {
  if (!hasPlane()) return;
  const auto [rows, cols] = getDim();
  if (rows <= 0 || cols <= 0) return;
  const ControlLook look(skin_, getPlane().getStyles(), enabled());
  setBgColor(look.background);
  erase();
  fill();
  const int row = rows / 2;
  if (!fits()) {
    setBgColor(focused_ ? look.focus : look.track);
    setFgColor(focused_ ? look.focus_ink : look.ink);
    putstr(row, 0, std::string(static_cast<size_t>(cols), ' '));
    if (selected_ >= 0) putstr(row, 1, utf8::truncateToWidth(options_[static_cast<size_t>(selected_)], cols - 4));
    putstr(row, cols - 2, "▾");
  } else {
    for (int i = 0; i < static_cast<int>(options_.size()); i++) {
      const bool lit = i == selected_;
      setBgColor(!lit ? look.track : focused_ ? look.focus : look.accent);
      setFgColor(!lit ? look.quiet : focused_ ? look.focus_ink : look.background);
      putstr(row, optionPlace(i).first, " " + options_[static_cast<size_t>(i)] + " ");
    }
  }
  invalidate();
}

}  // namespace cellui
