#include "TestFramework.h"

#include <cellui/Application.h>
#include <cellui/PollEventLoop.h>
#include <cellui/TestBackend.h>

#include <sys/socket.h>
#include <csignal>
#include <sys/time.h>
#include <unistd.h>

#include <memory>
#include <stdexcept>
#include <thread>
#include <utility>

using namespace cellui;

namespace {

struct Pipe {
  int fds[2];
  Pipe() { CHECK(::pipe(fds) == 0); }
  ~Pipe() {
    ::close(fds[0]);
    ::close(fds[1]);
  }
  void raise() { CHECK(::write(fds[1], "x", 1) == 1); }
  void drain() {
    char c;
    CHECK(::read(fds[0], &c, 1) == 1);
  }
};

// Counts the calls of the protocol, and can be told what to answer.
struct Probe : EventSource {
  int prepared = 0, checked = 0, cancelled = 0, dispatched = 0;
  bool ready = false, nests = false, late = false;
  std::function<void()> on_prepare, on_check, on_dispatch;
  std::optional<TimePoint> prepare(std::vector<Wait> &) override {
    prepared++;
    if (on_prepare) on_prepare();
    return ready ? std::optional<TimePoint>(TimePoint{}) : std::nullopt;
  }
  bool check(std::span<const Wait>) override {
    checked++;
    if (on_check) on_check();
    return ready;
  }
  void cancel() override { cancelled++; }
  void dispatch() override {
    dispatched++;
    if (on_dispatch) on_dispatch();
  }
  bool pending() const override { return late; }
  bool reentrant() const override { return nests; }
  bool settled() const { return prepared == checked + cancelled; }
};

using std::chrono::milliseconds;

}  // namespace

TEST(eventloop_runs_the_handler_of_a_ready_source) {
  PollEventLoop loop;
  Pipe a, b;
  int ran_a = 0, ran_b = 0;
  auto source1 = loop.addSource(a.fds[0], [&] { ran_a++; a.drain(); });
  auto source2 = loop.addSource(b.fds[0], [&] { ran_b++; b.drain(); });
  CHECK(!loop.iterate(false));
  b.raise();
  CHECK(loop.iterate(true));
  CHECK(ran_a == 0 && ran_b == 1);
  CHECK(!loop.iterate(false));
}

TEST(eventloop_source_of_several_fds_runs_once_per_turn) {
  PollEventLoop loop;
  Pipe a, b;
  int ran = 0;
  auto both = loop.addSource(std::vector<Wait>{ { a.fds[0] }, { b.fds[0] } }, [&](std::span<const Wait>) { ran++; a.drain(); b.drain(); });
  a.raise();
  b.raise();
  loop.iterate(true);
  CHECK(ran == 1);
}

TEST(eventloop_hooks_bracket_a_turn_and_limit_the_wait) {
  PollEventLoop loop;
  std::string order;
  loop.setBefore([&] { order += "b"; return 5; });
  loop.setAfter([&](bool ready) { order += ready ? "R" : "t"; });
  CHECK(!loop.iterate(true));
  CHECK(order == "bt");
}

TEST(eventloop_run_ends_on_quit) {
  PollEventLoop loop;
  Pipe p;
  int turns = 0;
  auto source3 = loop.addSource(p.fds[0], [&] { p.drain(); });
  loop.setBefore([] { return 1; });
  loop.setAfter([&](bool) { if (++turns == 3) loop.quit(); });
  loop.run();
  CHECK(turns == 3);
  CHECK(loop.depth() == 0);
  loop.quit();  // outside run(): nothing
  CHECK(loop.depth() == 0);
}

TEST(eventloop_runs_nest_and_quit_ends_the_innermost) {
  PollEventLoop loop;
  Pipe outer, inner;
  std::string log;
  int inner_depth = 0;
  auto source4 = loop.addSource(outer.fds[0], [&] {
    outer.drain();
    log += "o";
    inner.raise();
    loop.run();  // a modal wait inside a handler
    log += "O";
    loop.quit();
  });
  auto source5 = loop.addSource(inner.fds[0], [&] {
    inner.drain();
    log += "i";
    inner_depth = loop.depth();
    loop.quit();
  });
  outer.raise();
  loop.run();
  CHECK(log == "oiO");
  CHECK(inner_depth == 2);
  CHECK(loop.depth() == 0);
}

