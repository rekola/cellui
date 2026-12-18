#include "X11CapsLock.h"

#if defined(CELLUI_HAS_X11) && defined(GDK_WINDOWING_X11)
#include <X11/XKBlib.h>
#include <gdk/x11/gdkx.h>

void x11ClearCapsLock(GdkDisplay * display) {
  if (!GDK_IS_X11_DISPLAY(display)) return;
  Display * x = gdk_x11_display_get_xdisplay(display);
  XkbLockModifiers(x, XkbUseCoreKbd, LockMask, 0);
  XFlush(x);
}
#else
void x11ClearCapsLock(GdkDisplay *) { }
#endif
