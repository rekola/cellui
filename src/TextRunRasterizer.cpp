#include "TextRunRasterizer.h"

#include "FontFallback.h"
#include "FontSpans.h"
#include "NativeContext.h"
#include "TextMargin.h"

#include <canvas/Context.h>

#ifdef CELLUI_TEXT_PROVIDER
#include "text/TextProvider.h"
#endif

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <string_view>

namespace cellui {

// The two faces: the proportional family at a size that fits a row, and the monospace one at the size the
// cells use.
struct TextRunRasterizer::Faces {
  std::string proportional, monospace;
  int cell_w = 0, cell_h = 0;
  int margin = 0;  // of proportional text (textMargin())
  float mono_size = 0;
  std::unique_ptr<canvas::Context> probe;
#ifdef CELLUI_TEXT_PROVIDER
  std::unique_ptr<text::TextProvider> provider;  // null: canvas sets proportional text too

  text::Shaped shape(const std::string & s, TextFont which, int weight, bool italic, const std::vector<text::Span> & parts = {}) const {
    text::Font font;
    font.family = which == TextFont::MONOSPACE ? monospace : proportional;
    font.pixels = static_cast<double>(sizeOf(which));
    font.weight = weight;
    font.italic = italic;
    font.colour = false;
    return provider->shape(s, font, parts);
  }
  bool drawProvided(const TextRun & run, int w, int h, std::vector<uint8_t> & plain, std::vector<uint8_t> & strong) const;
#endif
  // A character the family lacks is drawn in the installed font that has it.
  mutable FontFallback proportional_fallback, monospace_fallback;

