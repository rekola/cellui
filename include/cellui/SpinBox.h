#pragma once

#include <cellui/Widget.h>
#include <cellui/StyleProvider.h>
#include <cellui/SpinnerWheel.h>
#include <cellui/Color.h>
#include <cellui/Input.h>
#include <cellui/InputEvents.h>
#include <cellui/Signal.h>
#include <cellui/Digit.h>
#include <cellui/Utf8.h>

#include <algorithm>
#include <functional>
#include <string>


namespace cellui {

namespace spinbox_detail {
// `text` centred in `width` columns, the extra column (if any) on the right.
inline std::string centered(const std::string & text, int width) {
  int gap = std::max(0, width - utf8::displayWidth(text));
  return std::string(static_cast<size_t>(gap / 2), ' ') + text + std::string(static_cast<size_t>(gap - gap / 2), ' ');
}
}  // namespace spinbox_detail

// A small, reusable inline numeric stepper: an optional label and a compact
// SpinnerWheel (the same component as a form's spinner: ivory, ebony on a light
// theme) with an arrow each side of the value. A click on an arrow steps, on the
// value types a number. Sized to disappear into a single line (e.g. an info bar).
// Owns none of the value itself (only get_value/set_value callbacks), so
// the same class can back any bounded integer.
class SpinBox : public Widget {
 public:
  // bg_color/fg_color are the widget's own idle colors (label text only -
  // the value field always has the spinner look, see render())
  // - passed in rather than pulled from StyleProvider since this widget is
  // meant to blend into whatever bar it's embedded in, not the theme's
  // generic window colors.
  SpinBox(Plane & parent, std::string label, int min_value, int max_value,
          std::function<int()> get_value, std::function<void(int)> set_value,
          Color bg_color, Color fg_color)
    : Widget(parent), label_(std::move(label)), min_value_(min_value), max_value_(max_value),
      get_value_(std::move(get_value)), set_value_(std::move(set_value)),
      bg_color_(bg_color), fg_color_(fg_color) {
    // The mouse arrives as events; keys while editing come from the app's key layers.
    connections_.push_back(on<MouseDown>([this](const MouseDown & e, EventContext &) { return e.button == 1 && press(e.row, e.col) ? Handled::yes : Handled::no; }));
    // A drag with the button held follows the pointer on or off an arrow.
    connections_.push_back(on<MouseMove>([this](const MouseMove & e, EventContext &) { return (e.buttons & 1) && press(e.row, e.col) ? Handled::yes : Handled::no; }));
    connections_.push_back(on<MouseUp>([this](const MouseUp & e, EventContext &) { return e.button == 1 && release(e.row, e.col) ? Handled::yes : Handled::no; }));
    connections_.push_back(on<Paste>([this](const Paste & e, EventContext &) { return paste(e.text) ? Handled::yes : Handled::no; }));
    connections_.push_back(on<Wheel>([this](const Wheel & e, EventContext &) { return e.dy != 0 && wheel(e.dy > 0) ? Handled::yes : Handled::no; }));
  }

  // Exact column width this widget needs at its current label/min/max -
  // callers size their resize() call from this instead of guessing a
  // round number, so layout and hit-testing can never drift apart.
  int preferredWidth() const { return wheelStart() + wheelWidth() + 1; } // +1: blank column right of the wheel

  bool render(const StyleProvider & styles, bool refresh = false) {
    auto value = get_value_();
    if (!refresh && value == current_value_ && editing_ == current_editing_ && edit_buffer_ == current_edit_buffer_) {
      return false;
    }

    auto cols = getDim().second;

    // Blank the whole row first in the ambient bar colors - otherwise the
    // gap after the label (and anything else render() doesn't explicitly
    // overwrite below) would show through as whatever a freshly created
    // plane's own base cell defaults to (see Plane::createChild()),
    // not a blend-in blank.
    setFgColor(fg_color_);
    setBgColor(bg_color_);
    putstr(0, 0, std::string(static_cast<size_t>(std::max(0, cols)), ' '));
    if (!label_.empty()) putstr(0, 0, label_);

    SpinnerWheel::Typed typed{fieldText(), styles.highlight_fg_color, styles.highlight_bg_color};
    wheel_.draw(getPlane(), 0, wheelStart(), wheelWidth(), items(), value - min_value_, false, false, editing_ ? &typed : nullptr);

    current_value_ = value;
    current_editing_ = editing_;
    current_edit_buffer_ = edit_buffer_;
    return true;
  }

