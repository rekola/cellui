#pragma once

#include <cellui/Color.h>
#include <cellui/Theme.h>

#include <algorithm>
#include <cmath>
#include <iterator>
#include <memory>
#include <utility>

namespace cellui {

// What every plane draws its colours from. The application's one is changed in place by the UI thread
// (applyTheme(), window_focused, reduced_motion), so another thread never reads it: it reads a snapshot().
// A provider (this one and anything derived from it) therefore holds plain values only and computes nothing
// lazily: no mutable member, no cache, no static state, so a const one may be read from any thread.
class StyleProvider {
 public:
  virtual ~StyleProvider() = default;
  StyleProvider(const StyleProvider &) = default;
  StyleProvider & operator=(const StyleProvider &) = default;

  // A copy of this provider as it is now, of the same (derived) type: a class derived from StyleProvider
  // overrides it to copy itself. The copy is never modified afterwards, so a thread that holds it may read it
  // for as long as it likes.
  virtual std::shared_ptr<const StyleProvider> snapshot() const { return std::make_shared<const StyleProvider>(*this); }

  // The application's motion preference, independent of the theme and quality.
  bool reduced_motion = false;
  // States change at once when either the preference or the quality budget
  // calls for reduced motion.
  bool reducedMotion() const { return reduced_motion || quality_reduced_motion_; }

  StyleProvider() { applyTheme(Theme::dark()); }
  explicit StyleProvider(const Theme & initial) { applyTheme(initial); }

  // Sets every colour from the theme's tokens.
  void applyTheme(const Theme & t) {
    theme = t;
    highlight_fg_color = t.text_on_accent;
    highlight_bg_color = t.accent;
    highlight_unfocused_bg_color = t.accent_dim;
    window_border_color = t.surface_overlay;
    window_fg_color = t.text_secondary;
    window_bg_color = t.surface_base;
    window_accent_fg_color = t.text_primary;
    window_accent_bg_color = t.surface_panel;
    heading_bg_color = t.surface_raised;
    cursor_tint_color = t.cursor_tint;
    cursor_row_tint_color = t.cursor_row_tint;
    reader_text_color = t.reader_text;
    info_line_fg_color = t.info_line_fg;
    info_line_bg_color = t.info_line_bg;
    level_full_color = t.level_full;
    level_active_color = t.level_active;
    level_low_color = t.level_low;
    level_mid_color = t.level_mid;
    line_low_color = t.line_low;
    line_high_color = t.line_high;
    emphasis_color = t.emphasis;
    button_fg_color = t.button_fg;
    button_bg_color = t.button_bg;
    button_pressed_bg_color = t.button_pressed_bg;
    row_selected_bg_color = t.row_selected_bg;
    row_pressed_bg_color = t.row_pressed_bg;
    menu_fg_color = t.menu_fg;
    menu_bg_color = t.menu_bg;
    menu_section_fg_color = t.menu_section_fg;
    menu_section_bg_color = t.menu_section_bg;
    plane_base_bg_color = t.plane_base_bg;
    picker_bg_color = t.picker_bg;
    error_color = Color(0xf8, 0x51, 0x49);
    picker_fg_color = t.picker_fg;
    tooltip_bg_color = t.tooltip_bg;
    tooltip_fg_color = t.tooltip_fg;
    tooltip_emphasis_color = t.tooltip_emphasis;
  }

  Theme theme;

  // Cursor and playhead colors lean cyan, so they never read as the
  // neutral grey bar/beat highlighting.
  // The cursor/region of the focused widget.
  Color highlight_fg_color;
  Color highlight_bg_color;
  // The cursor of an unfocused widget - where its edits would land - on
  // plain window_fg_color text.
  Color highlight_unfocused_bg_color;
  // What a colored cell (a clip, an arrangement instance) brightens toward
  // under a cursor or playhead, instead of taking either background above.
  Color cursor_tint_color;
  // The translucent tint over a marked row: the pattern editor's cursor
  // row and playheads (in Arrangement view the transport's row, in
  // Live View each track's own), the clip grid's scene row and the
  // arrangement grid's playing row.
  // Whether the window has the focus; cursors are hidden while it has not.
  bool window_focused = true;
  Color cursor_row_tint_color;
  static constexpr float kRowTintAlpha = 0.35f;
  Color cursorRowTint(Color base) const { return base.blend(kRowTintAlpha, cursor_row_tint_color); }

  Color window_border_color;
  Color window_fg_color;
  Color window_bg_color;
  Color window_accent_fg_color;
  Color window_accent_bg_color;

  // Typed text in a reader (the status line's name prompts, inline name editors).
  Color reader_text_color;

  // The info bar at the bottom, and the controls sitting inline in it.
  Color info_line_fg_color;
  Color info_line_bg_color;

