#include <cellui/win32/Win32EventLoop.h>

#include <windows.h>

#include <algorithm>

namespace cellui::win32 {

void Win32EventLoop::wait(std::span<Wait> waits, int timeout_ms) {
  // A wait takes a handle once, however many sources watch it.
  struct Watched {
    HANDLE handle;
    Ready ready;
  };
  std::vector<Watched> watched;
  std::vector<HANDLE> waited;
  // From the back, where the oldest sources are, the loop's own wakeup among them: a newer one is the one too many.
  for (size_t i = waits.size(); i-- > 0;) {
    const Wait & w = waits[i];
    if (!w.handle || std::any_of(watched.begin(), watched.end(), [&](const Watched & o) { return o.handle == w.handle; })) continue;
    Ready ready = Ready::NONE;
    DWORD flags = 0;
    if (waited.size() >= MAXIMUM_WAIT_OBJECTS - 1 || !GetHandleInformation(w.handle, &flags)) ready = Ready::INVALID;
    else waited.push_back(w.handle);
    // One that cannot be waited on would fail the wait for all; it is reported, and the turn does not sleep on it.
    if (any(ready)) timeout_ms = 0;
    watched.push_back({ w.handle, ready });
  }
  // MWMO_INPUTAVAILABLE: a message already in the queue ends the wait even
  // if it was seen by an earlier call.
  MsgWaitForMultipleObjectsEx(static_cast<DWORD>(waited.size()), waited.empty() ? nullptr : waited.data(),
                              timeout_ms < 0 ? INFINITE : static_cast<DWORD>(timeout_ms), QS_ALLINPUT, MWMO_INPUTAVAILABLE);

  // The window procedures run here and may signal the sources.
  MSG msg;
  while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
    TranslateMessage(&msg);
    DispatchMessageW(&msg);
  }

  for (Watched & w : watched) {
    if (!any(w.ready) && WaitForSingleObject(w.handle, 0) == WAIT_OBJECT_0) w.ready = Ready::READ;
  }
  for (Wait & w : waits) {
    for (const Watched & o : watched) {
      if (o.handle == w.handle) w.ready = o.ready;
    }
  }
}

}  // namespace cellui::win32
