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

// A one-line text input as a widget: focusable, on one row, editing through a TextField (typing, a paste made one
// line, the keys of the application's keymap profile). Enter emits `submitted`; every change of the text emits
// `changed`, and one the user made (not setText()) `edited` after it, for a program that writes the field itself; Escape, Tab and the other keys the field does not use go on to the keymap and the focus order.
// Under the desktop profile Ctrl+A selects all, Shift with the arrows selects, Ctrl+C and Ctrl+X copy and cut (a
// paste arrives as a Paste), and a press or drag of the left button places the cursor or selects; a second press
// close to the first selects the word, and a drag held past either end scrolls the text on, one cluster for each
// move and for each `kAutoscrollInterval` the pointer rests. It is a sunk box with a border, the accent's while it has
// the focus, and one cell of padding at each side of the text. While it has
// the focus the cursor cell is drawn in the highlight; with no focus and no text it shows `hint` quietly.
class TextInput : public Widget {
 public:
  static constexpr double kDoubleClickSeconds = 0.4;
  static constexpr double kAutoscrollInterval = 0.05;

  explicit TextInput(Plane & parent) : Widget(parent) { init(); }
  // In a container widget: drawn and heard through it (Widget(ChildOf)).
  explicit TextInput(ChildOf parent) : Widget(parent) { init(); }
  // One row of `width` cells.
  TextInput(Plane & parent, int width) : TextInput(parent) { resize(1, width); }
  TextInput(ChildOf parent, int width) : TextInput(parent) { resize(1, width); }

  void setText(const std::string & text) {
    if (text == field_.text()) return;
    field_.setText(text);
    render();
    semanticsChanged(SemanticChange::Value);
    changed.emit();
  }
  std::string text() const { return field_.text(); }
  // Marks what the field holds as wrong: it is drawn in the error colour while it is enabled.
  void setInvalid(bool invalid) {
    if (invalid_ == invalid) return;
    invalid_ = invalid;
    render();
    semanticsChanged(SemanticChange::State);
  }
  bool invalid() const { return invalid_; }
  void setHint(std::string hint) {
    hint_ = std::move(hint);
    render();
  }

  SemanticInfo semantics() const override {
    auto info = semanticInfo(Role::TextInput);
    info.value = text();
    info.state.invalid = invalid_;
    info.actions.push_back(Action::SetValue);
    info.actions.push_back(Action::Press);
    return info;
  }
  ActionResult perform(const ActionRequest & request) override {
    if (request.action == Action::Press) {
      if (!semanticActionAvailable()) return ActionResult::Unavailable;
      submit();
      return ActionResult::Applied;
    }
    if (request.action != Action::SetValue) return Widget::perform(request);
    if (!semanticActionAvailable()) return ActionResult::Unavailable;
    auto value = std::get_if<std::string>(&request.argument);
    if (!value) return ActionResult::InvalidArgument;
    field_.editor().selectAll();
    pasteText(*value);
    return ActionResult::Applied;
  }

  std::optional<std::pair<int, int>> textCursor() const override {
    if (!focused_ || !enabled() || !hasPlane()) return std::nullopt;
    const auto [row, col] = screenPosition();
    return std::pair(row, col + kPadding + cursor_column_);
  }

  bool composing() const override { return field_.editor().composing(); }

  Signal<> changed;
  Signal<> edited;
  Signal<> submitted;

