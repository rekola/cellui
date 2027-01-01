#pragma once

#include <chrono>
#include <optional>
#include <string>

namespace cellui {

class Input;

// The events a display's input becomes (see InputDispatcher). Plain structs,
// posted to widgets like any other event (Widget::post()).

struct Modifiers {
  bool shift = false, ctrl = false, alt = false, meta = false;
};

// A key went down. `key` is a Key:: id; `text` is what typing it inserts, in
// UTF-8, empty for a key that inserts nothing (arrows, or any shortcut with
// Ctrl, Alt or Meta). Shift is a key too (isShiftKey()) where DisplayInfo::key_release.
struct KeyDown {
  int key = 0;
  Modifiers mods;
  std::string text;
  bool repeat = false;
  // The display reports this key's release (a plain terminal never does).
  bool release_reported = false;
  // When the display got the key, for telling a chord from taps in quick succession.
  std::chrono::steady_clock::time_point timestamp{};
  // The key without Shift, where the display reports it and Shift is held ('2' for Shift+2 on any layout); 0 otherwise.
  int base_key = 0;
};

// Text pasted from the clipboard (one line: newlines are spaces). Goes to the
// focused widget, or to the open modal dialog; a text reader takes it first.
struct Paste {
  std::string text;
};

// Text an input method is still composing: shown at the cursor, underlined, and no part of any value until it is
// committed, which types it as keys. `start` and `length` are the cursor or the selection inside it, in code points.
// An empty `text` ends it. Goes where a Paste goes. A widget that keeps it overrides Widget::composing().
struct Composition {
  std::string text;
  int start = 0, length = 0;
};

// A frame is about to be composed, `seconds` after the last (at most 0.1). A notice (broadcast): a widget that eases
// moves on by it and, while it is still moving, draws and invalidate()s so the next frame is asked for.
struct FrameStarted {
  double seconds = 0;
};

// A widget asks for `text` to go on the system clipboard (a copy). Posted to the root; the application passes it to the display.
struct CopyToClipboard {
  std::string text;
};

// Only where DisplayInfo::key_release.
struct KeyUp {
  int key = 0;
  Modifiers mods;
  int base_key = 0; // as KeyDown::base_key
};

// A pointer position: x and y in cells from the top left, with a fraction
// where DisplayInfo::precise_mouse, else whole; row and col are the cell.
struct MouseDown {
  float x = 0, y = 0;
  int row = 0, col = 0;
  int button = 1;  // 1 left, 2 middle, 3 right
  Modifiers mods;
};

// buttons: the held ones, bit n-1 for button n; 0 for plain hover.
// over: whether the pointer was on the widget this was sent to, or on one in it, by what was on the screen then. The widget may
// have moved since, so a control that acts when it is let go asks this and not its own place. Unset in an event no dispatcher sent.
struct MouseMove {
  float x = 0, y = 0;
  int row = 0, col = 0;
  unsigned buttons = 0;
  Modifiers mods;
  std::optional<bool> over = std::nullopt;
};

struct MouseUp {
  float x = 0, y = 0;
  int row = 0, col = 0;
  int button = 1;
  Modifiers mods;
  std::optional<bool> over = std::nullopt;
};

// dy > 0 is up (content moves down), dx > 0 is right, in steps of one notch.
struct Wheel {
  float x = 0, y = 0;
  int row = 0, col = 0;
  int dx = 0, dy = 0;
  Modifiers mods;
  // When the display got it (unset: now). An application that was busy takes several at once, which are no quicker for that.
  std::chrono::steady_clock::time_point timestamp{};
};

// The pointer came onto a widget (outermost first) or left it (deepest
// first). Sent to that widget only, never to its ancestors.
struct Enter {
  int row = 0, col = 0;
};
struct Leave {
  int row = 0, col = 0;
};

// The keyboard focus came to a widget or went from it. Sent to that widget
// only.
struct FocusIn { };
struct FocusOut { };

// Cells a widget shows changed: the application presents a frame (the display's pacing decides when). Broadcast to the
// tree by Widget::invalidate(); not an input, and nobody takes it.
struct Invalidated { };

// The theme or the style's values changed: a widget that drew itself from them draws again. Reaches every handler of
// the tree (Widget::broadcast()).
struct StylesChanged { };

// The display changed size. Broadcast: reaches every handler of the tree, whatever the others return.
struct Resize {
  int rows = 0, cols = 0;
};

}  // namespace cellui
