#include "CoveragePainter.h"

#include "scene/LinearPixel.h"
#include "raster/PathRasterizer.h"

#ifdef CELLUI_TEXT_PROVIDER
#include "text/TextProvider.h"
#endif

#include <algorithm>
#include <charconv>
#include <cmath>
#include <limits>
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

  bool solid() const { return stops_.empty(); }
  const Pixel & colour() const { return solid_; }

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
  const bool opaque = shade.solid() && shade.colour()[3] >= 1.0f;
  for (int y = 0; y < mask.height; y++) {
    const float * coverage = mask.coverage.data() + static_cast<size_t>(y) * static_cast<size_t>(mask.width);
    float * out = pixelAt(target, mask.left, mask.top + y);
    for (int x = 0; x < mask.width; x++, out += 4) {
      const float c = coverage[x];
      if (c <= 0) continue;
      if (opaque && c >= 1.0f) std::copy_n(shade.colour().data(), 4, out);
      else over(out, shade.solid() ? shade.colour() : shade.at(mask.left + x, mask.top + y), c);
    }
  }
}

// An outline of few points can span much of the target and cover little of it (a long slanted line): a band of rows at a
// time, its masks stay near it. One of many points is done whole, its edges looked at once.
void layOutline(const std::vector<raster::Contour> & outline, const Shade & shade, const LinearTarget & target) {
  constexpr size_t kFewPoints = 32;
  constexpr int kBandRows = 16;
  size_t points = 0;
  double top = std::numeric_limits<double>::infinity(), bottom = -top;
  for (const raster::Contour & c : outline) {
    points += c.points.size();
    for (const raster::Point & p : c.points) top = std::min(top, p.y), bottom = std::max(bottom, p.y);
  }
  if (points > kFewPoints) return lay(raster::rasterize(outline, target.width, target.height), shade, target);
  const int from = static_cast<int>(std::clamp(std::floor(top), 0.0, static_cast<double>(target.height)));
  const int to = static_cast<int>(std::clamp(std::ceil(bottom), 0.0, static_cast<double>(target.height)));
  for (int y = from; y < to; y += kBandRows) lay(raster::rasterize(outline, target.width, target.height, y, std::min(y + kBandRows, to)), shade, target);
}

// A rectangle's coverage is the product of what each axis covers, so it needs no mask, and an opaque one is a fill.
void paintRect(const FillRect & r, double scale, const LinearTarget & target) {
  double x0 = r.x * scale, y0 = r.y * scale, x1 = (r.x + r.width) * scale, y1 = (r.y + r.height) * scale;
  if (!std::isfinite(x0) || !std::isfinite(y0) || !std::isfinite(x1) || !std::isfinite(y1)) return;
  if (x1 < x0) std::swap(x0, x1);
  if (y1 < y0) std::swap(y0, y1);
  x0 = std::clamp(x0, 0.0, static_cast<double>(target.width)), x1 = std::clamp(x1, 0.0, static_cast<double>(target.width));
  y0 = std::clamp(y0, 0.0, static_cast<double>(target.height)), y1 = std::clamp(y1, 0.0, static_cast<double>(target.height));
  if (!(x1 > x0 && y1 > y0)) return;
  const Shade shade(r.paint, scale);
  const bool opaque = shade.solid() && shade.colour()[3] >= 1.0f;
  const int left = static_cast<int>(x0), right = static_cast<int>(std::ceil(x1));
  const int top = static_cast<int>(y0), bottom = static_cast<int>(std::ceil(y1));
  auto covered = [](int i, double from, double to) {
    return static_cast<float>(std::min<double>(i + 1, to) - std::max<double>(i, from));
  };
  const int whole_left = static_cast<int>(std::ceil(x0)), whole_right = static_cast<int>(x1);
  for (int y = top; y < bottom; y++) {
    const float tall = covered(y, y0, y1);
    float * out = pixelAt(target, left, y);
    for (int x = left; x < right; x++, out += 4) {
      if (opaque && tall >= 1.0f && x == whole_left && whole_right > whole_left) {
        for (; x < whole_right; x++, out += 4) std::copy_n(shade.colour().data(), 4, out);
        if (x >= right) break;
      }
      over(out, shade.solid() ? shade.colour() : shade.at(x, y), tall * covered(x, x0, x1));
    }
  }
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
  if (d.erase) {
    const raster::Mask mask = raster::rasterize(path.contours(), target.width, target.height);
    for (int y = 0; y < mask.height; y++) {
      float * out = pixelAt(target, mask.left, mask.top + y);
      for (int x = 0; x < mask.width; x++, out += 4) {
        const float keep = 1.0f - std::clamp(mask.coverage[static_cast<size_t>(y) * static_cast<size_t>(mask.width) + static_cast<size_t>(x)], 0.0f, 1.0f);
        for (int k = 0; k < 4; k++) out[k] *= keep;
      }
    }
    return;
  }
  const Shade shade(d.paint, scale);
  if (d.strokeWidth) layOutline(raster::strokeOutline(path, *d.strokeWidth * scale), shade, target);
  else layOutline(path.contours(), shade, target);
}

#ifdef CELLUI_TEXT_PROVIDER

// One provider for each thread that paints text, on one reading of the font configuration.
text::TextProvider * provider() {
  thread_local const std::unique_ptr<text::TextProvider> mine = text::makeTextProvider(text::sharedFontSetup());
  return mine.get();
}

int weightOf(const std::string & weight) {
  if (weight == "bold") return 700;
  int value = 400;
  const auto [end, error] = std::from_chars(weight.data(), weight.data() + weight.size(), value);
  return error == std::errc() ? std::clamp(value, 100, 900) : 400;
}

bool canPaintText(const FillText &) { return provider() != nullptr; }

bool paintText(const FillText & t, double scale, const LinearTarget & target) {
  if (!canPaintText(t)) return false;
  text::TextProvider * fonts = provider();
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

bool canPaintText(const FillText &) { return false; }
bool paintText(const FillText &, double, const LinearTarget &) { return false; }

#endif

}  // namespace

bool canPaint(const Command & command) {
  if (const auto * t = std::get_if<FillText>(&command)) return canPaintText(*t);
  return std::holds_alternative<FillRect>(command) || std::holds_alternative<DrawPath>(command);
}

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
