#pragma once

#include <cellui/BackendState.h>
#include <cellui/Input.h>

#include <cstdint>
#include <memory>
#include <optional>
#include <string>

namespace cellui {

// One thing a backend reports to the application.
struct BackendEvent {
  enum class Type {
    INPUT,   // a key or a mouse event
    RESIZE,  // rows, cols hold the new size
    PASTE,   // text holds the pasted text
    CLOSE,   // the backend is gone: end of input, hang-up or a closed window
    DISPLAY, // the display's description changed: display holds all of it, the size too
    FOCUS,   // the window gained or lost the focus: focused holds which
    VISIBLE, // the window can be seen again or no longer (minimised, covered, on another workspace): visible holds which
    LINE,    // a line of the command prompt (line platform): text holds it, without its newline
    POINTER_LEAVE, // the pointer left the display; no position is available
    LINK,    // the link's status changed, if only in a measurement: link holds it
    FULLSCREEN, // the window fills the screen or no longer does: fullscreen holds which
    FAILURE, // frames do not reach the screen: text says why; fatal: nothing more will be shown
    COMPOSITION, // an input method's unfinished text (see Composition): text, start, length
  };

  Type type = Type::INPUT;
  Input input{ Key::Invalid, -1, -1, false, false, false, false };
  // The frame that was on the screen when the event was collected (Backend::poll()): a pointer event is about what stood
  // there then. Unset, it is about the last.
  std::optional<uint64_t> generation;
  int rows = 0, cols = 0;
  std::string text;
  bool focused = true;
  bool visible = true;
  int start = 0, length = 0;
  // A paste asked for with the paste shortcut (Ctrl+V in a window): where nothing takes the text, the key is
  // offered as an ordinary one, so a program's own paste command runs.
  bool from_shortcut = false;
  bool fullscreen = false;
  bool fatal = false;
  std::shared_ptr<const DisplayState> display;  // filled in by Backend::poll()
  std::shared_ptr<const LinkStatus> link;

  static BackendEvent makeInput(const Input & input) {
    BackendEvent e;
    e.input = input;
    return e;
  }
  static BackendEvent makeResize(int rows, int cols) {
    BackendEvent e;
    e.type = Type::RESIZE;
    e.rows = rows;
    e.cols = cols;
    return e;
  }
  static BackendEvent makePaste(std::string text) {
    BackendEvent e;
    e.type = Type::PASTE;
    e.text = std::move(text);
    return e;
  }
  static BackendEvent makeComposition(std::string text, int start = 0, int length = 0) {
    BackendEvent e;
    e.type = Type::COMPOSITION;
    e.text = std::move(text);
    e.start = start;
    e.length = length;
    return e;
  }
  static BackendEvent makeDisplay() {
    BackendEvent e;
    e.type = Type::DISPLAY;
    return e;
  }
  static BackendEvent makeFocus(bool focused) {
    BackendEvent e;
    e.type = Type::FOCUS;
    e.focused = focused;
    return e;
  }
  static BackendEvent makeVisible(bool visible) {
    BackendEvent e;
    e.type = Type::VISIBLE;
    e.visible = visible;
    return e;
  }
  static BackendEvent makeLine(std::string text) {
    BackendEvent e;
    e.type = Type::LINE;
    e.text = std::move(text);
    return e;
  }
  static BackendEvent makePointerLeave() {
    BackendEvent e;
    e.type = Type::POINTER_LEAVE;
    return e;
  }
  static BackendEvent makeLink(LinkStatus status) {
    BackendEvent e;
    e.type = Type::LINK;
    e.link = std::make_shared<const LinkStatus>(std::move(status));
    return e;
  }
  static BackendEvent makeFullscreen(bool on) {
    BackendEvent e;
    e.type = Type::FULLSCREEN;
    e.fullscreen = on;
    return e;
  }
  static BackendEvent makeFailure(std::string why, bool fatal) {
    BackendEvent e;
    e.type = Type::FAILURE;
    e.text = std::move(why);
    e.fatal = fatal;
    return e;
  }
  static BackendEvent makeClose() {
    BackendEvent e;
    e.type = Type::CLOSE;
    return e;
  }
};

}  // namespace cellui
