#pragma once

#include <cellui/TextStyle.h>
#include <cellui/Utf8.h>

#include <string>

namespace cellui {

// How wide the display sets text it lays out itself (Plane::putText() in a proportional face), in cells and not whole
// ones: what a wrapping dialog needs to fill its lines. It has fonts of its own and asks nothing of what draws, so it
// belongs to the thread that lays out (Backend::makeTextMeasure()). One thread uses it at a time. A width has the margin
// the text keeps from the edge of its box in it, so a box sized by it keeps all of that margin. This one gives the
// cells' own width, for a display that draws text in cells.
class TextMeasure {
 public:
  virtual ~TextMeasure() = default;
  virtual double width(const std::string & text, const TextFace &) { return utf8::displayWidth(text); }
};

}  // namespace cellui
