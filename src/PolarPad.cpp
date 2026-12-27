#include <cellui/PolarPad.h>

#include <cellui/Input.h>
#include <cellui/InputEvents.h>
#include <cellui/Utf8.h>

#include "ControlDrawing.h"

#include <algorithm>
#include <cmath>

namespace cellui {

using namespace control_drawing;

PolarPad::PolarPad(ChildOf parent, std::string name) : Widget(parent) { init(std::move(name)); }
PolarPad::PolarPad(Plane & parent, std::string name) : Widget(parent) { init(std::move(name)); }

void PolarPad::init(std::string name) {
  setAccessibleName(std::move(name));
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
    if (e.button != 1 || !has_handle_) return Handled::no;
    pressed_ = true;
    turned_ = false;
    return Handled::yes;
  });
  handle<MouseMove>([this](const MouseMove & e, EventContext &) {
    if (!pressed_ || !(e.buttons & 1u)) return Handled::no;
    auto alive = life();
    if (!turned_) turn_began.emit();
    if (alive.expired()) return Handled::yes;
    turned_ = true;
    pointAt(e.x, e.y);
    return Handled::yes;
  });
  handle<MouseUp>([this](const MouseUp & e, EventContext &) {
    if (e.button != 1 || !pressed_) return Handled::no;
    pressed_ = false;
    if (turned_) turn_ended.emit();
    else pointAt(e.x, e.y);
    return Handled::yes;
  });
  handle<Wheel>([this](const Wheel & e, EventContext &) {
    if (e.dy == 0 || !has_handle_) return Handled::no;
    user(angle_, scale_.stepped(second_, e.dy > 0 ? 1 : -1, e.mods.shift));
    return Handled::yes;
  });
  handle<KeyDown>([this](const KeyDown & e, EventContext &) {
    if (!has_handle_ || e.mods.ctrl || e.mods.alt || e.mods.meta) return Handled::no;
    if (e.key == Key::Up || e.key == Key::Down) user(angle_, scale_.stepped(second_, e.key == Key::Up ? 1 : -1, e.mods.shift));
    else if ((e.key == Key::Left || e.key == Key::Right) && e.mods.shift) user(angle_ + (e.key == Key::Right ? 5.0f : -5.0f), second_);
    else if (e.key == Key::Enter && !e.repeat) openForm();
    else return Handled::no;
    return Handled::yes;
  });
}

void PolarPad::setHandle(std::string angle_name, std::string second_name, ValueScale second, bool spread) {
  angle_name_ = std::move(angle_name);
  second_name_ = std::move(second_name);
  scale_ = std::move(second);
  spread_ = spread;
  has_handle_ = true;
  setFocusable(true);
  render();
}

void PolarPad::setValues(float angle, float second) {
  if (angle == angle_ && second == second_) return;
  angle_ = angle;
  second_ = second;
  semanticsChanged(SemanticChange::Value);
  render();
}

void PolarPad::setMarks(std::vector<PolarMark> marks) {
  auto same = [](const PolarMark & a, const PolarMark & b) {
    return a.angle == b.angle && a.distance == b.distance && a.size == b.size && a.strength == b.strength && a.label == b.label;
  };
  if (marks.size() == marks_.size() && std::equal(marks.begin(), marks.end(), marks_.begin(), same)) return;
  marks_ = std::move(marks);
  render();
}

void PolarPad::setSkin(ControlSkin skin) {
  skin_ = std::move(skin);
  render();
}

void PolarPad::user(float angle, float second) {
  if (!enabled()) return;
  while (angle > 180.0f) angle -= 360.0f;
  while (angle < -180.0f) angle += 360.0f;
  if (angle == angle_ && second == second_) return;
  setValues(angle, second);
  changed.emit(angle, second);
}

void PolarPad::pointAt(float x, float y) {
  const auto [row, col] = screenPosition();
  const auto [rows, cols] = getDim();
  // A cell is about twice as high as it is wide; the disc is as wide as it is high.
  const float radius = std::min(static_cast<float>(rows), static_cast<float>(cols) / 2.0f) / 2.0f;
  if (radius <= 0.0f) return;
  const float dx = (x - static_cast<float>(col) - static_cast<float>(cols) / 2.0f) / 2.0f, dy = static_cast<float>(row) + static_cast<float>(rows) / 2.0f - y;
  const float far = std::min(1.0f, std::sqrt(dx * dx + dy * dy) / radius);
  // In the very middle there is no direction to read.
  const float angle = far < 0.1f ? angle_ : std::round(std::atan2(dx, dy) * 180.0f / static_cast<float>(kPi));
  user(angle, scale_.snap(scale_.value(far)));
}

