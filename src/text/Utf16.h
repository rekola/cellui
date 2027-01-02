#pragma once

// A line as the providers whose libraries take UTF-16 have it, and their clusters brought to graphemes.

#include "TextProvider.h"

#include <utf8proc.h>

#include <algorithm>
#include <string>
#include <utility>
#include <vector>

namespace cellui::text {

// The line as UTF-16, with the byte each unit's code point starts at, and the text's size after the last.
struct Utf16 {
  std::u16string units;
  std::vector<size_t> bytes;
  std::vector<uint32_t> points;  // of the code points
  std::vector<size_t> starts;    // the byte of each
};

// A byte that is no UTF-8 is one U+FFFD; a control character is a space.
inline Utf16 decode(std::string_view text) {
  Utf16 code;
  for (size_t i = 0; i < text.size();) {
    utf8proc_int32_t c = 0;
    auto n = utf8proc_iterate(reinterpret_cast<const utf8proc_uint8_t *>(text.data()) + i, static_cast<utf8proc_ssize_t>(text.size() - i), &c);
    if (n <= 0) {
      c = 0xFFFD;
      n = 1;
    }
    if (c < 0x20 || c == 0x7F) c = 0x20;
    code.points.push_back(static_cast<uint32_t>(c));
    code.starts.push_back(i);
    if (c >= 0x10000) {
      code.units.push_back(static_cast<char16_t>(0xD800 + ((c - 0x10000) >> 10)));
      code.units.push_back(static_cast<char16_t>(0xDC00 + ((c - 0x10000) & 0x3FF)));
      code.bytes.insert(code.bytes.end(), 2, i);
    } else {
      code.units.push_back(static_cast<char16_t>(c));
      code.bytes.push_back(i);
    }
    i += static_cast<size_t>(n);
  }
  code.bytes.push_back(text.size());
  return code;
}

// By the first letter with a direction.
inline bool rightToLeft(const std::vector<uint32_t> & points) {
  for (const uint32_t c : points) {
    const auto direction = utf8proc_get_property(static_cast<utf8proc_int32_t>(c))->bidi_class;
    if (direction == UTF8PROC_BIDI_CLASS_L) return false;
    if (direction == UTF8PROC_BIDI_CLASS_R || direction == UTF8PROC_BIDI_CLASS_AL) return true;
  }
  return false;
}

// Puts the clusters in the text's order, joins those that start inside a grapheme to the one before, and says where
// each one's graphemes start.
inline void joinGraphemes(std::vector<Cluster> & clusters, const Utf16 & code) {
  std::stable_sort(clusters.begin(), clusters.end(), [](const Cluster & a, const Cluster & b) { return a.from < b.from; });
  std::vector<size_t> graphemes;
  utf8proc_int32_t state = 0;
  for (size_t i = 0; i < code.points.size(); i++)
    if (i == 0 || utf8proc_grapheme_break_stateful(static_cast<utf8proc_int32_t>(code.points[i - 1]),
                                                   static_cast<utf8proc_int32_t>(code.points[i]), &state))
      graphemes.push_back(code.starts[i]);
  std::vector<Cluster> joined;
  for (Cluster & c : clusters) {
    if (!joined.empty() && !std::binary_search(graphemes.begin(), graphemes.end(), c.from)) {
      Cluster & last = joined.back();
      const double right = std::max(last.left + last.width, c.left + c.width);
      last.left = std::min(last.left, c.left);
      last.width = right - last.left;
      last.to = c.to;
    } else {
      joined.push_back(std::move(c));
    }
  }
  for (Cluster & c : joined)
    for (const size_t at : graphemes)
      if (at >= c.from && at < c.to) c.graphemes.push_back(at);
  clusters = std::move(joined);
}

}  // namespace cellui::text
