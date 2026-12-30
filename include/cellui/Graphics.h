#pragma once

#include <cellui/Color.h>

#include <cmath>
#include <cstddef>
#include <limits>
#include <memory>
#include <string>
#include <utility>
#include <variant>
#include <vector>

namespace cellui {

namespace graphics {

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

// Only the text settings needed by the migrated painters. Match canvas'
// names and defaults; extend these when a painter needs another setting.
enum class TextBaseline { ALPHABETIC, MIDDLE };
enum class TextAlign { LEFT };
struct Font {
  std::string family = "sans-serif";
  float size = 10.0f;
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
  bool operator==(const FillText &) const = default;
};

using Command = std::variant<FillRect, FillText>;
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
  const std::vector<graphics::Command> & commands() const { return commands_; }
  bool operator==(const Graphics &) const = default;

 private:
  friend class graphics::Context;
  Graphics(const Graphics &) = delete;
  Graphics & operator=(const Graphics &) = delete;
  Graphics(int width, int height, double scale, std::vector<graphics::Command> commands)
      : width_(width), height_(height), scale_(scale), commands_(std::move(commands)) {}
  int width_, height_;
  double scale_;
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
  Font font;
  TextBaseline textBaseline = TextBaseline::ALPHABETIC;
  TextAlign textAlign = TextAlign::LEFT;

  LinearGradient createLinearGradient(double x0, double y0, double x1, double y1) const {
    return {x0, y0, x1, y1, {}};
  }
  Context & fillRect(double x, double y, double width, double height) {
    commands_.emplace_back(FillRect{x, y, width, height, fillStyle});
    return *this;
  }
  Context & fillText(const std::string & text, double x, double y) {
    commands_.emplace_back(FillText{text, x, y, font, textBaseline, textAlign, fillStyle});
    return *this;
  }

  // Consume the recorder and publish only its immutable drawing data.
  std::shared_ptr<const Graphics> finish() && {
    if (!width_ || !height_ || width_ > std::numeric_limits<int>::max() || height_ > std::numeric_limits<int>::max() ||
        !std::isfinite(scale_) || scale_ <= 0 || size_t(width_) > std::vector<float>().max_size() / 4 / height_)
      return {};
    return std::shared_ptr<const Graphics>(new const Graphics(static_cast<int>(width_), static_cast<int>(height_), scale_, std::move(commands_)));
  }

 private:
  unsigned width_, height_;
  double scale_;
  std::vector<Command> commands_;
};

}  // namespace graphics
}  // namespace cellui
