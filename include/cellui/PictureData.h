#pragma once

#include <cstdint>
#include <vector>

namespace cellui {

// What a painter draws: either 8-bit pixels (R, G, B, A in memory order, width*height of them) or, when
// the display asked for them and the canvas backend has float surfaces, floats (R, G, B, A in linear
// Rec.2020, 1.0 = SDR white, width*height*4 of them). The painters draw the same colours either way;
// on an 8-bit canvas, canvas itself maps each colour to sRGB.
struct Picture {
  int width = 0, height = 0;
  std::vector<uint32_t> pixels;
  std::vector<float> hdr;
  // The floats as stored: the true light is their colour channels times `hdr_scale`, and `hdr_peak` bounds
  // it (0: not known). See Image::hdr_scale.
  float hdr_scale = 1.0f;
  float hdr_peak = 0.0f;
  bool isHdr() const { return !hdr.empty(); }
  bool operator==(const Picture &) const = default;
};

}  // namespace cellui
