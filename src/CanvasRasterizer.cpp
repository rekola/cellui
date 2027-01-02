#include <cellui/CellRasterizer.h>
#include <cellui/term/TextBlocks.h>
#include <cellui/Utf8.h>

#include <canvas/Context.h>
#include "NativeContext.h"

#include "FontFallback.h"
#include "FontSpans.h"
#ifdef CELLUI_TEXT_PROVIDER
#include "text/TextProvider.h"
#endif

#include <algorithm>
#include <cmath>
#include <map>

namespace cellui {

namespace {

// An opaque RGB picture that rectangles are drawn into with their exact
// coverage of each pixel, so shapes smaller than a pixel still count.
class Pixels {
 public:
  Pixels(int width, int height, const Color & fill)
    : width_(width), height_(height),
      rgb_(static_cast<size_t>(width) * static_cast<size_t>(height) * 3) {
    auto rgb = fill.toSrgb8();
    for (size_t i = 0; i < rgb_.size(); i += 3) {
      rgb_[i] = static_cast<float>(rgb[0]);
      rgb_[i + 1] = static_cast<float>(rgb[1]);
      rgb_[i + 2] = static_cast<float>(rgb[2]);
    }
  }

  // A rectangle in pixels, `alpha` of `color` over what is there.
  void fill(double x, double y, double w, double h, const Color & color, float alpha = 1.0f) {
    int px0 = std::max(0, static_cast<int>(std::floor(x))), px1 = std::min(width_, static_cast<int>(std::ceil(x + w)));
    int py0 = std::max(0, static_cast<int>(std::floor(y))), py1 = std::min(height_, static_cast<int>(std::ceil(y + h)));
    auto rgb = color.toSrgb8();
    for (int py = py0; py < py1; py++) {
      double cover_y = std::min(y + h, py + 1.0) - std::max(y, static_cast<double>(py));
      for (int px = px0; px < px1; px++) {
        double cover_x = std::min(x + w, px + 1.0) - std::max(x, static_cast<double>(px));
        blendRgb(px, py, rgb, static_cast<float>(cover_x * cover_y) * alpha);
      }
    }
  }
  // One pixel, `alpha` of `color`.
  void blend(int px, int py, const Color & color, float alpha) { blendRgb(px, py, color.toSrgb8(), alpha); }
  // The same with the colour already as 8-bit sRGB. The picture holds
  // encoded values: a shape's edge coverage mixes in that space.
  void blendRgb(int px, int py, const std::array<uint8_t, 3> & rgb, float alpha) {
    if (alpha <= 0.0f) return;
    float * p = &rgb_[(static_cast<size_t>(py) * static_cast<size_t>(width_) + static_cast<size_t>(px)) * 3];
    p[0] += (static_cast<float>(rgb[0]) - p[0]) * alpha;
    p[1] += (static_cast<float>(rgb[1]) - p[1]) * alpha;
    p[2] += (static_cast<float>(rgb[2]) - p[2]) * alpha;
  }
  // As canvas reads an image: bytes R, G, B, A.
  std::vector<unsigned char> rgba() const {
    std::vector<unsigned char> out(static_cast<size_t>(width_) * static_cast<size_t>(height_) * 4);
    for (size_t i = 0, j = 0; i < rgb_.size(); i += 3, j += 4) {
      for (size_t k = 0; k < 3; k++) out[j + k] = static_cast<unsigned char>(std::clamp(rgb_[i + k] + 0.5f, 0.0f, 255.0f));
      out[j + 3] = 255;
    }
    return out;
  }

 private:
  int width_, height_;
  std::vector<float> rgb_;
};

class CanvasRasterizer : public CellRasterizer {
 public:
  CanvasRasterizer(std::string family, bool cell_shapes) : family_(family), fonts_(std::move(family)), cell_shapes_(cell_shapes) {
#ifdef CELLUI_TEXT_PROVIDER
    provider_ = text::switchedTextProvider();
#endif
  }

