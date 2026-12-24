#pragma once

#include <cellui/Color.h>
#include <cellui/StyleProvider.h>

#include <optional>

namespace cellui {

// How a control on a panel of its own colour looks: what the panel's designer chooses, everything else the theme's. One skin
// serves all the controls of a panel.
struct ControlSkin {
  // What a knob's cap is: a plain disc with a line, a disc in a skirt, a small dot at the rim, or a pointer (a chicken head).
  enum class Cap { LINE, SKIRT, DOT, POINTER };

  std::optional<Color> background;  // the panel the control lies on
  std::optional<Color> ink;         // values and names
  std::optional<Color> quiet;       // captions, ticks
  std::optional<Color> accent;      // how far a value is turned, what is on
  std::optional<Color> track;       // the rest of the way
  std::optional<Color> cap, pointer;
  std::optional<Color> screen, screen_ink;  // a graph's own background, and what is written on it
  Cap cap_shape = Cap::LINE;
  bool ticks = false;  // marks around a knob or along a fader
};

// A skin with nothing left open.
struct ControlLook {
  Color background, ink, quiet, accent, track, cap, pointer, screen, screen_ink;
  Color focus, focus_ink;  // the focused control's caption
  ControlSkin::Cap cap_shape = ControlSkin::Cap::LINE;
  bool ticks = false;

  ControlLook(const ControlSkin & skin, const StyleProvider & styles, bool enabled = true);
};

}  // namespace cellui
