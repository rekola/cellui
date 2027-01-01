#include "Painter.h"

#include "TextMargin.h"

#include <algorithm>
#include <cmath>
#include <optional>
#include <utility>

namespace cellui::win32 {

namespace {

D2D1_COLOR_F colorOf(const Color & c, float alpha = 1.0f) {
  return D2D1::ColorF(c.getRed() / 255.0f, c.getGreen() / 255.0f, c.getBlue() / 255.0f, alpha);
}

}  // namespace

std::unique_ptr<Painter> Painter::create(HWND hwnd, const std::string & font, double font_points, const WindowState & state) {
  std::unique_ptr<Painter> p(new Painter());
  p->hwnd_ = hwnd;
  p->font_ = font;
  p->font_points_ = font_points;
  p->state_ = state;
  if (FAILED(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, __uuidof(ID2D1Factory), nullptr, reinterpret_cast<void **>(p->d2d.put())))) return nullptr;
  if (!createTextFactory(p->dwrite)) return nullptr;
  p->application_fonts_.load(*p->dwrite.get());
  p->makeFonts();
  if (!p->formats[0] || !p->createTarget()) return nullptr;
  return p;
}

bool Painter::createTarget() {
  if (target && brush) return true;
  // Pixels are the unit: the target is 96 dpi whatever the monitor's.
  const D2D1_RENDER_TARGET_PROPERTIES rt = D2D1::RenderTargetProperties(D2D1_RENDER_TARGET_TYPE_DEFAULT, D2D1::PixelFormat(), 96.0f, 96.0f);
  const D2D1_HWND_RENDER_TARGET_PROPERTIES hw = D2D1::HwndRenderTargetProperties(
      hwnd_, D2D1::SizeU(static_cast<UINT32>(std::max(state_.width, 1)), static_cast<UINT32>(std::max(state_.height, 1))));
  if (FAILED(d2d->CreateHwndRenderTarget(rt, hw, target.put())) || FAILED(target->CreateSolidColorBrush(D2D1::ColorF(0), brush.put()))) {
    dropTarget();
    return false;
  }
  // Text is drawn with ClearType where the system has it turned on.
  target->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_DEFAULT);
  return true;
}

void Painter::dropTarget() {
  brush.reset();
  bitmaps.clear();
  target.reset();
}

void Painter::follow(const WindowState & state) {
  const WindowState before = std::exchange(state_, state);
  if (state.dpi != before.dpi) {
    makeFonts();
    bitmaps.clear();
  }
  if (target && (state.width != before.width || state.height != before.height) &&
      FAILED(target->Resize(D2D1::SizeU(static_cast<UINT32>(std::max(state.width, 1)), static_cast<UINT32>(std::max(state.height, 1))))))
    dropTarget();
}

void Painter::setFrame(const CellBuffer & cells, const CursorRequest & caret, const std::vector<ImagePlacement> & pictures, const FrameInfo * info) {
  frame = cells;
  cursor = caret;
  images = pictures;
  layers = info ? info->backdrops : std::vector<BackdropLayer>();
  elevations = info ? info->elevations : std::vector<ElevatedArea>();
  shiftByPixels(layers, elevations, cell_w, cell_h);
  std::stable_sort(elevations.begin(), elevations.end(), [](const ElevatedArea & a, const ElevatedArea & b) { return a.elevation < b.elevation; });
  text_runs = info ? info->text_runs : std::vector<TextRun>();
}

// The text formats at the monitor's DPI.
void Painter::makeFonts() {
  cell_w = state_.cell.width;
  cell_h = state_.cell.height;
  font_size = fontPixels(font_points_, state_.dpi);
  weighted.clear();
  const std::wstring family = widen(font_);
  for (int i = 0; i < 4; i++) {
    DWRITE_FONT_WEIGHT weight = (i & 1) ? DWRITE_FONT_WEIGHT_BOLD : DWRITE_FONT_WEIGHT_NORMAL;
    DWRITE_FONT_STYLE style = (i & 2) ? DWRITE_FONT_STYLE_ITALIC : DWRITE_FONT_STYLE_NORMAL;
    dwrite->CreateTextFormat(family.c_str(), nullptr, weight, style, DWRITE_FONT_STRETCH_NORMAL, font_size, L"", formats[i].put());
    if (formats[i]) {
      formats[i]->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
    }
    dwrite->CreateTextFormat(L"Segoe UI", nullptr, weight, style, DWRITE_FONT_STRETCH_NORMAL, font_size, L"", proportional[i].put());
    if (proportional[i]) proportional[i]->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
  }
}

// A picture's Direct2D bitmap, made again when its version changed.
ID2D1Bitmap * Painter::bitmapFor(const ImagePlacement & placement) {
  if (!placement.image || !target) return nullptr;
  Bitmap & b = bitmaps[placement.key];
  if (b.bitmap && b.version == placement.image->version) return b.bitmap.get();
  const Image & image = *placement.image;
  if (image.width <= 0 || image.height <= 0 || image.pixels.size() < static_cast<size_t>(image.width) * static_cast<size_t>(image.height)) return nullptr;
  D2D1_BITMAP_PROPERTIES props = D2D1::BitmapProperties(D2D1::PixelFormat(DXGI_FORMAT_R8G8B8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED));
  b.bitmap.reset();
  if (FAILED(target->CreateBitmap(D2D1::SizeU(static_cast<UINT32>(image.width), static_cast<UINT32>(image.height)), image.pixels.data(),
                                  static_cast<UINT32>(image.width) * 4, props, b.bitmap.put())))
    return nullptr;
  b.version = image.version;
  return b.bitmap.get();
}

