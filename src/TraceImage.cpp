#include <cellui/StageStats.h>
#include <cellui/TraceImage.h>

#include <canvas/Context.h>
#include "NativeContext.h"

#include <algorithm>
#include <array>
#include <cmath>

namespace cellui {

namespace trace_image {

namespace {

// A colour as canvas takes it from a linear Rec.2020 context: the components as they are.
canvas::Color toCanvas(const Color & c, float alpha = 1.0f) { return canvas::Color(c.r(), c.g(), c.b(), alpha); }

}  // namespace

std::vector<float> resample(std::span<const float> values, size_t count, std::optional<std::pair<float, float>> range) {
  std::vector<float> finite;
  finite.reserve(values.size());
  for (float v : values) {
    if (std::isfinite(v)) finite.push_back(v);
  }
  std::vector<float> out;
  if (finite.empty() || count == 0) return out;
  auto [lo, hi] = std::minmax_element(finite.begin(), finite.end());
  const float low = range ? range->first : *lo, span = range ? range->second - range->first : *hi - *lo;
  out.reserve(count);
  for (size_t i = 0; i < count; i++) {
    // The position in the series of point i: the first point is the first
    // value and the last point the last.
    double at = count == 1 ? 0.0 : static_cast<double>(i) * static_cast<double>(finite.size() - 1) / static_cast<double>(count - 1);
    size_t k = static_cast<size_t>(at);
    double t = at - static_cast<double>(k);
    float v = k + 1 < finite.size() ? static_cast<float>(finite[k] * (1.0 - t) + finite[k + 1] * t) : finite[k];
    out.push_back(span > 0.0f ? std::clamp((v - low) / span, 0.0f, 1.0f) : 0.5f);
  }
  return out;
}

namespace {

// The finite values of a trace with where each is (along x, in the series' own unit), its light and whether its stretch is broken.
struct Points {
  std::vector<double> x;
  std::vector<float> v, light;
  std::vector<uint8_t> broken;
};

bool atIsUsable(std::span<const float> values, const TraceLook & look) {
  if (look.at.size() != values.size() || values.empty()) return false;
  double before = look.at[0];
  for (double a : look.at) {
    if (!std::isfinite(a) || a < before) return false;
    before = a;
  }
  return true;
}

Points pointsOf(std::span<const float> values, const TraceLook & look) {
  Points p;
  const bool at = atIsUsable(values, look), lit = look.light.size() == values.size(), marked = look.broken.size() == values.size();
  uint8_t carried = 0;  // a broken stretch whose end value is left out is the stretch to the next value that is kept
  for (size_t i = 0; i < values.size(); i++) {
    if (marked && i > 0 && look.broken[i]) carried = 1;
    if (!std::isfinite(values[i])) continue;
    p.x.push_back(at ? look.at[i] : static_cast<double>(i));
    p.v.push_back(values[i]);
    p.light.push_back(lit && std::isfinite(look.light[i]) ? std::clamp(look.light[i], 0.0f, 1.0f) : 0.0f);
    p.broken.push_back(p.x.size() > 1 ? carried : 0);
    carried = 0;
  }
  return p;
}

}  // namespace

Samples sampleTrace(std::span<const float> values, const TraceLook & look, size_t count) {
  Samples out;
  // Every column has an entry, whether the line is there or not.
  out.level.assign(count, 0.5f);
  out.light.assign(count, 0.0f);
  out.present.assign(count, 0);
  out.dashed.assign(count, 0);
  if (!look.timed()) {
    const std::vector<float> levels = resample(values, count, look.range);
    if (levels.empty()) return out;
    out.level = levels;
    out.light = resampleLight(look, values.size(), count);
    out.present.assign(count, 1);
    return out;
  }
  const Points p = pointsOf(values, look);
  if (p.v.empty() || count == 0) return out;
  const auto [lo_it, hi_it] = std::minmax_element(p.v.begin(), p.v.end());
  const float low = look.range ? look.range->first : *lo_it, span = look.range ? look.range->second - look.range->first : *hi_it - *lo_it;
  double left = p.x.front(), right = p.x.back();
  if (look.domain && std::isfinite(look.domain->first) && std::isfinite(look.domain->second) && look.domain->second > look.domain->first) {
    left = look.domain->first;
    right = look.domain->second;
  }
  // A box whose x is no wider than a point (one value, or all at one time) is the points as they come, evenly.
  const bool flat = !(right > left);
  size_t k = 0;  // the value at or before the column
  for (size_t c = 0; c < count; c++) {
    double x = flat ? p.x.front() : count == 1 ? left : left + (right - left) * static_cast<double>(c) / static_cast<double>(count - 1);
    // The line is where there are values; half a column of slack, so the ends of the domain are on the line.
    const double slack = flat || count == 1 ? 0.0 : (right - left) / static_cast<double>(count - 1) * 1e-6;
    if (x < p.x.front() - slack || x > p.x.back() + slack) continue;
    while (k + 1 < p.x.size() && p.x[k + 1] < x) k++;
    // x is in (p.x[k], p.x[k + 1]], or at the first value.
    float v, l;
    uint8_t dash = 0;
    if (k + 1 >= p.x.size() || x <= p.x[k] || p.x[k + 1] <= p.x[k]) {
      const size_t at = k + 1 < p.x.size() && x > p.x[k] ? k + 1 : k;
      v = p.v[at];
      l = p.light[at];
      dash = at > 0 && x > p.x[at - 1] ? p.broken[at] : 0;
    } else {
      const double t = (x - p.x[k]) / (p.x[k + 1] - p.x[k]);
      v = static_cast<float>(p.v[k] * (1.0 - t) + p.v[k + 1] * t);
      l = static_cast<float>(p.light[k] * (1.0 - t) + p.light[k + 1] * t);
      dash = p.broken[k + 1];
    }
    out.level[c] = span > 0.0f ? std::clamp((v - low) / span, 0.0f, 1.0f) : 0.5f;
    out.light[c] = l;
    out.present[c] = 1;
    out.dashed[c] = dash;
  }
  out.lone = p.v.size() > 1 && p.broken.back() != 0;
  return out;
}

float placeOf(std::span<const float> values, const TraceLook & look, size_t index) {
  if (values.size() < 2) return 0.5f;
  index = std::min(index, values.size() - 1);
  if (!atIsUsable(values, look)) return static_cast<float>(index) / static_cast<float>(values.size() - 1);
  double left = look.at.front(), right = look.at.back();
  if (look.domain && std::isfinite(look.domain->first) && std::isfinite(look.domain->second) && look.domain->second > look.domain->first) {
    left = look.domain->first;
    right = look.domain->second;
  }
  if (!(right > left)) return static_cast<float>(index) / static_cast<float>(values.size() - 1);
  return static_cast<float>(std::clamp((look.at[index] - left) / (right - left), 0.0, 1.0));
}

std::vector<float> resampleLight(const TraceLook & look, size_t values_size, size_t count) {
  std::vector<float> out(count, 0.0f);
  const std::span<const float> light = look.light;
  if (light.empty() || light.size() != values_size) return out;
  auto level = [&](size_t k) { return std::isfinite(light[k]) ? std::clamp(light[k], 0.0f, 1.0f) : 0.0f; };
  for (size_t i = 0; i < count; i++) {
    double at = count == 1 ? 0.0 : static_cast<double>(i) * static_cast<double>(light.size() - 1) / static_cast<double>(count - 1);
    size_t k = static_cast<size_t>(at);
    double t = at - static_cast<double>(k);
    out[i] = k + 1 < light.size() ? static_cast<float>(level(k) * (1.0 - t) + level(k + 1) * t) : level(k);
  }
  return out;
}

namespace {

// The plain line with its fill, which is all a table's cell is, rasterised here: one height to a pixel column needs no
// general path renderer, and a screen of new rows has dozens to draw between two frames. Marks, a cursor and dashed
// stretches are left to the canvas. The colours are those the canvas paths would have: blended in linear light for a
// float picture, in encoded sRGB for an 8-bit one.
Picture renderPlain(const Samples & samples, const TraceLook & look, unsigned width, unsigned height, float scale, bool hdr) {
  using Rgb = std::array<float, 3>;
  auto rgb = [hdr](const Color & c) -> Rgb {
    if (hdr) return {c.r(), c.g(), c.b()};
    const std::array<uint8_t, 3> s = c.toSrgb8();
    return {static_cast<float>(s[0]), static_cast<float>(s[1]), static_cast<float>(s[2])};
  };
  auto over = [](float * dst, const Rgb & src, float a) {
    for (size_t k = 0; k < 3; k++) dst[k] += (src[k] - dst[k]) * a;
  };
  const size_t n = static_cast<size_t>(width) * height;
  const Rgb paper = rgb(look.background);
  std::vector<float> px(n * 3);
  for (size_t i = 0; i < n; i++) std::copy(paper.begin(), paper.end(), &px[i * 3]);

  // Everything from here is in pixels.
  const float h = static_cast<float>(height);
  const float inset = std::min(2.0f * scale, h / 4.0f);
  std::vector<float> ys(width);
  for (size_t x = 0; x < width; x++) ys[x] = h - (samples.level[x] * (h - 2.0f * inset) + inset);
  const float half = std::max(0.5f, look.line_width * scale * 0.5f);
  std::vector<float> coverage(n, 0.0f);

  for (size_t begin = 0; begin < width;) {
    if (!samples.present[begin]) {
      begin++;
      continue;
    }
    size_t end = begin;
    while (end < width && samples.present[end]) end++;
    if (look.fill && end - begin > 1) {
      // Fades in from nothing at the bottom, and at its strongest is only as bright as a neutral line is. It runs from the
      // middle of the first column to the middle of the last.
      const Rgb fill = rgb(*look.fill);
      for (size_t y = 0; y < height; y++) {
        const float up = (h - (static_cast<float>(y) + 0.5f)) / h;
        const float alpha = (0.03f + 0.27f * up) * kNeutralLine;
        for (size_t x = begin; x < end; x++) {
          const float below = std::clamp(static_cast<float>(y + 1) - ys[x], 0.0f, 1.0f);
          if (below > 0.0f) over(&px[(y * width + x) * 3], fill, alpha * below * (x == begin || x + 1 == end ? 0.5f : 1.0f));
        }
      }
    }
    // How much of each pixel the stroke covers, from its distance to the nearest segment.
    for (size_t i = begin; i < end; i++) {
      const size_t j = std::min(i + 1, end - 1);
      const float x0 = static_cast<float>(i) + 0.5f, x1 = static_cast<float>(j) + 0.5f, y0 = ys[i], y1 = ys[j];
      const float dx = x1 - x0, dy = y1 - y0, length2 = dx * dx + dy * dy;
      const int reach = static_cast<int>(std::ceil(half + 0.5f));
      const int left = std::max(static_cast<int>(begin), static_cast<int>(i) - reach), right = std::min(static_cast<int>(end) - 1, static_cast<int>(j) + reach);
      const int top = std::max(0, static_cast<int>(std::floor(std::min(y0, y1))) - reach);
      const int bottom = std::min(static_cast<int>(height) - 1, static_cast<int>(std::ceil(std::max(y0, y1))) + reach);
      for (int y = top; y <= bottom; y++) {
        for (int x = left; x <= right; x++) {
          const float cx = static_cast<float>(x) + 0.5f - x0, cy = static_cast<float>(y) + 0.5f - y0;
          const float t = length2 > 0.0f ? std::clamp((cx * dx + cy * dy) / length2, 0.0f, 1.0f) : 0.0f;
          const float ex = cx - t * dx, ey = cy - t * dy;
          float & c = coverage[static_cast<size_t>(y) * width + static_cast<size_t>(x)];
          c = std::max(c, std::clamp(half + 0.5f - std::sqrt(ex * ex + ey * ey), 0.0f, 1.0f));
        }
      }
    }
    begin = end;
  }

  // The line's colour goes by the column (the light along the line) or by the row (its height).
  const bool by_height = look.light_from == LightFrom::HEIGHT;
  std::vector<Rgb> colors(by_height ? height : width);
  for (size_t i = 0; i < colors.size(); i++) {
    const float t = by_height ? (h - (static_cast<float>(i) + 0.5f)) / h : samples.light[i];
    colors[i] = i > 0 && !by_height && t == samples.light[i - 1] ? colors[i - 1] : rgb(lineColorAt(look, t, true));
  }
  for (size_t y = 0; y < height; y++) {
    for (size_t x = 0; x < width; x++) {
      const float a = coverage[y * width + x];
      if (a > 0.0f) over(&px[(y * width + x) * 3], colors[by_height ? y : x], a);
    }
  }

  Picture out;
  out.width = static_cast<int>(width);
  out.height = static_cast<int>(height);
  if (hdr) {
    // As a float canvas keeps light past white: the floats stay within 1 and the scale says what they are worth.
    float peak = 0.0f;
    for (float v : px) peak = std::max(peak, v);
    out.hdr_scale = std::max(1.0f, peak);
    out.hdr_peak = peak;
    out.hdr.resize(n * 4);
    const float inverse = 1.0f / out.hdr_scale;
    for (size_t i = 0; i < n; i++) {
      for (size_t k = 0; k < 3; k++) out.hdr[i * 4 + k] = px[i * 3 + k] * inverse;
      out.hdr[i * 4 + 3] = 1.0f;
    }
  } else {
    out.pixels.resize(n);
    for (size_t i = 0; i < n; i++) {
      const auto byte = [&](size_t k) { return static_cast<uint32_t>(px[i * 3 + k] + 0.5f); };
      out.pixels[i] = byte(0) | (byte(1) << 8) | (byte(2) << 16) | 0xff000000u;
    }
  }
  return out;
}

}  // namespace

Picture renderPicture(std::span<const float> values, const TraceLook & look, unsigned width, unsigned height, float scale, bool prefer_float) {
  StageTimer timer(Stage::PICTURE_RENDER);
  Picture blank;
  blank.width = static_cast<int>(width);
  blank.height = static_cast<int>(height);
  blank.pixels.assign(static_cast<size_t>(width) * height, 0);
  if (width == 0 || height == 0) return blank;

  scale = std::max(1.0f, scale);
  // One point per pixel column. A trace with a time axis has columns with no line (before its first value, after its last) and
  // stretches that are dashed: it is the same sampling the cells use (sampleTrace()), so the two versions agree.
  const Samples samples = sampleTrace(values, look, width);
  if (look.marks.empty() && !look.cursor && std::none_of(samples.dashed.begin(), samples.dashed.end(), [](uint8_t d) { return d != 0; }))
    return renderPlain(samples, look, width, height, scale, prefer_float);

  LinearContext drawn = nativeLinearContext(width, height, scale, prefer_float);
  if (!drawn.context) return blank;
  canvas::Context & ctx = *drawn.context;
  const float w = static_cast<float>(width) / scale, h = static_cast<float>(height) / scale;
  ctx.fillStyle = toCanvas(look.background);
  ctx.fillRect(0, 0, std::ceil(w), std::ceil(h));

  // The line is a little in from the top and bottom edges so the stroke is not cut off.
  const std::vector<float> & levels = samples.level;
  size_t first = levels.size(), last = 0;
  for (size_t x = 0; x < levels.size(); x++) {
    if (!samples.present[x]) continue;
    first = std::min(first, x);
    last = x;
  }
  if (first < levels.size()) {
    const float inset = std::min(2.0f, h / 4.0f);
    auto x_at = [&](size_t x) { return (static_cast<double>(x) + 0.5) / scale; };
    auto y_at = [&](size_t x) { return h - (levels[x] * (h - 2.0f * inset) + inset); };
    auto solid = [&](size_t x) { return samples.present[x] && !samples.dashed[x]; };
    // The stretches of columns that satisfy `pick`, as [begin, end).
    auto runs = [&](auto pick) {
      std::vector<std::pair<size_t, size_t>> out;
      for (size_t x = 0; x < levels.size();) {
        if (!pick(x)) {
          x++;
          continue;
        }
        size_t end = x;
        while (end < levels.size() && pick(end)) end++;
        out.emplace_back(x, end);
        x = end;
      }
      return out;
    };
    if (look.fill) {
      // Fades in from nothing at the bottom, so the line's body is the brightest part of the fill, and at its
      // strongest it is only as bright as a neutral line is (kNeutralLine of the colour at 0.30). None under a dashed stretch.
      auto fill = ctx.createLinearGradient(0, h, 0, 0);
      fill.addColorStop(0.0f, toCanvas(*look.fill, 0.03f * kNeutralLine));
      fill.addColorStop(1.0f, toCanvas(*look.fill, 0.30f * kNeutralLine));
      for (const auto & [begin, end] : runs(solid)) {
        ctx.beginPath().moveTo(x_at(begin), h);
        for (size_t x = begin; x < end; x++) ctx.lineTo(x_at(x), y_at(x));
        ctx.lineTo(x_at(end - 1), h).closePath();
        ctx.fillStyle = fill;
        ctx.fill();
      }
    }
    // The line is one path where it is solid and present; the dashed stretches are drawn after it.
    if (look.light_from == LightFrom::HEIGHT) {
      // Brighter up the box; the light past white rises on a curve, so the gradient is more than its two ends.
      auto stroke = ctx.createLinearGradient(0, h, 0, 0);
      for (int i = 0; i <= 8; i++) {
        const float t = static_cast<float>(i) / 8.0f;
        stroke.addColorStop(t, toCanvas(lineColorAt(look, t, true)));
      }
      ctx.strokeStyle = stroke;
    } else {
      // The brightness changes along the line, so the gradient runs across the box with a stop for each pixel column.
      auto stroke = ctx.createLinearGradient(0, 0, w, 0);
      for (size_t x = 0; x < samples.light.size(); x++) stroke.addColorStop(static_cast<float>(x_at(x) * scale / static_cast<double>(width)), toCanvas(lineColorAt(look, samples.light[x], true)));
      ctx.strokeStyle = stroke;
    }
    ctx.lineWidth = look.line_width;
    // A solid stretch runs from its first column to the first column after it, where a dashed one begins (the join is part of the dash's
    // line, so the two meet): a run of solid columns [begin, end) is stroked through x = end as well when that column is present.
    for (const auto & [begin, end] : runs(solid)) {
      ctx.beginPath().moveTo(x_at(begin), y_at(begin));
      for (size_t x = begin + 1; x < end; x++) ctx.lineTo(x_at(x), y_at(x));
      if (end - begin == 1) ctx.lineTo(x_at(begin) + 0.01, y_at(begin));  // a single column: a point
      ctx.stroke();
    }
    // Dashed and dim: the colour a neutral stroke has faded halfway to the background, thinner, in dashes of about 4 logical pixels
    // (counted from the start of the stretch, so a stretch is the same whatever else is in the box). Each dash reaches the next column so
    // that a dashed stretch joins the solid line at both ends.
    const size_t dash = std::max<size_t>(2, static_cast<size_t>(std::lround(4.0f * scale)));
    ctx.strokeStyle = toCanvas(look.background.blend(kDashedLine, look.line));
    ctx.lineWidth = std::max(1.0f, look.line_width * 0.75f);
    for (const auto & [begin, end] : runs([&](size_t x) { return samples.present[x] && samples.dashed[x]; })) {
      const size_t from = begin > 0 && samples.present[begin - 1] ? begin - 1 : begin;
      for (size_t x = from; x < end; x += 2 * dash) {
        ctx.beginPath().moveTo(x_at(x), y_at(x));
        for (size_t q = x + 1; q <= std::min(end - 1, x + dash); q++) ctx.lineTo(x_at(q), y_at(q));
        ctx.stroke();
      }
    }
    // The lone point at the end of a dashed stretch: a dot, in the colour of the dashes but full.
    if (samples.lone && samples.present[last] && samples.dashed[last]) {
      ctx.beginPath().arc(x_at(last), y_at(last), 3.0, 0.0, 6.2831853);
      ctx.fillStyle = toCanvas(lineColorAt(look, 1.0f, false));
      ctx.fill();
    }

    if (look.cursor) {
      // A hairline through the whole height, softer than the line, and a dot where it crosses.
      size_t x = static_cast<size_t>(std::lround(std::clamp(*look.cursor, 0.0f, 1.0f) * static_cast<float>(levels.size() - 1)));
      x = std::clamp(x, first, last);
      ctx.beginPath().moveTo(x_at(x), 0).lineTo(x_at(x), h);
      ctx.strokeStyle = toCanvas(look.background.blend(0.6f, look.line));
      ctx.lineWidth = 1.0f;
      ctx.stroke();
      ctx.beginPath().arc(x_at(x), y_at(x), 3.0, 0.0, 6.2831853);
      ctx.fillStyle = toCanvas(lineColorAt(look, 1.0f, false));
      ctx.fill();
    }
  }

  for (const auto & mark : look.marks) {
    const float inset = std::min(2.0f, h / 4.0f), edge = mark.radius + 1.5f;
    const float x = std::clamp(mark.x * w, std::min(edge, w / 2.0f), std::max(w - edge, w / 2.0f));
    const float y = std::clamp(h - (mark.y * (h - 2.0f * inset) + inset), std::min(edge, h / 2.0f), std::max(h - edge, h / 2.0f));
    // A rim of the background sets it off from the line it is on.
    ctx.beginPath().arc(x, y, edge, 0.0, 6.2831853);
    ctx.fillStyle = toCanvas(look.background);
    ctx.fill();
    ctx.beginPath().arc(x, y, mark.radius, 0.0, 6.2831853);
    ctx.fillStyle = toCanvas(mark.color);
    ctx.fill();
    if (mark.label.empty()) continue;
    ctx.font.family = "sans-serif";
    ctx.font.size = mark.radius * 1.5f;
    ctx.textBaseline = canvas::TextBaseline::MIDDLE;
    ctx.textAlign = canvas::TextAlign::LEFT;
    ctx.fillStyle = toCanvas(mark.ink);
    ctx.fillText(mark.label, x - static_cast<float>(ctx.measureText(mark.label).width) / 2.0f, y);
  }

  Picture out = readPicture(drawn, width, height, scale);
  return out.width ? out : blank;
}

std::vector<uint32_t> render(std::span<const float> values, const TraceLook & look, unsigned width, unsigned height, float scale) {
  return renderPicture(values, look, width, height, scale, false).pixels;
}

}  // namespace trace_image

}  // namespace cellui