std::string PolarPad::reading() const {
  return spread_ ? turn_.text(angle_) + " ± " + scale_.text(second_) : turn_.text(angle_) + " · " + scale_.text(second_);
}

void PolarPad::openForm() {
  if (!enabled() || !shown() || !uiContext()) return;
  auto check = [](const ValueScale & scale) {
    return [scale](const std::string & text) { return scale.read(text) ? std::string() : std::string("Not a value"); };
  };
  auto alive = life();
  const std::string angle_text = turn_.text(angle_), second_text = scale_.text(second_);
  const auto texts = uiContext()->askForm(semantics().name, {{angle_name_, angle_text, check(turn_)}, {second_name_, second_text, check(scale_)}});
  if (alive.expired() || !texts || texts->size() != 2) return;
  user((*texts)[0] == angle_text ? angle_ : turn_.read((*texts)[0]).value_or(angle_), (*texts)[1] == second_text ? second_ : scale_.read((*texts)[1]).value_or(second_));
}

SemanticInfo PolarPad::semantics() const { return semanticInfo(Role::Group); }

std::vector<SemanticPart> PolarPad::semanticParts() const {
  if (!has_handle_) return {};
  std::vector<SemanticPart> parts(2);
  for (size_t i = 0; i < 2; i++) {
    const auto & scale = i == 0 ? turn_ : scale_;
    parts[i].id = i == 0 ? "angle" : "second";
    parts[i].role = Role::SpinButton;
    parts[i].name = i == 0 ? angle_name_ : second_name_;
    parts[i].value = RangeValue{static_cast<double>(i == 0 ? angle_ : second_), static_cast<double>(scale.min), static_cast<double>(scale.max), std::nullopt};
    parts[i].state.enabled = enabled();
    parts[i].state.visible = shown();
    parts[i].actions = {Action::SetValue};
  }
  return parts;
}

ActionResult PolarPad::performPart(const std::string & id, const ActionRequest & request) {
  if (!has_handle_ || (id != "angle" && id != "second")) return ActionResult::Unavailable;
  if (request.action != Action::SetValue) return ActionResult::Unsupported;
  if (!semanticActionAvailable()) return ActionResult::Unavailable;
  const auto & scale = id == "angle" ? turn_ : scale_;
  std::optional<float> value;
  if (auto number = std::get_if<double>(&request.argument)) value = scale.snap(static_cast<float>(*number));
  else if (auto text = std::get_if<std::string>(&request.argument)) value = scale.read(*text);
  if (!value) return ActionResult::InvalidArgument;
  user(id == "angle" ? *value : angle_, id == "angle" ? second_ : *value);
  return ActionResult::Applied;
}

