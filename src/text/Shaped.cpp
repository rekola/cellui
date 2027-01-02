#include "TextProvider.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <limits>

namespace cellui::text {

namespace {

// Where the edge before grapheme `i` of a cluster is; i = count is after the last. A ligature's width is divided evenly.
double edge(const Cluster & c, size_t i) {
  const double part = c.width * static_cast<double>(i) / static_cast<double>(std::max<size_t>(c.graphemes.size(), 1));
  return c.rtl ? c.left + c.width - part : c.left + part;
}

}  // namespace

double Shaped::caret(size_t at) const {
  if (clusters.empty()) return 0;
  for (const Cluster & c : clusters) {
    if (at >= c.to) continue;
    // A byte inside a grapheme stands where the grapheme starts.
    size_t i = 0;
    while (i + 1 < c.graphemes.size() && c.graphemes[i + 1] <= at) i++;
    return edge(c, i);
  }
  return edge(clusters.back(), clusters.back().graphemes.size());
}

size_t Shaped::byteAt(double x) const {
  size_t best = 0;
  double distance = std::numeric_limits<double>::max();
  auto offer = [&](double at, size_t byte) {
    if (std::fabs(at - x) < distance) {
      distance = std::fabs(at - x);
      best = byte;
    }
  };
  for (const Cluster & c : clusters) {
    for (size_t i = 0; i < c.graphemes.size(); i++) offer(edge(c, i), c.graphemes[i]);
    offer(edge(c, c.graphemes.size()), c.to);
  }
  return best;
}

std::shared_ptr<const FontSetup> sharedFontSetup() {
  static const std::shared_ptr<const FontSetup> fonts = loadFontSetup();
  return fonts;
}

std::unique_ptr<TextProvider> switchedTextProvider() {
  const char * asked = std::getenv("CELLUI_TEXT");
  if (asked && std::string_view(asked) == "canvas") return nullptr;
  return makeTextProvider(sharedFontSetup());
}

}  // namespace cellui::text
