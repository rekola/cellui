#include "RunAtlas.h"

#include "FontFallback.h"
#include "NativeContext.h"

#include <cellui/Utf8.h>

#include <canvas/Context.h>

#include <algorithm>
#include <cmath>
#include <cstring>

namespace cellui::vulkan {

// What draws the runs: canvas, in the proportional family at a size that fits a row, or in the monospace one at the size
// the cells use.
struct RunAtlas::Drawer {
  std::string proportional, monospace;
  int cell_w = 0, cell_h = 0;
  float mono_size = 0;
  std::unique_ptr<canvas::Context> probe;
  // A character the family lacks is drawn in the installed font that has it.
  mutable FontFallback proportional_fallback, monospace_fallback;

  Drawer(std::string p, std::string m, int w, int h)
      : proportional(std::move(p)), monospace(std::move(m)), cell_w(w), cell_h(h), proportional_fallback(proportional), monospace_fallback(monospace) {
    probe = cellui::nativeContext(1, 1);
    if (!probe) return;
    probe->font.family = monospace;
    probe->font.size = 100.0f;
    const double advance = probe->measureText("MMMMMMMMMM").width / 10.0;
    mono_size = static_cast<float>(cell_h) * 0.8f;
    if (advance > 0) mono_size = std::min(mono_size, static_cast<float>(100.0 * cell_w / advance));
  }

  float sizeOf(TextFont font) const { return font == TextFont::MONOSPACE ? mono_size : static_cast<float>(cell_h) * 0.72f; }

  void face(canvas::Context & ctx, TextFont font, int weight, bool italic, const std::string & family = {}) const {
    ctx.font.family = !family.empty() ? family : font == TextFont::MONOSPACE ? monospace : proportional;
    ctx.font.size = sizeOf(font);
    ctx.font.weight = weight >= 600 ? "bold" : "normal";
    ctx.font.style = italic ? canvas::Font::ITALIC : canvas::Font::NORMAL_STYLE;
  }

  // The text in stretches that one font draws each (the family empty for the one asked for).
  struct Span {
    std::string text, family;
  };
  std::vector<Span> spans(const std::string & text, TextFont font) const {
    FontFallback & fonts = font == TextFont::MONOSPACE ? monospace_fallback : proportional_fallback;
    std::vector<Span> out;
    for (size_t at = 0; at < text.size();) {
      size_t end = at + 1;
      while (end < text.size() && (static_cast<unsigned char>(text[end]) & 0xC0) == 0x80) end++;
      const std::string & family = fonts.familyFor(firstCodepoint(text.substr(at, end - at)));
      if (out.empty() || out.back().family != family) out.push_back({"", family});
      out.back().text.append(text, at, end - at);
      at = end;
    }
    return out;
  }

  double advance(canvas::Context & ctx, const std::string & text, TextFont font, int weight, bool italic) const {
    double total = 0.0;
    for (const Span & span : spans(text, font)) {
      face(ctx, font, weight, italic, span.family);
      total += ctx.measureText(span.text).width;
    }
    return total;
  }

