#pragma once

#include <cellui/Color.h>
#include <cellui/PictureData.h>

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <variant>
#include <vector>

namespace cellui {

namespace graphics {

// A logical cell has a reference extent when a display has no picture
// pixels. This is a coordinate convention, not a terminal glyph resolution.
inline constexpr int kReferenceCellWidth = 8, kReferenceCellHeight = 16;

// The recording context takes linear Rec.2020 colours, including HDR, with
// straight alpha. A cellui Color can be assigned directly to fillStyle.
struct Ink {
  Color color;
  float alpha = 1.0f;
  Ink(Color c, float a = 1.0f) : color(c), alpha(a) {}
  bool operator==(const Ink &) const = default;
};

struct Stop {
  float offset;
  Ink ink;
  bool operator==(const Stop &) const = default;
};

struct LinearGradient {
  double x0, y0, x1, y1;
  std::vector<Stop> stops;
  void addColorStop(float offset, Ink ink) { stops.push_back({offset, ink}); }
  bool operator==(const LinearGradient &) const = default;
};

using Paint = std::variant<Ink, LinearGradient>;

// SDR drawings retain their SDR appearance on a display with HDR pictures
// (e.g. the existing gauges). DISPLAY permits wide-gamut and HDR light.
enum class ColorRange { DISPLAY, SDR };

// Only the text settings needed by the migrated painters. Match canvas'
// names and defaults; extend these when a painter needs another setting.
enum class TextBaseline { ALPHABETIC, MIDDLE };
enum class TextAlign { LEFT, CENTER };
struct Font {
  std::string family = "sans-serif";
  float size = 10.0f;
  std::string weight = "normal";
  bool operator==(const Font &) const = default;
};

// Value-only display-list records for the renderer. These are not widgets,
// semantic objects or hit regions. Each captures the state at its draw call.
struct FillRect {
  double x, y, width, height;
  Paint paint;
  bool operator==(const FillRect &) const = default;
};

struct FillText {
  std::string text;
  double x, y;
  Font font;
  TextBaseline baseline;
  TextAlign align;
  Paint paint;
  // When present, x anchors this fraction of the run and its left edge
  // is clamped to the target extent. The renderer measures the run.
  std::optional<double> clampedAnchor;
  bool operator==(const FillText &) const = default;
};

// A source picture owned by the recording, in the same straight-alpha
// formats as a pixel producer. Its dimensions need not match the target.
struct DrawImage {
  Picture image;
  double x, y, width, height;
  bool smoothing;
  bool operator==(const DrawImage &) const = default;
};

// Keep paths in local coordinates; replay their geometry, not a flattened raster.
struct MoveTo {
  double x, y;
  bool operator==(const MoveTo &) const = default;
};
struct LineTo {
  double x, y;
  bool operator==(const LineTo &) const = default;
};
struct ClosePath {
  bool operator==(const ClosePath &) const = default;
};
struct Arc {
  double x, y, radius, from, to;
  bool anticlockwise;
  bool operator==(const Arc &) const = default;
};
using PathElement = std::variant<MoveTo, LineTo, Arc, ClosePath>;
struct DrawPath {
  std::vector<PathElement> path;
  Paint paint;
  std::optional<float> strokeWidth;  // absent for a fill
  // Takes the shape out of what the recording drew before, as far as the next picture before it, instead of painting.
  bool erase = false;
  bool operator==(const DrawPath &) const = default;
};

// Compact, already sampled geometry for the existing direct trace rasteriser.
// One sample per pixel column. Not a chart model: no time axis, labels,
// borrowed inputs or widget state. A plain trace occupies its own picture.
struct PlainTrace {
  std::vector<float> level, light;
  std::vector<uint8_t> present;
  Color background, line;
  std::optional<Color> fill;
  float hdr_gain, line_width;
  bool light_by_height;
  bool operator==(const PlainTrace &) const = default;
};

using Command = std::variant<FillRect, FillText, DrawPath, PlainTrace, DrawImage>;
class Context;

}  // namespace graphics

// Immutable, owned recording of drawing operations. The extent is physical
// pixels and scale maps local drawing coordinates to those pixels. Neither
// the recorder nor the recording owns surfaces, canvas handles or callbacks.
class Graphics {
 public:
  int width() const { return width_; }
  int height() const { return height_; }
  double scale() const { return scale_; }
  graphics::ColorRange colorRange() const { return color_range_; }
  const std::vector<graphics::Command> & commands() const { return commands_; }
  bool operator==(const Graphics &) const = default;

 private:
  friend class graphics::Context;
  Graphics(const Graphics &) = delete;
  Graphics & operator=(const Graphics &) = delete;
  Graphics(int width, int height, double scale, graphics::ColorRange color_range, std::vector<graphics::Command> commands)
      : width_(width), height_(height), scale_(scale), color_range_(color_range), commands_(std::move(commands)) {}
  int width_, height_;
  double scale_;
  graphics::ColorRange color_range_;
  std::vector<graphics::Command> commands_;
};

namespace graphics {

// A lightweight canvas-style recording context, not a canvas implementation.
// Keep the familiar drawing operations and state; add features only as a
// migrating painter needs them. Drawing never allocates a raster surface.
class Context {
 public:
  Context(unsigned width, unsigned height, double scale = 1.0)
      : width_(width), height_(height), scale_(scale) {}