  Image render(const CellBuffer & cells, const std::vector<ImagePlacement> & images, int row, int col, int rows, int cols, int cell_h,
               int cell_w, int scale, Color default_fg, Color default_bg,
               const std::vector<TextRun> & runs) override {
    scale = std::max(1, scale);
    Image out;
    out.width = std::max(1, cols * cell_w / scale);
    out.height = std::max(1, rows * cell_h / scale);
    out.pixels.assign(static_cast<size_t>(out.width) * static_cast<size_t>(out.height), Image::pack(0, 0, 0));
    // Everything but text is drawn here, in pixels of the smaller picture.
    const double s = scale, w = cell_w / s, h = cell_h / s;
    Pixels px(out.width, out.height, default_bg);
    int r_lo = std::max(row, 0), r_hi = std::min(row + rows, cells.rows());
    int c_lo = std::max(col, 0), c_hi = std::min(col + cols, cells.cols());
    bool any_text = false;
    for (int r = r_lo; r < r_hi; r++) {
      for (int c = c_lo; c < c_hi; c++) {
        const CellBuffer::Cell & cell = cells.at(r, c);
        double x = (c - col) * w, y = (r - row) * h;
        if (cell.image > 0) {
          if (static_cast<size_t>(cell.image) <= images.size()) drawImageCell(px, images[static_cast<size_t>(cell.image - 1)], r, c, x, y, w, h, s, cell_h, cell_w);
          continue;
        }
        if (cell.continuation) continue;
        if (cell.bg) px.fill(x, y, w, h, *cell.bg);
        if (!drawShape(px, cell, x, y, w, h, cell.fg.value_or(default_fg)) || (cell.text_run > 0 && !runs.empty())) any_text = true;
      }
    }
    auto rgba = px.rgba();
    bool provided = false;
#ifdef CELLUI_TEXT_PROVIDER
    provided = provider_ != nullptr;
    if (any_text && provided) setText(rgba, cells, runs, row, col, r_lo, r_hi, c_lo, c_hi, out.width, out.height, w, h, default_fg);
#endif
    if (any_text && !provided) drawText(rgba, cells, runs, row, col, r_lo, r_hi, c_lo, c_hi, out.width, out.height, s, cell_h, cell_w, default_fg);
    for (size_t i = 0; i < out.pixels.size(); i++) out.pixels[i] = Image::pack(rgba[4 * i], rgba[4 * i + 1], rgba[4 * i + 2]);
    return out;
  }

 private:
  // The part of a picture one cell shows, sampled at each pixel's centre.
  static void drawImageCell(Pixels & px, const ImagePlacement & p, int r, int c, double x, double y, double w, double h, double s,
                            int cell_h, int cell_w) {
    const Image & img = *p.image;
    if (img.width <= 0 || img.height <= 0) return;
    int ix0, ix1, iy0, iy1;
    img.pixelSpan(c - p.col, 1, cell_w, true, ix0, ix1);
    img.pixelSpan(r - p.row, 1, cell_h, false, iy0, iy1);
    if (ix1 <= ix0 || iy1 <= iy0) return;
    (void)s;
    for (int py = static_cast<int>(std::floor(y)); py < static_cast<int>(std::ceil(y + h)); py++) {
      for (int pxl = static_cast<int>(std::floor(x)); pxl < static_cast<int>(std::ceil(x + w)); pxl++) {
        double u = std::clamp((pxl + 0.5 - x) / w, 0.0, 0.999), v = std::clamp((py + 0.5 - y) / h, 0.0, 0.999);
        int sx = ix0 + static_cast<int>(u * (ix1 - ix0)), sy = iy0 + static_cast<int>(v * (iy1 - iy0));
        uint32_t src = img.pixels[static_cast<size_t>(sy) * static_cast<size_t>(img.width) + static_cast<size_t>(sx)];
        px.fill(pxl, py, 1, 1, Color(Image::red(src), Image::green(src), Image::blue(src)), Image::alpha(src) / 255.0f);
      }
    }
  }