TEST(eventloop_quit_all_ends_every_run_and_a_run_begun_after_it_returns_at_once) {
  PollEventLoop loop;
  Pipe outer, inner;
  std::string log;
  auto source6 = loop.addSource(outer.fds[0], [&] {
    outer.drain();
    inner.raise();
    loop.run();
    log += "O";
    loop.run();  // begun while the quit is unwinding: returns at once
    log += "R";
  });
  auto source7 = loop.addSource(inner.fds[0], [&] {
    inner.drain();
    log += "i";
    loop.quitAll();
  });
  outer.raise();
  loop.run();
  CHECK(log == "iOR");
  CHECK(loop.depth() == 0);
  // Over once the outermost run has ended: the next run() waits as usual.
  Pipe later;
  auto source8 = loop.addSource(later.fds[0], [&] {
    later.drain();
    loop.quit();
  });
  later.raise();
  loop.run();
  CHECK(loop.depth() == 0);
}

TEST(eventloop_each_source_gets_its_own_entries_in_order_and_a_descriptor_may_have_several) {
  PollEventLoop loop;
  Pipe a, b;
  std::vector<Ready> first;
  std::vector<int> handles;
  int second = 0;
  auto one = loop.addSource(std::vector<Wait>{ { b.fds[0] }, { -1 }, { a.fds[1], Ready::WRITE }, { a.fds[0] } }, [&](std::span<const Wait> waits) {
    first.clear();
    handles.clear();
    for (const Wait & w : waits) {
      first.push_back(w.ready);
      handles.push_back(w.handle);
    }
  });
  auto two = loop.addSource(a.fds[0], [&] { second++; });
  a.raise();
  CHECK(loop.iterate(true));
  CHECK((first == std::vector<Ready>{ Ready::NONE, Ready::NONE, Ready::WRITE, Ready::READ }));
  CHECK((handles == std::vector<int>{ b.fds[0], -1, a.fds[1], a.fds[0] }));
  CHECK(second == 1);
}

TEST(eventloop_reports_a_hangup_with_what_is_left_to_read_and_a_closed_descriptor_as_invalid) {
  PollEventLoop loop;
  int pair[2];
  CHECK(::socketpair(AF_UNIX, SOCK_STREAM, 0, pair) == 0);
  Ready got = Ready::NONE;
  CHECK(::write(pair[1], "x", 1) == 1);
  ::close(pair[1]);
  Connection source = loop.addSource(std::vector<Wait>{ { pair[0] } }, [&](std::span<const Wait> waits) { got = waits[0].ready; });
  CHECK(loop.iterate(true));
  CHECK(any(got & Ready::READ) && any(got & Ready::HANGUP));
  source.disconnect();
  ::close(pair[0]);
  got = Ready::NONE;
  source = loop.addSource(std::vector<Wait>{ { pair[0] } }, [&](std::span<const Wait> waits) {
    got = waits[0].ready;
    source.disconnect();
  });
  CHECK(loop.iterate(true));
  CHECK(got == Ready::INVALID);
  CHECK(!loop.iterate(false));
}

TEST(eventloop_a_source_may_remove_itself_and_its_handler_outlives_the_call) {
  PollEventLoop loop;
  Pipe p;
  p.raise();  // stays ready
  auto alive = std::make_shared<int>(0);
  std::weak_ptr<int> watch = alive;
  Connection source;
  source = loop.addSource(p.fds[0], [&, alive] {
    source.disconnect();
    CHECK(!source.connected());
    CHECK(!watch.expired());
    ++*alive;
  });
  alive.reset();
  CHECK(loop.iterate(true));
  CHECK(watch.expired());
  CHECK(!loop.iterate(false));
}

