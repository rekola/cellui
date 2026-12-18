#pragma once

#include <gdk/gdk.h>

// Turns the server's Caps Lock off where the display is X11 (and Xlib was found at configure time); no-op elsewhere.
// Its own file because Xlib's macros (Button1, ...) collide with the key names.
void x11ClearCapsLock(GdkDisplay * display);