  // Render geometric Unicode characters as exact shapes when requested, even
  // when the font does not provide them. False for ordinary text.
  bool drawShape(Pixels & px, const CellBuffer::Cell & cell, double x, double y, double w, double h, const Color & fg) {
    uint32_t cp = firstCodepoint(cell.text);
    if (cp == 0 || cp == ' ') return true;
    if (!cell_shapes_) return false;
    if (cp == 0x2588) {
      px.fill(x, y, w, h, fg);
    } else if (cp >= 0x2581 && cp <= 0x2587) {  // lower eighths
      double part = h * (cp - 0x2580) / 8.0;
      px.fill(x, y + h - part, w, part, fg);
    } else if (cp >= 0x2589 && cp <= 0x258F) {  // left eighths
      px.fill(x, y, w * (0x2590 - cp) / 8.0, h, fg);
    } else if (cp == 0x2580) {
      px.fill(x, y, w, h / 2, fg);
    } else if (cp == 0x2590) {
      px.fill(x + w / 2, y, w / 2, h, fg);
    } else if (cp >= 0x2591 && cp <= 0x2593) {  // shades
      px.fill(x, y, w, h, fg, static_cast<float>(cp - 0x2590) / 4.0f);
    } else if (cp >= 0x2800 && cp <= 0x28FF) {  // braille: dots 1-3 and 7 left, 4-6 and 8 right
      static const int kDotRow[8] = {0, 1, 2, 0, 1, 2, 3, 3}, kDotCol[8] = {0, 0, 0, 1, 1, 1, 0, 1};
      uint32_t bits = cp - 0x2800;
      for (int d = 0; d < 8; d++) {
        if (!(bits & (1u << d))) continue;
        px.fill(x + w * (0.25 + 0.5 * kDotCol[d]) - w / 8, y + h * (0.125 + 0.25 * kDotRow[d]) - h / 16, w / 4, h / 8, fg);
      }
    } else {
      return false;
    }
    return true;
  }

#ifdef CELLUI_TEXT_PROVIDER
  // The glyphs and underlines of the cells with the text provider: each cell's character shaped alone, its left edge and
  // baseline on whole pixels. `w` x `h` is a cell of the picture.
  void setText(std::vector<unsigned char> & rgba, const CellBuffer & cells, const std::vector<TextRun> & runs, int row, int col, int r_lo, int r_hi, int c_lo, int c_hi,
               int width, int height, double w, double h, const Color & default_fg) {
    measure(w, h);
    Pixels none(1, 1, Color());
    for (int r = r_lo; r < r_hi; r++) {
      const int top = static_cast<int>(std::lround((r - row) * h));
      for (int c = c_lo; c < c_hi; c++) {
        const CellBuffer::Cell & cell = cells.at(r, c);
        if (cell.image > 0 || cell.continuation || drawShape(none, cell, 0, 0, 1, 1, Color())) continue;
        const int left = static_cast<int>(std::lround((c - col) * w));
        const auto fg = cell.fg.value_or(default_fg).toSrgb8();
        const uint8_t ink[3] = {static_cast<uint8_t>(fg[0]), static_cast<uint8_t>(fg[1]), static_cast<uint8_t>(fg[2])};
        if (cell.underline) {
          const int thickness = std::max(1, static_cast<int>(std::lround(h / 14.0)));
          const int y0 = top + static_cast<int>(std::lround(h)) - 2 * thickness;
          const int wide = std::max(1, utf8::displayWidth(cell.text));
          for (int y = y0; y < y0 + thickness; y++)
            for (int x = left; x < left + static_cast<int>(std::lround(wide * w)); x++) blend(rgba, width, height, x, y, ink, 255, 255);
        }
        stamp(rgba, width, height, glyphOf(cell, w), left, top, ink);
      }
    }
    forWholeBlocks(cells, runs, [&](const term::TextBlock & block, int scale, const uint8_t (&ink)[3]) {
      text::Font font;
      font.family = family_;
      font.pixels = provided_size_ * scale;
      font.weight = block.pen.bold() ? 700 : 400;
      font.italic = block.pen.italic;
      const text::Shaped line = provider_->shape(block.text, font);
      const int baseline = static_cast<int>(std::lround(scale * h / 2.0 + (line.ascent - line.descent) / 2.0));
      const int left = static_cast<int>(std::lround((block.col - col) * w)), top = static_cast<int>(std::lround((block.row - row) * h));
      if (block.pen.underline) {
        const int thickness = std::max(1, static_cast<int>(std::lround(scale * h / 14.0)));
        const int y0 = top + static_cast<int>(std::lround(scale * h)) - 2 * thickness;
        for (int y = y0; y < y0 + thickness; y++)
          for (int x = left; x < left + static_cast<int>(std::lround(block.cells * w)); x++) blend(rgba, width, height, x, y, ink, 255, 255);
      }
      stamp(rgba, width, height, provider_->draw(line, 0.0, baseline), left, top, ink);
    }, default_fg);
  }

