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

TEST(win32_loop_reports_a_handle_it_may_not_wait_on_and_waits_for_the_others) {
  win32::Win32EventLoop loop;
  HANDLE event = CreateEventW(nullptr, TRUE, FALSE, nullptr), limited = nullptr;
  // Open, but without SYNCHRONIZE.
  CHECK(DuplicateHandle(GetCurrentProcess(), event, GetCurrentProcess(), &limited, EVENT_MODIFY_STATE, FALSE, 0));
  Ready got = Ready::NONE;
  int runs = 0;
  auto good = loop.addSource(event, [&] { runs++; });
  auto bad = loop.addSource(std::vector<Wait>{ { limited } }, [&](std::span<const Wait> waits) { got = waits[0].ready; });
  CHECK(loop.iterate(true));
  CHECK(got == Ready::INVALID);
  CHECK(runs == 0);
  SetEvent(event);
  CHECK(loop.iterate(true));
  CHECK(runs == 1);
  bad.disconnect();
  ResetEvent(event);
  // With it gone the loop sleeps again.
  loop.setBefore([] { return 60; });
  const auto start = EventLoop::Clock::now();
  CHECK(!loop.iterate(true));
  CHECK(EventLoop::Clock::now() - start >= std::chrono::milliseconds(40));
  CloseHandle(limited);
  CloseHandle(event);
}

TEST(win32_loop_dispatches_messages_once_the_sources_are_checked) {
  struct Checked : EventSource {
    int prepared = 0, checked = 0;
    std::optional<TimePoint> prepare(std::vector<Wait> &) override {
      prepared++;
      return std::nullopt;
    }
    bool check(std::span<const Wait>) override {
      checked++;
      return false;
    }
    void dispatch() override { }
  };
  static std::shared_ptr<Checked> source;
  static int called = 0;
  source = std::make_shared<Checked>();
  win32::Win32EventLoop loop;
  auto added = loop.add(source);
  // A timer's procedure is called by DispatchMessage().
  const UINT_PTR timer = SetTimer(nullptr, 0, 10, [](HWND, UINT, UINT_PTR, DWORD) {
    called++;
    CHECK(source->prepared == source->checked);
  });
  loop.setBefore([] { return 500; });
  for (int turn = 0; turn < 10 && !called; turn++) loop.iterate(true);
  CHECK(called > 0);
  KillTimer(nullptr, timer);
  source.reset();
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