// The face for a weight and slant: the four made at start for normal and
// bold, any other made on first use.
IDWriteTextFormat * Painter::textFormat(bool prop, int weight, bool italic) {
  if (weight == kWeightNormal || weight == kWeightBold) return (prop ? proportional : formats)[(weight == kWeightBold ? 1 : 0) | (italic ? 2 : 0)].get();
  Com<IDWriteTextFormat> & slot = weighted[(weight * 2 + (italic ? 1 : 0)) * 2 + (prop ? 1 : 0)];
  if (!slot) {
    std::wstring family = prop ? std::wstring(L"Segoe UI") : widen(font_);
    dwrite->CreateTextFormat(family.c_str(), nullptr, static_cast<DWRITE_FONT_WEIGHT>(weight), italic ? DWRITE_FONT_STYLE_ITALIC : DWRITE_FONT_STYLE_NORMAL,
                             DWRITE_FONT_STRETCH_NORMAL, font_size, L"", slot.put());
    if (slot) slot->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
  }
  return slot.get();
}

void Painter::drawTextRun(const TextRun & run, float x, float y, int box_cols, const Color & fg) {
  IDWriteTextFormat * format = textFormat(run.font == TextFont::PROPORTIONAL, run.weight, run.italic);
  if (!format) return;
  const float w = static_cast<float>(box_cols * cell_w), h = static_cast<float>(cell_h);
  std::wstring text = widen(run.text);
  Com<IDWriteTextLayout> layout;
  if (FAILED(dwrite->CreateTextLayout(text.c_str(), static_cast<UINT32>(text.size()), format, w, h, layout.put()))) return;
  if (run.underline) layout->SetUnderline(TRUE, DWRITE_TEXT_RANGE{ 0, static_cast<UINT32>(text.size()) });
  // The emphasised parts (byte ranges of the UTF-8 text, so their places in the UTF-16 one are counted), bold and in
  // their own colour: a brush as the drawing effect of the range.
  auto utf16_at = [&](int byte) { return static_cast<UINT32>(widen(run.text.substr(0, static_cast<size_t>(std::max(0, byte)))).size()); };
  if (!run.emphasis.empty()) {
    Com<ID2D1SolidColorBrush> emphasis_brush;
    if (run.emphasis_fg) rt_->CreateSolidColorBrush(colorOf(tinted(*run.emphasis_fg, x, y, w, h)), emphasis_brush.put());
    for (size_t r = 0; r < run.emphasis.size(); r++) {
      const auto [from, to] = run.emphasis[r];
      UINT32 start = utf16_at(from), end = utf16_at(to);
      if (end <= start) continue;
      DWRITE_TEXT_RANGE range{ start, end - start };
      if (run.emphasis_bold) layout->SetFontWeight(DWRITE_FONT_WEIGHT_BOLD, range);
      Com<ID2D1SolidColorBrush> own;
      if (r < run.emphasis_colors.size()) rt_->CreateSolidColorBrush(colorOf(tinted(run.emphasis_colors[r], x, y, w, h)), own.put());
      if (own) layout->SetDrawingEffect(own.get(), range);
      else if (emphasis_brush) layout->SetDrawingEffect(emphasis_brush.get(), range);
    }
  }
  for (const auto & [from, to] : run.italic_ranges) {
    const UINT32 start = utf16_at(from), end = utf16_at(to);
    if (end > start) layout->SetFontStyle(DWRITE_FONT_STYLE_ITALIC, DWRITE_TEXT_RANGE{ start, end - start });
  }
  // An application's font has its own line box; the run stays on the baseline it had without.
  DWRITE_LINE_METRICS own_line{};
  UINT32 lines = 0;
  layout->GetLineMetrics(&own_line, 1, &lines);
  DWRITE_TEXT_METRICS own_metrics{};
  layout->GetMetrics(&own_metrics);
  const bool borrowed = application_fonts_.apply(*layout.get(), text);
  DWRITE_TEXT_METRICS natural;
  TextRoom room{ 0, w };
  if (run.font == TextFont::PROPORTIONAL && SUCCEEDED(layout->GetMetrics(&natural)))
    room = textRoom(w, natural.widthIncludingTrailingWhitespace, run.align, textMargin(state_.scale()));
  const float left = static_cast<float>(room.left), width = static_cast<float>(room.width);
  layout->SetMaxWidth(width);
  if (run.align == TextAlign::RIGHT) layout->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_TRAILING);
  else if (run.align == TextAlign::CENTER) layout->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
  if (run.overflow == TextOverflow::ELLIPSIS) {
    Com<IDWriteInlineObject> sign;
    if (SUCCEEDED(dwrite->CreateEllipsisTrimmingSign(layout.get(), sign.put()))) {
      DWRITE_TRIMMING trimming = { DWRITE_TRIMMING_GRANULARITY_CHARACTER, 0, 0 };
      layout->SetTrimming(&trimming, sign.get());
    }
  }
  DWRITE_TEXT_METRICS metrics;
  float top = 0;
  if (SUCCEEDED(layout->GetMetrics(&metrics))) top = std::max(0.0f, (h - metrics.height) / 2.0f);
  DWRITE_LINE_METRICS line{};
  if (borrowed && SUCCEEDED(layout->GetLineMetrics(&line, 1, &lines)))
    top = std::max(0.0f, (h - own_metrics.height) / 2.0f) + own_line.baseline - line.baseline;
  brush->SetColor(colorOf(tinted(fg, x, y, w, h)));
  rt_->PushAxisAlignedClip(D2D1::RectF(x + left, y, x + left + width, y + h), D2D1_ANTIALIAS_MODE_ALIASED);
  rt_->DrawTextLayout(D2D1::Point2F(x + left, y + top), layout.get(), brush.get(), D2D1_DRAW_TEXT_OPTIONS_ENABLE_COLOR_FONT);
  rt_->PopAxisAlignedClip();
}