  static void blend(std::vector<unsigned char> & rgba, int width, int height, int x, int y, const uint8_t * colour, int alpha, int under) {
    if (x < 0 || y < 0 || x >= width || y >= height || alpha <= 0) return;
    unsigned char * to = &rgba[(static_cast<size_t>(y) * static_cast<size_t>(width) + static_cast<size_t>(x)) * 4];
    for (int k = 0; k < 3; k++) to[k] = static_cast<unsigned char>(std::min(255, colour[k] * under / 255 + (to[k] * (255 - alpha) + 127) / 255));
  }

  // A drawn character, its origin at (left, top) of the picture.
  static void stamp(std::vector<unsigned char> & rgba, int width, int height, const text::Coverage & glyph, int left, int top,
                    const uint8_t (&ink)[3]) {
    for (int y = 0; y < glyph.height; y++)
      for (int x = 0; x < glyph.width; x++) {
        const auto i = static_cast<size_t>(y) * static_cast<size_t>(glyph.width) + static_cast<size_t>(x);
        const int a = glyph.mask[i];
        blend(rgba, width, height, left + glyph.left + x, top + glyph.top + y, ink, a, a);
        // A colour glyph is premultiplied: its colours are added whole.
        if (!glyph.colour.empty()) {
          blend(rgba, width, height, left + glyph.left + x, top + glyph.top + y, &glyph.colour[i * 4], glyph.colour[i * 4 + 3], 255);
        }
      }
  }

  // The size at which the font's advance is a cell's width (and its height fits the cell), and the baseline that has its
  // text in the middle of the cell, measured once per cell size.
  void measure(double w, double h) {
    if (w == provided_w_ && h == provided_h_) return;
    provided_w_ = w;
    provided_h_ = h;
    glyphs_.clear();
    text::Font font;
    font.family = family_;
    font.pixels = 100.0;
    const double advance = provider_->shape("MMMMMMMMMM", font).advance / 10.0;
    provided_size_ = h * 0.8;
    if (advance > 0) provided_size_ = std::min(provided_size_, 100.0 * w / advance);
    font.pixels = provided_size_;
    const text::Shaped line = provider_->shape("M", font);
    baseline_ = static_cast<int>(std::lround(h / 2.0 + (line.ascent - line.descent) / 2.0));
  }

  // A cell's character, drawn once for each weight and slant: relative to the cell's left top corner.
  const text::Coverage & glyphOf(const CellBuffer::Cell & cell, double w) {
    std::string key = cell.text;
    key.push_back(static_cast<char>('0' + (cell.bold() ? 1 : 0) + (cell.italic ? 2 : 0)));
    if (auto found = glyphs_.find(key); found != glyphs_.end()) return found->second;
    if (glyphs_.size() >= 4096) glyphs_.clear();
    text::Font font;
    font.family = family_;
    font.pixels = provided_size_;
    font.weight = cell.bold() ? 700 : 400;
    font.italic = cell.italic;
    const double room = std::max(1, utf8::displayWidth(cell.text)) * w;
    text::Shaped line = provider_->shape(cell.text, font);
    // Shrunk to its cells if its font draws it wider.
    if (line.advance > room + 0.5) {
      font.pixels *= room / line.advance;
      line = provider_->shape(cell.text, font);
    }
    // An application's character is centred in its cells.
    const double x = applicationFontFamily(firstCodepoint(cell.text)) ? std::floor((room - line.advance) / 2.0 + 0.5) : 0.0;
    return glyphs_.emplace(std::move(key), provider_->draw(line, x, baseline_)).first->second;
  }
#endif

  // The text, a cell at a time in runs of one colour and weight, over the picture,
  // in the system's font sized so that its advance is a cell's width.
  void drawText(std::vector<unsigned char> & rgba, const CellBuffer & cells, const std::vector<TextRun> & runs, int row, int col, int r_lo, int r_hi, int c_lo, int c_hi,
                int width, int height, double s, int cell_h, int cell_w, const Color & default_fg) {
    auto context = cellui::nativeContext(static_cast<unsigned>(width), static_cast<unsigned>(height));
    canvas::Context & ctx = *context;
    canvas::ImageData base(rgba.data(), static_cast<unsigned>(width), static_cast<unsigned>(height), 4);
    ctx.drawImage(base, 0, 0, width, height);
    drawTextRuns(ctx, cells, row, col, r_lo, r_hi, c_lo, c_hi, s, cell_h, cell_w, default_fg);
    drawBlocks(ctx, cells, runs, row, col, cell_h, cell_w, default_fg);
    // The surface's own layout is bytes B, G, R, A (opaque here).
    auto result = ctx.getDefaultSurface().createImage(1.0f);
    const canvas::ImageData & data = result->getData();
    if (data.getNumChannels() != 4 || static_cast<int>(data.getWidth()) != width || static_cast<int>(data.getHeight()) != height) return;
    const unsigned char * src = data.getData();
    for (size_t i = 0; i < rgba.size(); i += 4) {
      rgba[i] = src[i + 2];
      rgba[i + 1] = src[i + 1];
      rgba[i + 2] = src[i];
    }
  }


