#include "scene/GraphicsRasterizer.h"

#include "NativeContext.h"
#include <cellui/StageStats.h>

#include <algorithm>
#include <cmath>

namespace cellui {
namespace {
canvas::Color color(const graphics::Ink & ink) {
  return canvas::Color(ink.color.r(), ink.color.g(), ink.color.b(), std::clamp(ink.alpha, 0.0f, 1.0f));
}
}  // namespace

Picture rasterizeGraphics(const Graphics & drawing, bool hdr) {
  StageTimer timer(Stage::PICTURE_RENDER);
  const unsigned w = static_cast<unsigned>(drawing.width()), h = static_cast<unsigned>(drawing.height());
  LinearContext drawn = nativeLinearContext(w, h, 1.0f, hdr);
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
      ctx.textBaseline = text.baseline == graphics::TextBaseline::MIDDLE ? canvas::TextBaseline::MIDDLE : canvas::TextBaseline::ALPHABETIC;
      ctx.textAlign = canvas::TextAlign::LEFT;
      ctx.fillText(text.text, px(text.x), px(text.y));
    } else {
      const auto & path = std::get<graphics::DrawPath>(command);
      const bool stroke = path.strokeWidth.has_value();
      const float width = static_cast<float>(px(path.strokeWidth.value_or(1.0f)));
      if ((stroke && (!std::isfinite(width) || width <= 0)) ||
          !setPaint(stroke ? ctx.strokeStyle : ctx.fillStyle, path.paint)) continue;
      ctx.beginPath();
      for (const auto & a : path.path) {
        const double x = px(a.x), y = px(a.y), radius = px(a.radius);
        if (!std::isfinite(x) || !std::isfinite(y) || !std::isfinite(radius)) continue;
        ctx.arc(x, y, radius, a.from, a.to, a.anticlockwise);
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