TEST(eventloop_a_source_removed_by_another_handler_is_not_run_though_it_was_ready) {
  PollEventLoop loop;
  auto first = std::make_shared<Probe>(), second = std::make_shared<Probe>();
  first->ready = second->ready = true;
  auto a = loop.add(first), b = loop.add(second);
  first->on_dispatch = [&] { b.disconnect(); };
  CHECK(loop.iterate(false));
  CHECK(first->dispatched == 1 && second->dispatched == 0);
  CHECK(second->settled());
}

TEST(eventloop_a_source_added_in_a_handler_joins_the_next_turn) {
  PollEventLoop loop;
  auto first = std::make_shared<Probe>(), second = std::make_shared<Probe>();
  first->ready = second->ready = true;
  Connection b, a = loop.add(first);
  first->on_dispatch = [&] {
    if (!b.connected()) b = loop.add(second);
  };
  loop.iterate(false);
  CHECK(second->prepared == 0);
  loop.iterate(false);
  CHECK(second->dispatched == 1);
}

TEST(eventloop_a_connection_may_outlive_the_loop) {
  Connection timer, source;
  auto probe = std::make_shared<Probe>();
  {
    PollEventLoop loop;
    source = loop.add(probe);
    timer = loop.addTimer(milliseconds(1), [] { });
    CHECK(source.connected() && timer.connected());
  }
  CHECK(!source.connected() && !timer.connected());
  CHECK(probe.use_count() == 1);
  source.disconnect();
}

TEST(eventloop_every_prepared_source_is_checked_or_cancelled_however_the_turn_ends) {
  PollEventLoop loop;
  auto first = std::make_shared<Probe>(), second = std::make_shared<Probe>(), third = std::make_shared<Probe>();
  auto a = loop.add(first), b = loop.add(second), c = loop.add(third);
  auto throwing = [] { throw std::runtime_error("given up"); };
  auto turn = [&] {
    try {
      loop.iterate(false);
    } catch (const std::runtime_error &) {
      return false;
    }
    return true;
  };
  // Prepared last to first: the third is prepared when the second gives up.
  second->on_prepare = throwing;
  CHECK(!turn());
  CHECK(first->prepared == 0 && third->cancelled == 1);
  second->on_prepare = nullptr;
  second->on_check = throwing;
  CHECK(!turn());
  CHECK(first->checked == 1 && third->cancelled == 2);
  second->on_check = nullptr;
  second->ready = true;
  second->on_dispatch = throwing;
  CHECK(!turn());
  second->ready = false;
  // Removed between the two, by a source prepared after it and by one checked before it.
  second->on_prepare = [&] { c.disconnect(); };
  CHECK(turn());
  c = loop.add(third);
  second->on_prepare = nullptr;
  second->on_check = [&] { c.disconnect(); };
  CHECK(turn());
  CHECK(first->settled() && third->settled());
  CHECK(third->cancelled == 4);
  second->on_check = nullptr;
  CHECK(turn());
}

