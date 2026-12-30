#include "ShapeRasterizer.h"

#include "../NativeContext.h"
#include <cellui/StageStats.h>

#include <algorithm>
#include <cmath>

namespace cellui {
namespace {
canvas::Color color(const shape::Ink & ink) {
  return canvas::Color(ink.color.r(), ink.color.g(), ink.color.b(), std::clamp(ink.alpha, 0.0f, 1.0f));
}
}  // namespace

Picture rasterizeShapes(const ShapeList & shapes, bool hdr) {
  StageTimer timer(Stage::PICTURE_RENDER);
  const unsigned w = static_cast<unsigned>(shapes.width()), h = static_cast<unsigned>(shapes.height());
  LinearContext drawn = nativeLinearContext(w, h, 1.0f, hdr);
  if (!drawn.context) return {};
  canvas::Context & ctx = *drawn.context;
  auto px = [&](double v) { return static_cast<float>(v * shapes.scale()); };
  for (const auto & primitive : shapes.shapes()) {
    if (const auto * rect = std::get_if<shape::Rect>(&primitive)) {
      if (!std::isfinite(px(rect->x)) || !std::isfinite(px(rect->y)) ||
          !std::isfinite(px(rect->width)) || !std::isfinite(px(rect->height)) ||
          rect->width <= 0 || rect->height <= 0) continue;
      if (const auto * ink = std::get_if<shape::Ink>(&rect->paint)) {
        ctx.fillStyle = color(*ink);
      } else {
        const auto & g = std::get<shape::LinearGradient>(rect->paint);
        if (!std::isfinite(px(g.x0)) || !std::isfinite(px(g.y0)) ||
            !std::isfinite(px(g.x1)) || !std::isfinite(px(g.y1)) || g.stops.empty()) continue;
        auto gradient = ctx.createLinearGradient(px(g.x0), px(g.y0), px(g.x1), px(g.y1));
        for (const auto & stop : g.stops)
          if (std::isfinite(stop.offset)) gradient.addColorStop(std::clamp(stop.offset, 0.0f, 1.0f), color(stop.ink));
        ctx.fillStyle = gradient;
      }
      ctx.fillRect(px(rect->x), px(rect->y), px(rect->width), px(rect->height));
    } else {
      const auto & text = std::get<shape::Text>(primitive);
      if (!std::isfinite(px(text.x)) || !std::isfinite(px(text.y)) || !std::isfinite(px(text.size)) || text.size <= 0) continue;
      ctx.fillStyle = color(text.ink);
      ctx.font.family = text.family;
      ctx.font.size = px(text.size);
      ctx.textBaseline = canvas::TextBaseline::MIDDLE;
      ctx.textAlign = canvas::TextAlign::LEFT;
      ctx.fillText(text.text, px(text.x), px(text.y));
    }
  }
  return readPicture(drawn, w, h, 1.0f, true);
}

}  // namespace cellui
