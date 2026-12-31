#include "scene/GraphicsRasterizer.h"
#include "scene/PlainTraceRasterizer.h"

#include "NativeContext.h"
#include <cellui/StageStats.h>
#include <cellui/Image.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <span>

namespace cellui {
namespace {
canvas::Color color(const graphics::Ink & ink) {
  return canvas::Color(ink.color.r(), ink.color.g(), ink.color.b(), std::clamp(ink.alpha, 0.0f, 1.0f));
}
// Bars/spans already had a direct pixel renderer. Keep that cheap path on
// the rendering side for opaque, pixel-aligned SDR rectangles covering the
// picture. Everything else uses exactly the same Canvas replay as before.
Picture rasterizeOpaqueRects(const Graphics & drawing) {
  if (drawing.colorRange() != graphics::ColorRange::SDR || drawing.scale() != 1.0 || drawing.commands().empty()) return {};
  struct Rect { int x, y, w, h; uint32_t color; };
  std::vector<Rect> rects;
  for (const auto & command : drawing.commands()) {
    const auto * r = std::get_if<graphics::FillRect>(&command);
    if (!r) return {};
    const auto * ink = std::get_if<graphics::Ink>(&r->paint);
    if (!ink || ink->alpha != 1.0f ||
        !(r->x >= 0 && r->y >= 0 && r->width > 0 && r->height > 0 &&
          r->x + r->width <= drawing.width() && r->y + r->height <= drawing.height()) ||
        std::floor(r->x) != r->x || std::floor(r->y) != r->y ||
        std::floor(r->width) != r->width || std::floor(r->height) != r->height) return {};
    const auto c = ink->color.toSrgb8();
    rects.push_back({static_cast<int>(r->x), static_cast<int>(r->y), static_cast<int>(r->width), static_cast<int>(r->height),
                     Image::pack(c[0], c[1], c[2])});
  }
  const Rect & first = rects.front();
  if (first.x != 0 || first.y != 0 || first.w != drawing.width() || first.h != drawing.height()) return {};
  Picture picture;
  picture.width = first.w;
  picture.height = first.h;
  picture.pixels.assign(static_cast<size_t>(first.w) * static_cast<size_t>(first.h), first.color);
  for (size_t i = 1; i < rects.size(); i++) {
    const Rect & r = rects[i];
    for (int y = r.y; y < r.y + r.h; y++)
      std::fill_n(picture.pixels.data() + static_cast<size_t>(y) * static_cast<size_t>(first.w) + static_cast<size_t>(r.x), r.w, r.color);
  }
  return picture;
}
// Replay a consecutive batch of ordinary drawing commands. With images
// in the list these become transparent layers between image operations.
Picture replayCanvas(const Graphics & drawing, std::span<const graphics::Command> commands, bool hdr) {
  const unsigned w = static_cast<unsigned>(drawing.width()), h = static_cast<unsigned>(drawing.height());
  LinearContext drawn = nativeLinearContext(w, h, 1.0f, hdr && drawing.colorRange() == graphics::ColorRange::DISPLAY);
  if (!drawn.context) return {};
  canvas::Context & ctx = *drawn.context;
  auto px = [&](double v) { return v * drawing.scale(); };

  auto setPaint = [&](canvas::Style & style, const graphics::Paint & paint) {
    if (const auto * ink = std::get_if<graphics::Ink>(&paint)) {
      style = color(*ink);
    } else {
      const auto & g = std::get<graphics::LinearGradient>(paint);
      if (!std::isfinite(px(g.x0)) || !std::isfinite(px(g.y0)) ||
          !std::isfinite(px(g.x1)) || !std::isfinite(px(g.y1)) || g.stops.empty()) return false;
      auto gradient = ctx.createLinearGradient(px(g.x0), px(g.y0), px(g.x1), px(g.y1));
      for (const auto & stop : g.stops)
        if (std::isfinite(stop.offset)) gradient.addColorStop(std::clamp(stop.offset, 0.0f, 1.0f), color(stop.ink));
      style = gradient;
    }
    return true;
  };

  for (const auto & command : commands) {
    if (const auto * rect = std::get_if<graphics::FillRect>(&command)) {
      if (!std::isfinite(px(rect->x)) || !std::isfinite(px(rect->y)) ||
          !std::isfinite(px(rect->width)) || !std::isfinite(px(rect->height)) ||
          rect->width == 0 || rect->height == 0 || !setPaint(ctx.fillStyle, rect->paint)) continue;
      ctx.fillRect(px(rect->x), px(rect->y), px(rect->width), px(rect->height));
    } else if (const auto * text_command = std::get_if<graphics::FillText>(&command)) {
      const auto & text = *text_command;
      const float size = static_cast<float>(px(text.font.size));
      if (!std::isfinite(px(text.x)) || !std::isfinite(px(text.y)) ||
          !std::isfinite(size) || size <= 0 || !setPaint(ctx.fillStyle, text.paint)) continue;
      ctx.font.family = text.font.family;
      ctx.font.size = size;
      ctx.font.weight = text.font.weight;
      ctx.textBaseline = text.baseline == graphics::TextBaseline::MIDDLE ? canvas::TextBaseline::MIDDLE : canvas::TextBaseline::ALPHABETIC;
      ctx.textAlign = text.align == graphics::TextAlign::CENTER ? canvas::TextAlign::CENTER : canvas::TextAlign::LEFT;
      double x = px(text.x);
      if (text.clampedAnchor) {
        const double advance = ctx.measureText(text.text).width;
        if (!std::isfinite(advance) || advance < 0) continue;
        x = std::clamp(x - *text.clampedAnchor * advance, 0.0, std::max(0.0, static_cast<double>(w) - advance));
      }
      ctx.fillText(text.text, x, px(text.y));
    } else if (const auto * path_command = std::get_if<graphics::DrawPath>(&command)) {
      const auto & path = *path_command;
      const bool stroke = path.strokeWidth.has_value();
      const float width = static_cast<float>(px(path.strokeWidth.value_or(1.0f)));
      if ((stroke && (!std::isfinite(width) || width <= 0)) ||
          !setPaint(stroke ? ctx.strokeStyle : ctx.fillStyle, path.paint)) continue;
      ctx.beginPath();
      for (const auto & part : path.path) {
        if (const auto * move = std::get_if<graphics::MoveTo>(&part)) {
          if (std::isfinite(px(move->x)) && std::isfinite(px(move->y))) ctx.moveTo(px(move->x), px(move->y));
        } else if (const auto * line = std::get_if<graphics::LineTo>(&part)) {
          if (std::isfinite(px(line->x)) && std::isfinite(px(line->y))) ctx.lineTo(px(line->x), px(line->y));
        } else if (const auto * a = std::get_if<graphics::Arc>(&part)) {
          const double x = px(a->x), y = px(a->y), radius = px(a->radius);
          if (std::isfinite(x) && std::isfinite(y) && std::isfinite(radius) && radius > 0) ctx.arc(x, y, radius, a->from, a->to, a->anticlockwise);
        } else {
          ctx.closePath();
        }
      }
      if (stroke) {
        ctx.lineWidth = width;
        ctx.stroke();
      } else {
        ctx.fill();
      }
    }
  }
  return readPicture(drawn, w, h, 1.0f, true);
}


// Image commands use one renderer on all platforms, including those whose
// transitional Canvas cannot draw floats. The scratch pixels are premultiplied
// linear Rec.2020. A Canvas batch contributes coverage and ink over them;
// the result is mapped to the display format only after all layers are drawn.
using Pixel = std::array<float, 4>;

Pixel linearPixel(const Picture & picture, size_t index) {
  if (picture.isHdr()) {
    const float * p = picture.hdr.data() + index * 4;
    const float a = std::isfinite(p[3]) ? std::clamp(p[3], 0.0f, 1.0f) : 0.0f;
    if (a == 0) return {};
    auto light = [&](float v) {
      const float value = v * picture.hdr_scale * a;
      return std::isfinite(value) ? std::max(0.0f, value) : 0.0f;
    };
    return {light(p[0]), light(p[1]), light(p[2]), a};
  }
  const uint32_t p = picture.pixels[index];
  const float a = static_cast<float>(p >> 24) / 255.0f;
  if (a == 0) return {};
  const Color c(static_cast<int>(p & 255), static_cast<int>((p >> 8) & 255), static_cast<int>((p >> 16) & 255));
  return {c.r() * a, c.g() * a, c.b() * a, a};
}

void over(float * out, const Pixel & src, float coverage = 1.0f) {
  const float alpha = src[3] * coverage;
  if (alpha <= 0) return;
  if (alpha >= 1.0f) {
    std::copy(src.begin(), src.end(), out);
    return;
  }
  for (size_t c = 0; c < 4; ++c) out[c] = src[c] * coverage + out[c] * (1.0f - alpha);
}

// Pixel centres select the source sample. Partial target-edge coverage is
// independent of the sampling filter. Clip before converting to integers.
struct AxisSample {
  size_t lo, hi;
  float fraction, coverage;
};
std::vector<AxisSample> samples(int begin, int end, double origin, double extent, int count, bool smoothing) {
  std::vector<AxisSample> out;
  out.reserve(static_cast<size_t>(end - begin));
  for (int d = begin; d < end; ++d) {
    const double coverage = std::min(static_cast<double>(d) + 1.0, origin + extent) - std::max(static_cast<double>(d), origin);
    const double u = std::clamp((static_cast<double>(d) + 0.5 - origin) / extent, 0.0, 1.0);
    const double source = std::clamp(u * count - (smoothing ? 0.5 : 0.0), 0.0, static_cast<double>(count - 1));
    const size_t lo = static_cast<size_t>(source);
    out.push_back({lo, std::min(lo + 1, static_cast<size_t>(count - 1)), smoothing ? static_cast<float>(source - static_cast<double>(lo)) : 0.0f,
                   static_cast<float>(std::clamp(coverage, 0.0, 1.0))});
  }
  return out;
}

void replayImage(Picture & result, const graphics::DrawImage & cmd, double scale) {
  double x = cmd.x * scale, y = cmd.y * scale, w = cmd.width * scale, h = cmd.height * scale;
  // Canvas negative destination extents extend in the other direction,
  // without reflecting the source.
  if (w < 0) { x += w; w = -w; }
  if (h < 0) { y += h; h = -h; }
  if (!(w > 0 && h > 0) || !std::isfinite(x) || !std::isfinite(y) || !std::isfinite(x + w) || !std::isfinite(y + h)) return;
  const int left = static_cast<int>(std::clamp(std::floor(x), 0.0, static_cast<double>(result.width)));
  const int right = static_cast<int>(std::clamp(std::ceil(x + w), 0.0, static_cast<double>(result.width)));
  const int top = static_cast<int>(std::clamp(std::floor(y), 0.0, static_cast<double>(result.height)));
  const int bottom = static_cast<int>(std::clamp(std::ceil(y + h), 0.0, static_cast<double>(result.height)));
  if (left >= right || top >= bottom) return;
  const size_t sw = static_cast<size_t>(cmd.image.width), sh = static_cast<size_t>(cmd.image.height);
  std::vector<Pixel> source(sw * sh);
  for (size_t i = 0; i < source.size(); ++i) source[i] = linearPixel(cmd.image, i);
  const auto xs = samples(left, right, x, w, cmd.image.width, cmd.smoothing);
  const auto ys = samples(top, bottom, y, h, cmd.image.height, cmd.smoothing);
  for (size_t iy = 0; iy < ys.size(); ++iy) {
    const auto & sy = ys[iy];
    const Pixel * row0 = source.data() + sy.lo * sw;
    const Pixel * row1 = source.data() + sy.hi * sw;
    float * dst = result.hdr.data() + ((static_cast<size_t>(top) + iy) * static_cast<size_t>(result.width) + static_cast<size_t>(left)) * 4;
    for (const auto & sx : xs) {
      Pixel p = row0[sx.lo];
      if (cmd.smoothing) {
        for (size_t c = 0; c < 4; ++c)
          p[c] = std::lerp(std::lerp(p[c], row0[sx.hi][c], sx.fraction), std::lerp(row1[sx.lo][c], row1[sx.hi][c], sx.fraction), sy.fraction);
      }
      over(dst, p, sx.coverage * sy.coverage);
      dst += 4;
    }
  }
}

Picture rasterizeImages(const Graphics & drawing, bool hdr) {
  Picture result;
  result.width = drawing.width();
  result.height = drawing.height();
  const size_t count = static_cast<size_t>(result.width) * static_cast<size_t>(result.height);
  result.hdr.assign(count * 4, 0.0f);
  const std::span<const graphics::Command> commands(drawing.commands());
  auto overlay = [&](std::span<const graphics::Command> batch) {
    if (batch.empty()) return;
    // The same layer for SDR and HDR targets. Even on an 8-bit Canvas
    // only its ink/coverage is quantised, never the pixels below it.
    Picture layer = replayCanvas(drawing, batch, true);
    if (!layer.width) return;
    for (size_t i = 0; i < count; ++i) over(result.hdr.data() + i * 4, linearPixel(layer, i));
  };
  size_t start = 0;
  for (size_t i = 0; i < commands.size(); ++i) {
    if (const auto * image = std::get_if<graphics::DrawImage>(&commands[i])) {
      overlay(commands.subspan(start, i - start));
      replayImage(result, *image, drawing.scale());
      start = i + 1;
    }
  }
  overlay(commands.subspan(start));

  // Return straight alpha as required by Picture. For the common nearest
  // grid, adjacent pixels have the same colour: avoid mapping that colour
  // to sRGB again for every enlarged pixel.
  if (!hdr) result.pixels.resize(count);
  Pixel previous{};
  uint32_t encoded = 0;
  for (size_t i = 0; i < count; ++i) {
    float * p = result.hdr.data() + i * 4;
    if (p[3] > 0 && p[3] < 1)
      for (size_t c = 0; c < 3; ++c) p[c] /= p[3];
    if (!hdr) {
      const Pixel current{p[0], p[1], p[2], p[3]};
      if (current != previous) {
        const auto rgb = Color::linear(p[0], p[1], p[2]).toSrgb8();
        encoded = Image::pack(rgb[0], rgb[1], rgb[2], static_cast<uint8_t>(std::lround(std::clamp(p[3], 0.0f, 1.0f) * 255.0f)));
        previous = current;
      }
      result.pixels[i] = encoded;
    }
  }
  if (!hdr) std::vector<float>().swap(result.hdr);
  return result;
}

}  // namespace

Picture rasterizeGraphics(const Graphics & drawing, bool hdr, std::optional<OptionalFeature> feature) {
  StageTimer update(feature);
  StageTimer timer(Stage::PICTURE_RENDER);
  if (drawing.commands().size() == 1) {
    if (const auto * trace = std::get_if<graphics::PlainTrace>(&drawing.commands().front()))
      return rasterizePlainTrace(*trace, static_cast<unsigned>(drawing.width()), static_cast<unsigned>(drawing.height()), static_cast<float>(drawing.scale()), hdr);
  }
  if (std::any_of(drawing.commands().begin(), drawing.commands().end(), [](const auto & cmd) { return std::holds_alternative<graphics::DrawImage>(cmd); }))
    return rasterizeImages(drawing, hdr && drawing.colorRange() == graphics::ColorRange::DISPLAY);
  if (auto picture = rasterizeOpaqueRects(drawing); picture.width) return picture;
  return replayCanvas(drawing, drawing.commands(), hdr);
}

}  // namespace cellui
