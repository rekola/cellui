#include <cellui/term/CellGraphics.h>
#include <cellui/term/SubcellGlyphs.h>
#include <cellui/Graphics.h>
#include <cellui/Utf8.h>

#include "scene/LinearPixel.h"

#include <algorithm>
#include <array>
#include <cmath>

namespace cellui::term {
namespace {

using graphics::Pixel;
using graphics::linearPixel;
using graphics::over;

size_t index2D(int row, int col, int width) {
  return static_cast<size_t>(row) * static_cast<size_t>(width) + static_cast<size_t>(col);
}

// The area of a destination subcell covered by a rectangle, in subcell
// coordinates. The callback receives the part of the rectangle in that cell
// as fractions of its width and height, and the coverage in [0,1].
template <typename Paint>
void paintRect(std::vector<Pixel> & raster, int cols, int rows, double limit_x, double limit_y, double x, double y, double w, double h, Paint paint) {
  if (w < 0) { x += w; w = -w; }
  if (h < 0) { y += h; h = -h; }
  if (!(w > 0 && h > 0) || !std::isfinite(x) || !std::isfinite(y) ||
      !std::isfinite(x + w) || !std::isfinite(y + h)) return;
  const int left = static_cast<int>(std::clamp(std::floor(x), 0.0, double(cols)));
  const int right = static_cast<int>(std::clamp(std::ceil(std::min(x + w, limit_x)), 0.0, double(cols)));
  const int top = static_cast<int>(std::clamp(std::floor(y), 0.0, double(rows)));
  const int bottom = static_cast<int>(std::clamp(std::ceil(std::min(y + h, limit_y)), 0.0, double(rows)));
  for (int r = top; r < bottom; ++r) {
    const double y0 = std::max(y, double(r)), y1 = std::min({y + h, double(r + 1), limit_y});
    for (int c = left; c < right; ++c) {
      const double x0 = std::max(x, double(c)), x1 = std::min({x + w, double(c + 1), limit_x});
      if (x1 <= x0 || y1 <= y0) continue;
      const float coverage = static_cast<float>((x1 - x0) * (y1 - y0));
      over(raster[index2D(r, c, cols)].data(), paint((x0 - x) / w, (y0 - y) / h, (x1 - x) / w, (y1 - y) / h), coverage);
    }
  }
}

// Area sampling, including fractional source-bin coverage. Unlike just
// picking the centre, a narrow peak cannot completely vanish when reduced
// to the terminal's much smaller sample grid. A terminal always filters
// to its subcell area; this is not a full-resolution image smoothing filter.
Pixel sampleImage(const std::vector<Pixel> & src, int w, int h, double u0, double v0, double u1, double v1) {
  const double x0 = std::clamp(u0 * w, 0.0, double(w)), x1 = std::clamp(u1 * w, 0.0, double(w));
  const double y0 = std::clamp(v0 * h, 0.0, double(h)), y1 = std::clamp(v1 * h, 0.0, double(h));
  if (x0 >= x1 || y0 >= y1) return {};
  const double area = (x1 - x0) * (y1 - y0);
  Pixel result{};
  for (int y = static_cast<int>(std::floor(y0)); y < static_cast<int>(std::ceil(y1)); ++y) {
    const double overlap_y = std::min(y1, double(y + 1)) - std::max(y0, double(y));
    for (int x = static_cast<int>(std::floor(x0)); x < static_cast<int>(std::ceil(x1)); ++x) {
      const float weight = static_cast<float>(overlap_y * (std::min(x1, double(x + 1)) - std::max(x0, double(x))) / area);
      const Pixel & p = src[index2D(y, x, w)];
      for (size_t c = 0; c < 4; ++c) result[c] += p[c] * weight;
    }
  }
  return result;
}

Color rgb(const SubcellRgb & c) {
  return Color(static_cast<int>(std::lround(c.r)), static_cast<int>(std::lround(c.g)), static_cast<int>(std::lround(c.b)));
}

std::optional<CellBuffer> render(const Graphics & drawing, int cell_w, int cell_h, const Color & background, bool sextants) {
  if (cell_w <= 0 || cell_h <= 0) return {};
  const int rows = (drawing.height() - 1) / cell_h + 1, cols = (drawing.width() - 1) / cell_w + 1;
  if (static_cast<size_t>(rows) > CellBuffer::kMaxCells / static_cast<size_t>(cols)) return {};
  const int sub_rows = sextants ? 3 : 2;
  const int sw = cols * 2, sh = rows * sub_rows;
  const double sx = 2.0 * drawing.scale() / cell_w, sy = sub_rows * drawing.scale() / cell_h;
  const double limit_x = 2.0 * drawing.width() / cell_w, limit_y = static_cast<double>(sub_rows) * drawing.height() / cell_h;
  std::vector<Pixel> raster(static_cast<size_t>(sw) * static_cast<size_t>(sh));
  std::vector<const graphics::FillText *> texts;
  for (const auto & command : drawing.commands()) {
    if (const auto * text = std::get_if<graphics::FillText>(&command)) {
      if (!std::holds_alternative<graphics::Ink>(text->paint)) return {};
      texts.push_back(text);
    } else if (!texts.empty()) {
      // The initial cell representation handles geometry with text on top,
      // not arbitrary painting over previously placed terminal glyphs.
      return {};
    } else if (const auto * image = std::get_if<graphics::DrawImage>(&command)) {
      const size_t count = static_cast<size_t>(image->image.width) * static_cast<size_t>(image->image.height);
      std::vector<Pixel> source(count);
      for (size_t i = 0; i < count; ++i) source[i] = linearPixel(image->image, i);
      paintRect(raster, sw, sh, limit_x, limit_y, image->x * sx, image->y * sy, image->width * sx, image->height * sy,
                [&](double u0, double v0, double u1, double v1) { return sampleImage(source, image->image.width, image->image.height, u0, v0, u1, v1); });
    } else if (const auto * rect = std::get_if<graphics::FillRect>(&command)) {
      const auto * ink = std::get_if<graphics::Ink>(&rect->paint);
      if (!ink) return {};
      const float a = std::isfinite(ink->alpha) ? std::clamp(ink->alpha, 0.0f, 1.0f) : 0.0f;
      const Pixel p{ink->color.r() * a, ink->color.g() * a, ink->color.b() * a, a};
      paintRect(raster, sw, sh, limit_x, limit_y, rect->x * sx, rect->y * sy, rect->width * sx, rect->height * sy,
                [&](double, double, double, double) { return p; });
    } else {
      return {};  // other painters have their existing cell representation
    }
  }

  CellBuffer cells(rows, cols);
  std::vector<Color> means(static_cast<size_t>(rows) * static_cast<size_t>(cols));
  std::vector<SubcellRgb> samples(static_cast<size_t>(2 * sub_rows));
  for (int r = 0; r < rows; ++r) {
    for (int c = 0; c < cols; ++c) {
      std::array<float, 3> sum{};
      bool painted = false;
      for (int y = 0; y < sub_rows; ++y) {
        for (int x = 0; x < 2; ++x) {
          const Pixel & p = raster[index2D(r * sub_rows + y, c * 2 + x, sw)];
          const float a = std::clamp(p[3], 0.0f, 1.0f);
          painted |= a > 0;
          const auto mapped = Color::linear(p[0] + background.r() * (1 - a), p[1] + background.g() * (1 - a),
                                            p[2] + background.b() * (1 - a)).toSrgb8();
          samples[static_cast<size_t>(y * 2 + x)] = {float(mapped[0]), float(mapped[1]), float(mapped[2])};
          // The mean is of the displayed sample colours, in linear light,
          // not the quantized pair of colours chosen for the block glyph.
          const Color displayed(mapped[0], mapped[1], mapped[2]);
          sum[0] += displayed.r();
          sum[1] += displayed.g();
          sum[2] += displayed.b();
        }
      }
      const float n = static_cast<float>(samples.size());
      means[index2D(r, c, cols)] = Color::linear(sum[0] / n, sum[1] / n, sum[2] / n);
      if (!painted) continue;
      SubcellRgb on{}, off{};
      const int mask = quantizeToTwoColors(samples, on, off);
      CellBuffer::Cell cell;
      cell.text = utf8::encodeCodepoint(sextants ? sextantCodepoint(mask) : kQuadrantCodepoints[static_cast<size_t>(mask)]);
      cell.fg = rgb(on);
      cell.bg = rgb(off);
      cells.put(r, c, cell);
    }
  }
  if (texts.empty()) return cells;

  // Text is native terminal text, not sampled glyph coverage. Each glyph
  // covers one or two cells; preserve combining marks and never split a
  // double-width cluster at the edge. A terminal draws a wide glyph with
  // one background, so average both cells for that glyph.
  const CellBuffer base = cells;
  auto restoreWide = [&](int row, int col) {
    if (cells.at(row, col).continuation && col > 0) {
      cells.put(row, col - 1, base.at(row, col - 1));
      cells.put(row, col, base.at(row, col));
    } else if (col + 1 < cols && cells.at(row, col + 1).continuation) {
      cells.put(row, col, base.at(row, col));
      cells.put(row, col + 1, base.at(row, col + 1));
    }
  };
  for (const auto * text : texts) {
    const auto & ink = std::get<graphics::Ink>(text->paint);
    if (!std::isfinite(ink.alpha) || ink.alpha <= 0 || !std::isfinite(text->font.size) || text->font.size <= 0) continue;
    const double y = (text->y - (text->baseline == graphics::TextBaseline::MIDDLE ? 0.0 : text->font.size / 2.0)) * drawing.scale() / cell_h;
    double x = text->x * drawing.scale() / cell_w;
    if (!std::isfinite(x) || !std::isfinite(y) || y < 0 || y >= rows) continue;
    const int row = static_cast<int>(std::floor(y)), width = utf8::displayWidth(text->text);
    if (text->clampedAnchor) x = std::clamp(x - *text->clampedAnchor * width, 0.0, double(std::max(0, cols - width)));
    else if (text->align == graphics::TextAlign::CENTER) x -= width / 2.0;
    if (x < -double(width) - 1 || x >= cols + 1.0) continue;
    int col = static_cast<int>(std::floor(x + 0.5));
    for (const auto & glyph : utf8::clusters(text->text)) {
      const int advance = utf8::displayWidth(glyph);
      if (advance <= 0 || advance > 2) continue;
      if (col >= 0 && col + advance <= cols) {
        for (int i = 0; i < advance; ++i) restoreWide(row, col + i);
        Color bg = means[index2D(row, col, cols)];
        if (advance == 2) bg = bg.mix(means[index2D(row, col + 1, cols)], 0.5f);
        CellBuffer::Cell cell;
        cell.text = glyph;
        cell.bg = bg;
        cell.fg = bg.mix(ink.color, std::clamp(ink.alpha, 0.0f, 1.0f));
        cell.weight = text->font.weight == "bold" ? 700 : 400;
        cells.put(row, col, cell);
        if (advance == 2) {
          cell.text.clear();
          cell.continuation = true;
          cells.put(row, col + 1, cell);
        }
      }
      col += advance;
      if (col >= cols) break;
    }
  }
  return cells;
}

}  // namespace

CellGraphicsRenderer cellGraphicsRenderer(bool sextants) {
  return [sextants](const Graphics & drawing, int w, int h, const Color & bg) { return render(drawing, w, h, bg, sextants); };
}

}  // namespace cellui::term