  Paint fillStyle = Ink{Color(0, 0, 0)};
  Paint strokeStyle = Ink{Color(0, 0, 0)};
  float lineWidth = 1.0f;
  Font font;
  TextBaseline textBaseline = TextBaseline::ALPHABETIC;
  TextAlign textAlign = TextAlign::LEFT;
  bool imageSmoothingEnabled = true;

  LinearGradient createLinearGradient(double x0, double y0, double x1, double y1) const {
    return {x0, y0, x1, y1, {}};
  }
  Context & fillRect(double x, double y, double width, double height) {
    commands_.emplace_back(FillRect{x, y, width, height, fillStyle});
    return *this;
  }
  Context & fillText(const std::string & text, double x, double y) {
    commands_.emplace_back(FillText{text, x, y, font, textBaseline, textAlign, fillStyle, std::nullopt});
    return *this;
  }

  // Text anchored by a fraction of its measured width, kept inside the
  // drawing's horizontal extent (e.g. labels on either edge of a chart).
  Context & fillTextClamped(const std::string & text, double x, double y, double anchor) {
    if (std::isfinite(anchor))
      commands_.emplace_back(FillText{text, x, y, font, textBaseline, TextAlign::LEFT, fillStyle, anchor});
    return *this;
  }

  // Canvas 2D's destination-rectangle form. Move a picture in to avoid a
  // copy; recording owns the pixels, not a mutable producer buffer.
  Context & drawImage(Picture image, double x, double y, double width, double height) {
    if (image.width <= 0 || image.height <= 0 || !std::isfinite(x) || !std::isfinite(y) ||
        !std::isfinite(width) || !std::isfinite(height) || width == 0 || height == 0) return *this;
    const size_t w = static_cast<size_t>(image.width), h = static_cast<size_t>(image.height);
    if (w > std::numeric_limits<size_t>::max() / h) return *this;
    const size_t count = w * h;
    if (image.isHdr()) {
      if (!image.pixels.empty() || count > std::numeric_limits<size_t>::max() / 4 ||
          image.hdr.size() != count * 4 || !(image.hdr_scale > 0) || !std::isfinite(image.hdr_scale)) return *this;
    } else if (image.pixels.size() != count) return *this;
    commands_.emplace_back(DrawImage{std::move(image), x, y, width, height, imageSmoothingEnabled});
    return *this;
  }

  Context & beginPath() {
    path_.clear();
    return *this;
  }
  Context & moveTo(double x, double y) {
    if (std::isfinite(x) && std::isfinite(y)) path_.emplace_back(MoveTo{x, y});
    return *this;
  }
  Context & lineTo(double x, double y) {
    if (std::isfinite(x) && std::isfinite(y)) path_.emplace_back(LineTo{x, y});
    return *this;
  }
  Context & closePath() {
    if (!path_.empty()) path_.emplace_back(ClosePath{});
    return *this;
  }
  Context & arc(double x, double y, double radius, double from, double to, bool anticlockwise = false) {
    if (std::isfinite(x) && std::isfinite(y) && std::isfinite(radius) && radius > 0 &&
        std::isfinite(from) && std::isfinite(to))
      path_.emplace_back(Arc{x, y, radius, from, to, anticlockwise});
    return *this;
  }
  Context & fill() {
    if (!path_.empty()) commands_.emplace_back(DrawPath{path_, fillStyle, std::nullopt});
    return *this;
  }
  Context & stroke() {
    if (!path_.empty() && std::isfinite(lineWidth) && lineWidth > 0)
      commands_.emplace_back(DrawPath{path_, strokeStyle, lineWidth});
    return *this;
  }

  // The current path's fill made clear again: a hole for what lies below the picture to show through. It reaches what
  // was drawn since the last drawImage().
  Context & erase() {
    if (!path_.empty()) commands_.emplace_back(DrawPath{path_, Ink{Color(0, 0, 0)}, std::nullopt, true});
    return *this;
  }

  // The specialised trace kernel paints a whole picture, not an operation
  // that can be interleaved with paths. Preserve its compact representation.
  std::shared_ptr<const Graphics> finishTrace(PlainTrace trace) && {
    if (!commands_.empty() || trace.level.size() != width_ ||
        trace.light.size() != width_ || trace.present.size() != width_)
      return {};
    commands_.emplace_back(std::move(trace));
    return std::move(*this).finish();
  }

  // Consume the recorder and publish only its immutable drawing data.
  std::shared_ptr<const Graphics> finish(ColorRange color_range = ColorRange::DISPLAY) && {
    if (!width_ || !height_ || width_ > std::numeric_limits<int>::max() || height_ > std::numeric_limits<int>::max() ||
        !std::isfinite(scale_) || scale_ <= 0 || size_t(width_) > std::vector<float>().max_size() / 4 / height_)
      return {};
    return std::shared_ptr<const Graphics>(new const Graphics(static_cast<int>(width_), static_cast<int>(height_), scale_, color_range, std::move(commands_)));
  }

 private:
  unsigned width_, height_;
  double scale_;
  std::vector<Command> commands_;
  std::vector<PathElement> path_;
};

}  // namespace graphics
}  // namespace cellui
