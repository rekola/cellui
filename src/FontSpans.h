#pragma once

// Text drawn on a canvas context in more than one font: the application's fonts draw their characters, the context's own
// the rest. All stand on one baseline, that of the context's font.

#include "ApplicationFontRegistry.h"

#include <canvas/Context.h>

#include <string>
#include <utility>
#include <vector>

namespace cellui {

// A stretch of text that one family draws; empty for the font asked for.
struct FontSpan {
  std::string text, family;
  float raise = 0;  // above the baseline, in em
};

// The code point at `at` and the byte after its last.
inline std::pair<uint32_t, size_t> codepointAt(const std::string & s, size_t at) {
  const auto first = static_cast<unsigned char>(s[at]);
  uint32_t cp = first < 0x80 ? first : first >> 5 == 6 ? first & 0x1Fu : first >> 4 == 14 ? first & 0x0Fu : first & 0x07u;
  size_t end = at + 1;
  while (end < s.size() && (static_cast<unsigned char>(s[end]) & 0xC0) == 0x80) cp = cp << 6 | (static_cast<unsigned char>(s[end++]) & 0x3Fu);
  return {cp, end};
}

// `otherwise(cp)` names the family of a character no application font claims.
template <class Otherwise>
std::vector<FontSpan> fontSpans(const std::string & text, Otherwise otherwise) {
  std::vector<FontSpan> out;
  for (size_t at = 0; at < text.size();) {
    const auto [cp, end] = codepointAt(text, at);
    const std::string * own = applicationFontFamily(cp);
    const std::string & family = own ? *own : otherwise(cp);
    const float raise = own ? applicationFontRaise(cp) : 0.0f;
    if (out.empty() || out.back().family != family || out.back().raise != raise) out.push_back({"", family, raise});
    out.back().text.append(text, at, end - at);
    at = end;
  }
  return out;
}

inline bool usesApplicationFont(const std::string & text) {
  if (applicationFonts().empty()) return false;
  for (size_t at = 0; at < text.size();) {
    const auto [cp, end] = codepointAt(text, at);
    if (applicationFontFamily(cp)) return true;
    at = end;
  }
  return false;
}

// How far the pen moves over `text` in the context's font. measureText() gives the width of the ink, which leaves out the
// side bearings; twice the text is exactly one advance wider than once. Text without ink is measured between two bars.
inline double textAdvance(canvas::Context & ctx, const std::string & text) {
  const double once = ctx.measureText(text).width;
  if (once > 0) return static_cast<double>(ctx.measureText(text + text).width) - once;
  return static_cast<double>(ctx.measureText("|" + text + "|").width) - static_cast<double>(ctx.measureText("||").width);
}

// How far below the middle of the context's font its alphabetic baseline lies.
inline double middleToBaseline(canvas::Context & ctx) {
  const canvas::TextBaseline asked = ctx.textBaseline.get();
  ctx.textBaseline = canvas::TextBaseline::ALPHABETIC;
  const canvas::TextMetrics metrics = ctx.measureText("M");
  ctx.textBaseline = asked;
  return (static_cast<double>(metrics.fontBoundingBoxAscent) - static_cast<double>(metrics.fontBoundingBoxDescent)) / 2.0;
}

inline double spansAdvance(canvas::Context & ctx, const std::vector<FontSpan> & spans) {
  const std::string own = ctx.font.family;
  double total = 0.0;
  for (const FontSpan & span : spans) {
    ctx.font.family = span.family.empty() ? own : span.family;
    total += textAdvance(ctx, span.text);
  }
  ctx.font.family = own;
  return total;
}

// Draws the spans from `x` on, at `y` by the context's own baseline setting; left aligned. Says where they end.
inline double fillSpans(canvas::Context & ctx, const std::vector<FontSpan> & spans, double x, double y) {
  const std::string own = ctx.font.family;
  const canvas::TextBaseline asked = ctx.textBaseline.get();
  if (asked == canvas::TextBaseline::MIDDLE) y += middleToBaseline(ctx);
  ctx.textBaseline = canvas::TextBaseline::ALPHABETIC;
  for (const FontSpan & span : spans) {
    ctx.font.family = span.family.empty() ? own : span.family;
    ctx.fillText(span.text, x, y - span.raise * static_cast<float>(ctx.font.size));
    x += textAdvance(ctx, span.text);
  }
  ctx.font.family = own;
  ctx.textBaseline = asked;
  return x;
}

}  // namespace cellui