// A cell's character that an application's font draws: centred in its cells, or shrunk to them, on the cells' baseline.
// False, having drawn nothing, for any other.
bool Painter::drawBorrowedGlyph(const std::wstring & text, IDWriteTextFormat & format, float x, float y, float room) {
  if (applicationFonts().empty()) return false;
  Com<IDWriteTextLayout> layout;
  if (FAILED(dwrite->CreateTextLayout(text.c_str(), static_cast<UINT32>(text.size()), &format, room, static_cast<float>(cell_h), layout.put())) ||
      !application_fonts_.apply(*layout.get(), text))
    return false;
  DWRITE_TEXT_METRICS metrics;
  if (SUCCEEDED(layout->GetMetrics(&metrics)) && metrics.width > room)
    layout->SetFontSize(font_size * room / metrics.width, DWRITE_TEXT_RANGE{ 0, static_cast<UINT32>(text.size()) });
  layout->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
  DWRITE_LINE_METRICS line{};
  UINT32 lines = 0;
  layout->GetLineMetrics(&line, 1, &lines);
  const float raise = applicationFontRaise(text.size() > 1 && text[0] >= 0xD800 && text[0] < 0xDC00
                                                 ? 0x10000u + ((text[0] - 0xD800u) << 10) + (text[1] - 0xDC00u)
                                                 : static_cast<uint32_t>(text[0]));
  rt_->DrawTextLayout(D2D1::Point2F(x, y + state_.cell.baseline - line.baseline - raise * font_size), layout.get(), brush.get(), D2D1_DRAW_TEXT_OPTIONS_ENABLE_COLOR_FONT);
  return true;
}

void Painter::drawCells(const CellBuffer & cells, bool transparent, int origin_row, int origin_col, double shift_x, double shift_y, const CellRange * only) {
  const Color default_fg = state_.fg;
  const float w = static_cast<float>(cell_w), h = static_cast<float>(cell_h);
  int r0 = 0, r1 = cells.rows(), c0 = 0, c1 = cells.cols();
  if (only) {
    r0 = std::max(r0, only->row - origin_row);
    r1 = std::min(r1, only->row + only->rows - origin_row);
    c0 = std::max(c0, only->col - origin_col);
    c1 = std::min(c1, only->col + only->cols - origin_col);
  }
  for (int r = r0; r < r1; r++) {
    const float y = static_cast<float>((origin_row + r) * cell_h - shift_y);
    const auto left = [&](int c) { return static_cast<float>((origin_col + c) * cell_w - shift_x); };
    // All of the row's first, as a text run or a wide character reaches over more than one cell.
    for (int c = c0; c < c1; c++) {
      const CellBuffer::Cell & cell = cells.at(r, c);
      if (!cell.bg || (transparent && CellBuffer::isBlank(cell))) continue;
      const float x = left(c);
      brush->SetColor(colorOf(tinted(*cell.bg, x, y, w, h)));
      rt_->FillRectangle(D2D1::RectF(x, y, x + w, y + h), brush.get());
    }
    for (int c = c0; c < c1; c++) {
      const CellBuffer::Cell & cell = cells.at(r, c);
      if (transparent && CellBuffer::isBlank(cell)) continue;
      const float x = left(c);
      // Its pictures are placed in `cells`, wherever those are on the screen.
      if (cell.image > 0 && static_cast<size_t>(cell.image) <= images.size()) {
        const ImagePlacement & p = images[static_cast<size_t>(cell.image - 1)];
        if (ID2D1Bitmap * bitmap = bitmapFor(p)) {
          const Image & image = *p.image;
          int lo_x, hi_x, lo_y, hi_y;
          image.pixelSpan(c - p.col, 1, cell_w, true, lo_x, hi_x);
          image.pixelSpan(r - p.row, 1, cell_h, false, lo_y, hi_y);
          if (hi_x > lo_x && hi_y > lo_y) {
            rt_->DrawBitmap(bitmap, D2D1::RectF(x, y, x + w, y + h), 1.0f,
                               image.stretched() ? D2D1_BITMAP_INTERPOLATION_MODE_LINEAR : D2D1_BITMAP_INTERPOLATION_MODE_NEAREST_NEIGHBOR,
                               D2D1::RectF(static_cast<float>(lo_x), static_cast<float>(lo_y), static_cast<float>(hi_x), static_cast<float>(hi_y)));
          }
        }
        continue;
      }
      if (cell.continuation) continue;
      Color fg = cell.fg ? *cell.fg : default_fg;
      if (cell.text_run > 0) {
        // The run is laid out once, from its first cell over all it marks.
        if (c == c0 || cells.at(r, c - 1).text_run != cell.text_run) {
          int end = c + 1;
          while (end < cells.cols() && cells.at(r, end).text_run == cell.text_run) end++;
          if (static_cast<size_t>(cell.text_run) <= text_runs.size()) {
            const TextRun & run = text_runs[static_cast<size_t>(cell.text_run - 1)];
            drawTextRun(run, x, y, end - c, run.fg.value_or(default_fg));
          }
        }
        continue;
      }
      bool blank = cell.text.empty() || cell.text == " ";
      if (!blank) {
        // A double-width character spans its continuation cell too.
        bool wide = c + 1 < cells.cols() && cells.at(r, c + 1).continuation;
        std::wstring text = widen(cell.text);
        IDWriteTextFormat * format = textFormat(false, cell.weight, cell.italic);
        if (format) {
          brush->SetColor(colorOf(tinted(fg, x, y, w, h)));
          D2D1_RECT_F box = D2D1::RectF(x, y, x + (wide ? 2 * w : w), y + h);
          rt_->PushAxisAlignedClip(box, D2D1_ANTIALIAS_MODE_ALIASED);
          if (!drawBorrowedGlyph(text, *format, x, y, wide ? 2 * w : w))
            rt_->DrawText(text.c_str(), static_cast<UINT32>(text.size()), format, D2D1::RectF(x, y, x + 4 * w, y + 2 * h), brush.get(),
                          D2D1_DRAW_TEXT_OPTIONS_ENABLE_COLOR_FONT);
          rt_->PopAxisAlignedClip();
        }
      }
      if (cell.underline) {
        bool wide = c + 1 < cells.cols() && cells.at(r, c + 1).continuation;
        brush->SetColor(colorOf(tinted(fg, x, y, w, h)));
        float line = y + h - std::max(1.0f, h / 12.0f);
        rt_->FillRectangle(D2D1::RectF(x, line, x + (wide ? 2 * w : w), line + std::max(1.0f, h / 16.0f)), brush.get());
      }
    }
  }
}

