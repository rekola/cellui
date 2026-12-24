#include <cellui/ToggleControl.h>

#include <cellui/Input.h>
#include <cellui/InputEvents.h>
#include <cellui/Utf8.h>

#include "ControlDrawing.h"

#include <algorithm>

namespace cellui {

using namespace control_drawing;

ToggleControl::ToggleControl(ChildOf parent, std::string name) : Widget(parent) { init(std::move(name)); }
ToggleControl::ToggleControl(Plane & parent, std::string name) : Widget(parent) { init(std::move(name)); }

void ToggleControl::init(std::string name) {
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
    pressed_ = true;
    return Handled::yes;
  });
  handle<MouseUp>([this](const MouseUp & e, EventContext &) {
    if (e.button != 1 || !pressed_) return Handled::no;
    pressed_ = false;
    const auto [row, col] = localCell(e.row, e.col);
    const auto [rows, cols] = getDim();
    if (row >= 0 && row < rows && col >= 0 && col < cols) toggle();  // let go elsewhere: thought better of
    return Handled::yes;
  });
  handle<KeyDown>([this](const KeyDown & e, EventContext &) {
    if ((e.key != Key::Space && e.key != Key::Enter) || e.mods.ctrl || e.mods.alt || e.mods.meta || e.mods.shift) return Handled::no;
    if (!e.repeat) toggle();
    return Handled::yes;
  });
}

void ToggleControl::setOn(bool on) {
  if (on == on_) return;
  on_ = on;
  semanticsChanged(SemanticChange::State);
  render();
}

void ToggleControl::toggle() {
  if (!enabled()) return;
  setOn(!on_);
  toggled.emit(on_);
}

void ToggleControl::setSkin(ControlSkin skin) {
  skin_ = std::move(skin);
  render();
}

SemanticInfo ToggleControl::semantics() const {
  auto info = semanticInfo(Role::CheckBox);
  info.value = on_;
  info.state.checked = on_;
  info.actions.push_back(Action::Toggle);
  return info;
}

ActionResult ToggleControl::perform(const ActionRequest & request) {
  if (request.action != Action::Toggle) return Widget::perform(request);
  if (!semanticActionAvailable()) return ActionResult::Unavailable;
  toggle();
  return ActionResult::Applied;
}

void ToggleControl::render() {
  if (!hasPlane()) return;
  const auto [rows, cols] = getDim();
  if (rows <= 0 || cols <= 0) return;
  const ControlLook look(skin_, getPlane().getStyles(), enabled());
  setFgColor(look.ink);
  setBgColor(look.background);
  erase();
  fill();
  draw(look);
  invalidate();
}

void PowerButton::draw(const ControlLook & look) {
  const auto [rows, cols] = getDim();
  const Color ink = on() ? getPlane().getStyles().level_active_color : look.quiet;
  const Color ground = focused() ? look.focus : look.background;
  setBgColor(ground);
  setFgColor(focused() ? look.focus_ink : ink);
  fill();
  int cell_h = 0, cell_w = 0;
  if (getPlane().cellPixelSize(cell_h, cell_w)) {
    // The symbol itself: few fonts have it.
    const Color color = focused() ? look.focus_ink : ink;
    const int width = cols * cell_w, height = rows * cell_h;
    const float unit = std::max(1.0f, static_cast<float>(getPlane().displayScale()));
    PictureHash hash;
    hash.add(color).add(ground).add(on() ? 1u : 0u).add(static_cast<uint64_t>(cols));
    bool drawn = true;
    getPlane().drawSharedImageAt(0, 0, ImageKey{"power", hash.value()}, width, height, [&] {
      auto pixels = paintPicture(width, height, ground, [&](canvas::Context & ctx) {
        const float x = static_cast<float>(width) / 2.0f, h = static_cast<float>(height), y = h * 0.53f, r = h * 0.3f;
        const float thick = on() ? 2.2f * unit : 1.3f * unit;
        arc(ctx, color, thick, x, y, r, -0.28 * kPi, 1.28 * kPi);
        line(ctx, color, thick, x, y - r * 1.25f, x, y - (on() ? 0.0f : r * 0.4f));
      });
      drawn = !pixels.empty();
      return pixels;
    });
    if (drawn) return;
  }
  putstr(rows / 2, cols / 2, on() ? "●" : "○");
}

LatchButton::LatchButton(ChildOf parent, std::string label) : ToggleControl(parent, label), label_(std::move(label)) {
  resize(1, utf8::displayWidth(label_) + 4);
}
LatchButton::LatchButton(Plane & parent, std::string label) : ToggleControl(parent, label), label_(std::move(label)) {
  resize(1, utf8::displayWidth(label_) + 4);
}

void LatchButton::draw(const ControlLook & look) {
  const auto [rows, cols] = getDim();
  setBgColor(on() ? look.accent : focused() ? look.focus : look.track);
  setFgColor(on() ? look.background : focused() ? look.focus_ink : look.ink);
  fill();
  // Its state by its marks too, for a display with few colours.
  const auto shown = utf8::truncateToWidth(on() ? "● " + label_ : "○ " + label_, cols);
  setUnderline(focused() && on());
  putstr(rows / 2, (cols - utf8::displayWidth(shown)) / 2, shown);
  setUnderline(false);
  getPlane().setCornerRadius(4.0);
  getPlane().setBorder(focused() ? look.focus : look.quiet, focused() ? 2.0 : 1.0, focused() ? 1.0f : 0.5f);
}

}  // namespace cellui
