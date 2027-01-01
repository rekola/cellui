#include "CoveragePainter.h"

#include "scene/LinearPixel.h"
#include "raster/PathRasterizer.h"

#ifdef CELLUI_TEXT_PROVIDER
#include "ApplicationFontRegistry.h"
#include "FontSpans.h"
#include "text/TextProvider.h"
#endif

#include <algorithm>
#include <charconv>
#include <cmath>
#include <vector>

namespace cellui::graphics {

namespace {

Pixel premultiplied(const Ink & ink) {
  const float a = std::isfinite(ink.alpha) ? std::clamp(ink.alpha, 0.0f, 1.0f) : 0.0f;
  return {ink.color.r() * a, ink.color.g() * a, ink.color.b() * a, a};
}

// A paint as a colour for each pixel. A gradient is interpolated in premultiplied light, so that a clear stop lends no
// colour; one without length or stops paints nothing.
class Shade {
 public:
  Shade(const Paint & paint, double scale) {
    if (const auto * ink = std::get_if<Ink>(&paint)) {
      solid_ = premultiplied(*ink);
      return;
    }
    const auto & g = std::get<LinearGradient>(paint);
    x0_ = g.x0 * scale, y0_ = g.y0 * scale;
    const double dx = g.x1 * scale - x0_, dy = g.y1 * scale - y0_, length = dx * dx + dy * dy;
    if (!std::isfinite(x0_) || !std::isfinite(y0_) || !std::isfinite(length) || !(length > 0)) return;
    ux_ = dx / length, uy_ = dy / length;
    for (const Stop & s : g.stops)
      if (std::isfinite(s.offset)) stops_.push_back({std::clamp(s.offset, 0.0f, 1.0f), premultiplied(s.ink)});
    std::stable_sort(stops_.begin(), stops_.end(), [](const At & a, const At & b) { return a.offset < b.offset; });
  }

  // At the centre of pixel (x, y).
  Pixel at(int x, int y) const {
    if (stops_.empty()) return solid_;
    const double t = (x + 0.5 - x0_) * ux_ + (y + 0.5 - y0_) * uy_;
    const auto after = std::upper_bound(stops_.begin(), stops_.end(), t, [](double v, const At & s) { return v < s.offset; });
    if (after == stops_.begin()) return after->colour;
    if (after == stops_.end()) return stops_.back().colour;
    const auto before = after - 1;
    const float f = static_cast<float>((t - before->offset) / (after->offset - before->offset));
    Pixel out;
    for (size_t c = 0; c < 4; c++) out[c] = std::lerp(before->colour[c], after->colour[c], f);
    return out;
  }