  // The glyphs and underlines of the cells, drawn on `ctx` over whatever it holds.
  void drawTextRuns(canvas::Context & ctx, const CellBuffer & cells, int row, int col, int r_lo, int r_hi, int c_lo, int c_hi, double s,
                    int cell_h, int cell_w, const Color & default_fg) {
    ctx.scale(1.0 / s, 1.0 / s);
    ctx.font.family = family_;
    ctx.font.size = fontSize(ctx, cell_h, cell_w);
    ctx.textBaseline = canvas::TextBaseline::MIDDLE;
    for (int r = r_lo; r < r_hi; r++) {
      for (int c = c_lo; c < c_hi;) {
        const CellBuffer::Cell & first = cells.at(r, c);
        Pixels none(1, 1, Color());
        if (first.image > 0 || first.continuation || drawShape(none, first, 0, 0, 1, 1, Color())) {
          c++;
          continue;
        }
        Color fg = first.fg.value_or(default_fg);
        auto fg8 = fg.toSrgb8();
        ctx.fillStyle = canvas::Color(fg8[0] / 255.0f, fg8[1] / 255.0f, fg8[2] / 255.0f, 1.0f);
        ctx.font.weight = first.bold() ? "bold" : "normal";
        ctx.font.style = first.italic ? canvas::Font::ITALIC : canvas::Font::NORMAL_STYLE;
        auto draw = [&](const std::string & text, int at, const std::string & family) {
          if (text.empty()) return;
          ctx.font.family = family;
          ctx.fillText(text, (at - col) * cell_w, (r - row) * cell_h + cell_h / 2.0);
        };
        for (; c < c_hi; c++) {
          const CellBuffer::Cell & cell = cells.at(r, c);
          if (cell.continuation) continue;
          Color cell_fg = cell.fg.value_or(default_fg);
          if (cell.image > 0 || cell.bold() != first.bold() || cell.italic != first.italic || cell_fg.toSrgb8() != fg8 || drawShape(none, cell, 0, 0, 1, 1, Color()))
            break;
          // Under the character however it is drawn below, over all of its cells.
          if (cell.underline) {
            const double thickness = std::max(1.0, cell_h / 14.0);
            const int wide = std::max(1, utf8::displayWidth(cell.text));
            ctx.fillRect((c - col) * cell_w, (r - row) * cell_h + cell_h - 2.0 * thickness, wide * cell_w, thickness);
          }
          if (const std::string * own = applicationFontFamily(firstCodepoint(cell.text))) {
            // Centred in its cells, or shrunk to them, and on the cell font's baseline.
            const double baseline = (r - row) * cell_h + cell_h / 2.0 + middleToBaseline(ctx);
            const float size = ctx.font.size;
            const double room = std::max(1, utf8::displayWidth(cell.text)) * cell_w;
            ctx.font.family = *own;
            double advance = textAdvance(ctx, cell.text);
            if (advance > room) {
              ctx.font.size = static_cast<float>(size * room / advance);
              advance = room;
            }
            ctx.textBaseline = canvas::TextBaseline::ALPHABETIC;
            ctx.fillText(cell.text, (c - col) * cell_w + (room - advance) / 2.0, baseline - applicationFontRaise(firstCodepoint(cell.text)) * ctx.font.size);
            ctx.textBaseline = canvas::TextBaseline::MIDDLE;
            ctx.font.family = family_;
            ctx.font.size = size;
            continue;
          }
          const std::string & other = fonts_.familyFor(firstCodepoint(cell.text));
          if (!other.empty()) {
            // A character of another font stands alone in its cell.
            // Shrunk to its cell if its font draws it wider.
            float size = ctx.font.size;
            ctx.font.family = other;
            double glyph_width = ctx.measureText(cell.text).width;
            int cells_wide = std::max(1, utf8::displayWidth(cell.text));
            if (glyph_width > cells_wide * cell_w) ctx.font.size = static_cast<float>(size * cells_wide * cell_w / glyph_width);
            draw(cell.text, c, other);
            ctx.font.size = size;
            continue;
          }
          // One cell at a time, so the glyphs sit on the grid whatever the
          // font's advances are (a space is not always as wide as a letter).
          if (cell.text != " ") draw(cell.text, c, family_);
        }
      }
    }
  }

