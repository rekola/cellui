#pragma once

#include <cellui/OptionalFeature.h>

#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace cellui {

// Pixels a plane shows instead of text: width*height pixels, row 0 at the
// top, one uint32_t per pixel with bytes R, G, B, A in memory order. Each
// new picture gets a new version, so a backend sends it only when it
// changed.
struct Image {
  int width = 0, height = 0;
  std::vector<uint32_t> pixels;
  // Instead of `pixels`, for a display that asked for them (DisplayInfo::hdr_pictures): width*height*4
  // floats, R, G, B, A in linear Rec.2020, 1.0 = SDR white, above it HDR. Straight alpha, which the
  // pictures drawn so far never use (all opaque). `pixels` is empty then.
  std::vector<float> hdr;
  // What the floats are worth, as canvas reports it for a float surface (Surface::getScale()/getPeak()):
  // the true light is the colour channels times `hdr_scale` (alpha is never scaled), so a picture carries
  // its scale instead of being multiplied in a pass of its own, and every loop that reads it applies it.
  // `hdr_peak` is an upper bound on any true colour component (0: not known); a picture whose peak is
  // 1 or less has no light past white and is not bloomed.
  float hdr_scale = 1.0f;
  float hdr_peak = 0.0f;
  // Instead of `pixels` too, for a Sixel terminal (HdrBloom.h's stage A, flattenHdr() with quantise off): the
  // picture as sRGB-encoded floats, R, G, B, A, 0..1, straight alpha, nothing rounded and nothing dithered.
  // The Sixel encoder snaps them straight to the terminal's 101 colour levels with its own ordered dither.
  std::vector<float> encoded;
  uint64_t version = 0;
  // The cells the picture is stretched over (a picture drawn at a lower
  // resolution than the display's, a blurred backdrop); 0 for its natural
  // size, a pixel to a pixel.
  int cols = 0, rows = 0;
  // Pixels on every side of a stretched picture that are not shown, only
  // there for the display to blend the shown edges with as it scales them
  // (it would blend them with transparency, leaving a seam between tiles).
  int pad = 0;
  // Producer attribution for backend upload/bloom update costs, not the
  // cost of drawing a retained picture. Essential images leave this empty.
  std::optional<OptionalFeature> optional_feature{};

  // Instead of pixels, a shared PNG when the destination can upload it unchanged.
  std::shared_ptr<const std::string> png{};

  bool isHdr() const { return !hdr.empty(); }
  bool isEncodedFloat() const { return !encoded.empty(); }
  bool stretched() const { return cols > 0 && rows > 0; }
  // The cells it covers at the display's cell size.
  int coveredRows(int cell_h) const { return stretched() ? rows : (height + cell_h - 1) / cell_h; }
  int coveredCols(int cell_w) const { return stretched() ? cols : (width + cell_w - 1) / cell_w; }
  // The picture's own pixels under `cells` cells from cell `first`, along
  // one axis: [lo, hi).
  void pixelSpan(int first, int cells, int cell_px, bool horizontal, int & lo, int & hi) const {
    int border = stretched() ? pad : 0;
    int size = (horizontal ? width : height) - 2 * border;
    int count = horizontal ? cols : rows;
    if (stretched()) {
      lo = first * size / count;
      hi = (first + cells) * size / count;
    } else {
      lo = first * cell_px;
      hi = (first + cells) * cell_px;
    }
    if (lo < 0) lo = 0;
    if (hi > size) hi = size;
    lo += border;
    hi += border;
  }

  static uint8_t red(uint32_t p) { return static_cast<uint8_t>(reinterpret_cast<const uint8_t *>(&p)[0]); }
  static uint8_t green(uint32_t p) { return static_cast<uint8_t>(reinterpret_cast<const uint8_t *>(&p)[1]); }
  static uint8_t blue(uint32_t p) { return static_cast<uint8_t>(reinterpret_cast<const uint8_t *>(&p)[2]); }
  static uint8_t alpha(uint32_t p) { return static_cast<uint8_t>(reinterpret_cast<const uint8_t *>(&p)[3]); }
  static uint32_t pack(uint8_t r, uint8_t g, uint8_t b, uint8_t a = 255) {
    uint32_t p;
    uint8_t * bytes = reinterpret_cast<uint8_t *>(&p);
    bytes[0] = r;
    bytes[1] = g;
    bytes[2] = b;
    bytes[3] = a;
    return p;
  }
};

// Where a composed frame shows an image: the image, the plane it belongs to
// (a key stable for the plane's lifetime), and the screen cell of the
// image's top-left corner. The cells it occupies in the frame are marked
// with `index` + 1 (CellBuffer::Cell::image); a cell another plane covers
// is not marked.
// Every picture that is shared has an identity: what kind of picture, and which of them. Icons often have
// the same size, so size says nothing; the kind does. `kind` is a string literal ("dial", "icon", ...);
// `id` is within the kind, whatever the caller needs to tell its pictures apart.
struct ImageKey {
  const char * kind = nullptr;
  uint64_t id = 0;
  bool valid() const { return kind != nullptr; }
  bool operator==(const ImageKey & o) const { return id == o.id && (kind == o.kind || (kind && o.kind && std::string_view(kind) == o.kind)); }
};

// The next picture version: one counter for the whole process, atomic, so a picture made on any thread (a writer's,
// ImageSlot.h) never shares a version with another. Never 0.
uint64_t nextImageVersion();

struct ImagePlacement {
  std::shared_ptr<const Image> image;
  uint64_t key = 0;
  // Set when the pixels are the same for every placement of the key (Plane::drawSharedImageAt()): a
  // backend that stores pictures sends them once and places them wherever they show.
  ImageKey shared;
  int row = 0, col = 0;
  int index = 0;
};

}  // namespace cellui
