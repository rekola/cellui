#include <cellui/Fader.h>

#include "ControlDrawing.h"

#include <algorithm>
#include <cmath>

namespace cellui {

std::pair<int, int> Fader::line() const {
  const auto [rows, cols] = getDim();
  if (way_ == Way::UPRIGHT) return {1, std::max(0, rows - 2)};
  const int name = std::min(cols / 3, 10), reading = std::min(cols / 3, 9);
  return {name + 1, std::max(0, cols - name - reading - 2)};
}

void Fader::setLevel(float level) {
  const auto steps = static_cast<float>(std::max(1, line().second) * 8);
  if (std::lround(level * steps) == std::lround(level_ * steps)) return;
  level_ = level;
  render();
}

float Fader::dragPerRow() const { return way_ == Way::UPRIGHT ? 1.0f / static_cast<float>(std::max(1, line().second)) : 0.12f; }

std::optional<float> Fader::fractionAt(float x, float y) const {
  const auto [from, length] = line();
  if (length <= 0) return std::nullopt;
  const float along = (way_ == Way::UPRIGHT ? static_cast<float>(from + length) - y : x - static_cast<float>(from)) / static_cast<float>(length);
  // A press on the name or the reading is only a press.
  if (!turning() && (along < -0.05f || along > 1.05f)) return std::nullopt;
  return std::clamp(along, 0.0f, 1.0f);
}

// The line, its ticks, the level beside it and the handle, to the pixel.
bool Fader::drawPicture(const ControlLook & look, int from, int length) {
  int cell_h = 0, cell_w = 0;
  if (!getPlane().cellPixelSize(cell_h, cell_w)) return false;
  const int cols = getDim().second, width = cols * cell_w, height = length * cell_h;
  auto pixel = [height](float at) { return static_cast<int>(std::lround(std::clamp(at, 0.0f, 1.0f) * static_cast<float>(height))); };
  const int filled = pixel(fraction()), level = level_ < 0.0f ? -1 : pixel(level_);
  control_drawing::PictureHash hash;
  hash.add(static_cast<uint64_t>(filled)).add(static_cast<uint64_t>(level + 1)).add(static_cast<uint64_t>(cols)).add(static_cast<uint64_t>(length)).add(look.ticks ? 1u : 0u);
  for (const Color & color : {look.background, look.ink, look.quiet, look.accent, look.track, look.pointer}) hash.add(color);
  bool drawn = true;
  getPlane().drawSharedImageAt(from, 0, ImageKey{"fader", hash.value()}, width, height, [&] {
    auto pixels = control_drawing::paintPicture(width, height, look.background, [&](canvas::Context & ctx) {
      const auto cell = static_cast<float>(cell_w), high = static_cast<float>(height);
      auto box = [&](const Color & color, float x, float top, float w, float h) {
        ctx.fillStyle = control_drawing::toCanvas(color);
        ctx.fillRect(x, top, w, h);
      };
      const float middle = std::floor(static_cast<float>(width) / 2.0f), line = std::max(3.0f, cell * 0.8f);
      if (look.ticks) {
        for (int i = 0; i <= 10; i++) box(look.quiet, middle - cell * 1.5f, std::round((high - 1.0f) * static_cast<float>(i) / 10.0f), cell * 0.7f, 1.0f);
      }
      const auto fill = static_cast<float>(filled);
      box(look.track, middle - line / 2.0f, 0.0f, line, high);
      box(look.accent, middle - line / 2.0f, high - fill, line, fill);
      if (level >= 0) {
        const float x = middle + cell * 1.6f, w = std::max(2.0f, cell * 0.4f);
        box(look.track, x, 0.0f, w, high);
        box(look.ink, x, high - static_cast<float>(level), w, static_cast<float>(level));
      }
      const float thick = std::min(high, std::max(5.0f, static_cast<float>(cell_h) * 0.55f)), wide = std::min(static_cast<float>(width), cell * 3.4f);
      const float top = std::clamp(high - fill - thick / 2.0f, 0.0f, high - thick);
      box(look.pointer, middle - wide / 2.0f, top, wide, thick);
      box(look.background, middle - wide / 2.0f, std::round(top + thick / 2.0f), wide, 1.0f);
    });
    drawn = !pixels.empty();
    return pixels;
  });
  return drawn;
}

void Fader::draw(const ControlLook & look) {
  const auto [rows, cols] = getDim();
  const auto [from, length] = line();
  const float at = fraction(), origin = scale().originFraction();
  if (way_ == Way::LYING) {
    drawCaption(look, 0, 0, from - 1, true);
    control_drawing::drawSpan(getPlane(), 0, from, length, origin, at, look.accent, look.track);
    setBgColor(look.background);
    drawReading(look, 0, from + length + 1, cols - from - length - 1, true);
    return;
  }
  drawCaption(look, 0, 0, cols);
  if (length > 0 && !drawPicture(look, from, length)) {
    static constexpr const char * kEighths[] = {" ", "▁", "▂", "▃", "▄", "▅", "▆", "▇", " "};
    const int col = std::max(0, cols / 2 - 1);
    const int fill = static_cast<int>(std::lround(at * static_cast<float>(length * 8)));
    const int level = level_ < 0.0f ? 0 : static_cast<int>(std::lround(std::min(level_, 1.0f) * static_cast<float>(length * 8)));
    for (int i = 0; i < length; i++) {
      const int row = from + length - 1 - i;
      const char * part = kEighths[std::clamp(fill - i * 8, 0, 8)];
      setBgColor(fill >= (i + 1) * 8 ? look.accent : look.track); // a full cell is its background: no seams between glyphs
      setFgColor(look.accent);
      putstr(row, col, part);
      if (col + 1 < cols) putstr(row, col + 1, part);
      if (level_ < 0.0f || col + 3 >= cols) continue;
      setBgColor(level >= (i + 1) * 8 ? look.ink : look.track);
      setFgColor(look.ink);
      putstr(row, col + 3, kEighths[std::clamp(level - i * 8, 0, 8)]);
    }
    if (look.ticks && col > 0) {
      setBgColor(look.background);
      setFgColor(look.quiet);
      for (int i = 0; i < length; i++) putstr(from + i, col - 1, i % 2 == 0 ? "╴" : " ");
    }
    // The handle, over the line's top.
    setBgColor(look.pointer);
    setFgColor(look.background);
    const int handle = from + length - 1 - std::clamp((fill - 1) / 8, 0, length - 1);
    const int first = std::max(0, col - 1);
    putstr(handle, first, std::string(static_cast<size_t>(std::min(4, cols - first)), ' '));
    setBgColor(look.background);
  }
  if (rows > 1) drawReading(look, rows - 1, 0, cols);
}

}  // namespace cellui