  // Calls fn(block, scale, ink) for each character of the scaled runs that shows in its block.
  template <class F>
  void forWholeBlocks(const CellBuffer & cells, const std::vector<TextRun> & runs, F fn, const Color & default_fg) const {
    for (size_t i = 0; i < runs.size(); i++) {
      const int scale = term::blockScale(runs[i]);
      if (!scale) continue;
      for (const term::TextBlock & block : term::textBlocks(runs[i], scale)) {
        // As the terminal shows it: whole, or not at all.
        bool whole = block.row >= 0 && block.col >= 0 && block.row + scale <= cells.rows() && block.col + block.cells <= cells.cols();
        for (int r = block.row; whole && r < block.row + scale; r++) {
          for (int c = block.col; c < block.col + block.cells; c++) whole &= cells.at(r, c).text_run == static_cast<int>(i) + 1;
        }
        if (!whole) continue;
        const CellBuffer::Cell & under = cells.at(block.row, block.col);
        const auto fg = (under.fg == runs[i].fg ? block.pen.fg : under.fg).value_or(default_fg).toSrgb8();
        const uint8_t ink[3] = {static_cast<uint8_t>(fg[0]), static_cast<uint8_t>(fg[1]), static_cast<uint8_t>(fg[2])};
        fn(block, scale, ink);
      }
    }
  }

  // The characters of scaled runs, in the context drawTextRuns() has set up.
  void drawBlocks(canvas::Context & ctx, const CellBuffer & cells, const std::vector<TextRun> & runs, int row, int col, int cell_h,
                  int cell_w, const Color & default_fg) {
    const float size = fontSize(ctx, cell_h, cell_w);
    forWholeBlocks(cells, runs, [&](const term::TextBlock & block, int scale, const uint8_t (&ink)[3]) {
      ctx.fillStyle = canvas::Color(ink[0] / 255.0f, ink[1] / 255.0f, ink[2] / 255.0f, 1.0f);
      ctx.font.family = family_;
      ctx.font.size = size * static_cast<float>(scale);
      ctx.font.weight = block.pen.bold() ? "bold" : "normal";
      ctx.font.style = block.pen.italic ? canvas::Font::ITALIC : canvas::Font::NORMAL_STYLE;
      if (block.pen.underline) {
        const double thickness = std::max(1.0, scale * cell_h / 14.0);
        ctx.fillRect((block.col - col) * cell_w, (block.row - row + scale) * cell_h - 2.0 * thickness, block.cells * cell_w, thickness);
      }
      ctx.fillText(block.text, (block.col - col) * cell_w, (block.row - row) * cell_h + scale * cell_h / 2.0);
    }, default_fg);
    ctx.font.size = size;
  }

  // The size at which the font's advance is a cell's width (and its height
  // fits the cell), measured once per cell size.
  float fontSize(canvas::Context & ctx, int cell_h, int cell_w) {
    if (cell_h != measured_h_ || cell_w != measured_w_) {
      measured_h_ = cell_h;
      measured_w_ = cell_w;
      ctx.font.size = 100.0f;
      double advance = ctx.measureText("MMMMMMMMMM").width / 10.0;
      font_size_ = static_cast<float>(cell_h) * 0.8f;
      if (advance > 0) font_size_ = std::min(font_size_, static_cast<float>(100.0 * cell_w / advance));
    }
    return font_size_;
  }

  std::string family_;
  FontFallback fonts_;
  bool cell_shapes_;
  int measured_h_ = 0, measured_w_ = 0;
  float font_size_ = 0;
#ifdef CELLUI_TEXT_PROVIDER
  std::unique_ptr<text::TextProvider> provider_;  // null: canvas sets the text
  std::map<std::string, text::Coverage> glyphs_;
  double provided_w_ = 0, provided_h_ = 0, provided_size_ = 0;
  int baseline_ = 0;
#endif
};

}  // namespace

std::unique_ptr<CellRasterizer> canvasRasterizer(const std::string & family, bool cell_shapes) { return std::make_unique<CanvasRasterizer>(family, cell_shapes); }

}  // namespace cellui
