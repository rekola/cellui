#include "TestFramework.h"

#include <cellui/win32/Win32EventLoop.h>

#include <windows.h>

using namespace cellui;

TEST(win32_loop_runs_the_handler_of_a_signalled_handle) {
  HANDLE event = CreateEventW(nullptr, TRUE, FALSE, nullptr);
  win32::Win32EventLoop loop;
  int runs = 0;
  loop.addHandles({ event }, [&] {
    runs++;
    ResetEvent(event);
  });
  CHECK(!loop.iterate(false));
  CHECK(runs == 0);
  SetEvent(event);
  CHECK(loop.iterate(false));
  CHECK(runs == 1);
  // Reset by the handler, so the next turn finds nothing.
  CHECK(!loop.iterate(false));
  CloseHandle(event);
}

TEST(win32_loop_run_ends_on_quit_and_waits_no_longer_than_before_says) {
  win32::Win32EventLoop loop;
  int turns = 0;
  loop.setBefore([] { return 10; });
  loop.setAfter([&](bool) {
    if (++turns == 3) loop.quit();
  });
  loop.run();
  CHECK(turns == 3);
}