  // A level indicator's colours: the alarm colour (a Lamp's, lit), and sounding.
  Color level_full_color;
  Color level_active_color;
  // A warm ink for what counts or is marked (`Tooltip`'s rows).
  Color emphasis_color;
  // The level meters' bars are one hue, shaded by height from quiet to loud, like the spectrum's: the
  // theme's greens, low to level_active_color at the top. A warning is a Lamp's to show, not the bar's.
  Color level_low_color;
  Color level_mid_color;
  // The spectrum's bars shade from low to high.
  Color line_low_color;
  Color line_high_color;

  // The color of a level meter at `fraction` (0..1, level_meter::fraction())
  // of its height.
  Color levelColor(float fraction) const {
    fraction = std::clamp(fraction, 0.0f, 1.0f);
    return fraction < 0.5f ? level_low_color.blend(fraction * 2.0f, level_mid_color) : level_mid_color.blend((fraction - 0.5f) * 2.0f, level_active_color);
  }
  // levelColor() continued past level_active_color into light past white (the active colour times up to
  // 1 + kLevelHdrGain), for a meter drawn as a picture: the loud end glows in the bar's own green on a display
  // that can show it. Each height gets the colour on that path whose shown lightness (OKLab L of what an sRGB
  // display shows, Color::shownLightness()) is the same fraction of the way from the bottom's to the top's, so
  // the bar brightens evenly. Multiplying light by a fixed gain from a height on would not: a gain is far
  // brighter than its share of the height, and the mapping into sRGB holds everything past white near white.
  Color levelLitColor(float fraction) const;
  static constexpr float kLevelHdrGain = 8.0f;
  // The colour of a Lamp (Lamp.h): colourless while off, a grey a little way from the background toward the text
  // (so there is no doubt whether it is lit), and when lit the alarm colour well past white. It colours the dot of a
  // display without pictures, and the glass of an unlit lamp's picture.
  Color lampColor(bool lit, const Color & background) const {
    return lit ? level_full_color * (1.0f + kLampGain) : background.blend(0.3f, window_fg_color);
  }
  static constexpr float kLampGain = 3.0f;
  // The grey of a Lamp's border and base where it is drawn as a picture: further toward the text than the glass of
  // one that is off, so the outline shows round a dark lamp and a lit one.
  Color lampRimColor(const Color & background) const { return background.blend(0.6f, window_fg_color); }
  // The spectrum's colour at a level, 0 to 1: the ramp from line_low_color to line_high_color, whose top
  // is lit past white (a channel above 1, HDR) from kLineHdrStart on, so the loudest part of a curve
  // glows on a display that can show it, and is the ramp's own colour washed toward white on one that
  // cannot (Color::toSrgb8()). lineFillColor() is the ramp without the light.
  Color lineColor(float fraction) const { return lineFillColor(fraction) * litGain(fraction, kLineHdrStart, kLineHdrGain); }
  Color lineFillColor(float fraction) const { return line_low_color.blend(std::clamp(fraction, 0.0f, 1.0f), line_high_color); }
  static constexpr float kLineHdrStart = 0.35f, kLineHdrGain = 6.0f;
  // How much light a ramp's colour is multiplied by at `fraction`: 1 up to `start`, then up to 1 + `gain` at
  // the top on a smooth curve.
  static float litGain(float fraction, float start, float gain) { return 1.0f + gain * rampStep(fraction, start); }
  // 0 up to `start`, then 1 at the top, on a smooth curve.
  static float rampStep(float fraction, float start) {
    float t = std::clamp((std::clamp(fraction, 0.0f, 1.0f) - start) / (1.0f - start), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
  }

  // Panel headers (a list's heading, a grid's header row, and
  // the divider between them) - brighter than
  // window_accent_bg_color, so they read as a stronger accent than the
  // content beneath them.
  Color heading_bg_color;

  // Action buttons in a details panel.
  Color button_fg_color;
  Color button_bg_color;
  // While the mouse is held down on a button, all of it.
  Color button_pressed_bg_color;
  // The selected row of a table.
  Color row_selected_bg_color;
  // While the mouse is held down on a list row (a bit darker than the selected one).
  Color row_pressed_bg_color;

  // The menu bar, and the sections that drop down from it.
  Color menu_fg_color;
  Color menu_bg_color;
  Color menu_section_fg_color;
  Color menu_section_bg_color;

  // A widget plane's base, shown where the widget draws nothing, and the
  // list picker's background and text.
  Color plane_base_bg_color;
  Color picker_bg_color;
  // What is wrong: a field that cannot be accepted.
  Color error_color;
  Color picker_fg_color;
  // A tooltip's note, its ink, and its ink for what counts.
  Color tooltip_bg_color;
  Color tooltip_fg_color;
  Color tooltip_emphasis_color;

 private:
  friend class Application;
  bool quality_reduced_motion_ = false;
};

}  // namespace cellui