  // Draws it again, in the styles of the plane it is on.
  void render() {
    if (!hasPlane() || getDim().first <= 0 || getDim().second <= 0) return;
    const StyleProvider & styles = getPlane().getStyles();
    const int cols = getDim().second;
    const bool on = enabled();
    const bool here = on && focused_;
    const bool wrong = on && invalid_;
    const Color fg = on ? styles.window_fg_color : styles.theme.text_disabled;
    const Color bg = !on ? styles.window_bg_color : wrong ? styles.picker_bg_color.blend(0.45f, styles.error_color) : styles.picker_bg_color;
    setFgColor(fg);
    setBgColor(bg);
    putstr(0, 0, std::string(static_cast<size_t>(cols), ' '));
    const TextField::Ink ink{fg, bg};
    // One cell stays clear at each side: the cursor may stand one past the text, in the right one.
    const TextField::Drawn view = field_.draw(getPlane(), 0, kPadding, std::max(1, cols - 2 * kPadding), &ink);
    cursor_column_ = view.cursor_column;
    if (view.text.empty() && !here && !hint_.empty()) {
      setFgColor(styles.theme.text_secondary);
      putstr(0, kPadding, utf8::truncateToWidth(hint_, std::max(0, cols - 2 * kPadding)));
    } else if (view.selection_begin < view.selection_end) {
      // The selected cells, in the highlight (the focused one's look, quieter without the focus).
      setFgColor(styles.highlight_fg_color);
      setBgColor(here ? styles.highlight_bg_color : styles.theme.text_secondary);
      std::string shown;
      int at = 0;
      for (const std::string & cluster : utf8::clusters(view.text)) {
        if (at >= view.selection_begin && at < view.selection_end) shown += cluster;
        at += utf8::displayWidth(cluster);
      }
      getPlane().setLift(kCursorLift, false, false);
      getPlane().setUnderline(view.composedAt(view.selection_begin));
      putstr(0, kPadding + view.selection_begin, shown);
      getPlane().setUnderline(false);
      getPlane().setLift(0);
    } else if (here) {
      setFgColor(styles.highlight_fg_color);
      setBgColor(styles.highlight_bg_color);
      getPlane().setLift(kCursorLift, false, false);
      getPlane().setUnderline(view.composedAt(view.cursor_column));
      putstr(0, kPadding + view.cursor_column, TextField::cellUnder(view));
      getPlane().setUnderline(false);
      getPlane().setLift(0);
    }
    getPlane().setCornerRadius(kCornerRadius);
    getPlane().setInsetShadow(on);
    if (wrong) getPlane().setBorder(styles.error_color, here ? 2.0 : 1.0);
    else if (here) getPlane().setBorder(styles.highlight_bg_color, 2.0);
    else getPlane().setBorder(styles.window_fg_color, 1.0, on ? 0.35f : 0.2f);
    invalidate();
  }

 protected:
  void onResize() override { render(); }
  void enabledChanged() override {
    dragging_ = false;
    rest_ = 0;
    render();
  }

 private:
  static constexpr int kPadding = 1;
  static constexpr double kCornerRadius = 4.0;
  // Lifts the cursor and the selection out of the field's inner shadow, casting none of their own.
  static constexpr float kCursorLift = 0.1f;

  // The text column under a screen cell, as LineEditor counts it.
  int textColumn(int row, int col) const { return localCell(row, col).second - kPadding; }
  int textWidth() const { return std::max(1, getDim().second - 2 * kPadding); }

