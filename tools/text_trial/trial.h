// The one interface the candidates for the Linux text provider are tried behind (plans/canvas-replacement.md, C2).
#pragma once

#include <memory>
#include <string>
#include <vector>

namespace trial {

// Premultiplied RGBA, 8 bits. Text is drawn in white, so a pixel whose channels differ has a colour of its own.
struct Image {
  int width = 0, height = 0;
  std::vector<unsigned char> rgba;
  Image(int w, int h) : width(w), height(h), rgba(static_cast<size_t>(w) * static_cast<size_t>(h) * 4, 0) {}
  unsigned char * at(int x, int y) { return &rgba[static_cast<size_t>(y * width + x) * 4]; }
};

struct Line {
  double advance = 0;
  int missing = 0;              // glyphs no font had
  std::vector<int> clusters;    // byte offset of each glyph's cluster, in visual order
};

// One font family ("sans") at a size in pixels. An instance belongs to the thread that made it.
class Provider {
 public:
  virtual ~Provider() = default;
  virtual Line shape(const std::string & text, double px) = 0;
  // The line of the last shape(), its left end at x and its baseline at y.
  virtual void draw(Image & image, double x, double y) = 0;
};

std::unique_ptr<Provider> makeProvider();
extern const char * const kName;

}  // namespace trial