  // The left button: a press shows an arrow pressed, the release steps, opens
  // the editor or, elsewhere, closes it (a click is resolved on release).
  bool press(int screen_y, int screen_x) {
    arrow_press_ = hitsArrow(screen_y, screen_x);
    return true;
  }
  bool release(int screen_y, int screen_x) {
    arrow_press_ = false;
    auto [pos_y, pos_x] = screenPosition();
    auto [rows, cols] = getDim();
    auto y = screen_y - pos_y, x = screen_x - pos_x;
    if (y < 0 || y >= rows || x < 0 || x >= cols) return true; // shouldn't happen - only reached while this is the click's own target
    const auto hit = y == 0 ? wheel_.hitAt(items(), wheelWidth(), x - wheelStart()).hit : SpinnerWheel::Hit::NONE;
    if (hit == SpinnerWheel::Hit::PREVIOUS) {
      cancelEditing();
      step(-1);
    } else if (hit == SpinnerWheel::Hit::NEXT) {
      cancelEditing();
      step(1);
    } else if (hit == SpinnerWheel::Hit::ITEM) {
      editing_ = true;
      edit_buffer_.clear();
    } else {
      cancelEditing();
    }
    return true;
  }
  // The scroll wheel steps the value.
  bool wheel(bool up) {
    cancelEditing();
    step(up ? 1 : -1);
    return true;
  }
  // While editing, every key: false when not editing, or when the key ended
  // the edit and is left for the app to handle.
  bool key(const KeyDown & e) {
    if (!editing_) return false;
    if (e.key == Key::Enter) {
      commitEdit();
    } else if (e.key == Key::Escape) {
      cancelEditing();
    } else if (e.key == Key::Backspace) {
      if (!edit_buffer_.empty()) edit_buffer_.pop_back();
    } else if (auto d = digit(e.key, 10); d >= 0 && !e.mods.ctrl && !e.mods.alt && !e.mods.meta) {
      typeDigit(d);
    } else {
      cancelEditing();
      return false;
    }
    return true;
  }
  // Pasted text while editing: its digits are typed, anything else (spaces, separators) is
  // skipped, and the edit ends where typing would have ended it. False when not editing.
  bool paste(const std::string & text) {
    if (!editing_) return false;
    for (char c : text) {
      if (!editing_) break;
      if (c >= '0' && c <= '9') typeDigit(c - '0');
    }
    return true;
  }
  // A key's release while editing is consumed.
  bool keyUp() const { return editing_; }

  bool isEditing() const { return editing_; }

  // Whether a screen cell is on either arrow button; clicks there are
  // handled without taking focus.
  bool hitsArrow(int screen_y, int screen_x) const {
    auto [pos_y, pos_x] = screenPosition();
    if (screen_y - pos_y != 0) return false;
    const auto hit = wheel_.hitAt(items(), wheelWidth(), screen_x - pos_x - wheelStart()).hit;
    return hit == SpinnerWheel::Hit::PREVIOUS || hit == SpinnerWheel::Hit::NEXT;
  }

  // True between a press on an arrow and its release.
  bool arrowPressPending() const { return arrow_press_; }

  // Discards any half-typed value without committing it - called both by
  // this widget's own press()/release() (a click on +/-/elsewhere while
  // editing) and by whatever tracks focus (a click that moves focus away
  // from this widget entirely). The contract is "explicit commit or cancel,
  // never commit-on-blur".
  void cancelEditing() { editing_ = false; edit_buffer_.clear(); }

 private:
  void typeDigit(int d) {
    edit_buffer_ += static_cast<char>('0' + d);
    if (parsedBuffer() * 10 > max_value_ || static_cast<int>(edit_buffer_.size()) >= fieldWidth()) commitEdit(); // no further digit could apply
  }
  // Single-row layout: "<label><gap><wheel>" with the wheel as wide as its value needs (SpinnerWheel::preferredWidth()).
  int wheelStart() const {
    const auto label_width = utf8::displayWidth(label_);
    return label_width + (label_width > 0 ? 1 : 0); // 1-column gap after a non-empty label
  }
  int wheelWidth() const { return wheel_.preferredWidth(items()); }
  SpinnerItems items() const {
    SpinnerItems items;
    items.count = max_value_ - min_value_ + 1;
    items.wrap = false;
    items.widest = fieldWidth() ;
    const int low = min_value_;
    items.text = [low](int i) { return std::to_string(low + i); };
    return items;
  }

  int fieldWidth() const {
    auto w = static_cast<int>(std::to_string(max_value_).size());
    if (min_value_ < 0) w = std::max(w, static_cast<int>(std::to_string(min_value_).size()));
    return std::max(w, 1);
  }

  std::string fieldText() const {
    if (editing_ && !edit_buffer_.empty()) return edit_buffer_;
    return std::to_string(get_value_());
  }

  int parsedBuffer() const {
    int parsed = 0;
    for (char ch : edit_buffer_) parsed = parsed * 10 + (ch - '0');
    return parsed;
  }

  void commitEdit() {
    if (!edit_buffer_.empty()) set_value_(std::clamp(parsedBuffer(), min_value_, max_value_));
    cancelEditing();
  }

  void step(int delta) { set_value_(std::clamp(get_value_() + delta, min_value_, max_value_)); }

  std::string label_;
  int min_value_, max_value_;
  std::function<int()> get_value_;
  std::function<void(int)> set_value_;
  Color bg_color_, fg_color_;

  bool editing_ = false;
  std::vector<Connection> connections_;
  bool arrow_press_ = false;
  SpinnerWheel wheel_{SpinnerWheel::Form::COMPACT};
  std::string edit_buffer_;

  // Dirty-check cache, same convention as the other widgets' current_*_ fields.
  int current_value_ = 0;
  bool current_editing_ = false;
  std::string current_edit_buffer_;
};

}  // namespace cellui
