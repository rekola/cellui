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

  auto setPaint = [&](const graphics::Paint & paint) {
    if (const auto * ink = std::get_if<graphics::Ink>(&paint)) {
      ctx.fillStyle = color(*ink);
    } else {
      const auto & g = std::get<graphics::LinearGradient>(paint);
      if (!std::isfinite(px(g.x0)) || !std::isfinite(px(g.y0)) ||
          !std::isfinite(px(g.x1)) || !std::isfinite(px(g.y1)) || g.stops.empty()) return false;
      auto gradient = ctx.createLinearGradient(px(g.x0), px(g.y0), px(g.x1), px(g.y1));
      for (const auto & stop : g.stops)
        if (std::isfinite(stop.offset)) gradient.addColorStop(std::clamp(stop.offset, 0.0f, 1.0f), color(stop.ink));
      ctx.fillStyle = gradient;
    }
    return true;
  };

  for (const auto & command : drawing.commands()) {
    if (const auto * rect = std::get_if<graphics::FillRect>(&command)) {
      if (!std::isfinite(px(rect->x)) || !std::isfinite(px(rect->y)) ||
          !std::isfinite(px(rect->width)) || !std::isfinite(px(rect->height)) ||
          rect->width == 0 || rect->height == 0 || !setPaint(rect->paint)) continue;
      ctx.fillRect(px(rect->x), px(rect->y), px(rect->width), px(rect->height));
    } else {
      const auto & text = std::get<graphics::FillText>(command);
      const float size = static_cast<float>(px(text.font.size));
      if (!std::isfinite(px(text.x)) || !std::isfinite(px(text.y)) ||
          !std::isfinite(size) || size <= 0 || !setPaint(text.paint)) continue;
      ctx.font.family = text.font.family;
      ctx.font.size = size;
      ctx.textBaseline = text.baseline == graphics::TextBaseline::MIDDLE ? canvas::TextBaseline::MIDDLE : canvas::TextBaseline::ALPHABETIC;
      ctx.textAlign = canvas::TextAlign::LEFT;
      ctx.fillText(text.text, px(text.x), px(text.y));
    }
  }
  return readPicture(drawn, w, h, 1.0f, true);
}

}  // namespace cellui
