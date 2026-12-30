#include "TestFramework.h"

#include <cellui/Application.h>
#include <cellui/LatencyStats.h>
#include <cellui/TestBackend.h>
#include <cellui/Widget.h>

#include <thread>
#include <vector>

using namespace cellui;

namespace {

using std::chrono::microseconds;
using std::chrono::milliseconds;

struct Counting {
  Counting() {
    LatencyStats::reset();
    LatencyStats::enable();
  }
  ~Counting() {
    LatencyStats::enable(false);
    LatencyStats::reset();
  }
};

LatencyStats::Summary of(Latency kind) { return LatencyStats::summary(kind); }

}  // namespace

TEST(latency_quantiles_are_close_and_the_maximum_is_exact) {
  Counting counting;
  for (int us = 1; us <= 1000; us++) LatencyStats::add(Latency::RENDER, microseconds(us));
  LatencyStats::add(Latency::RENDER, microseconds(777777));
  const auto s = of(Latency::RENDER);
  CHECK(s.count == 1001 && s.max == 777777);
  CHECK(s.median >= 501 && s.median <= 501 * 9 / 8);
  CHECK(s.p99 >= 991 && s.p99 <= 991 * 9 / 8);
  CHECK(of(Latency::INPUT).count == 0);
}

TEST(latency_that_is_rare_shows_in_the_maximum_and_times_out_of_range_are_kept) {
  Counting counting;
  LatencyStats::add(Latency::INPUT, microseconds(-5));  // clocks of two threads
  CHECK(of(Latency::INPUT).max == 0 && of(Latency::INPUT).count == 1);
  LatencyStats::add(Latency::INPUT, std::chrono::hours(24 * 365));
  CHECK(of(Latency::INPUT).max == int64_t{365} * 24 * 3600 * 1000000);
  CHECK(of(Latency::INPUT).p99 == of(Latency::INPUT).max);
}

TEST(latency_is_counted_only_while_switched_on) {
  LatencyStats::reset();
  LatencyStats::add(Latency::RENDER, milliseconds(1));
  CHECK(of(Latency::RENDER).count == 0 && LatencyStats::report().empty());
}

TEST(latency_is_counted_from_several_threads) {
  Counting counting;
  std::vector<std::thread> threads;
  for (int t = 0; t < 4; t++) threads.emplace_back([t] { for (int i = 0; i < 5000; i++) LatencyStats::add(Latency::RENDER, microseconds(i + t)); });
  for (auto & t : threads) t.join();
  CHECK(of(Latency::RENDER).count == 20000 && of(Latency::RENDER).max == 5002);
}

// What a slow frame costs the key behind it is input latency, and what the frame itself costs is not.
TEST(latency_of_input_and_of_rendering_are_told_apart) {
  auto owned = std::make_unique<test::TestBackend>(5, 20);
  test::TestBackend & backend = *owned;
  auto adopted = Application::adopt(std::move(owned));
  Application & app = *adopted;
  app.settle();
  Counting counting;
  bool slow = true;
  int steps = 0;
  app.setBeforeRefresh([&] {
    if (std::exchange(slow, false)) std::this_thread::sleep_for(milliseconds(30));
    app.root().putstr(0, 0, std::to_string(steps++));
  });
  Widget keys;
  keys.setFocusable(true);
  keys.attach(app.widgets());
  app.input().setFocus(&keys);
  auto acted = keys.on<KeyDown>([](const KeyDown &, EventContext &) {
    std::this_thread::sleep_for(milliseconds(10));
    InputLatency::mark();
    return Handled::yes;
  });
  InputLatency::mark();  // not in an event
  app.requestFrame();
  backend.pushKey('a');
  std::this_thread::sleep_for(milliseconds(20));  // the application is busy
  app.settle();
  CHECK(of(Latency::INPUT).count == 1 && of(Latency::INPUT).max >= 20000);
  CHECK(of(Latency::ACTION).count == 1 && of(Latency::ACTION).max >= of(Latency::INPUT).max + 10000);
  CHECK(of(Latency::FRAME_WAIT).count >= 1 && of(Latency::FRAME_WAIT).max >= 20000);
  CHECK(of(Latency::FRAME_STEP).max >= 30000);
  CHECK(of(Latency::RENDER).count == of(Latency::FRAME_STEP).count && of(Latency::RENDER).max < 30000);
}