// `c` as it shows under the blends laid over the cell at (x, y), in the order
// they were laid.
Color Painter::tinted(const Color & c, float x, float y, float w, float h) const {
  if (!tinting_) return c;
  Color out = c;
  float cx = x + w / 2, cy = y + h / 2;
  for (const Tint & t : tints_) {
    if (t.layer < tint_from_) continue;
    if (cx < t.rect.left || cx >= t.rect.right || cy < t.rect.top || cy >= t.rect.bottom) continue;
    out = blendColors(t.mode, out, t.color, t.alpha);
  }
  return out;
}

// Layer `index` drawn again inside `clip` (its cells, its scrolled plane, its
// plain band and its dimming), without any blur and not its own blends.
void Painter::drawLayerAgain(size_t index, const CellRange & range) {
  const BackdropLayer & layer = layers[index];
  drawCells(layer.cells, index > 0, 0, 0, 0, 0, &range);
  if (layer.scroll) {
    const ScrollContent & content = *layer.scroll;
    if (!content.blended()) {
      D2D1_RECT_F shown = D2D1::RectF(static_cast<float>(content.col * cell_w), static_cast<float>(content.row * cell_h),
                                      static_cast<float>((content.col + content.cols) * cell_w), static_cast<float>((content.row + content.rows) * cell_h));
      rt_->PushAxisAlignedClip(shown, D2D1_ANTIALIAS_MODE_ALIASED);
      drawCells(content.cells, true, content.row, content.col, content.shift_cols * cell_w, content.shift_rows * cell_h, &range);
      if (content.band && content.band->blend == BlendMode::NORMAL) {
        const Band & band = *content.band;
        float bx = static_cast<float>((content.col + band.col) * cell_w), by = static_cast<float>((content.row + band.row) * cell_h);
        float bw = static_cast<float>(band.cols * cell_w), bh = static_cast<float>(band.rows * cell_h);
        brush->SetColor(colorOf(tinted(band.color, bx, by, bw, bh), band.alpha));
        rt_->FillRectangle(D2D1::RectF(bx, by, bx + bw, by + bh), brush.get());
      }
      rt_->PopAxisAlignedClip();
    }
  }
  if (layer.backdrop.dim > 0.0f) {
    D2D1_RECT_F region = D2D1::RectF(static_cast<float>(layer.col * cell_w), static_cast<float>(layer.row * cell_h),
                                     static_cast<float>((layer.col + layer.cols) * cell_w), static_cast<float>((layer.row + layer.rows) * cell_h));
    brush->SetColor(colorOf(layer.backdrop.tint.value_or(state_.bg), layer.backdrop.dim));
    rt_->FillRectangle(region, brush.get());
  }
}