bool PolarPad::drawPicture(const ControlLook & look, int rows, int cols) {
  int cell_h = 0, cell_w = 0;
  if (!getPlane().cellPixelSize(cell_h, cell_w)) return false;
  const int width = cols * cell_w, height = rows * cell_h;
  const float unit = std::max(1.0f, static_cast<float>(getPlane().displayScale()));
  auto pixels = paintPicture(width, height, look.screen, [&](canvas::Context & ctx) {
    const float cx = static_cast<float>(width) / 2.0f, cy = static_cast<float>(height) / 2.0f, radius = std::min(cx, cy) - 5.0f * unit;
    auto at = [&](float angle, float distance) {
      const float a = angle * static_cast<float>(kPi) / 180.0f;
      return std::pair{cx + std::sin(a) * distance * radius, cy - std::cos(a) * distance * radius};
    };
    for (float ring : {1.0f, 0.5f}) arc(ctx, look.screen_ink, unit, cx, cy, radius * ring, 0.0, 2.0 * kPi, ring == 1.0f ? 0.7f : 0.3f);
    line(ctx, look.screen_ink, unit, cx, cy - radius, cx, cy + radius, 0.2f);
    line(ctx, look.screen_ink, unit, cx - radius, cy, cx + radius, cy, 0.2f);
    if (has_handle_ && spread_) {
      const double middle = (static_cast<double>(angle_) - 90.0) * kPi / 180.0, half = std::min(static_cast<double>(second_), 180.0) * kPi / 180.0;
      ctx.fillStyle = toCanvas(look.accent, 0.28f);
      ctx.beginPath();
      if (half < kPi) ctx.moveTo(cx, cy);
      ctx.arc(cx, cy, radius, middle - half, middle + half);
      ctx.closePath();
      ctx.fill();
    }
    for (auto & mark : marks_) {
      const auto [x, y] = at(mark.angle, mark.distance);
      const float strength = std::clamp(mark.strength, 0.0f, 1.0f);
      // One with a label is made large enough to read it on, where the disc is.
      const float dot = std::max(4.5f * unit, mark.label.empty() ? 0.0f : radius * 0.13f) * mark.size;
      disc(ctx, look.accent, x, y, dot + 3.0f * unit, 0.25f * strength);
      disc(ctx, look.accent, x, y, dot, 0.2f + 0.8f * strength);
      if (mark.label.empty()) continue;
      ctx.font.family = "sans-serif";
      ctx.font.weight = "bold";
      ctx.font.size = dot * 1.5f;
      ctx.textBaseline = canvas::TextBaseline::MIDDLE;
      ctx.textAlign = canvas::TextAlign::CENTER;
      ctx.fillStyle = toCanvas(strength > 0.35f ? look.screen : look.ink);
      ctx.fillText(mark.label, x, y);
    }
    disc(ctx, look.ink, cx, cy, 2.5f * unit);
    if (has_handle_) {
      const auto [x, y] = at(angle_, std::max(0.08f, scale_.fraction(second_)));
      disc(ctx, look.screen, x, y, 6.5f * unit);
      disc(ctx, focused_ && enabled() ? look.focus : look.accent, x, y, 5.0f * unit);
    }
  });
  if (pixels.empty()) return false;
  getPlane().drawImageAt(0, 0, pixels, width, height, 1);
  return true;
}

void PolarPad::render() {
  if (!hasPlane()) return;
  const auto [rows, cols] = getDim();
  if (rows <= 0 || cols <= 0) return;
  const ControlLook look(skin_, getPlane().getStyles(), enabled());
  setBgColor(look.screen);
  setFgColor(look.screen_ink);
  erase();
  fill();
  // Too small for a disc: only what it says. Enter still opens the form.
  if (rows >= 3 && cols >= 6 && drawPicture(look, rows, cols)) {
    invalidate();
    return;
  }
  const bool lit = focused_ && enabled();
  if (rows >= 3 && cols >= 6) {
    // The same disc in characters: the listener, and what lies round it to the nearest cell.
    const int plot = has_handle_ ? rows - 1 : rows;
    const float ry = static_cast<float>(plot - 1) / 2.0f, rx = std::min(static_cast<float>(cols - 1) / 2.0f, ry * 2.0f);
    auto put = [&](float angle, float distance, const std::string & text) {
      const float a = angle * static_cast<float>(kPi) / 180.0f;
      const int row = static_cast<int>(std::lround(ry - std::cos(a) * distance * ry)), col = static_cast<int>(std::lround(static_cast<float>(cols - 1) / 2.0f + std::sin(a) * distance * rx));
      if (row >= 0 && row < plot && col >= 0 && col < cols) putstr(row, col, text);
    };
    for (int i = 0; i < 16; i++) put(static_cast<float>(i) * 22.5f, 1.0f, "·");
    setFgColor(look.ink);
    put(0.0f, 0.0f, "○");
    for (auto & mark : marks_) {
      setFgColor(look.screen.blend(0.25f + 0.75f * std::clamp(mark.strength, 0.0f, 1.0f), look.accent));
      put(mark.angle, mark.distance, mark.label.empty() ? "•" : mark.label);
    }
    if (has_handle_) {
      setFgColor(lit ? look.focus : look.accent);
      put(angle_, scale_.fraction(second_), "●");
    }
  }
  if (has_handle_) {
    setFgColor(lit ? look.focus_ink : look.ink);
    setBgColor(lit ? look.focus : look.screen);
    const auto text = utf8::truncateToWidth(reading(), cols);
    putstr(rows - 1, (cols - utf8::displayWidth(text)) / 2, text);
  }
  invalidate();
}

}  // namespace cellui
