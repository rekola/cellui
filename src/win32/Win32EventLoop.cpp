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
    // Tried by itself: one that cannot be waited on, closed or without the right to it, would fail the wait for all.
    const DWORD alone = WaitForSingleObject(w.handle, 0);
    if (alone == WAIT_OBJECT_0) ready = Ready::READ;
    else if (alone == WAIT_FAILED || waited.size() >= MAXIMUM_WAIT_OBJECTS - 1) ready = Ready::INVALID;
    else waited.push_back(w.handle);
    // Something to report already, so the turn does not sleep.
    if (any(ready)) timeout_ms = 0;
    watched.push_back({ w.handle, ready });
  }
  // MWMO_INPUTAVAILABLE: a message already in the queue ends the wait even
  // if it was seen by an earlier call.
  const DWORD limit = timeout_ms < 0 ? INFINITE : static_cast<DWORD>(timeout_ms);
  const DWORD woken = MsgWaitForMultipleObjectsEx(static_cast<DWORD>(waited.size()), waited.empty() ? nullptr : waited.data(), limit,
                                                  QS_ALLINPUT, MWMO_INPUTAVAILABLE);
  bool blamed = false;
  for (Watched & w : watched) {
    if (any(w.ready)) continue;
    const DWORD alone = WaitForSingleObject(w.handle, 0);
    if (alone == WAIT_OBJECT_0) w.ready = Ready::READ;
    // Closed by another thread since it was tried.
    if (alone == WAIT_FAILED) {
      w.ready = Ready::INVALID;
      blamed = true;
    }
  }
  // No handle's fault, so there is no source to tell: the messages alone are waited for, and not for long, or the loop would
  // spin for as long as it lasts.
  if (woken == WAIT_FAILED && !blamed) MsgWaitForMultipleObjectsEx(0, nullptr, std::min<DWORD>(limit, 10), QS_ALLINPUT, MWMO_INPUTAVAILABLE);

  for (Wait & w : waits) {
    for (const Watched & o : watched) {
      if (o.handle == w.handle) w.ready = o.ready;
    }
  }
}

bool Win32EventLoop::serve() {
  bool any = false;
  // The window procedures run here.
  MSG msg;
  while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
    any = true;
    TranslateMessage(&msg);
    DispatchMessageW(&msg);
  }
  return any;
}

}  // namespace cellui::win32