// `color` blended over `rect` with `mode`, on top of layers 0 to `index` as
// drawn so far: the region is drawn again from the cells, every colour in it
// run through the blends laid there (this one last).
void Painter::blendRegion(size_t index, const D2D1_RECT_F & rect, BlendMode mode, const Color & color, float alpha) {
  tints_.push_back(Tint{rect, mode, color, alpha, index});
  tinting_ = true;
  // The cells the region touches, with a margin for a plane shifted by a part of a cell.
  int r0 = static_cast<int>(std::floor(rect.top / static_cast<float>(cell_h))) - 1, c0 = static_cast<int>(std::floor(rect.left / static_cast<float>(cell_w))) - 1;
  int r1 = static_cast<int>(std::ceil(rect.bottom / static_cast<float>(cell_h))) + 1, c1 = static_cast<int>(std::ceil(rect.right / static_cast<float>(cell_w))) + 1;
  CellRange range = { std::max(r0, 0), std::max(c0, 0), r1 - std::max(r0, 0), c1 - std::max(c0, 0) };
  rt_->PushAxisAlignedClip(rect, D2D1_ANTIALIAS_MODE_ALIASED);
  const Color base = state_.bg;
  brush->SetColor(colorOf(tinted(base, rect.left, rect.top, rect.right - rect.left, rect.bottom - rect.top)));
  rt_->FillRectangle(rect, brush.get());
  for (size_t j = 0; j <= index && j < layers.size(); j++) {
    tint_from_ = j;
    drawLayerAgain(j, range);
  }
  tint_from_ = 0;
  rt_->PopAxisAlignedClip();
  tinting_ = false;
}

