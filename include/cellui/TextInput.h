#pragma once

#include <cellui/InputEvents.h>
#include <cellui/Input.h>
#include <cellui/Signal.h>
#include <cellui/StyleProvider.h>
#include <cellui/TextField.h>
#include <cellui/Utf8.h>
#include <cellui/Widget.h>

#include <string>

namespace cellui {

// A one-line text input as a widget: focusable, on one row, editing through a TextField (typing and the Emacs
// keys, a paste made one line). Enter emits `submitted`; every change of the text emits `changed`; Escape, Tab
// and the other keys the field does not use go on to the keymap and the focus order. While it has the focus its
// cursor cell is drawn in the highlight; with no focus and no text it shows `hint` quietly.
class TextInput : public Widget {
 public:
  explicit TextInput(Plane & parent) : Widget(parent) { init(); }
  // In a container widget: drawn and heard through it (Widget(ChildOf)).
  explicit TextInput(ChildOf parent) : Widget(parent) { init(); }

  void setText(const std::string & text) {
    if (text == field_.text()) return;
    field_.setText(text);
    render();
    changed.emit();
  }
  std::string text() const { return field_.text(); }
  void setHint(std::string hint) {
    hint_ = std::move(hint);
    render();
  }

  Signal<> changed;
  Signal<> submitted;

  // Draws it again, in the styles of the plane it is on.
  void render() {
    if (!hasPlane() || getDim().first <= 0 || getDim().second <= 0) return;
    const StyleProvider & styles = getPlane().getStyles();
    const int cols = getDim().second;
    const bool here = focused_;
    const Color fg = styles.window_fg_color, bg = styles.picker_bg_color;
    setFgColor(fg);
    setBgColor(bg);
    putstr(0, 0, std::string(static_cast<size_t>(cols), ' '));
    const TextField::Ink ink{fg, bg};
    const TextField::Drawn view = field_.draw(getPlane(), 0, 0, cols - 1, &ink);
    if (view.text.empty() && !here && !hint_.empty()) {
      setFgColor(styles.theme.text_secondary);
      putstr(0, 0, utf8::truncateToWidth(hint_, cols));
    } else if (here) {
      setFgColor(styles.highlight_fg_color);
      setBgColor(styles.highlight_bg_color);
      putstr(0, view.cursor_column, TextField::cellUnder(view));
    }
    invalidate();
  }

 protected:
  void onResize() override { render(); }

 private:
  void init() {
    setFocusable(true);
    handle<FocusIn>([this](const FocusIn &, EventContext &) { return setFocused(true); });
    handle<FocusOut>([this](const FocusOut &, EventContext &) { return setFocused(false); });
    handle<StylesChanged>([this](const StylesChanged &, EventContext &) { render(); return Handled::no; });
    handle<KeyDown>([this](const KeyDown & e, EventContext &) { return key(e) ? Handled::yes : Handled::no; });
    handle<Paste>([this](const Paste & e, EventContext &) {
      const std::string before = field_.text();
      field_.paste(e.text);
      render();
      if (field_.text() != before) changed.emit();
      return Handled::yes;
    });
  }

  Handled setFocused(bool on) {
    focused_ = on;
    render();
    return Handled::no;
  }

  bool key(const KeyDown & e) {
    if (e.key == Key::Enter && !e.mods.ctrl && !e.mods.alt && !e.mods.meta) {
      if (!e.repeat) submitted.emit();
      return true;
    }
    const std::string before = field_.text();
    if (!field_.key(e)) return false;
    render();
    if (field_.text() != before) changed.emit();
    return true;
  }

  TextField field_;
  std::string hint_;
  bool focused_ = false;
};

}  // namespace cellui
