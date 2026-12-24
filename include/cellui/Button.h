#pragma once

#include <cellui/Command.h>
#include <cellui/InputEvents.h>
#include <cellui/Signal.h>
#include <cellui/Utf8.h>
#include <cellui/Widget.h>

#include <algorithm>
#include <cctype>
#include <string>
#include <vector>

namespace cellui {

// ⓘ-like "circled information source" (U+1F6C8): the info button's glyph. A font without it shows a box or nothing; the
// face is the one place to change that (a different glyph, or a picture).
inline constexpr const char * kInfoGlyph = "\xF0\x9F\x9B\x88";

// What a button shows. A glyph (text) now; a picture drawn where the display has pictures, with the glyph where it has
// none, is one more member here, and nothing that takes a face changes.
struct ButtonFace {
  std::string glyph;
  std::string label;  // optional human-readable name; glyph alone is not a name

  ButtonFace() = default;
  ButtonFace(std::string g) : glyph(std::move(g)) {}
  ButtonFace(const char * g) : glyph(g) {}
  ButtonFace(std::string g, std::string name) : glyph(std::move(g)), label(std::move(name)) {}
  static ButtonFace info() { return ButtonFace(kInfoGlyph, "Information"); }

  // A word (a letter or digit in it) rather than a lone symbol.
  bool worded() const {
    return std::any_of(glyph.begin(), glyph.end(), [](unsigned char c) { return std::isalnum(c) != 0; });
  }
  // The cells it takes (a Button pads a word on its own).
  int width() const { return utf8::displayWidth(glyph); }
};

// A small button on one row, pressed while the left button is held on it. A worded face is a button of its own:
// padded, filled in the theme's button colours, with a rounded border; with the focus the border is the accent's,
// or, where the display draws no borders, the fill is the highlight. A lone symbol (an info mark in a row) is drawn
// bare in the accent colour, focused with the highlight. A press and release on it (or Space or Enter while it has the focus) emits `clicked`; a
// release elsewhere does not. An activation can also invoke a named command. It is as large as its face
// (preferredWidth() x 1) and follows it when the face changes, until resize() gives it a size, which then stays.
// It draws itself again whenever something changes.
class Button : public Widget {
 public:
  explicit Button(Plane & parent, ButtonFace face = {}, Command command = {});
  // In a container widget: drawn and heard through it (Widget(ChildOf)).
  Button(ChildOf parent, ButtonFace face = {}, Command command = {});

  void setFace(ButtonFace face);
  const ButtonFace & face() const { return face_; }
  int preferredWidth() const { return face_.width() + (face_.worded() ? 2 : 0); }
  bool pressed() const { return pressed_; }

  // Bind an application action to activation, or leave the button as a signal-only control.
  void bind(Command command) { command_ = std::move(command); semanticsChanged(SemanticChange::Properties); }
  void unbind() { bind({}); }
  const Command & command() const { return command_; }

  // Local notification, emitted after the command if the button still exists.
  Signal<> clicked;

  SemanticInfo semantics() const override;
  ActionResult perform(const ActionRequest & request) override;
  std::string tooltip() const override;
  void render();

 protected:
  void enabledChanged() override {
    pressed_ = false;
    render();
  }
  void onResize() override {
    if (!fitting_) sized_ = true;
    render();
  }

 private:
  void init();
  void fit();
  void activate();
  bool inside(int screen_row, int screen_col) const;

  ButtonFace face_;
  Command command_;
  bool pressed_ = false, focused_ = false;
  bool fitting_ = false, sized_ = false;  // resizing to the face; resize() was called by someone else
};

}  // namespace cellui
