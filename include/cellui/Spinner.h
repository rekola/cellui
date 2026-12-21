#pragma once

#include <cellui/Widget.h>
#include <cellui/StyleProvider.h>
#include <cellui/Color.h>
#include <cellui/Input.h>
#include <cellui/InputEvents.h>
#include <cellui/Signal.h>

#include <chrono>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace cellui {

// The one spinner: a wheel of ivory seen from its rim (ebony on a light theme) with the chosen value in the middle and an arrow at
// each end, over a whole number in a range or one of a list of names. Every spinner in the toolkit is this class; it comes in two
// forms, chosen where it is made:
//   WIDE     double-width arrows, up to two neighbours each side dimmed and darker as the surface turns away, the chosen one
//            larger where the display zooms text, and a short slide when the value changes (`animating()`; the owner draws
//            again while it is true). A form's field.
//   COMPACT  a one-cell arrow at each end and only the chosen value between them: a chip that fits a line of a bar
//            (`preferredWidth()` is its width). The value slides too.
// An optional label comes before the wheel. Left button: an arrow steps, a neighbour turns to it, the value (of a numeric one)
// opens typing; the wheel steps. It owns no value, only get/set callbacks, so it can back any bounded integer or any list.
class Spinner : public Widget {
 public:
  enum class Form { WIDE, COMPACT };

  // A whole number from `min_value` to `max_value`: stepping stops at the ends and a digit typed after a click on the value sets it.
  // bg_color/fg_color are the idle colours of the label alone (the spinner is the same in every bar).
  Spinner(Plane & parent, Form form, std::string label, int min_value, int max_value, std::function<int()> get_value,
          std::function<void(int)> set_value, Color bg_color, Color fg_color);
  // One of `options`: the value is the index, stepping goes round the ends.
  Spinner(Plane & parent, Form form, std::string label, std::vector<std::string> options, std::function<int()> get_value,
          std::function<void(int)> set_value, Color bg_color, Color fg_color);

  // The width this spinner needs with its label (for a COMPACT one; a WIDE one may be given more).
  int preferredWidth() const;

  // Draws it, true if anything was drawn: `refresh` draws whatever has not changed, and so does a slide in progress. `focused`
  // lights the chosen value, `wrong` marks it.
  bool render(const StyleProvider & styles, bool refresh = false);
  void setFocused(bool focused) { focused_ = focused; semanticsChanged(SemanticChange::Focus); }
  void setWrong(bool wrong) { wrong_ = wrong; semanticsChanged(SemanticChange::State); }
  // Whether it is still sliding to its new value, so another frame is due.
  bool animating() const { return active_; }
  // Turns the slide off (a test reads the screen at once).
  void setAnimated(bool animated) {
    animated_ = animated;
    if (!animated) active_ = false;
  }
  // Replaces the list of names, keeping the value where there is such a one (a spinner of options).
  void setOptions(std::vector<std::string> options);

  // The left button: a press shows an arrow pressed, the release steps, opens the editor or, elsewhere, closes it (a click is
  // resolved on release).
  bool press(int screen_y, int screen_x);
  bool release(int screen_y, int screen_x);
  // The scroll wheel steps the value.
  bool wheel(bool up);
  // While editing, every key: false when not editing, or when the key ended the edit and is left for the app to handle.
  bool key(const KeyDown & e);
  // Pasted text while editing: its digits are typed, anything else is skipped. False when not editing.
  bool paste(const std::string & text);
  // A key's release while editing is consumed.
  bool keyUp() const { return editing_; }
  bool isEditing() const { return editing_; }
  // Steps the value by one place, round the ends of a list and stopping at the ends of a range.
  void step(int delta);
  // Turns to the neighbour `offset` places from the chosen one (what a click on it does).
  void turnTo(int offset);
  // Whether a screen cell is on either arrow button; clicks there are handled without taking focus.
  bool hitsArrow(int screen_y, int screen_x) const;
  // The column (in this spinner's cells) clicked: what a click there does, as a form's owner needs it before it presses.
  enum class Hit { NONE, PREVIOUS, NEXT, ITEM };
  struct Where {
    Hit hit = Hit::NONE;
    int offset = 0;  // for ITEM: places from the chosen value (0 is the middle)
  };
  Where hitAt(int col) const;
  // True between a press on an arrow and its release.
  bool arrowPressPending() const { return arrow_press_; }
  // Discards any half-typed value without committing it: the contract is "explicit commit or cancel, never commit-on-blur".
  void cancelEditing() {
    editing_ = false;
    edit_buffer_.clear();
  }

  SemanticInfo semantics() const override;
  ActionResult perform(const ActionRequest & request) override;

 private:
  void changeValue(int value);
  struct Slots {
    int arrow = 2, slot = 3, sides = 0, first = 2;
  };
  Slots slots(int width) const;
  int wheelStart() const;
  int wheelWidth() const;
  int valueWidth() const;   // the widest value in cells
  int count() const { return max_value_ - min_value_ + 1; }
  std::string textOf(int value) const;
  // The value `offset` places from the chosen one, or none where there is none (past an end of a range, or fewer than places).
  bool valueAt(int offset, int & out) const;
  void typeDigit(int d);
  int parsedBuffer() const;
  void commitEdit();
  std::string fieldText() const;
  void turnFrom(int from, int to);
  void draw(const StyleProvider & styles);

  Form form_;
  std::string label_;
  int min_value_, max_value_;
  std::vector<std::string> options_;
  bool numeric_;
  std::function<int()> get_value_;
  std::function<void(int)> set_value_;
  Color bg_color_, fg_color_;

  bool focused_ = false, wrong_ = false;
  bool editing_ = false;
  std::unique_ptr<Plane> rim_plane_;  // the slots between the arrows, shifted by a fraction of a cell where the display can
  bool arrow_press_ = false;
  std::string edit_buffer_;

  bool animated_ = true, active_ = false;
  float from_ = 0;  // the slide's start, in slots: the wheel is drawn this far to the right of where it rests
  std::chrono::steady_clock::time_point start_;

  // Dirty-check cache, same convention as the other widgets' current_*_ fields.
  int current_value_ = 0;
  bool shown_ = false, current_editing_ = false, current_focused_ = false, current_wrong_ = false;
  std::string current_edit_buffer_;
};

}  // namespace cellui
