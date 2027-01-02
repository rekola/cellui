#include "scene/GraphicsRasterizer.h"
#include "CoveragePainter.h"
#include "scene/PlainTraceRasterizer.h"
#include "scene/LinearPixel.h"

#include "NativeContext.h"
#include "FontSpans.h"
#include <cellui/StageStats.h>
#include <cellui/Image.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <span>
#include <string_view>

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
      const bool mixed = usesApplicationFont(text.text);
      const std::vector<FontSpan> spans = mixed ? fontSpans(text.text, [](uint32_t) { return std::string(); }) : std::vector<FontSpan>();
      if (text.clampedAnchor) {
        const double advance = mixed ? spansAdvance(ctx, spans) : ctx.measureText(text.text).width;
        if (!std::isfinite(advance) || advance < 0) continue;
        x = std::clamp(x - *text.clampedAnchor * advance, 0.0, std::max(0.0, static_cast<double>(w) - advance));
      }
      if (mixed) {
        // A clamped anchor has set x at the text's left already.
        if (text.align == graphics::TextAlign::CENTER) x -= spansAdvance(ctx, spans) / 2.0;
        ctx.textAlign = canvas::TextAlign::LEFT;
        fillSpans(ctx, spans, x, px(text.y));
      } else {
        ctx.fillText(text.text, x, px(text.y));
      }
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
      if (path.erase) {
        ctx.save();
        ctx.clip();
        ctx.clearRect(0, 0, w, h);
        ctx.restore();
      } else if (stroke) {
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
using graphics::Pixel;
using graphics::linearPixel;
using graphics::over;

// A small, unchanged overlay (e.g. labels on changing sample pixels) need
// not allocate or read back another full-sized Canvas surface. Keep at most
// the last sparse batch per render thread; dense/complex layers are not
// cached here. This cache is independent of the scene's whole-picture cache.
struct OverlayPixel {
  size_t index;
  Pixel value;
};

struct CachedOverlay {
  int width, height;
  double scale;
  graphics::ColorRange range;
  std::vector<graphics::Command> commands;
  std::vector<OverlayPixel> pixels;
};
thread_local std::optional<CachedOverlay> overlay_cache;

// A batch drawn without canvas over premultiplied linear pixels. What the painter cannot draw (text without a provider
// for it) comes from canvas, one layer for each run of such commands.
void paintBatch(const Graphics & drawing, std::span<const graphics::Command> batch, float * pixels) {
  const graphics::LinearTarget target{pixels, drawing.width(), drawing.height()};
  for (size_t n = 0; n < batch.size();) {
    if (graphics::paintCommand(batch[n], drawing.scale(), target)) {
      ++n;
      continue;
    }
    size_t end = n + 1;
    while (end < batch.size() && !graphics::canPaint(batch[end])) ++end;
    const Picture layer = replayCanvas(drawing, batch.subspan(n, end - n), true);
    const size_t count = static_cast<size_t>(layer.width) * static_cast<size_t>(layer.height);
    for (size_t i = 0; i < count; ++i) over(pixels + i * 4, linearPixel(layer, i));
    n = end;
  }
}

// The same as a layer of its own: each covered pixel once, as compositeCanvasBatch gives it.
template <typename Blend>
void compositePaintedBatch(const Graphics & drawing, std::span<const graphics::Command> batch, Blend blend) {
  if (batch.empty()) return;
  const size_t count = static_cast<size_t>(drawing.width()) * static_cast<size_t>(drawing.height());
  std::vector<float> layer(count * 4, 0.0f);
  paintBatch(drawing, batch, layer.data());
  for (size_t i = 0; i < count; ++i) {
    const float * p = layer.data() + i * 4;
    if (p[3] > 0) blend(i, Pixel{p[0], p[1], p[2], p[3]});
  }
}

template <typename Blend>
void compositeCanvasBatch(const Graphics & drawing, std::span<const graphics::Command> batch, Blend blend) {
  if (batch.empty()) return;
  // Both the key and covered pixels have a fixed upper bound. An image or
  // a large path never gets copied into this cache.
  constexpr size_t pixel_limit = 8192;
  auto & cache = overlay_cache;
  const bool small = batch.size() <= 32 && std::all_of(batch.begin(), batch.end(), [](const auto & command) {
    if (const auto * text = std::get_if<graphics::FillText>(&command))
      return text->text.size() <= 256 && text->font.family.size() <= 128 && text->font.weight.size() <= 32 &&
             std::holds_alternative<graphics::Ink>(text->paint);
    if (const auto * rect = std::get_if<graphics::FillRect>(&command))
      return std::holds_alternative<graphics::Ink>(rect->paint);
    return false;
  });
  if (small && cache && cache->width == drawing.width() && cache->height == drawing.height() &&
      cache->scale == drawing.scale() && cache->range == drawing.colorRange() &&
      std::equal(batch.begin(), batch.end(), cache->commands.begin(), cache->commands.end())) {
    for (const auto & p : cache->pixels) blend(p.index, p.value);
    return;
  }

  Picture layer = replayCanvas(drawing, batch, true);
  if (!layer.width) return;
  if (small) cache = CachedOverlay{drawing.width(), drawing.height(), drawing.scale(), drawing.colorRange(),
                                   {batch.begin(), batch.end()}, {}};
  bool remember = small;
  auto emit = [&](size_t i) {
    const Pixel p = linearPixel(layer, i);
    blend(i, p);
    if (remember) {
      if (cache->pixels.size() == pixel_limit) {
        cache.reset();
        remember = false;
      } else {
        cache->pixels.push_back({i, p});
      }
    }
  };
  const size_t count = static_cast<size_t>(layer.width) * static_cast<size_t>(layer.height);
  if (layer.isHdr()) {
    for (size_t i = 0; i < count; ++i)
      if (layer.hdr[i * 4 + 3] > 0) emit(i);
  } else {
    for (size_t i = 0; i < count; ++i)
      if (layer.pixels[i] >> 24) emit(i);
  }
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

uint32_t encodePixel(const Pixel & p);

// Colours are converted once: antialiased edges and text repeat a small set of them.
class Encoder {
 public:
  uint32_t operator()(const float * p) {
    std::array<uint32_t, 4> bits;
    std::memcpy(bits.data(), p, sizeof(bits));
    const uint32_t hash = ((bits[0] * 2654435761u) ^ (bits[1] * 2246822519u) ^ (bits[2] * 3266489917u) ^ (bits[3] * 668265263u)) >> 24;
    Entry & e = entries_[hash];
    if (!e.used || e.bits != bits) e = {bits, encodePixel({p[0], p[1], p[2], p[3]}), true};
    return e.value;
  }

 private:
  struct Entry {
    std::array<uint32_t, 4> bits;
    uint32_t value;
    bool used;
  };
  std::array<Entry, 256> entries_{};
};

uint32_t encodePixel(const Pixel & p) {
  const auto rgb = Color::linear(p[0], p[1], p[2]).toSrgb8();
  return Image::pack(rgb[0], rgb[1], rgb[2], static_cast<uint8_t>(std::lround(std::clamp(p[3], 0.0f, 1.0f) * 255.0f)));
}

// A full opaque nearest-neighbour image is already the background. Scale
// directly into the final format, mapping each source color to SDR once.
// Ordinary overlays still composite in linear light (only covered pixels
// need blending). This is the fast case for sampled grids, not a separate
// chart primitive. All other image lists use the general path below.
Picture rasterizeOpaqueImage(const Graphics & drawing, bool hdr, bool painted) {
  const std::span<const graphics::Command> commands(drawing.commands());
  if (commands.empty()) return {};
  const auto * cmd = std::get_if<graphics::DrawImage>(&commands.front());
  if (!cmd || cmd->smoothing || cmd->x != 0 || cmd->y != 0 ||
      cmd->width * drawing.scale() != drawing.width() || cmd->height * drawing.scale() != drawing.height() ||
      std::any_of(commands.begin() + 1, commands.end(), [](const auto & c) { return std::holds_alternative<graphics::DrawImage>(c); }))
    return {};
  const size_t sw = static_cast<size_t>(cmd->image.width), sh = static_cast<size_t>(cmd->image.height);
  std::vector<Pixel> source(sw * sh);
  std::vector<uint32_t> encoded;
  if (!hdr) encoded.resize(source.size());
  for (size_t i = 0; i < source.size(); ++i) {
    source[i] = linearPixel(cmd->image, i);
    if (source[i][3] != 1.0f) return {};
    if (!hdr) encoded[i] = encodePixel(source[i]);
  }
  Picture result;
  result.width = drawing.width();
  result.height = drawing.height();
  const size_t width = static_cast<size_t>(result.width), height = static_cast<size_t>(result.height);
  if (hdr) result.hdr.resize(width * height * 4);
  else result.pixels.resize(width * height);
  const auto xs = samples(0, result.width, 0, result.width, cmd->image.width, false);
  const auto ys = samples(0, result.height, 0, result.height, cmd->image.height, false);
  // First enlarge the background; only pixels under the overlay have to
  // be blended/encoded again. The HDR result stores straight (opaque) light.
  for (size_t y = 0; y < height; ++y) {
    // Nearest sampling repeats entire rows of a small source grid.
    if (y && ys[y].lo == ys[y - 1].lo) {
      if (hdr) std::copy_n(result.hdr.data() + (y - 1) * width * 4, width * 4, result.hdr.data() + y * width * 4);
      else std::copy_n(result.pixels.data() + (y - 1) * width, width, result.pixels.data() + y * width);
      continue;
    }
    const size_t row = ys[y].lo * sw;
    for (size_t x = 0; x < width; ++x) {
      const size_t i = y * width + x, src = row + xs[x].lo;
      if (hdr) std::copy(source[src].begin(), source[src].end(), result.hdr.data() + i * 4);
      else result.pixels[i] = encoded[src];
    }
  }
  auto blend = [&](size_t i, const Pixel & ink) {
    if (hdr) {
      over(result.hdr.data() + i * 4, ink);
    } else {
      // Use the original linear colour, not the already mapped SDR pixel.
      Pixel p = source[ys[i / width].lo * sw + xs[i % width].lo];
      over(p.data(), ink);
      result.pixels[i] = encodePixel(p);
    }
  };
  if (painted) compositePaintedBatch(drawing, commands.subspan(1), blend);
  else compositeCanvasBatch(drawing, commands.subspan(1), blend);
  if (painted && hdr)  // as the general compositor says it
    for (size_t i = 0; i < width * height; ++i) {
      const float * p = result.hdr.data() + i * 4;
      result.hdr_peak = std::max({result.hdr_peak, p[0], p[1], p[2]});
    }
  return result;
}

// Any list of commands, over a buffer of linear light.
Picture rasterizeImages(const Graphics & drawing, bool hdr, bool painted) {
  Picture result;
  result.width = drawing.width();
  result.height = drawing.height();
  const size_t count = static_cast<size_t>(result.width) * static_cast<size_t>(result.height);
  // An SDR picture keeps none of the linear buffer, so a thread keeps one of moderate size for the next.
  constexpr size_t kKept = size_t{1} << 20;
  static thread_local std::vector<float> kept;
  if (!hdr && count <= kKept) result.hdr.swap(kept);
  result.hdr.assign(count * 4, 0.0f);
  const std::span<const graphics::Command> commands(drawing.commands());
  size_t start = 0;  // past the latest image
  auto overlay = [&](std::span<const graphics::Command> batch) {
    auto blend = [&](size_t i, const Pixel & ink) { over(result.hdr.data() + i * 4, ink); };
    // A batch that is all canvas' goes through its cache of overlays.
    if (!painted || std::none_of(batch.begin(), batch.end(), graphics::canPaint)) return compositeCanvasBatch(drawing, batch, blend);
    // Over an image the batch is a layer of its own, as the shortcut for an opaque image composites it: painted straight
    // on, it rounds differently where the compiler fuses the arithmetic.
    if (start) compositePaintedBatch(drawing, batch, blend);
    else paintBatch(drawing, batch, result.hdr.data());
  };
  for (size_t i = 0; i < commands.size(); ++i) {
    if (const auto * image = std::get_if<graphics::DrawImage>(&commands[i])) {
      overlay(commands.subspan(start, i - start));
      replayImage(result, *image, drawing.scale());
      start = i + 1;
    }
  }
  overlay(commands.subspan(start));

  // Return straight alpha as required by Picture. Adjacent pixels often have the same colour (a flat fill, an enlarged
  // grid), which is then not converted again.
  if (hdr) {
    for (size_t i = 0; i < count; ++i) {
      float * p = result.hdr.data() + i * 4;
      if (p[3] > 0 && p[3] < 1)
        for (size_t c = 0; c < 3; ++c) p[c] /= p[3];
      if (painted && p[3] > 0) result.hdr_peak = std::max({result.hdr_peak, p[0], p[1], p[2]});
    }
    return result;
  }
  result.pixels.resize(count);
  Encoder encode;
  std::array<float, 4> previous{};
  uint32_t encoded = 0;
  for (size_t i = 0; i < count; ++i) {
    float * p = result.hdr.data() + i * 4;
    if (std::memcmp(p, previous.data(), sizeof(previous)) != 0) {
      std::memcpy(previous.data(), p, sizeof(previous));
      if (p[3] > 0 && p[3] < 1) {
        const float straight[4] = {p[0] / p[3], p[1] / p[3], p[2] / p[3], p[3]};
        encoded = encode(straight);
      } else {
        encoded = p[3] > 0 ? encode(p) : 0;
      }
    }
    result.pixels[i] = encoded;
  }
  if (count <= kKept) kept.swap(result.hdr);
  std::vector<float>().swap(result.hdr);
  return result;
}

}  // namespace

std::optional<CellBuffer> renderGraphicsCells(const CellGraphicsRenderer & renderer, const Graphics & drawing, int cell_width, int cell_height,
                                              const Color & background, std::optional<OptionalFeature> feature) {
  StageTimer update(feature);
  StageTimer timer(Stage::PICTURE_RENDER);
  return renderer(drawing, cell_width, cell_height, background);
}

Picture rasterizeGraphics(const Graphics & drawing, bool hdr, std::optional<OptionalFeature> feature, RasterEngine engine) {
  static const bool canvas_asked = [] {
    const char * value = std::getenv("CELLUI_RASTER");
    return value && std::string_view(value) == "canvas";
  }();
  const bool painted = engine == RasterEngine::COVERAGE || (engine == RasterEngine::ENVIRONMENT && !canvas_asked);
  StageTimer update(feature);
  StageTimer timer(Stage::PICTURE_RENDER);
  if (drawing.commands().size() == 1) {
    if (const auto * trace = std::get_if<graphics::PlainTrace>(&drawing.commands().front()))
      return rasterizePlainTrace(*trace, static_cast<unsigned>(drawing.width()), static_cast<unsigned>(drawing.height()), static_cast<float>(drawing.scale()), hdr);
  }
  const bool output_hdr = hdr && drawing.colorRange() == graphics::ColorRange::DISPLAY;
  if (std::any_of(drawing.commands().begin(), drawing.commands().end(), [](const auto & cmd) { return std::holds_alternative<graphics::DrawImage>(cmd); })) {
    if (auto picture = rasterizeOpaqueImage(drawing, output_hdr, painted); picture.width) return picture;
    return rasterizeImages(drawing, output_hdr, painted);
  }
  if (auto picture = rasterizeOpaqueRects(drawing); picture.width) return picture;
  if (painted) return rasterizeImages(drawing, output_hdr, true);
  return replayCanvas(drawing, drawing.commands(), hdr);
}

}  // namespace cellui
