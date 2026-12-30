#pragma once

#include <cellui/DisplayInfo.h>
#include <cellui/LinkStatus.h>

#include <memory>

namespace cellui {

class Charts;
class TextMeasure;

// What an application knows of its display, handed over by value: a DISPLAY event has a new one, and nothing in it asks
// the backend.
struct DisplayState {
  DisplayInfo info;
  int rows = 0, cols = 0;
  // Measures text as the display lays it out, for the cells as they are now. Used on one thread.
  std::shared_ptr<TextMeasure> text;
  std::shared_ptr<const Charts> charts;
};

// All an application is told at its start (Backend::takeState()). Each part changes by an event afterwards.
struct BackendState {
  DisplayState display;
  LinkStatus link;
  bool fullscreen = false;
  // Whether present() uses the planes and the focus in its FrameInfo.
  bool wants_frame_info = false;
  // Backend::framesApart().
  bool frames_apart = false;
  // Backend::framesOnWorker().
  bool frames_on_worker = false;
};

}  // namespace cellui