TEST(eventloop_a_wait_a_signal_interrupts_checks_the_sources_with_nothing_ready) {
  PollEventLoop loop;
  Pipe p;
  int ran = 0;
  auto quiet = loop.addSource(p.fds[0], [&] { ran++; });
  auto probe = std::make_shared<Probe>();
  auto a = loop.add(probe);
  struct sigaction action {}, before {};
  action.sa_handler = [](int) { };
  sigaction(SIGALRM, &action, &before);
  itimerval soon{ { 0, 0 }, { 0, 20'000 } };
  setitimer(ITIMER_REAL, &soon, nullptr);
  CHECK(!loop.iterate(true));
  sigaction(SIGALRM, &before, nullptr);
  CHECK(ran == 0);
  CHECK(probe->checked == 1 && probe->cancelled == 0);
}

TEST(eventloop_a_handler_is_not_entered_again_by_a_loop_it_runs_unless_it_asks_for_it) {
  PollEventLoop loop;
  auto once = std::make_shared<Probe>(), nesting = std::make_shared<Probe>();
  once->ready = true;
  nesting->nests = true;
  auto a = loop.add(once), b = loop.add(nesting);
  int depth_seen = 0;
  once->on_dispatch = [&] {
    nesting->ready = true;
    loop.run();
    once->ready = false;
  };
  nesting->on_dispatch = [&] {
    depth_seen = loop.depth();
    if (nesting->dispatched == 1) {
      loop.run();  // from inside its own handler, and served there
      loop.quit();
    } else {
      nesting->ready = false;
      loop.quit();
    }
  };
  auto outer = loop.onFrame([&] {
    if (loop.depth() == 1 && once->dispatched) loop.quit();
  });
  loop.run();
  CHECK(once->dispatched == 1);
  CHECK(nesting->dispatched == 2);
  CHECK(depth_seen == 3);
  CHECK(once->settled() && nesting->settled());
}

TEST(eventloop_the_platforms_handlers_run_with_nothing_prepared_and_may_run_the_loop) {
  // As a toolkit's queue that calls the application (a frame's tick), and that opens a dialog.
  struct Toolkit : PollEventLoop {
    std::function<void()> tick;
    bool serve() override {
      auto fn = std::exchange(tick, nullptr);
      if (fn) fn();
      return fn != nullptr;
    }
  } loop;
  Pipe p;
  auto probe = std::make_shared<Probe>();
  int read = 0;
  auto a = loop.add(probe);
  auto b = loop.addSource(p.fds[0], [&] {
    p.drain();
    read++;
    loop.quit();
  });
  loop.tick = [&] {
    CHECK(probe->checked == 1);
    p.raise();
    loop.run();
  };
  loop.iterate(false);
  CHECK(read == 1);
  CHECK(probe->cancelled == 0 && probe->settled());
  // What a handler gives a source is dispatched in the turn it ran in.
  loop.tick = [&] { probe->late = true; };
  CHECK(loop.iterate(false));
  CHECK(probe->dispatched == 1);
}

TEST(eventloop_does_not_wait_for_a_source_that_was_removed_while_the_turn_was_prepared) {
  struct Watching : PollEventLoop {
    std::function<void(std::span<const Wait>, int)> waiting;
    void wait(std::span<Wait> waits, int timeout_ms) override {
      if (waiting) waiting(waits, timeout_ms);
      PollEventLoop::wait(waits, timeout_ms);
    }
  } loop;
  Pipe p, kept;
  // Prepared last to first: `fd` is, when `remover` takes it out.
  auto remover = std::make_shared<Probe>(), held = std::make_shared<Probe>();
  auto a = loop.add(remover);
  auto b = loop.addSource(kept.fds[0], [] { });
  auto c = loop.add(held);
  auto fd = loop.addSource(p.fds[0], [] { });
  const int gone = p.fds[0], stays = kept.fds[0];
  bool asked = false;
  loop.waiting = [&](std::span<const Wait> waits, int timeout_ms) {
    asked = true;
    CHECK(timeout_ms == 0);
    CHECK(held->cancelled == 1);
    CHECK(std::none_of(waits.begin(), waits.end(), [&](const Wait & w) { return w.handle == gone; }));
    CHECK(std::any_of(waits.begin(), waits.end(), [&](const Wait & w) { return w.handle == stays; }));
  };
  loop.setBefore([] { return 1000; });  // so that a failure is one, and no hang
  remover->on_prepare = [&] {
    c.disconnect();
    fd.disconnect();
  };
  CHECK(!loop.iterate(true));
  CHECK(asked && held->settled());
}

TEST(eventloop_a_source_added_while_a_turn_was_prepared_is_not_slept_past) {
  PollEventLoop loop;
  auto first = std::make_shared<Probe>(), added = std::make_shared<Probe>();
  added->ready = true;
  auto a = loop.add(first);
  Connection b;
  first->on_prepare = [&] {
    if (!b.connected()) b = loop.add(added);
  };
  loop.setBefore([] { return 1000; });
  const auto start = EventLoop::Clock::now();
  loop.iterate(true);
  CHECK(loop.iterate(true));
  CHECK(EventLoop::Clock::now() - start < milliseconds(500));
  CHECK(added->dispatched == 1);
}

TEST(eventloop_what_a_nested_turn_has_served_is_not_run_again_outside) {
  PollEventLoop loop;
  Pipe opener, other;
  int served = 0;
  auto a = loop.addSource(opener.fds[0], [&] {
    opener.drain();
    loop.run();
  });
  auto b = loop.addSource(other.fds[0], [&] {
    other.drain();  // would block if it ran with nothing there
    served++;
    loop.quit();
  });
  opener.raise();
  other.raise();
  CHECK(loop.iterate(true));
  CHECK(served == 1);
}

TEST(eventloop_a_busy_source_does_not_keep_the_others_from_their_turn) {
  PollEventLoop loop;
  std::vector<std::shared_ptr<Probe>> probes;
  std::vector<Connection> all;
  for (int i = 0; i < 4; i++) {
    probes.push_back(std::make_shared<Probe>());
    probes.back()->ready = true;
    all.push_back(loop.add(probes.back()));
  }
  for (int turn = 0; turn < 10; turn++) loop.iterate(false);
  for (const auto & probe : probes) CHECK(probe->dispatched == 10);
}

TEST(eventloop_timers_go_by_the_ui_clock) {
  PollEventLoop loop;
  auto clock = std::make_shared<ManualClock>();
  loop.setClock(clock);
  int once = 0;
  auto a = loop.addTimer(clock->now() + milliseconds(100), [&] { once++; });
  loop.iterate(false);
  CHECK(once == 0);
  clock->advance(milliseconds(100));
  CHECK(loop.iterate(true));
  CHECK(once == 1);
  clock->advance(milliseconds(1000));
  CHECK(!loop.iterate(false));
  CHECK(once == 1);
}

TEST(eventloop_a_repeating_timer_keeps_its_phase_and_does_not_catch_up) {
  PollEventLoop loop;
  auto clock = std::make_shared<ManualClock>();
  loop.setClock(clock);
  const auto start = clock->now();
  std::vector<long long> at;
  auto timer = loop.addTimer(milliseconds(10), [&] { at.push_back(std::chrono::duration_cast<milliseconds>(clock->now() - start).count()); });
  auto to = [&](int ms) {
    clock->set(start + milliseconds(ms));
    for (int turn = 0; turn < 5; turn++) loop.iterate(false);
  };
  to(9);
  to(13);  // late by 3
  to(19);
  to(20);  // and yet on time
  to(57);  // 30, 40 and 50 were missed: once for them all
  to(59);
  to(60);
  CHECK((at == std::vector<long long>{ 13, 20, 57, 60 }));
}

TEST(eventloop_a_timer_ends_the_wait_and_is_not_early) {
  PollEventLoop loop;
  const auto due = EventLoop::Clock::now() + milliseconds(20);
  bool ran = false, early = false;
  auto timer = loop.addTimer(due, [&] {
    ran = true;
    early = EventLoop::Clock::now() < due;
    loop.quit();
  });
  loop.run();
  CHECK(ran && !early);
}

TEST(application_driven_turn_by_turn_is_the_application_run_drives) {
  auto backend = std::make_unique<test::TestBackend>(5, 20);
  test::TestBackend * terminal = backend.get();
  auto app = Application::adopt(std::move(backend));
  Pipe midi;
  int read = 0, ticks = 0;
  auto source = app->eventLoop().addSource(midi.fds[0], [&] {
    midi.drain();
    read++;
    terminal->pushEnd();  // the display closes: the application ends
  });
  auto timer = app->eventLoop().addTimer(milliseconds(5), [&] {
    if (++ticks == 2) midi.raise();
  });
  for (int turn = 0; !app->quitting() && turn < 1000; turn++) app->step(StepMode::WAIT);
  CHECK(app->quitting() && app->exitStatus() == 0);
  CHECK(read == 1 && ticks >= 2);
  CHECK(terminal->frameCount() >= 1);
}