 private:
  struct At {
    float offset;
    Pixel colour;
  };
  Pixel solid_{};
  std::vector<At> stops_;
  double x0_ = 0, y0_ = 0, ux_ = 0, uy_ = 0;
};

float * pixelAt(const LinearTarget & target, int x, int y) {
  return target.pixels + (static_cast<size_t>(y) * static_cast<size_t>(target.width) + static_cast<size_t>(x)) * 4;
}

void lay(const raster::Mask & mask, const Shade & shade, const LinearTarget & target) {
  for (int y = 0; y < mask.height; y++)
    for (int x = 0; x < mask.width; x++) {
      const float coverage = mask.coverage[static_cast<size_t>(y) * static_cast<size_t>(mask.width) + static_cast<size_t>(x)];
      if (coverage <= 0) continue;
      const int tx = mask.left + x, ty = mask.top + y;
      over(pixelAt(target, tx, ty), shade.at(tx, ty), coverage);
    }
}

void paintRect(const FillRect & r, double scale, const LinearTarget & target) {
  const double x = r.x * scale, y = r.y * scale, right = (r.x + r.width) * scale, bottom = (r.y + r.height) * scale;
  if (!std::isfinite(x) || !std::isfinite(y) || !std::isfinite(right) || !std::isfinite(bottom)) return;
  raster::Path path;
  path.moveTo(x, y);
  path.lineTo(right, y);
  path.lineTo(right, bottom);
  path.lineTo(x, bottom);
  path.close();
  lay(raster::rasterize(path.contours(), target.width, target.height), Shade(r.paint, scale), target);
}

void paintPath(const DrawPath & d, double scale, const LinearTarget & target) {
  raster::Path path;
  for (const PathElement & part : d.path) {
    if (const auto * move = std::get_if<MoveTo>(&part)) path.moveTo(move->x * scale, move->y * scale);
    else if (const auto * line = std::get_if<LineTo>(&part)) path.lineTo(line->x * scale, line->y * scale);
    else if (const auto * a = std::get_if<Arc>(&part))
      path.arc(a->x * scale, a->y * scale, a->radius * scale, a->from, a->to, a->anticlockwise);
    else path.close();
  }
  const Shade shade(d.paint, scale);
  if (d.strokeWidth)
    lay(raster::rasterize(raster::strokeOutline(path, *d.strokeWidth * scale), target.width, target.height), shade, target);
  else
    lay(raster::rasterize(path.contours(), target.width, target.height), shade, target);
}

#ifdef CELLUI_TEXT_PROVIDER

// One provider for each thread that paints text, on one reading of the font configuration.
text::TextProvider * provider() {
  static const std::shared_ptr<const text::FontSetup> fonts = text::loadFontSetup();
  thread_local const std::unique_ptr<text::TextProvider> mine = text::makeTextProvider(fonts);
  return mine.get();
}

int weightOf(const std::string & weight) {
  if (weight == "bold") return 700;
  int value = 400;
  const auto [end, error] = std::from_chars(weight.data(), weight.data() + weight.size(), value);
  return error == std::errc() ? std::clamp(value, 100, 900) : 400;
}

bool paintText(const FillText & t, double scale, const LinearTarget & target) {
  if (usesApplicationFont(t.text)) return false;
  text::TextProvider * fonts = provider();
  if (!fonts) return false;
  text::Font font;
  font.family = t.font.family;
  font.pixels = static_cast<double>(t.font.size) * scale;
  font.weight = weightOf(t.font.weight);
  double x = t.x * scale, y = t.y * scale;
  if (!std::isfinite(x) || !std::isfinite(y) || !std::isfinite(font.pixels) || !(font.pixels > 0)) return true;
  const text::Shaped line = fonts->shape(t.text, font);
  if (t.clampedAnchor) {
    x = std::clamp(x - *t.clampedAnchor * line.advance, 0.0, std::max(0.0, target.width - line.advance));
  } else if (t.align == TextAlign::CENTER) {
    x -= line.advance / 2.0;
  }
  if (t.baseline == TextBaseline::MIDDLE) y += (line.ascent - line.descent) / 2.0;

  const text::Coverage c = fonts->draw(line, x, y);
  const Shade shade(t.paint, scale);
  for (int row = std::max(0, -c.top); row < c.height && c.top + row < target.height; row++)
    for (int col = std::max(0, -c.left); col < c.width && c.left + col < target.width; col++) {
      const auto i = static_cast<size_t>(row) * static_cast<size_t>(c.width) + static_cast<size_t>(col);
      const int tx = c.left + col, ty = c.top + row;
      const Pixel ink = shade.at(tx, ty);
      if (c.mask[i]) over(pixelAt(target, tx, ty), ink, static_cast<float>(c.mask[i]) / 255.0f);
      if (c.colour.empty() || !c.colour[i * 4 + 3]) continue;
      // A colour glyph keeps its own colours, and takes the paint's alpha.
      const uint8_t * p = &c.colour[i * 4];
      const float a = static_cast<float>(p[3]) / 255.0f;
      auto straight = [&](int v) { return std::min(255, static_cast<int>(std::lround(static_cast<float>(v) / a))); };
      const Color own(straight(p[0]), straight(p[1]), straight(p[2]));
      over(pixelAt(target, tx, ty), {own.r() * a, own.g() * a, own.b() * a, a}, ink[3]);
    }
  return true;
}

#else

bool paintText(const FillText &, double, const LinearTarget &) { return false; }

#endif

}  // namespace

bool paintCommand(const Command & command, double scale, const LinearTarget & target) {
  if (const auto * rect = std::get_if<FillRect>(&command)) {
    paintRect(*rect, scale, target);
  } else if (const auto * path = std::get_if<DrawPath>(&command)) {
    paintPath(*path, scale, target);
  } else if (const auto * t = std::get_if<FillText>(&command)) {
    return paintText(*t, scale, target);
  } else {
    return false;
  }
  return true;
}

}  // namespace cellui::graphics
