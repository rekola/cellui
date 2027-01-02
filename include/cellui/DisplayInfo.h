#pragma once

#include <cellui/Color.h>
#include <cellui/KeymapProfile.h>

#include <optional>

namespace cellui {

// The reported primaries of a display. UNKNOWN when the host cannot determine them.
enum class Gamut { SRGB, DISPLAY_P3, REC2020, UNKNOWN };

// The finest block characters the display draws a part of a cell with: halves of it, 2x2 or 2x3.
enum class CellBlocks { HALVES, QUADRANTS, SEXTANTS };

// What a display that shows HDR says of itself. Luminances are relative to
// SDR white (1.0 is what a Color of 1 shows), so the application never deals
// in nits.
struct HdrInfo {
  // The display shows HDR right now.
  bool available = false;
  // Its peak luminance, in SDR whites.
  float peak = 1.0f;
  // What SDR white is in nits, 0 when unknown.
  float sdr_white_nits = 0.0f;
  // The display's primaries.
  Gamut gamut = Gamut::SRGB;

  bool operator==(const HdrInfo & o) const {
    return available == o.available && peak == o.peak && sdr_white_nits == o.sdr_white_nits && gamut == o.gamut;
  }
  bool operator!=(const HdrInfo & o) const { return !(*this == o); }
};

// What a backend tells the application about the display it draws on,
// whatever the backend is.
struct DisplayInfo {
  // The cell size in pixels, 0 when unknown. It is also the base text size.
  int cell_px_height = 0, cell_px_width = 0;
  // Whether pictures can be shown (the cell size is then known).
  bool pictures = false;
  // The colours cells without one are drawn in, when known.
  std::optional<Color> default_fg, default_bg;
  // How many colours the display can show: 0 for the full range, otherwise the size of the palette it
  // is limited to (256, 16 or 8), or 1 when it has no colour at all.
  int palette_colours = 0;
  // 1 for a 96-dpi display, 2 for a typical HiDPI one; what the application
  // draws in pixels is scaled by it.
  double display_scale = 1.0;
  // Unset for a backend with no HDR presentation path. Independent of
  // whether it can consume and tone-map HDR pictures. It changes while
  // the program runs (HDR toggled in the OS, a window moved to another
  // monitor): BackendEvent::Type::DISPLAY says so.
  std::optional<HdrInfo> hdr;
  // Whether pictures can be given as linear Rec.2020 floats (Plane::drawHdrImage()) and the display
  // maps and blooms them itself. A display that cannot is given 8-bit pictures, drawn with the same
  // colours and mapped to sRGB by canvas.
  bool hdr_pictures = false;
  // Whether a plane's content can be shown shifted by a fraction of a cell
  // (Plane::setScrollOffset()), so a view can scroll smoothly.
  bool smooth_scroll = false;
  CellBlocks cell_blocks = CellBlocks::HALVES;  // for drawing without pictures
  // Whether a band's border is drawn on the display, as lines on the cell edges (the terminal with kitty
  // graphics) or as the window's own border (smooth_scroll displays); else the application tints.
  bool cell_borders = false;
  // Whether the display lays out text itself, so Plane::putText() can set it
  // in a proportional face; any other has the cells' own.
  bool proportional_text = false;
  // The largest font scale of a text the display draws (TextBox): 1 where it draws text at one size only.
  double max_font_scale = 1.0;
  // Only whole font scales are drawn (a terminal's blocks); any other is drawn at the normal size.
  bool whole_font_scales = false;
  // Whether menus and popups are glass: the display blurs the pixels below a plane's backdrop and draws
  // text over them (Plane::setFrosted()). The terminal's cell blur cannot keep text readable, so there
  // they stay opaque.
  bool frosted_popups = false;
  // The key shortcuts the application binds commands to here: the terminal's
  // are Emacs's, a window's the usual desktop ones.
  KeymapProfile keymap_profile = KeymapProfile::TERMINAL;
  // Whether a bare Escape may be the prefix of a Meta shortcut (a terminal sends
  // Meta-x as ESC x). A backend that reports Alt as a modifier clears it, and
  // Escape is then an ordinary key.
  bool escape_as_meta = true;
  // What input the display reports. A widget that needs one of these
  // checks the flag and offers another way when it is unset.
  // Key releases (KeyUp); otherwise only presses arrive.
  bool key_release = false;
  // The Caps Lock key as a key (Key::CapsLock); a terminal is told nothing of it, so there a hint names another key.
  bool caps_lock_key = false;
  bool toolkit_selection = false;  // Application handles dialog drags and copying.
  // Pointer positions finer than a cell (MouseDown::x and y have fractions).
  bool precise_mouse = false;
  // The pointer moving with no button held (MouseMove, Enter and Leave); a
  // display that reports no hover still reports a drag, as a MouseMove with the button held.
  bool hover = false;
  // Whether a widget can start a drag that carries something (DragDrop.h):
  // needs the pointer's motion with a button held and planes that follow it,
  // which every display with a mouse has (a terminal moves the ghost by whole
  // cells, a window to the pixel).
  bool drag_drop = false;
  // Whether the application can make its window fill the screen (Application::setFullscreen()).
  bool fullscreen = false;
  bool png_uploads = false;  // Can place a shared PNG without decoding it first.
};

}  // namespace cellui
