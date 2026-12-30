#pragma once

#include <cellui/Input.h>

#include <string>

namespace cellui {

// One thing a backend reports to the application.
struct BackendEvent {
  enum class Type {
    INPUT,   // a key or a mouse event
    RESIZE,  // rows, cols hold the new size
    PASTE,   // text holds the pasted text
    CLOSE,   // the backend is gone: end of input, hang-up or a closed window
    DISPLAY, // the display's description changed: display() has the new one
    FOCUS,   // the window gained or lost the focus: focused holds which
    LINE,    // a line of the command prompt (line platform): text holds it, without its newline
    POINTER_LEAVE, // the pointer left the display; no position is available
    COMPOSITION, // an input method's unfinished text (see Composition): text, start, length
  };

  Type type = Type::INPUT;
  Input input{ Key::Invalid, -1, -1, false, false, false, false };
  int rows = 0, cols = 0;
  std::string text;
  bool focused = true;
  int start = 0, length = 0;
  // A paste asked for with the paste shortcut (Ctrl+V in a window): where nothing takes the text, the key is
  // offered as an ordinary one, so a program's own paste command runs.
  bool from_shortcut = false;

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
  static BackendEvent makeClose() {
    BackendEvent e;
    e.type = Type::CLOSE;
    return e;
  }
};

}  // namespace cellui
