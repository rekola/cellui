#include <cellui/SpinnerWheel.h>

#include <cellui/StyleProvider.h>
#include <cellui/TextStyle.h>
#include <cellui/Utf8.h>

#include <algorithm>
#include <cmath>

namespace cellui {

namespace {

constexpr float kSlideSeconds = 0.16f;

// Ivory on a dark theme, ebony on a light one; the rim darkens (`turned`) towards the sides as the surface turns away.
struct Palette {
  Color face, turned, lit, ink, wrong;
};

Palette paletteFor(const StyleProvider & styles) {
  const bool light = styles.theme.surface_base.luminance() > styles.theme.text_primary.luminance();
  if (light) return {Color("#3a332c"), Color("#5f554a"), Color("#17130f"), Color("#f1ead6"), Color(0xff, 0x8a, 0x80)};
  return {Color("#f4eed8"), Color("#b8ad8c"), Color("#fffaf0"), Color("#3b3325"), Color(0xb0, 0x20, 0x20)};
}

int widestOf(const SpinnerItems & items) {
  if (items.widest >= 0) return std::max(1, items.widest);
  int widest = 1;
  for (int i = 0; i < items.count; i++) widest = std::max(widest, utf8::displayWidth(items.text(i)));
  return widest;
}

// The item `offset` places from `chosen`, or -1 where there is none (past an end of a wheel that does not wrap, or fewer items
// than places).
int itemAt(const SpinnerItems & items, int chosen, int offset) {
  const int n = items.count;
  if (n <= 0) return -1;
  if (!items.wrap) {
    const int k = chosen + offset;
    return k >= 0 && k < n ? k : -1;
  }
  if (n <= std::min(std::abs(offset), 2) * 2) return -1;
  return ((chosen + offset) % n + n) % n;
}

}  // namespace

SpinnerWheel::Slots SpinnerWheel::slots(const SpinnerItems & items, int width) const {
  if (form_ == Form::COMPACT) return {1, std::max(1, width - 2), 0, 1};  // the one slot is the whole rim
  const int widest = widestOf(items);
  const int arrow = 2;
  const int inner = std::max(1, width - 2 * arrow);
  const int slot = std::clamp(widest + 2, 3, std::max(3, inner));
  const int sides = std::min(2, std::max(0, (inner / slot - 1) / 2));
  const int shown = 2 * sides + 1;
  return {arrow, slot, sides, arrow + (inner - shown * slot) / 2};
}

int SpinnerWheel::preferredWidth(const SpinnerItems & items) const {
  return 2 * slots(items, 0).arrow + widestOf(items) + 2;
}

SpinnerWheel::Where SpinnerWheel::hitAt(const SpinnerItems & items, int width, int col) const {
  const Slots s = slots(items, width);
  if (col < 0 || col >= width) return {};
  if (col < s.arrow) return {Hit::PREVIOUS, 0};
  if (col >= width - s.arrow) return {Hit::NEXT, 0};
  if (col >= s.first && col < s.first + (2 * s.sides + 1) * s.slot) return {Hit::ITEM, (col - s.first) / s.slot - s.sides};
  return {};
}

void SpinnerWheel::turn(const SpinnerItems & items, int from, int to) {
  if (!animated_ || form_ == Form::COMPACT || items.count <= 0 || from == to) return;
  const int n = items.count;
  int d = items.wrap ? ((to - from) % n + n) % n : to - from;
  if (items.wrap && d > n / 2) d -= n;
  from_ = static_cast<float>(std::clamp(d, -2, 2));
  start_ = std::chrono::steady_clock::now();
  active_ = true;
}

void SpinnerWheel::draw(Plane & plane, int y, int x, int width, const SpinnerItems & items, int chosen, bool focused, bool bad, const Typed * typed) {
  const Palette look = paletteFor(plane.getStyles());
  const Color &ivory = look.face, &turned = look.turned, &lit = look.lit, &ink = look.ink;
  const Slots w = slots(items, width);
  const bool wide = form_ == Form::WIDE;
  const int shown = 2 * w.sides + 1;
  // The slide: eased out over a moment, in whole cells.
  float shift = 0;
  if (active_) {
    const float t = std::chrono::duration<float>(std::chrono::steady_clock::now() - start_).count() / kSlideSeconds;
    if (t >= 1) active_ = false;
    else shift = from_ * (1 - t) * (1 - t);
  }
  const int cells = static_cast<int>(std::lround(shift * static_cast<float>(w.slot)));
  auto shade = [&](int distance) { return (focused && distance == 0 ? lit : ivory).blend(0.28f * static_cast<float>(distance), turned); };
  const int hi = width - w.arrow;  // the rim between the arrows
  plane.clearFrosted();
  plane.setFgColor(ink.blend(0.4f, turned));
  plane.setBgColor(turned.blend(0.5f, ivory));
  plane.putstr(y, x, std::string(static_cast<size_t>(width), ' '));
  const TextStyle arrow{TextFont::PROPORTIONAL, TextOverflow::CLIP, kPlainFace, TextAlign::CENTER};
  plane.putText(y, x, w.arrow, wide ? "◁" : "◂", arrow);
  plane.putText(y, x + width - w.arrow, w.arrow, wide ? "▷" : "▸", arrow);
  // One slot more either side while it slides, cut off at the arrows. A compact wheel's one slot spans its whole rim.
  for (int i = -1; i <= shown; i++) {
    const int offset = i - w.sides, distance = std::abs(offset);
    const int left = wide ? w.first + i * w.slot + cells : w.arrow, right = wide ? left + w.slot : hi;
    const int from = std::max(left, w.arrow), to = std::min(right, hi);
    if (to <= from) continue;
    if (i < 0 || i >= shown) {
      if (cells == 0) continue;
    }
    if (!wide && offset != 0) continue;
    const bool typing = typed && offset == 0 && cells == 0;
    Color background = shade(std::min(distance, 2));
    Color foreground = bad && distance == 0 ? look.wrong : ink.blend(distance == 0 ? 0.0f : distance == 1 ? 0.45f : 0.7f, background);
    if (typing) {
      background = typed->bg;
      foreground = typed->fg;
    }
    plane.setBgColor(background);
    plane.setFgColor(foreground);
    plane.putstr(y, x + from, std::string(static_cast<size_t>(to - from), ' '));
    const int item = itemAt(items, chosen, offset);
    if (item < 0 && !typing) continue;  // fewer items than slots: the rest stays bare
    TextFace face = distance == 0 ? kBoldFace : kPlainFace;
    if (distance == 0 && wide) face.zoom = 30;
    // A slot cut off at an arrow keeps its text against the cut-off side.
    const TextAlign align = (to - from == w.slot || !wide) ? TextAlign::CENTER : from > left ? TextAlign::RIGHT : TextAlign::LEFT;
    plane.putText(y, x + from, to - from, typing ? typed->text : items.text(item), TextStyle{TextFont::PROPORTIONAL, TextOverflow::CLIP, face, align});
  }
}

}  // namespace cellui
