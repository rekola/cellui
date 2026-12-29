#include "TestFramework.h"

#include <cellui/win32/Win32EventLoop.h>

#include <windows.h>

using namespace cellui;

TEST(win32_loop_runs_the_handler_of_a_signalled_handle) {
  HANDLE event = CreateEventW(nullptr, TRUE, FALSE, nullptr);
  win32::Win32EventLoop loop;
  int runs = 0;
  auto source = loop.addSource(event, [&] {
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

TEST(win32_loop_takes_one_handle_for_two_sources_and_reports_a_handle_too_many) {
  win32::Win32EventLoop loop;
  HANDLE event = CreateEventW(nullptr, TRUE, TRUE, nullptr);
  int first = 0, second = 0;
  auto a = loop.addSource(event, [&] { first++; });
  auto b = loop.addSource(event, [&] { second++; });
  CHECK(loop.iterate(true));
  CHECK(first == 1 && second == 1);
  ResetEvent(event);
  CHECK(!loop.iterate(false));
  std::vector<HANDLE> many;
  std::vector<Wait> waits;
  for (int i = 0; i < MAXIMUM_WAIT_OBJECTS; i++) {
    many.push_back(CreateEventW(nullptr, TRUE, FALSE, nullptr));
    waits.push_back({ many.back() });
  }
  int invalid = 0;
  auto c = loop.addSource(waits, [&](std::span<const Wait> got) {
    for (const Wait & w : got) invalid += any(w.ready & Ready::INVALID) ? 1 : 0;
  });
  CHECK(loop.iterate(true));
  // The loop's own and the shared event, which were there first, are among the 63.
  CHECK(invalid == 3);
  SetEvent(event);
  CHECK(loop.iterate(true));
  CHECK(first == 2);
  ResetEvent(event);
  c.disconnect();
  CHECK(!loop.iterate(false));
  for (HANDLE h : many) CloseHandle(h);
  CloseHandle(event);
}
