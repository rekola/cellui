#pragma once

#include <cellui/Image.h>

namespace cellui {

// The GTK window's strengths of the light past white, in encoded space: the glow layer's alpha is multiplied
// by the gain after the blur, the core has the threshold taken off it, and each is scaled by its strength.
// Only the window (src/gtk/Window.cpp) reads these; the CPU path has its own, below, so changing one leaves
// the other alone. The radii are in cell heights.
constexpr double kPictureHaloRadius = 0.5, kPictureHaloGain = 12.0, kPictureHaloStrength = 0.8;
constexpr double kPictureCoreRadius = 0.1, kPictureCoreGain = 10.0, kPictureCoreThreshold = 0.5, kPictureCoreStrength = 1.0;

// How the CPU path blooms the light past white, in linear light:
//   result = picture + core_gain * tightBlur(excess) + halo_gain * wideBlur(excess)
// before the picture is gamut and tone mapped. `excess` is in units of kHdrGlowRange (an excess of that much
// is 1), so doubling the excess doubles the glow. Radii are in cell heights. The core has no threshold: in
// the window's old encoded-space blend it changed 24 pixels of a 96000 pixel test scene (the end caps of
// thin lines), so it is not carried over.
struct BloomLook {
  float core_radius, core_gain;
  float halo_radius, halo_gain;
  // How the excess is split into colour. false: each Rec.2020 channel's own excess over white, so a saturated
  // source's glow is more saturated than the source (the dominant channel is the one over white). true (the
  // default, kCpuBloom): the
  // source's hue (its channels scaled so the strongest is 1) times the strongest channel's excess, which is
  // what the window's glow layer does (glowOf()): the glow is the colour of the source.
  bool keep_hue;
};
constexpr BloomLook kCpuBloom{0.1f, 6.0f, 0.5f, 4.0f, true};

// What a display with no GPU shows of a float picture (Image::hdr), in two stages.
//
// Stage A, flattenEncoded(): linear float in, sRGB-encoded float out, nothing rounded. The picture's
// excess over white is blurred in linear light (a tight core and a wide halo, the halo at reduced
// resolution) and added back, times the gains (kCpuBloom), onto the picture; then each pixel is scaled (Image::hdr_scale,
// inside the same loop), gamut and tone mapped (canvas' linearRec2020ToSrgb(), Color::toSrgbFloat()) and
// encoded. A picture whose hdr_peak is 1 or less has no excess and skips the bloom; one with no pixel past
// white skips the blur. The glow stays inside the picture, since a terminal's pixels cannot spill past its
// cells. `cell_h` is the cell's height in pixels, which the blur radii are in.
//
// Stage B, quantiseEncoded(): encoded float to 8-bit with a dither. The noise is added in encoded space just
// before rounding, from the pixel's position in the picture alone (never time or a seed), strictly inside
// +-0.5 of a level and different for each channel, so a value on a level stays on it, and the same picture
// always gives the same bytes. Alpha is rounded as it is.
//
// flattenHdr() is A then B, as an 8-bit picture (`pixels`, same size, version, stretch and pad), for
// Kitty and iTerm2. With `quantise` false it is A alone, for a display that takes the floats (Sixel, which
// snaps them to its own 101 levels with its own dither): the result is an Image with `encoded` set and no
// `pixels`. An 8-bit picture is returned as it is.
std::vector<float> flattenEncoded(const Image & image, int cell_h, const BloomLook & look = kCpuBloom);

// `rgba` is width*height*4 encoded floats (0..1, straight alpha), the pixel (0, 0) being at
// (origin_x, origin_y) of its picture, which is what the noise follows. With `premultiplied` a colour is
// kept at or under its alpha.
std::vector<uint32_t> quantiseEncoded(const std::vector<float> & rgba, int width, int height, int origin_x = 0, int origin_y = 0,
                                      bool premultiplied = false);
// The noise of one channel of one pixel, in (-0.5, 0.5) of a level.
float ditherNoise(int x, int y, int channel);

// With `state`, a picture the same size, scale and peak as the last one given is not done again: only the
// rectangle whose floats changed, grown by how far the blur reaches, is recomputed (the encoded floats and
// the 8-bit result both), and every other pixel is the last result's, bit for bit, so what a terminal diffs
// (Sixel's cells) stays equal outside the damage. A different scale or peak is damage to the whole picture.
struct HdrFlattenState {
  std::vector<float> source;   // the floats the result was made from
  std::vector<float> encoded;  // stage A's result for them
  Image result;                // stage B's
  int cell_h = 0;
  float scale = 1.0f, peak = 0.0f;
  bool quantised = true;  // whether `result` has stage B's pixels (else only `encoded`)
};

Image flattenHdr(const Image & image, int cell_h, HdrFlattenState * state = nullptr, bool quantise = true);

// How many times coarser than the pixels the grid is that a halo of deviation `sigma` (pixels) is blurred on: 1, 2,
// 4 or 8, the largest that leaves the halo two samples of deviation. The CPU path and Vulkan share it.
int haloGridFactor(float sigma);

// How far, in pixels, the glow of one pixel reaches at this cell height.
int hdrBloomReach(int cell_h);

}  // namespace cellui
