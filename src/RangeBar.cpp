#include <cellui/RangeBar.h>

#include <cellui/Input.h>
#include <cellui/InputEvents.h>
#include <cellui/Utf8.h>

#include "ControlDrawing.h"

#include <algorithm>
#include <cmath>

namespace cellui {

RangeBar::RangeBar(ChildOf parent, std::string name, const Charts & charts, ValueScale scale, std::string low_name, std::string high_name)
    : Widget(parent), charts_(charts), scale_(std::move(scale)), low_name_(std::move(low_name)), high_name_(std::move(high_name)) { init(std::move(name)); }
RangeBar::RangeBar(Plane & parent, std::string name, const Charts & charts, ValueScale scale, std::string low_name, std::string high_name)
    : Widget(parent), charts_(charts), scale_(std::move(scale)), low_name_(std::move(low_name)), high_name_(std::move(high_name)) { init(std::move(name)); }

void RangeBar::init(std::string name) {
  low_ = scale_.min;
  high_ = scale_.max;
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
    const float x = e.x - static_cast<float>(screenPosition().second), low = cellOf(low_), high = cellOf(high_);
    const float to_low = std::fabs(x - low), to_high = std::fabs(x - high);
    // The ends reach a little inwards, but leave the middle of a short stretch to move it by.
    const float reach = std::clamp((high - low) / 4.0f, 0.75f, 2.0f);
    if (x < low || (to_low <= reach && to_low <= to_high)) grip_ = Grip::LOW;
    else if (x > high || to_high <= reach) grip_ = Grip::HIGH;
    else grip_ = Grip::BOTH;
    drag_x_ = e.x;
    drag_low_ = scale_.fraction(low_);
    drag_high_ = scale_.fraction(high_);
    turned_ = false;
    return Handled::yes;
  });
  handle<MouseMove>([this](const MouseMove & e, EventContext &) {
    if (grip_ == Grip::NONE || !(e.buttons & 1u)) return Handled::no;
    auto alive = life();
    if (!turned_) turn_began.emit();
    if (alive.expired()) return Handled::yes;
    turned_ = true;
    const float by = (e.x - drag_x_) * (e.mods.shift ? 0.15f : 1.0f) / static_cast<float>(std::max(1, getDim().second));
    drag_x_ = e.x;
    if (grip_ == Grip::BOTH) {
      const float moved = std::clamp(by, -drag_low_, 1.0f - drag_high_);
      drag_low_ += moved;
      drag_high_ += moved;
    } else if (grip_ == Grip::LOW) {
      drag_low_ = std::clamp(drag_low_ + by, 0.0f, drag_high_);
    } else {
      drag_high_ = std::clamp(drag_high_ + by, drag_low_, 1.0f);
    }
    user(grip_ == Grip::HIGH ? low_ : scale_.value(drag_low_), grip_ == Grip::LOW ? high_ : scale_.value(drag_high_));
    return Handled::yes;
  });
  handle<MouseUp>([this](const MouseUp & e, EventContext &) {
    if (e.button != 1 || grip_ == Grip::NONE) return Handled::no;
    grip_ = Grip::NONE;
    if (turned_) turn_ended.emit();
    return Handled::yes;
  });
  handle<Wheel>([this](const Wheel & e, EventContext &) {
    if (e.dy == 0) return Handled::no;
    moveBoth((e.dy > 0 ? 1.0f : -1.0f) * (e.mods.shift ? 0.004f : 0.03f));
    return Handled::yes;
  });
  handle<KeyDown>([this](const KeyDown & e, EventContext &) {
    if (e.mods.ctrl || e.mods.alt || e.mods.meta) return Handled::no;
    if (e.key == Key::Up || e.key == Key::Down) moveBoth((e.key == Key::Up ? 1.0f : -1.0f) * (e.mods.shift ? 0.004f : 0.03f));
    else if ((e.key == Key::Left || e.key == Key::Right) && e.mods.shift) user(low_, std::max(low_, scale_.stepped(high_, e.key == Key::Right ? 1 : -1, false)));
    else if (e.key == Key::Enter && !e.repeat) openForm();
    else return Handled::no;
    return Handled::yes;
  });
}

float RangeBar::cellOf(float value) const { return scale_.fraction(value) * static_cast<float>(getDim().second); }

void RangeBar::moveBoth(float by) {
  const float low = scale_.fraction(low_), high = scale_.fraction(high_);
  by = std::clamp(by, -low, 1.0f - high);
  if (by != 0.0f) user(scale_.value(low + by), scale_.value(high + by));
}

void RangeBar::setRange(float low, float high) {
  if (low == low_ && high == high_) return;
  low_ = low;
  high_ = high;
  semanticsChanged(SemanticChange::Value);
  render();
}

void RangeBar::user(float low, float high) {
  if (!enabled() || (low == low_ && high == high_)) return;
  setRange(low, high);
  changed.emit(low, high);
}