  void init() {
    setFocusable(true);
    handle<FocusIn>([this](const FocusIn &, EventContext &) { return setFocused(true); });
    handle<FocusOut>([this](const FocusOut &, EventContext &) { return setFocused(false); });
    handle<StylesChanged>([this](const StylesChanged &, EventContext &) { render(); return Handled::no; });
    handle<KeyDown>([this](const KeyDown & e, EventContext &) { return key(e) ? Handled::yes : Handled::no; });
    handle<MouseDown>([this](const MouseDown & e, EventContext & ctx) {
      if (e.button != 1) return Handled::no;
      dragging_ = true;
      const int column = textColumn(e.row, e.col);
      drag_column_ = column;
      rest_ = 0;
      const bool again = last_press_ >= 0 && ctx.time - last_press_ <= kDoubleClickSeconds && column == last_column_;
      last_press_ = again ? -1 : ctx.time;
      last_column_ = column;
      if (again) {
        field_.editor().selectWordAt(column);
        dragging_ = false;  // the word stays as chosen; a drag after it would only undo it
      } else {
        field_.editor().placeCursor(column, e.mods.shift);
      }
      render();
      return Handled::yes;
    });
    handle<MouseMove>([this](const MouseMove & e, EventContext &) {
      if (!dragging_ || !(e.buttons & 1u)) return Handled::no;
      drag_column_ = textColumn(e.row, e.col);
      rest_ = 0;
      dragTo(drag_column_);
      return Handled::yes;
    });
    handle<FrameStarted>([this](const FrameStarted & e, EventContext &) {
      if (!dragging_) return Handled::no;
      const auto & editor = field_.editor();
      const bool can_scroll = drag_column_ < 0 ? editor.cursor() > 0 : drag_column_ >= textWidth() && !editor.atEnd();
      if (!can_scroll) return Handled::no;
      rest_ += e.seconds;
      if (rest_ >= kAutoscrollInterval) {
        rest_ -= kAutoscrollInterval;
        dragTo(drag_column_);
      } else {
        // Keep requesting frames even between steps; otherwise an idle
        // display never delivers enough time to reach the next step.
        invalidate();
      }
      return Handled::no;
    });
    handle<MouseUp>([this](const MouseUp &, EventContext &) {
      dragging_ = false;
      rest_ = 0;
      return Handled::no;
    });
    handle<Composition>([this](const Composition & e, EventContext &) {
      field_.editor().compose(e.text, e.start, e.length);
      render();
      return Handled::yes;
    });
    handle<Paste>([this](const Paste & e, EventContext &) {
      pasteText(e.text);
      return Handled::yes;
    });
  }

  void submit() { submitted.emit(); }

  // The drag reaches `column`; past either end it steps one cluster on instead, which scrolls the view.
  void dragTo(int column) {
    const size_t before = field_.editor().cursor();
    if (column < 0) field_.editor().extendBy(-1);
    else if (column >= textWidth()) field_.editor().extendBy(1);
    else field_.editor().placeCursor(column, true);
    // At an end with nothing left to scroll to, drawing again would only keep frames coming.
    if (field_.editor().cursor() != before || (column >= 0 && column < textWidth())) render();
  }

  void pasteText(const std::string & text) {
    const std::string before = field_.text();
    field_.paste(text);
    render();
    if (field_.text() != before) userChanged();
  }

  // Last in whatever calls it: a handler may destroy the field.
  void userChanged() {
    semanticsChanged(SemanticChange::Value);
    auto alive = life();
    changed.emit();
    if (!alive.expired()) edited.emit();
  }

  Handled setFocused(bool on) {
    focused_ = on;
    if (!on) {
      dragging_ = false;
      rest_ = 0;
    }
    render();
    return Handled::no;
  }

  bool key(const KeyDown & e) {
    if (e.key == Key::Enter && !e.mods.ctrl && !e.mods.alt && !e.mods.meta) {
      if (!e.repeat) submit();
      return true;
    }
    const KeymapProfile profile = keymapProfile();
    if (profile == KeymapProfile::DESKTOP && e.mods.ctrl && !e.mods.alt && !e.mods.shift && (e.key == 'c' || e.key == 'x') &&
        field_.editor().hasSelection()) {
      postToRoot(CopyToClipboard{field_.editor().selectedText()});
      if (e.key == 'x') {
        field_.editor().deleteSelection();
        render();
        userChanged();
      }
      return true;
    }
    const std::string before = field_.text();
    if (!field_.key(e, profile)) return false;
    render();
    if (field_.text() != before) userChanged();
    return true;
  }

  TextField field_;
  std::string hint_;
  bool focused_ = false;
  bool invalid_ = false;
  bool dragging_ = false;
  int drag_column_ = 0;
  int cursor_column_ = 0;  // as last drawn
  double rest_ = 0;
  double last_press_ = -1;
  int last_column_ = -1;
};

}  // namespace cellui