// What lies below a blurring backdrop, blurred: the region is drawn small
// and then drawn large again, which smooths it by about the factor. (The
// window's target has no effects to blur with.) `below` is drawn on again
// afterwards.
void Painter::blurRegion(Com<ID2D1BitmapRenderTarget> & below, const D2D1_RECT_F & region, float radius) {
  float width = region.right - region.left, height = region.bottom - region.top;
  if (width < 1 || height < 1) return;
  float factor = std::clamp(radius / 2.0f, 2.0f, 16.0f);
  UINT32 small_w = static_cast<UINT32>(std::max(1.0f, std::ceil(width / factor))), small_h = static_cast<UINT32>(std::max(1.0f, std::ceil(height / factor)));
  below->EndDraw();
  Com<ID2D1Bitmap> bitmap;
  Com<ID2D1BitmapRenderTarget> small;
  if (SUCCEEDED(below->GetBitmap(bitmap.put())) && SUCCEEDED(below->CreateCompatibleRenderTarget(D2D1::SizeF(static_cast<float>(small_w), static_cast<float>(small_h)),
                                                                                                   D2D1::SizeU(small_w, small_h), small.put()))) {
    small->BeginDraw();
    small->DrawBitmap(bitmap.get(), D2D1::RectF(0, 0, static_cast<float>(small_w), static_cast<float>(small_h)), 1.0f, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR, region);
    small->EndDraw();
    Com<ID2D1Bitmap> reduced;
    if (SUCCEEDED(small->GetBitmap(reduced.put()))) {
      below->BeginDraw();
      below->DrawBitmap(reduced.get(), region, 1.0f, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
      return;
    }
  }
  below->BeginDraw();
}

// A soft shadow around every plane above the base that nothing blurs, the
// higher the softer and the further down: rings that fade outwards, drawn
// over the frame outside the plane, and under every plane higher than it,
// which is drawn again over it. Height is in cell widths.
void Painter::drawShadows() {
  if (elevations.empty()) return;
  const Color & bg = state_.bg;
  bool dark = bg.luminance() < 0.2f;
  float key_alpha = dark ? 0.65f : 0.18f, ambient_alpha = dark ? 0.4f : 0.12f;
  auto rectOf = [&](const ElevatedArea & a) {
    // A plane shifted by part of a cell sits that far up and to the left.
    float left = static_cast<float>((a.col - a.shift_col) * cell_w), top = static_cast<float>((a.row - a.shift_row) * cell_h);
    return D2D1::RectF(left, top, left + static_cast<float>(a.cols * cell_w), top + static_cast<float>(a.rows * cell_h));
  };
  // The part of it in view: what casts the shadow, and all that is drawn of the area itself.
  auto visibleOf = [&](const ElevatedArea & a) {
    const auto v = visibleOutline(a);
    return D2D1::RectF(static_cast<float>(v[1] * cell_w), static_cast<float>(v[0] * cell_h), static_cast<float>((v[1] + v[3]) * cell_w),
                       static_cast<float>((v[0] + v[2]) * cell_h));
  };
  // An area's corner radius in pixels: its logical one by the display's scale,
  // at most half the shorter side.
  auto radiusOf = [&](const ElevatedArea & a) {
    float limit = 0.5f * static_cast<float>(std::min(a.cols * cell_w, a.rows * cell_h));
    return std::clamp(static_cast<float>(a.radius * state_.scale()), 0.0f, limit);
  };
  auto ring = [&](const D2D1_RECT_F & r, float radius, float dx, float dy, float reach, float alpha) {
    // Steps of about 1.5 px; the strength falls off as a smooth bell.
    int steps = std::clamp(static_cast<int>(reach / 1.5f), 1, 40);
    float step = reach / static_cast<float>(steps);
    for (int j = steps; j >= 1; j--) {
      float t = static_cast<float>(j - 1) / static_cast<float>(steps);
      float a = alpha * (1.0f - t) * (1.0f - t) / static_cast<float>(steps) * 2.2f;
      brush->SetColor(D2D1::ColorF(0, 0, 0, std::min(a, 1.0f)));
      float grow = static_cast<float>(j) * step - step / 2;
      float arc = radius + grow;
      rt_->DrawRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(r.left + dx - grow, r.top + dy - grow, r.right + dx + grow, r.bottom + dy + grow), arc, arc),
                                brush.get(), step);
    }
  };
  // The lifted bands of scrolled planes, which are drawn in the layers below.
  struct LiftedBand {
    D2D1_RECT_F rect;
    CellRange cells;
    float elevation;
  };
  std::vector<LiftedBand> bands;
  for (const BackdropLayer & layer : layers) {
    if (!layer.scroll || !layer.scroll->band || layer.scroll->band->lift <= 0.0f) continue;
    const ScrollContent & content = *layer.scroll;
    const Band & band = *content.band;
    float left = static_cast<float>(std::max(static_cast<double>(content.col), content.col + band.col) * cell_w);
    float top = static_cast<float>(std::max(static_cast<double>(content.row), content.row + band.row) * cell_h);
    float right = static_cast<float>(std::min(static_cast<double>(content.col + content.cols), content.col + band.col + band.cols) * cell_w);
    float bottom = static_cast<float>(std::min(static_cast<double>(content.row + content.rows), content.row + band.row + band.rows) * cell_h);
    if (right <= left || bottom <= top) continue;
    int r0 = static_cast<int>(top) / cell_h, c0 = static_cast<int>(left) / cell_w;
    int r1 = (static_cast<int>(std::ceil(bottom)) + cell_h - 1) / cell_h, c1 = (static_cast<int>(std::ceil(right)) + cell_w - 1) / cell_w;
    bands.push_back(LiftedBand{ D2D1::RectF(left, top, right, bottom), { r0, c0, r1 - r0, c1 - c0 }, content.elevation + band.lift });
  }
  // Only a backdrop at or above an area's layer, over some of its cells, covers it (areaCovered()): with a
  // blur the stack cannot be drawn again as it is there, so such an area stays as it was drawn.
  auto shown = [&](const ElevatedArea & a) { return !areaCovered(layers, a); };
  auto edgeShown = [&](const ElevatedArea & a) { return !areaEdgeCovered(layers, a); };
  // An area's cells again: from the frame, or, when they were composed into a
  // layer below it, from the stack so far with the frame over it.
  auto redraw = [&](const ElevatedArea & a) {
    // Text with no background of its own (over glass) cannot be drawn again over itself without being drawn twice,
    // and the stack under it, blurred, is not drawn again here: such an area of the frame is left as it was drawn.
    if (a.see_through && a.layer >= layers.size()) return;
    CellRange range = { a.row, a.col, a.rows, a.cols };
    float radius = radiusOf(a);
    Com<ID2D1RoundedRectangleGeometry> shape;
    Com<ID2D1Layer> layer;
    if (radius > 0.0f && SUCCEEDED(d2d->CreateRoundedRectangleGeometry(D2D1::RoundedRect(rectOf(a), radius, radius), shape.put())) &&
        SUCCEEDED(rt_->CreateLayer(nullptr, layer.put()))) {
      rt_->PushLayer(D2D1::LayerParameters(D2D1::InfiniteRect(), shape.get()), layer.get());
    } else {
      radius = 0.0f;
      rt_->PushAxisAlignedClip(visibleOf(a), D2D1_ANTIALIAS_MODE_ALIASED);
    }
    if (a.layer < layers.size()) {
      rt_->Clear(colorOf(bg));
      for (size_t k = 0; k < layers.size(); k++) {
        drawLayer(k, &range);
        drawLayerDim(k);
      }
    }
    drawCells(frame, !layers.empty(), 0, 0, 0, 0, &range);
    if (radius > 0.0f) rt_->PopLayer();
    else rt_->PopAxisAlignedClip();
  };
  size_t i = 0;
  while (i < elevations.size()) {
    float e = elevations[i].elevation;
    size_t level_end = i;
    while (level_end < elevations.size() && elevations[level_end].elevation == e) level_end++;
    float px = e * static_cast<float>(cell_w);
    float dx = 0.3f * px, dy = 0.5f * px;
    bool any = false;
    for (size_t k = i; k < level_end; k++) {
      if (!edgeShown(elevations[k])) continue;              // a later backdrop covers its rim
      if (!elevations[k].shadow) continue;                  // stands above lower shadows, casts none
      D2D1_RECT_F r = visibleOf(elevations[k]);
      float radius = radiusOf(elevations[k]);
      if (radius > 0.0f) {
        // What shows in the corners the radius cuts away, under the shadow.
        for (int c = 0; c < 4; c++) {
          const auto & under = elevations[k].corner_bg[static_cast<size_t>(c)];
          brush->SetColor(colorOf(under ? *under : bg));
          float x = c % 2 ? r.right - radius : r.left, y = c / 2 ? r.bottom - radius : r.top;
          rt_->FillRectangle(D2D1::RectF(x, y, x + radius, y + radius), brush.get());
        }
      }
      ring(r, radius, 0, 0, std::max(2.0f, 0.25f * px), ambient_alpha);
      ring(r, radius, dx, dy, px, key_alpha);
      any = true;
    }
    if (any) {
      // A lifted band again, with what lies below and above it (unblurred).
      for (const LiftedBand & band : bands) {
        if (band.elevation < e) continue;
        rt_->PushAxisAlignedClip(band.rect, D2D1_ANTIALIAS_MODE_ALIASED);
        rt_->Clear(colorOf(bg));
        for (size_t k = 0; k < layers.size(); k++) {
          drawLayer(k, &band.cells);
          drawLayerDim(k);
        }
        drawCells(frame, !layers.empty(), 0, 0, 0, 0, &band.cells);
        rt_->PopAxisAlignedClip();
      }
      // Everything as high or higher is drawn again over the shadows.
      for (size_t j = i; j < elevations.size(); j++) {
        if (shown(elevations[j])) redraw(elevations[j]);
      }
      // A light top edge and a darker bottom one.
      for (size_t k = i; k < level_end; k++) {
        if (!edgeShown(elevations[k]) || !elevations[k].shadow) continue;
        D2D1_RECT_F r = rectOf(elevations[k]);
        // The outline's own edges, not ones along the line where the view cuts it.
        rt_->PushAxisAlignedClip(visibleOf(elevations[k]), D2D1_ANTIALIAS_MODE_ALIASED);
        brush->SetColor(D2D1::ColorF(1, 1, 1, dark ? 0.14f : 0.55f));
        float inset = radiusOf(elevations[k]);
        rt_->FillRectangle(D2D1::RectF(r.left + inset, r.top, r.right - inset, r.top + 1), brush.get());
        brush->SetColor(D2D1::ColorF(0, 0, 0, dark ? 0.3f : 0.1f));
        rt_->FillRectangle(D2D1::RectF(r.left + inset, r.bottom - 1, r.right - inset, r.bottom), brush.get());
        rt_->PopAxisAlignedClip();
      }
    }
    i = level_end;
  }
}