void RangeBar::setWave(std::vector<float> wave) {
  if (wave == wave_) return;
  wave_ = std::move(wave);
  render();
}

void RangeBar::setSkin(ControlSkin skin) {
  skin_ = std::move(skin);
  render();
}

void RangeBar::openForm() {
  if (!enabled() || !shown() || !uiContext()) return;
  auto check = [scale = scale_](const std::string & text) { return scale.read(text) ? std::string() : std::string("Not a value"); };
  const std::string low_text = scale_.text(low_), high_text = scale_.text(high_);
  auto alive = life();
  const auto texts = uiContext()->askForm(semantics().name, {{low_name_, low_text, check}, {high_name_, high_text, check}});
  if (alive.expired() || !texts || texts->size() != 2) return;
  const float low = (*texts)[0] == low_text ? low_ : scale_.read((*texts)[0]).value_or(low_);
  const float high = (*texts)[1] == high_text ? high_ : scale_.read((*texts)[1]).value_or(high_);
  user(std::min(low, high), std::max(low, high));
}

SemanticInfo RangeBar::semantics() const { return semanticInfo(Role::Group); }

std::vector<SemanticPart> RangeBar::semanticParts() const {
  std::vector<SemanticPart> parts(2);
  for (size_t i = 0; i < 2; i++) {
    parts[i].id = i == 0 ? "low" : "high";
    parts[i].role = Role::SpinButton;
    parts[i].name = i == 0 ? low_name_ : high_name_;
    parts[i].value = RangeValue{static_cast<double>(i == 0 ? low_ : high_), static_cast<double>(scale_.min), static_cast<double>(scale_.max), std::nullopt};
    parts[i].state.enabled = enabled();
    parts[i].state.visible = shown();
    parts[i].actions = {Action::SetValue};
  }
  return parts;
}

ActionResult RangeBar::performPart(const std::string & id, const ActionRequest & request) {
  if (id != "low" && id != "high") return ActionResult::Unavailable;
  if (request.action != Action::SetValue) return ActionResult::Unsupported;
  if (!semanticActionAvailable()) return ActionResult::Unavailable;
  std::optional<float> value;
  if (auto number = std::get_if<double>(&request.argument)) value = scale_.snap(static_cast<float>(*number));
  else if (auto text = std::get_if<std::string>(&request.argument)) value = scale_.read(*text);
  if (!value) return ActionResult::InvalidArgument;
  if (id == "low") user(std::min(*value, high_), high_);
  else user(low_, std::max(*value, low_));
  return ActionResult::Applied;
}

void RangeBar::render() {
  if (!hasPlane()) return;
  const auto [rows, cols] = getDim();
  if (rows <= 0 || cols <= 0) return;
  const ControlLook look(skin_, getPlane().getStyles(), enabled());
  setBgColor(look.screen);
  setFgColor(look.screen_ink);
  erase();
  fill();
  // The wave, the bar, and what the ends read.
  const int bar = rows >= 2 ? rows - 2 : 0;
  if (bar > 0 && !wave_.empty()) {
    TraceLook trace;
    trace.background = look.screen;
    trace.line = look.accent;
    trace.fill = look.accent;
    trace.range = std::pair{0.0f, 1.0f};
    trace.hdr_gain = 0.0f;
    charts_.drawTrace(getPlane(), 0, 0, bar, cols, wave_, trace, 0, bar, 1);
  }
  const bool lit = focused_ && enabled();
  // An end is there to be seen even where the two meet.
  int cell_h = 0, cell_w = 0;
  const bool meet = cellOf(high_) - cellOf(low_) < 0.5f, picture = getPlane().cellPixelSize(cell_h, cell_w);
  const float grow = meet && picture ? 0.15f / static_cast<float>(cols) : 0.0f;
  control_drawing::drawSpan(getPlane(), bar, 0, cols, scale_.fraction(low_) - grow, scale_.fraction(high_) + grow, lit ? look.focus : look.accent, look.screen.blend(0.2f, look.screen_ink));
  setBgColor(look.screen);
  if (meet && !picture) {
    setFgColor(lit ? look.focus : look.accent);
    putstr(bar, std::clamp(static_cast<int>(cellOf(low_)), 0, cols - 1), "┃");
  }
  if (rows >= 2) {
    setFgColor(look.screen_ink);
    const auto text = scale_.text(low_) + " – " + scale_.text(high_);
    const auto shown = utf8::truncateToWidth(text, cols);
    const int middle = static_cast<int>((cellOf(low_) + cellOf(high_)) / 2.0f) - utf8::displayWidth(shown) / 2;
    putstr(rows - 1, std::clamp(middle, 0, std::max(0, cols - utf8::displayWidth(shown))), shown);
  }
  invalidate();
}

}  // namespace cellui