  Faces(std::string p, std::string m, int w, int h)
      : proportional(std::move(p)), monospace(std::move(m)), cell_w(w), cell_h(h), proportional_fallback(proportional), monospace_fallback(monospace) {
    probe = nativeContext(1, 1);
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
  std::vector<FontSpan> spans(const std::string & text, TextFont font) const {
    FontFallback & fonts = font == TextFont::MONOSPACE ? monospace_fallback : proportional_fallback;
    return fontSpans(text, [&](uint32_t cp) -> const std::string & { return fonts.familyFor(cp); });
  }

  // How far the pen moves over the text, its spaces and side bearings included.
  double advance(canvas::Context & ctx, const std::string & text, TextFont font, int weight, bool italic) const {
    face(ctx, font, weight, italic);
    return spansAdvance(ctx, spans(text, font));
  }

  // Draws the text from `pen` on, stretch by stretch; says where it ends.
  double draw(canvas::Context & ctx, const std::string & text, TextFont font, int weight, bool italic, double pen, double y) const {
    face(ctx, font, weight, italic);
    if (usesApplicationFont(text)) return fillSpans(ctx, spans(text, font), pen, y);
    for (const FontSpan & span : spans(text, font)) {
      face(ctx, font, weight, italic, span.family);
      ctx.fillText(span.text, pen, y);
      pen += textAdvance(ctx, span.text);
    }
    return pen;
  }
};

namespace {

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

#ifdef CELLUI_TEXT_PROVIDER

namespace {

// The groups the parts of a run are drawn by.
constexpr int kPlain = 1, kStrong = 2;

// The run's text cut wherever an emphasised or an italic part begins or ends.
std::vector<text::Span> partsOf(const TextRun & run, const std::string & s) {
  auto clamped = [&](int byte) { return std::min(static_cast<size_t>(std::max(byte, 0)), s.size()); };
  std::vector<size_t> cuts = {0, s.size()};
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
  std::vector<text::Span> parts;
  for (size_t i = 0; i + 1 < cuts.size(); i++) {
    const bool emphasised = within(run.emphasis, cuts[i]);
    parts.push_back({cuts[i], cuts[i + 1], emphasised && run.emphasis_bold ? std::max(run.weight, 700) : run.weight,
                     run.italic || within(run.italic_ranges, cuts[i]), emphasised ? kStrong : kPlain});
  }
  return parts;
}

// Lays coverage into a mask of w x h, within [left, right) across.
void lay(const text::Coverage & c, std::vector<uint8_t> & out, int w, int h, double left, double right) {
  for (int y = std::max(0, -c.top); y < c.height && c.top + y < h; y++)
    for (int x = std::max(0, -c.left); x < c.width && c.left + x < w; x++) {
      const int to = c.left + x;
      const double inside = std::clamp(std::min<double>(to + 1, right) - std::max<double>(to, left), 0.0, 1.0);
      const auto from = static_cast<size_t>(y * c.width + x);
      const int value = std::max<int>(c.mask[from], c.colour.empty() ? 0 : c.colour[from * 4 + 3]);
      out[static_cast<size_t>((c.top + y) * w + to)] = static_cast<uint8_t>(std::lround(value * inside));
    }
}

}  // namespace

bool TextRunRasterizer::Faces::drawProvided(const TextRun & run, int w, int h, std::vector<uint8_t> & plain,
                                            std::vector<uint8_t> & strong) const {
  auto set = [&](const std::string & s) { return shape(s, run.font, run.weight, run.italic, partsOf(run, s)); };
  text::Shaped line = set(run.text);
  const TextRoom fit = textRoom(w, line.advance, run.align, run.font == TextFont::PROPORTIONAL ? margin : 0);
  if (run.overflow == TextOverflow::ELLIPSIS && line.advance > fit.width) {
    std::vector<size_t> starts;  // of the graphemes: where it may be cut
    for (const text::Cluster & c : line.clusters) starts.insert(starts.end(), c.graphemes.begin(), c.graphemes.end());
    do {
      const size_t end = starts.empty() ? 0 : starts.back();
      if (!starts.empty()) starts.pop_back();
      line = set(run.text.substr(0, end) + "\xE2\x80\xA6");
      if (end == 0) break;
    } while (line.advance > fit.width);
  }

  const double slack = std::max(0.0, fit.width - line.advance);
  double pen = fit.left + (run.align == TextAlign::RIGHT ? slack : run.align == TextAlign::CENTER ? slack / 2.0 : 0.0);
  // A monospace run's letters stand on whole pixels, as those of the cells do.
  if (run.font == TextFont::MONOSPACE) pen = std::floor(pen + 0.5);
  const double baseline = h / 2.0 + (line.ascent - line.descent) / 2.0;
  const double right = fit.left + fit.width;
  plain.assign(static_cast<size_t>(w) * static_cast<size_t>(h), 0);
  strong.assign(plain.size(), 0);
  lay(provider->draw(line, pen, baseline, kPlain), plain, w, h, fit.left, right);
  lay(provider->draw(line, pen, baseline, kStrong), strong, w, h, fit.left, right);

  if (run.underline && line.advance > 0.0) {
    const double top = std::floor(h / 2.0 + static_cast<double>(sizeOf(run.font)) * 0.45 + 0.5);
    const double bottom = top + std::max(1.0, std::floor(cell_h / 14.0 + 0.5));
    const double from = std::max<double>(pen, fit.left), to = std::min(pen + line.advance, right);
    for (int y = std::max(0, static_cast<int>(top)); y < h && y < bottom; y++)
      for (int x = std::max(0, static_cast<int>(from)); x < w && x < to; x++) {
        const double covered = (std::min<double>(y + 1, bottom) - std::max<double>(y, top)) *
                               (std::min<double>(x + 1, to) - std::max<double>(x, from));
        const long value = std::lround(std::clamp(covered, 0.0, 1.0) * 255.0);
        uint8_t & pixel = plain[static_cast<size_t>(y * w + x)];
        pixel = static_cast<uint8_t>(value + pixel * (255 - value) / 255);
      }
  }
  return true;
}

#endif

TextRunRasterizer::TextRunRasterizer(std::unique_ptr<Faces> faces, int cell_w, int cell_h) :faces_(std::move(faces)), cell_w_(cell_w), cell_h_(cell_h) { }
TextRunRasterizer::~TextRunRasterizer() = default;

std::unique_ptr<TextRunRasterizer> TextRunRasterizer::create(int cell_w, int cell_h, const std::string & proportional_family,
                                                             const std::string & monospace_family, double scale, TextEngine engine) {
  if (cell_w <= 0 || cell_h <= 0) return nullptr;
  auto faces = std::make_unique<Faces>(proportional_family, monospace_family, cell_w, cell_h);
  if (!faces->probe) return nullptr;
  faces->margin = textMargin(scale);
#ifdef CELLUI_TEXT_PROVIDER
  if (engine == TextEngine::SYSTEM) faces->provider = text::switchedTextProvider();
  if (faces->provider) {
    // Measured as the cells measure it, so that a monospace run sits as they do.
    text::Font font;
    font.family = monospace_family;
    font.pixels = 100.0;
    const double advance = faces->provider->shape("MMMMMMMMMM", font).advance / 10.0;
    faces->mono_size = static_cast<float>(cell_h) * 0.8f;
    if (advance > 0) faces->mono_size = std::min(faces->mono_size, static_cast<float>(100.0 * cell_w / advance));
  }
#else
  (void)engine;
#endif
  return std::unique_ptr<TextRunRasterizer>(new TextRunRasterizer(std::move(faces), cell_w, cell_h));
}

int TextRunRasterizer::margin() const { return faces_->margin; }

double TextRunRasterizer::width(const std::string & text, int weight, bool italic, TextFont font) {
#ifdef CELLUI_TEXT_PROVIDER
  if (faces_->provider) return faces_->shape(text, font, weight, italic).advance;
#endif
  return faces_->advance(*faces_->probe, text, font, weight, italic);
}

bool TextRunRasterizer::draw(const TextRun & run, int rows, int cols, std::vector<uint8_t> & text_coverage, std::vector<uint8_t> & emphasis_coverage) {
  const int w = cols * cell_w_, h = rows * cell_h_;
  if (w <= 0 || h <= 0) return false;
#ifdef CELLUI_TEXT_PROVIDER
  if (faces_->provider) return faces_->drawProvided(run, w, h, text_coverage, emphasis_coverage);
#endif
  // The text is cut where the box ends, or at an ellipsis.
  std::string text = run.text;
  const Faces & d = *faces_;
  canvas::Context & probe = *d.probe;
  auto spanWidth = [&](const std::string & s) { return d.advance(probe, s, run.font, run.weight, run.italic); };
  const double natural = spanWidth(text);
  const TextRoom fit = textRoom(w, natural, run.align, run.font == TextFont::PROPORTIONAL ? d.margin : 0);
  if (run.overflow == TextOverflow::ELLIPSIS && natural > fit.width) {
    const std::string ellipsis = "\xE2\x80\xA6";
    const double room = fit.width - spanWidth(ellipsis);
    size_t end = text.size();
    while (end > 0) {
      do end--;
      while (end > 0 && (static_cast<unsigned char>(text[end]) & 0xC0) == 0x80);
      if (spanWidth(text.substr(0, end)) <= room) break;
    }
    text = text.substr(0, end) + ellipsis;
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
  std::vector<double> advances;
  double total = 0.0;
  for (const Piece & p : pieces) {
    advances.push_back(d.advance(probe, p.text, run.font, p.weight, p.italic));
    total += advances.back();
  }
  const double slack = std::max(0.0, fit.width - total);
  double pen = fit.left + (run.align == TextAlign::RIGHT ? slack : run.align == TextAlign::CENTER ? slack / 2.0 : 0.0);
  const double start = pen;

  auto plain = nativeContext(static_cast<unsigned>(w), static_cast<unsigned>(h));
  auto strong = nativeContext(static_cast<unsigned>(w), static_cast<unsigned>(h));
  if (!plain || !strong) return false;
  for (canvas::Context * ctx : {plain.get(), strong.get()}) {
    ctx->fillStyle = canvas::Color(1.0f, 1.0f, 1.0f, 1.0f);
    ctx->textBaseline = canvas::TextBaseline::MIDDLE;
  }
  for (canvas::Context * ctx : {plain.get(), strong.get()}) {
    ctx->beginPath();
    ctx->rect(fit.left, 0.0, fit.width, h);
    ctx->clip();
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
  return coverageOf(*plain, w, h, text_coverage) && coverageOf(*strong, w, h, emphasis_coverage);
}

namespace {

class CanvasTextMeasure : public TextMeasure {
 public:
  explicit CanvasTextMeasure(std::unique_ptr<TextRunRasterizer> fonts) : fonts_(std::move(fonts)) { }
  double width(const std::string & text, const TextFace & face) override {
    // With the margin, so a box sized by this keeps all of it.
    const double pixels = fonts_->width(text, face.weight, face.slant == TextSlant::ITALIC, TextFont::PROPORTIONAL);
    return (pixels > 0 ? pixels + fonts_->margin() : 0.0) / fonts_->cellWidth();
  }

 private:
  std::unique_ptr<TextRunRasterizer> fonts_;
};

}  // namespace

std::unique_ptr<TextMeasure> canvasTextMeasure(int cell_w, int cell_h, const std::string & proportional_family, const std::string & monospace_family,
                                               double scale) {
  auto fonts = TextRunRasterizer::create(cell_w, cell_h, proportional_family, monospace_family, scale);
  if (!fonts) return std::make_unique<TextMeasure>();
  return std::make_unique<CanvasTextMeasure>(std::move(fonts));
}

}  // namespace cellui