// A layer's cells and its scrolled plane with its band.
void Painter::drawLayer(size_t i, const CellRange * only) {
  const BackdropLayer & layer = layers[i];
  drawCells(layer.cells, i > 0, 0, 0, 0, 0, only);
  if (!layer.scroll) return;
  const ScrollContent & content = *layer.scroll;
  D2D1_RECT_F shown = D2D1::RectF(static_cast<float>(content.col * cell_w), static_cast<float>(content.row * cell_h),
                                  static_cast<float>((content.col + content.cols) * cell_w), static_cast<float>((content.row + content.rows) * cell_h));
  rt_->PushAxisAlignedClip(shown, D2D1_ANTIALIAS_MODE_ALIASED);
  // The content is shifted by up to a cell, so one more of it may show.
  CellRange wider{};
  if (only) wider = { only->row, only->col, only->rows + 1, only->cols + 1 };
  // Blends are laid once, in the main pass; a partial redraw shows them as plain tints.
  const bool blends = !only;
  if (content.blended() && blends) {
    // A plane laid over what is below with a blend: each cell that sets a
    // background blends it over the cell's place, shifted as the plane is.
    for (int r = 0; r < content.cells.rows(); r++) {
      for (int c = 0; c < content.cells.cols();) {
        const CellBuffer::Cell & cell = content.cells.at(r, c);
        if (!cell.bg || cell.continuation) {
          c++;
          continue;
        }
        // A run of cells of one colour is one region.
        auto key = cell.bg->toSrgb8();
        int end = c + 1;
        while (end < content.cells.cols() && content.cells.at(r, end).bg && !content.cells.at(r, end).continuation &&
               content.cells.at(r, end).bg->toSrgb8() == key) {
          end++;
        }
        float x = static_cast<float>((content.col + c) * cell_w - content.shift_cols * cell_w);
        float y = static_cast<float>((content.row + r) * cell_h - content.shift_rows * cell_h);
        D2D1_RECT_F spot = D2D1::RectF(std::max(x, shown.left), std::max(y, shown.top), std::min(x + static_cast<float>((end - c) * cell_w), shown.right),
                                       std::min(y + static_cast<float>(cell_h), shown.bottom));
        if (spot.right > spot.left && spot.bottom > spot.top) blendRegion(i, spot, content.blend, *cell.bg, content.blend_alpha);
        c = end;
      }
    }
  } else {
    drawCells(content.cells, true, content.row, content.col, content.shift_cols * cell_w, content.shift_rows * cell_h, only ? &wider : nullptr);
  }
  if (content.band) {
    const Band & band = *content.band;
    float bx = static_cast<float>((content.col + band.col) * cell_w), by = static_cast<float>((content.row + band.row) * cell_h);
    D2D1_RECT_F strip = D2D1::RectF(bx, by, bx + static_cast<float>(band.cols * cell_w), by + static_cast<float>(band.rows * cell_h));
    if (band.blend != BlendMode::NORMAL && blends) {
      blendRegion(i, strip, band.blend, band.color, band.alpha);
    } else {
      brush->SetColor(colorOf(tinted(band.color, strip.left, strip.top, strip.right - strip.left, strip.bottom - strip.top), band.blend == BlendMode::NORMAL ? band.alpha : 0.45f));
      rt_->FillRectangle(strip, brush.get());
    }
    if (band.border_px > 0) {
      brush->SetColor(colorOf(band.border_color, band.border_alpha));
      BandBorderShape shape = bandBorder(band, bx, by, (content.col + band.border_skip_col) * cell_w, cell_w, cell_h);
      for (const BandBorderRect & r : shape.rects)
        rt_->FillRectangle(D2D1::RectF(static_cast<float>(r.x), static_cast<float>(r.y), static_cast<float>(r.x + r.w), static_cast<float>(r.y + r.h)), brush.get());
      // A round corner is the band's rounded outline stroked inside the border's
      // width, cut to the square the arc fills.
      float t = static_cast<float>(shape.thickness);
      for (const BandBorderCorner & corner : shape.corners) {
        float arc = static_cast<float>(corner.size) - t / 2;
        D2D1_RECT_F square = D2D1::RectF(static_cast<float>(corner.x), static_cast<float>(corner.y), static_cast<float>(corner.x + corner.size), static_cast<float>(corner.y + corner.size));
        rt_->PushAxisAlignedClip(square, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
        rt_->DrawRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(bx + t / 2, by + t / 2, strip.right - t / 2, strip.bottom - t / 2), arc, arc), brush.get(), t);
        rt_->PopAxisAlignedClip();
      }
    }
  }
  rt_->PopAxisAlignedClip();
}

