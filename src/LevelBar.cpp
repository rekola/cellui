#include <cellui/LevelBar.h>

#include <cellui/InputEvents.h>
#include <cellui/Utf8.h>

#include "ControlDrawing.h"

#include <algorithm>
#include <cmath>

namespace cellui {

LevelBar::LevelBar(ChildOf parent, std::string caption, bool from_right) : Widget(parent), caption_(std::move(caption)), from_right_(from_right) { init(); }
LevelBar::LevelBar(Plane & parent, std::string caption, bool from_right) : Widget(parent), caption_(std::move(caption)), from_right_(from_right) { init(); }

void LevelBar::init() {
  handle<StylesChanged>([this](const StylesChanged &, EventContext &) {
    render();
    return Handled::no;
  });
}

void LevelBar::setLevel(float level, std::string text) {
  level = level > 0.0f ? std::min(level, 1.0f) : 0.0f;
  const auto eighths = static_cast<float>(std::max(1, getDim().second) * 8);
  const bool same = std::lround(level * eighths) == std::lround(level_ * eighths) && text == text_;
  level_ = level;
  if (same) return;
  text_ = std::move(text);
  semanticsChanged(SemanticChange::Value);
  render();
}

void LevelBar::setSkin(ControlSkin skin) {
  skin_ = std::move(skin);
  render();
}

SemanticInfo LevelBar::semantics() const {
  auto info = semanticInfo(Role::Status, caption_);
  info.value = text_;
  return info;
}

void LevelBar::render() {
  if (!hasPlane()) return;
  const auto [rows, cols] = getDim();
  if (rows <= 0 || cols <= 0) return;
  const ControlLook look(skin_, getPlane().getStyles(), enabled());
  setBgColor(look.background);
  setFgColor(look.quiet);
  erase();
  fill();
  const int name = std::min(cols / 3, utf8::displayWidth(caption_)), reading = std::min(cols / 3, 9);
  putstr(0, 0, utf8::truncateToWidth(caption_, name));
  control_drawing::drawSpan(getPlane(), 0, name + 1, cols - name - reading - 2, from_right_ ? 1.0f - level_ : 0.0f, from_right_ ? 1.0f : level_, look.accent, look.track);
  setBgColor(look.background);
  setFgColor(look.ink);
  putstr(0, cols - reading, utf8::truncateToWidth(text_, reading));
  invalidate();
}

}  // namespace cellui
