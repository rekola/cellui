#include <cellui/Dial.h>

#include <cellui/Graphics.h>

#include <algorithm>
#include <cmath>

namespace cellui {

namespace dial_image {

namespace {

constexpr double kPi = 3.14159265358979323846;
// The ring is open this far either side of straight down, where the letter sits.
constexpr double kGapHalfAngle = 35.0 * kPi / 180.0;
constexpr float kRingPixels = 4.0f;
constexpr float kOutlinePixels = 2.0f;

// The old dial explicitly mapped its colours to sRGB bytes before drawing
// into an SDR surface. Retain that intent, even for an HDR theme.
Color sdrColor(const Color & color) {
  const auto rgb = color.toSrgb8();
  return Color(rgb[0], rgb[1], rgb[2]);
}

}  // namespace

std::shared_ptr<const Graphics> record(const DialReading & reading, const DialLook & look, unsigned width, unsigned height, float scale) {
  graphics::Context ctx(width, height);
  const Color background = sdrColor(look.background), foreground = sdrColor(look.foreground);
  const float alpha = reading.editing ? 0.3f : 1.0f;
  const float w = static_cast<float>(width), h = static_cast<float>(height);
  ctx.fillStyle = background;
  ctx.fillRect(0, 0, w, h);

  const float ring = kRingPixels * std::max(1.0f, std::round(scale));
  const float outline = kOutlinePixels * std::max(1.0f, std::round(scale));
  const float cx = w / 2.0f, cy = h / 2.0f;
  // The dial fills the smaller side less a pixel of margin.
  const float outer = std::max(ring, std::min(w, h) / 2.0f - 3.0f * std::max(1.0f, std::round(scale)));
  const float radius = outer - ring / 2.0f;  // the ring's centre line

  // The ring: canvas angles run clockwise from the right, so straight down is pi/2.
  // While typing, the dial is dimmed under what is typed (a text plane over the picture, drawn by Dial).
  const double start = kPi / 2.0 + kGapHalfAngle;
  const double sweep = 2.0 * kPi - 2.0 * kGapHalfAngle;
  ctx.strokeStyle = graphics::Ink{foreground, alpha};
  ctx.lineWidth = ring;
  ctx.beginPath();
  ctx.arc(cx, cy, radius, start, start + sweep);
  ctx.stroke();

  // The pointer, in a notch of background cut out of the ring so that it stays
  // apart from it: the outline, then the line itself, flush with the ring's outer edge.
  const double angle = start + sweep * std::clamp(reading.fraction, 0.0f, 1.0f);
  const float dx = static_cast<float>(std::cos(angle)), dy = static_cast<float>(std::sin(angle));
  ctx.strokeStyle = graphics::Ink{background, alpha};
  ctx.lineWidth = ring + 2.0f * outline;
  ctx.beginPath();
  ctx.moveTo(cx, cy);
  ctx.lineTo(cx + dx * (outer + outline), cy + dy * (outer + outline));
  ctx.stroke();
  ctx.strokeStyle = graphics::Ink{foreground, alpha};
  ctx.lineWidth = ring;
  ctx.beginPath();
  ctx.moveTo(cx, cy);
  ctx.lineTo(cx + dx * outer, cy + dy * outer);
  ctx.stroke();

  // The letter, in the gap at the bottom.
  if (!reading.letter.empty()) {
    ctx.fillStyle = graphics::Ink{foreground, alpha};
    ctx.font.family = "sans-serif";
    ctx.font.weight = "bold";
    ctx.font.size = std::max(6.0f, radius * 0.6f);
    ctx.textBaseline = graphics::TextBaseline::MIDDLE;
    ctx.textAlign = graphics::TextAlign::CENTER;
    ctx.fillText(reading.letter, cx, cy + radius);
  }

  return std::move(ctx).finish(graphics::ColorRange::SDR);
}

}  // namespace dial_image

}  // namespace cellui
