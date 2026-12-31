#include "scene/GraphicsRasterizer.h"
#include "scene/PlainTraceRasterizer.h"

#include "NativeContext.h"
#include <cellui/StageStats.h>
#include <cellui/Image.h>

#include <algorithm>
#include <cmath>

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
}  // namespace

Picture rasterizeGraphics(const Graphics & drawing, bool hdr, std::optional<OptionalFeature> feature) {
  StageTimer update(feature);
  StageTimer timer(Stage::PICTURE_RENDER);
  if (drawing.commands().size() == 1) {
    if (const auto * trace = std::get_if<graphics::PlainTrace>(&drawing.commands().front()))
      return rasterizePlainTrace(*trace, static_cast<unsigned>(drawing.width()), static_cast<unsigned>(drawing.height()), static_cast<float>(drawing.scale()), hdr);
  }
  if (auto picture = rasterizeOpaqueRects(drawing); picture.width) return picture;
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

  for (const auto & command : drawing.commands()) {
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
      ctx.fillText(text.text, px(text.x), px(text.y));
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

}  // namespace cellui