  // Draws the text from `pen` on, stretch by stretch; says where it ends.
  double draw(canvas::Context & ctx, const std::string & text, TextFont font, int weight, bool italic, double pen, double y) const {
    for (const Span & span : spans(text, font)) {
      face(ctx, font, weight, italic, span.family);
      ctx.fillText(span.text, pen, y);
      pen += ctx.measureText(span.text).width;
    }
    return pen;
  }
};

namespace {

std::string keyOf(const TextRun & run, int rows, int cols) {
  std::string key = run.text;
  key.push_back('\0');
  key += std::to_string(run.weight) + ',' + (run.italic ? 'i' : '-') + (run.underline ? 'u' : '-') + (run.overflow == TextOverflow::ELLIPSIS ? 'e' : '-') +
         std::to_string(static_cast<int>(run.align)) + ',' + std::to_string(static_cast<int>(run.font)) + ',' + std::to_string(rows) + 'x' +
         std::to_string(cols);
  for (const auto & [from, to] : run.emphasis) key += ',' + std::to_string(from) + '-' + std::to_string(to);
  if (!run.emphasis_bold) key += ",n";
  for (const auto & [from, to] : run.italic_ranges) key += ",i" + std::to_string(from) + '-' + std::to_string(to);
  return key;
}

// The bytes of the surface's alpha, row 0 first, `w` x `h`.
bool coverageOf(canvas::Context & ctx, int w, int h, std::vector<uint8_t> & out) {
  auto result = ctx.getDefaultSurface().createImage(1.0f);
  const canvas::ImageData & data = result->getData();
  if (data.getNumChannels() != 4 || static_cast<int>(data.getWidth()) != w || static_cast<int>(data.getHeight()) != h) return false;
  const unsigned char * src = data.getData();
  out.resize(static_cast<size_t>(w) * static_cast<size_t>(h));
  for (size_t i = 0; i < out.size(); i++) out[i] = src[i * 4 + 3];
  return true;
}

}  // namespace

RunAtlas::RunAtlas() = default;
RunAtlas::~RunAtlas() = default;

std::unique_ptr<RunAtlas> RunAtlas::create(const Device & device, int cell_w, int cell_h, const std::string & proportional_family,
                                           const std::string & monospace_family, const AtlasSize & size, std::string * error) {
  std::unique_ptr<RunAtlas> atlas(new RunAtlas);
  if (cell_w <= 0 || cell_h <= 0 || size.width < 2 * cell_w || size.initial_height < cell_h || size.max_height < size.initial_height) {
    if (error) *error = "a run atlas too small for its cells";
    return nullptr;
  }
  atlas->device_ = &device;
  atlas->cell_w_ = cell_w;
  atlas->cell_h_ = cell_h;
  atlas->limits_ = size;
  atlas->limits_.frame_height = std::max(size.max_height, std::min(size.frame_height, device.maxImageSize()));
  atlas->drawer_ = std::make_unique<Drawer>(proportional_family, monospace_family, cell_w, cell_h);
  if (!atlas->drawer_->probe) {
    if (error) *error = "no canvas backend to draw text with";
    return nullptr;
  }
  atlas->height_ = size.initial_height;
  atlas->pixels_.assign(static_cast<size_t>(size.width) * static_cast<size_t>(atlas->height_) * 4, 0);
  ImageDesc desc;
  desc.width = static_cast<uint32_t>(size.width);
  desc.height = static_cast<uint32_t>(atlas->height_);
  desc.format = VK_FORMAT_R8G8B8A8_UNORM;
  desc.usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
  atlas->image_ = Image::create(device, desc, error);
  if (!atlas->image_) return nullptr;
  atlas->dirty_to_ = atlas->height_;
  return atlas;
}

void RunAtlas::clear() {
  slots_.clear();
  std::fill(pixels_.begin(), pixels_.end(), uint8_t(0));
  next_x_ = next_y_ = shelf_h_ = 0;
  dirty_from_ = 0;
  dirty_to_ = height_;
  emptied_ = true;
}

bool RunAtlas::grow(std::string * error) {
  const int height = std::min(emptied_ ? limits_.frame_height : limits_.max_height, height_ * 2);
  pixels_.resize(static_cast<size_t>(limits_.width) * static_cast<size_t>(height) * 4, 0);
  ImageDesc desc;
  desc.width = static_cast<uint32_t>(limits_.width);
  desc.height = static_cast<uint32_t>(height);
  desc.format = VK_FORMAT_R8G8B8A8_UNORM;
  desc.usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
  Image bigger = Image::create(*device_, desc, error);
  if (!bigger) return false;
  image_ = std::move(bigger);
  height_ = height;
  dirty_from_ = 0;
  dirty_to_ = height_;
  return true;
}

double RunAtlas::width(const std::string & text, int weight, bool italic, TextFont font) {
  return drawer_->advance(*drawer_->probe, text, font, weight, italic) / static_cast<double>(cell_w_);
}

RunAtlas::Result RunAtlas::slot(const TextRun & run, int rows, int cols, GlyphSlot & out, std::string * error) {
  const std::string key = keyOf(run, rows, cols);
  if (auto found = slots_.find(key); found != slots_.end()) {
    out = found->second;
    return Result::OK;
  }
  const int w = cols * cell_w_, h = rows * cell_h_;
  if (w <= 0 || h <= 0 || w > limits_.width || h > limits_.frame_height) return Result::FULL;
  // A shelf as tall as the tallest box on it.
  int x = next_x_, y = next_y_, shelf = std::max(shelf_h_, h);
  if (x + w > limits_.width) {
    x = 0;
    y += shelf_h_;
    shelf = h;
  }
  while (y + h > height_) {
    if (height_ >= (emptied_ ? limits_.frame_height : limits_.max_height)) return Result::FULL;
    if (!grow(error)) return Result::FAILED;
  }

  // The text is cut where the box ends, or at an ellipsis.
  std::string text = run.text;
  const Drawer & d = *drawer_;
  canvas::Context & probe = *d.probe;
  auto spanWidth = [&](const std::string & s) { return d.advance(probe, s, run.font, run.weight, run.italic); };
  bool cut = false;
  if (run.overflow == TextOverflow::ELLIPSIS && spanWidth(text) > w) {
    const std::string ellipsis = "\xE2\x80\xA6";
    const double room = w - spanWidth(ellipsis);
    size_t end = text.size();
    while (end > 0) {
      do end--;
      while (end > 0 && (static_cast<unsigned char>(text[end]) & 0xC0) == 0x80);
      if (spanWidth(text.substr(0, end)) <= room) break;
    }
    text = text.substr(0, end) + ellipsis;
    cut = true;
  }
  // The pieces in order, each of one face and colour, drawn after the one before it: the text cut wherever an
  // emphasised or an italic part begins or ends.
  struct Piece {
    std::string text;
    bool emphasised;
    int weight;
    bool italic;
  };
  std::vector<Piece> pieces;
  auto clamped = [&](int byte) { return std::min(static_cast<size_t>(std::max(byte, 0)), text.size()); };
  std::vector<size_t> cuts = {0, text.size()};
  for (const auto * ranges : {&run.emphasis, &run.italic_ranges}) {
    for (const auto & [from, to] : *ranges) {
      cuts.push_back(clamped(from));
      cuts.push_back(clamped(to));
    }
  }
  std::sort(cuts.begin(), cuts.end());
  cuts.erase(std::unique(cuts.begin(), cuts.end()), cuts.end());
  auto within = [&](const std::vector<std::pair<int, int>> & ranges, size_t at) {
    return std::any_of(ranges.begin(), ranges.end(), [&](const auto & r) { return at >= clamped(r.first) && at < clamped(r.second); });
  };
  for (size_t i = 0; i + 1 < cuts.size(); i++) {
    const bool emphasised = within(run.emphasis, cuts[i]);
    pieces.push_back({text.substr(cuts[i], cuts[i + 1] - cuts[i]), emphasised, emphasised && run.emphasis_bold ? std::max(run.weight, 700) : run.weight,
                      run.italic || within(run.italic_ranges, cuts[i])});
  }
  (void)cut;
  std::vector<double> advances;
  double total = 0.0;
  for (const Piece & p : pieces) {
    advances.push_back(d.advance(probe, p.text, run.font, p.weight, p.italic));
    total += advances.back();
  }
  const double slack = std::max(0.0, w - total);
  double pen = run.align == TextAlign::RIGHT ? slack : run.align == TextAlign::CENTER ? slack / 2.0 : 0.0;
  const double start = pen;

  auto plain = cellui::nativeContext(static_cast<unsigned>(w), static_cast<unsigned>(h));
  auto strong = cellui::nativeContext(static_cast<unsigned>(w), static_cast<unsigned>(h));
  if (!plain || !strong) {
    if (error) *error = "no canvas backend to draw text with";
    return Result::FAILED;
  }
  for (canvas::Context * ctx : {plain.get(), strong.get()}) {
    ctx->fillStyle = canvas::Color(1.0f, 1.0f, 1.0f, 1.0f);
    ctx->textBaseline = canvas::TextBaseline::MIDDLE;
  }
  for (size_t i = 0; i < pieces.size(); i++) {
    canvas::Context & ctx = pieces[i].emphasised ? *strong : *plain;
    d.draw(ctx, pieces[i].text, run.font, pieces[i].weight, pieces[i].italic, pen, h / 2.0);
    pen += advances[i];
  }
  if (run.underline && total > 0.0) {
    const double thickness = std::max(1.0, cell_h_ / 14.0);
    plain->fillRect(start, h / 2.0 + d.sizeOf(run.font) * 0.45, total, thickness);
  }
  std::vector<uint8_t> a, b;
  if (!coverageOf(*plain, w, h, a) || !coverageOf(*strong, w, h, b)) {
    if (error) *error = "the text rasteriser returned a picture of the wrong size";
    return Result::FAILED;
  }
  for (int row = 0; row < h; row++) {
    for (int col = 0; col < w; col++) {
      uint8_t * dst = &pixels_[(static_cast<size_t>(y + row) * static_cast<size_t>(limits_.width) + static_cast<size_t>(x + col)) * 4];
      const size_t i = static_cast<size_t>(row) * static_cast<size_t>(w) + static_cast<size_t>(col);
      dst[0] = a[i];
      dst[1] = b[i];
      dst[2] = 0;
      dst[3] = 255;
    }
  }
  out = {x, y, w, h};
  slots_.emplace(key, out);
  next_x_ = x + w;
  next_y_ = y;
  shelf_h_ = shelf;
  dirty_from_ = dirty_to_ > dirty_from_ ? std::min(dirty_from_, y) : y;
  dirty_to_ = std::max(dirty_to_, y + h);
  return Result::OK;
}

bool RunAtlas::flush(UploadBatch & uploads, std::string * error) {
  if (dirty_to_ <= dirty_from_) return true;
  void * staged = uploads.stage(*device_, image_, dirty_from_, dirty_to_ - dirty_from_, error);
  if (!staged) return false;
  const size_t row_bytes = static_cast<size_t>(limits_.width) * 4;
  std::memcpy(staged, pixels_.data() + static_cast<size_t>(dirty_from_) * row_bytes, static_cast<size_t>(dirty_to_ - dirty_from_) * row_bytes);
  dirty_from_ = dirty_to_ = 0;
  return true;
}

}  // namespace cellui::vulkan