void Painter::drawLayerDim(size_t i) {
  const BackdropLayer & layer = layers[i];
  if (layer.backdrop.dim <= 0.0f) return;
  D2D1_RECT_F region = D2D1::RectF(static_cast<float>(layer.col * cell_w), static_cast<float>(layer.row * cell_h),
                                   static_cast<float>((layer.col + layer.cols) * cell_w), static_cast<float>((layer.row + layer.rows) * cell_h));
  brush->SetColor(colorOf(layer.backdrop.tint.value_or(state_.bg), layer.backdrop.dim));
  rt_->FillRectangle(region, brush.get());
}

bool Painter::paint() {
  if (!createTarget()) return false;
  const Color bg = state_.bg;
  bool blurs = false;
  for (const BackdropLayer & layer : layers) blurs |= layer.backdrop.blur > 0;

  // With a blurring backdrop everything is drawn offscreen first, as the
  // blur reads what is below it.
  Com<ID2D1BitmapRenderTarget> offscreen;
  if (blurs && SUCCEEDED(target->CreateCompatibleRenderTarget(D2D1::SizeF(static_cast<float>(state_.width), static_cast<float>(state_.height)),
                                                              D2D1::SizeU(static_cast<UINT32>(std::max(state_.width, 1)), static_cast<UINT32>(std::max(state_.height, 1))),
                                                              offscreen.put()))) {
    rt_ = offscreen.get();
  } else {
    blurs = false;
    rt_ = target.get();
  }
  blurring_ = blurs;
  rt_->BeginDraw();
  rt_->SetTransform(D2D1::Matrix3x2F::Identity());
  rt_->Clear(colorOf(bg));
  tints_.clear();
  if (frame.rows() > 0 && frame.cols() > 0) {
    // Each backdrop blurs and dims what is below it, over the cells it covers.
    for (size_t i = 0; i < layers.size(); i++) {
      const BackdropLayer & layer = layers[i];
      drawLayer(i, nullptr);
      if (blurs && layer.backdrop.blur > 0) {
        D2D1_RECT_F region = D2D1::RectF(static_cast<float>(layer.col * cell_w), static_cast<float>(layer.row * cell_h),
                                         static_cast<float>((layer.col + layer.cols) * cell_w), static_cast<float>((layer.row + layer.rows) * cell_h));
        double half_row = std::min(layer.backdrop.blur, Backdrop::kMaxBlur) * cell_h / 2.0;
        blurRegion(offscreen, region, static_cast<float>(2.0 * std::sqrt(2.0 * half_row * (half_row + 1.0) / 3.0)));
      }
      drawLayerDim(i);
    }
    drawCells(frame, !layers.empty(), 0, 0, 0, 0);
    drawShadows();
  }
  if (blurs) {
    rt_->EndDraw();
    Com<ID2D1Bitmap> composed;
    offscreen->GetBitmap(composed.put());
    rt_ = target.get();
    rt_->BeginDraw();
    rt_->SetTransform(D2D1::Matrix3x2F::Identity());
    if (composed) rt_->DrawBitmap(composed.get());
  }
  if (cursor.visible) {
    brush->SetColor(colorOf(state_.fg));
    float x = static_cast<float>(cursor.x * cell_w), y = static_cast<float>(cursor.y * cell_h);
    rt_->FillRectangle(D2D1::RectF(x, y, x + 2.0f, y + static_cast<float>(cell_h)), brush.get());
  }
  HRESULT hr = target->EndDraw();
  rt_ = nullptr;
  // The device was lost (a display driver reset): it is made again for the next try.
  if (FAILED(hr)) dropTarget();
  return SUCCEEDED(hr);
}

}  // namespace cellui::win32
