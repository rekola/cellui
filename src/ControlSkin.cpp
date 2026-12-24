#include <cellui/ControlSkin.h>

namespace cellui {

ControlLook::ControlLook(const ControlSkin & skin, const StyleProvider & styles, bool enabled) {
  background = skin.background.value_or(styles.window_accent_bg_color);
  ink = skin.ink.value_or(styles.window_accent_fg_color);
  quiet = skin.quiet.value_or(background.blend(0.65f, ink));
  accent = skin.accent.value_or(styles.level_active_color);
  track = skin.track.value_or(background.blend(0.22f, ink));
  cap = skin.cap.value_or(background.blend(0.12f, ink));
  pointer = skin.pointer.value_or(ink);
  screen = skin.screen.value_or(styles.window_bg_color);
  screen_ink = skin.screen_ink.value_or(screen.blend(0.6f, styles.window_accent_fg_color));
  focus = styles.highlight_bg_color;
  focus_ink = styles.highlight_fg_color;
  cap_shape = skin.cap_shape;
  ticks = skin.ticks;
  if (enabled) return;
  for (Color * color : {&ink, &quiet, &accent, &pointer}) *color = background.blend(0.4f, *color);
  screen_ink = screen.blend(0.4f, screen_ink);
}

}  // namespace cellui
