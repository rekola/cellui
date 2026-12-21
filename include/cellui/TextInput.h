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
// `changed`; Escape, Tab and the other keys the field does not use go on to the keymap and the focus order.
// Under the desktop profile Ctrl+A selects all, Shift with the arrows selects, Ctrl+C and Ctrl+X copy and cut (a
// paste arrives as a Paste), and a press or drag of the left button places the cursor or selects. While it has
// the focus the cursor cell is drawn in the highlight; with no focus and no text it shows `hint` quietly.
class TextInput : public Widget {
 public:
  explicit TextInput(Plane & parent) : Widget(parent) { init(); }
  // In a container widget: drawn and heard through it (Widget(ChildOf)).
  explicit TextInput(ChildOf parent) : Widget(parent) { init(); }

  void setText(const std::string & text) {
    if (text == field_.text()) return;
    field_.setText(text);
    render();
    semanticsChanged(SemanticChange::Value);
    changed.emit();
  }
  std::string text() const { return field_.text(); }
  void setHint(std::string hint) {
    hint_ = std::move(hint);
    render();
  }

  SemanticInfo semantics() const override {
    auto info = semanticInfo(Role::TextInput);
    info.value = text();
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
      putstr(0, view.selection_begin, shown);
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
    handle<MouseDown>([this](const MouseDown & e, EventContext &) {
      if (e.button != 1) return Handled::no;
      dragging_ = true;
      field_.editor().placeCursor(localCell(e.row, e.col).second, e.mods.shift);
      render();
      return Handled::yes;
    });
    handle<MouseMove>([this](const MouseMove & e, EventContext &) {
      if (!dragging_ || !(e.buttons & 1u)) return Handled::no;
      field_.editor().placeCursor(localCell(e.row, e.col).second, true);
      render();
      return Handled::yes;
    });
    handle<MouseUp>([this](const MouseUp &, EventContext &) {
      dragging_ = false;
      return Handled::no;
    });
    handle<Paste>([this](const Paste & e, EventContext &) {
      pasteText(e.text);
      return Handled::yes;
    });
  }

  void submit() { submitted.emit(); }

  void pasteText(const std::string & text) {
    const std::string before = field_.text();
    field_.paste(text);
    render();
    if (field_.text() != before) {
      semanticsChanged(SemanticChange::Value);
      changed.emit();
    }
  }

  Handled setFocused(bool on) {
    focused_ = on;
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
        semanticsChanged(SemanticChange::Value);
        changed.emit();
      }
      return true;
    }
    const std::string before = field_.text();
    if (!field_.key(e, profile)) return false;
    render();
    if (field_.text() != before) {
      semanticsChanged(SemanticChange::Value);
      changed.emit();
    }
    return true;
  }

  TextField field_;
  std::string hint_;
  bool focused_ = false;
  bool dragging_ = false;
};

}  // namespace cellui
