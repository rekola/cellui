#pragma once

// What every provider makes of its glyphs: each drawn alone, then laid over one another.

#include "TextProvider.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace cellui::text {

// The pixels of one glyph: a byte of coverage each, or premultiplied RGBA.
struct Pixels {
  int left = 0, top = 0, width = 0, height = 0;
  bool colour = false;
  std::vector<uint8_t> data;
};

// The glyphs over one another, in one box.
inline Coverage combine(const std::vector<Pixels> & glyphs) {
  Coverage out;
  if (glyphs.empty()) return out;
  out.left = glyphs[0].left;
  out.top = glyphs[0].top;
  int right = out.left, bottom = out.top;
  bool colour = false;
  for (const Pixels & p : glyphs) {
    out.left = std::min(out.left, p.left);
    out.top = std::min(out.top, p.top);
    right = std::max(right, p.left + p.width);
    bottom = std::max(bottom, p.top + p.height);
    colour = colour || p.colour;
  }
  out.width = right - out.left;
  out.height = bottom - out.top;
  const size_t size = static_cast<size_t>(out.width) * static_cast<size_t>(out.height);
  out.mask.assign(size, 0);
  if (colour) out.colour.assign(size * 4, 0);
  for (const Pixels & p : glyphs)
    for (int r = 0; r < p.height; r++)
      for (int c = 0; c < p.width; c++) {
        const size_t from = static_cast<size_t>(r * p.width + c);
        const size_t to = static_cast<size_t>((p.top - out.top + r) * out.width + (p.left - out.left + c));
        if (!p.colour) {
          out.mask[to] = static_cast<uint8_t>(p.data[from] + out.mask[to] * (255 - p.data[from]) / 255);
        } else {
          const int alpha = p.data[from * 4 + 3];
          for (size_t i = 0; i < 4; i++)
            out.colour[to * 4 + i] = static_cast<uint8_t>(p.data[from * 4 + i] + out.colour[to * 4 + i] * (255 - alpha) / 255);
        }
      }
  return out;
}

}  // namespace cellui::text
