#include "TestFramework.h"

#include <cellui/Application.h>
#include <cellui/TestBackend.h>
#include <cellui/UiClock.h>
#include <cellui/Widget.h>

using namespace cellui;
using std::chrono::milliseconds;

namespace {

struct Timed {
  test::TestBackend * backend;
  std::unique_ptr<Application> app;
  std::shared_ptr<ManualClock> clock = std::make_shared<ManualClock>();
  Timed(int rows = 10, int cols = 40) {
    auto owned = std::make_unique<test::TestBackend>(rows, cols);
    backend = owned.get();
    app = Application::adopt(std::move(owned));
    app->setClock(clock);
  }
  void pump() {
    for (const BackendEvent & event : backend->poll()) app->handle(event);
  }
};

}  // namespace

TEST(a_manual_clock_moves_only_when_told_to) {
  ManualClock clock;
  const auto start = clock.now();
  CHECK(clock.now() == start);
  clock.advance(milliseconds(250));
  CHECK(clock.now() - start == milliseconds(250));
  UiContext context;
  CHECK(context.clock() != nullptr);  // the real clock until another is set
  context.setClock(std::make_shared<ManualClock>());
  const auto first = context.now();
  CHECK(context.now() == first);
  context.setClock(nullptr);
  CHECK(context.now() != first);
}

TEST(the_frame_after_a_manual_clock_moved_eases_by_the_time_it_moved) {
  Timed t;
  std::vector<double> seconds;
  auto connection = t.app->frame_started.connect([&](double s) { seconds.push_back(s); });
  t.app->present();
  t.clock->advance(milliseconds(40));
  t.app->present();
  t.app->present();  // the clock did not move: no time passed
  CHECK(seconds.size() == 3);
  if (seconds.size() == 3) {
    CHECK(seconds[0] == 0.0);
    CHECK_NEAR(seconds[1], 0.04, 1e-9);
    CHECK(seconds[2] == 0.0);
  }
}

TEST(a_tooltip_waits_for_the_clock_not_for_real_time) {
  Timed t;
  Widget w{t.app->root()};
  w.attach(t.app->widgets());
  w.resize(1, 12).move(3, 4);
  w.setFocusable(true);
  w.setTooltip("Octave");
  t.app->present();
  auto shows = [&] { return t.backend->text().find("Octave") != std::string::npos; };
  t.backend->pushMotion(3, 6);
  t.pump();
  t.app->present();
  CHECK(!shows());
  t.clock->advance(milliseconds(400));
  t.app->present();
  CHECK(!shows());
  t.clock->advance(milliseconds(200));
  t.app->present();
  CHECK(shows());
}

TEST(a_bare_escape_stands_alone_when_the_clock_passes_its_deadline) {
  Timed t;
  int escapes = 0;
  t.app->setInputHook([&](const Input & in) {
    if (in.getId() == Key::Escape) escapes++;
    return false;
  });
  t.app->keyReader().setEscapeAsMeta(true);
  t.backend->pushKey(Key::Escape);
  t.pump();
  t.app->settle();
  CHECK(escapes == 0);  // held: a key may follow
  t.clock->advance(milliseconds(500));
  t.app->settle();
  CHECK(escapes == 0);
  t.clock->advance(milliseconds(600));
  t.app->settle();
  CHECK(escapes == 1);
}
