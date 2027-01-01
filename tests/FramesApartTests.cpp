#include "TestFramework.h"

#include "FrameFeedback.h"
#include "StallingBackend.h"
#include "StepPacer.h"

#include <cellui/Application.h>
#include <cellui/Button.h>
#include <cellui/TestBackend.h>

#include <algorithm>
#include <charconv>
#include <cmath>
#include <optional>
#include <string>
#include <thread>
#include <vector>

using namespace cellui;
using namespace std::chrono;

namespace {

using TimePoint = steady_clock::time_point;
const TimePoint kStart = TimePoint{} + hours(1);

double number(const std::string & text) {
  double value = 0;
  std::from_chars(text.data(), text.data() + text.size(), value);
  return value;
}

FrameReport report(TimePoint at, uint64_t generation = 1) { return {generation, at, milliseconds(16)}; }

// An application that draws on its own clock, with frames made apart from it; both clocks are the test's.
struct Apart {
  std::shared_ptr<ManualClock> clock = std::make_shared<ManualClock>();
  test::TestBackend * backend;
  std::unique_ptr<Application> app;
  int steps = 0;
  explicit Apart(double hz = 60, CadenceDivisor divisor = 0) {
    auto owned = std::make_unique<test::TestBackend>(6, 40);
    backend = owned.get();
    backend->setFramesApart(true);
    backend->setClock(clock);
    LinkStatus status;
    status.cadence = graphicalCadence(hz, RefreshSource::MODE, divisor ? std::optional<CadenceDivisor>(divisor) : std::nullopt);
    backend->setLinkStatus(status);
    app = Application::adopt(std::move(owned));
    app->setClock(clock);
  }
  // Turns of the loop for `time`, one each tenth of a millisecond.
  template <class F>
  void run(steady_clock::duration time, F && each) {
    for (const auto end = clock->now() + time; clock->now() < end; clock->advance(microseconds(100))) {
      app->step();
      each();
    }
  }
  void run(steady_clock::duration time) { run(time, [] {}); }
};

}  // namespace

TEST(a_step_for_input_comes_at_once_and_not_again_for_a_quarter_of_a_refresh) {
  StepPacer pacer;
  CHECK(!pacer.due());
  pacer.request();
  CHECK(pacer.due() && *pacer.due() <= kStart);
  pacer.reported(report(kStart));
  CHECK(pacer.begin(kStart) == kStart);
  pacer.ended(kStart);
  CHECK(!pacer.due());
  pacer.request();
  CHECK(pacer.due() == kStart + milliseconds(4));
}

TEST(steps_rest_for_as_long_as_the_last_one_took) {
  StepPacer pacer;
  pacer.request();
  pacer.begin(kStart);
  pacer.ended(kStart + milliseconds(30));
  pacer.request();
  CHECK(pacer.due() == kStart + milliseconds(60));
}

TEST(an_animations_steps_fall_between_the_frames_reported) {
  StepPacer pacer;
  pacer.reported(report(kStart));
  pacer.requestAutonomous();
  pacer.begin(kStart + milliseconds(1));
  pacer.requestAutonomous();
  CHECK(pacer.due() == kStart + milliseconds(8));
  // A step a little late draws for the time it was due at.
  CHECK(pacer.begin(kStart + milliseconds(11)) == kStart + milliseconds(8));
  pacer.requestAutonomous();
  CHECK(pacer.due() == kStart + milliseconds(24));
  // One that missed others draws for the last it missed.
  CHECK(pacer.begin(kStart + milliseconds(60)) == kStart + milliseconds(56));
}

TEST(an_animation_goes_no_faster_than_the_way_to_the_display_and_input_does_not_wait_for_it) {
  StepPacer pacer;
  FrameReport slow = report(kStart);
  slow.pace = milliseconds(100);
  pacer.reported(slow);
  pacer.requestAutonomous();
  pacer.begin(kStart);
  pacer.ended(kStart);
  pacer.requestAutonomous();
  CHECK(pacer.due() && *pacer.due() >= kStart + milliseconds(50));
  pacer.request();
  CHECK(pacer.due() == kStart + milliseconds(4));
  pacer.begin(kStart + milliseconds(4));
  // No report holds it back for long.
  slow.pace = seconds(30);
  pacer.reported(slow);
  pacer.requestAutonomous();
  CHECK(pacer.due() && *pacer.due() <= kStart + milliseconds(4) + 2 * StepPacer::kLongestPace);
}

TEST(an_animation_goes_on_without_reports) {
  StepPacer pacer;
  TimePoint now = kStart;
  pacer.requestAutonomous();
  pacer.begin(now);
  for (int i = 0; i < 10; i++) {
    pacer.requestAutonomous();
    const auto due = pacer.due();
    CHECK(due && *due > now && *due <= now + milliseconds(17));
    if (!due) return;
    now = *due;
    pacer.begin(now);
  }
}

TEST(areas_are_kept_by_generation_and_only_where_they_changed) {
  FrameFeedback feedback;
  const std::vector<HitArea> a{{0, 0, 1, 4, 7}}, b{{2, 0, 1, 4, 7}};
  CHECK(!feedback.areasOf(0));
  feedback.begin(1, a, {}, {});
  feedback.begin(2, a, {}, {});
  feedback.begin(3, b, {}, {});
  CHECK(feedback.entries() == 2);
  CHECK(!feedback.areasOf(0));
  CHECK(feedback.areasOf(2) && *feedback.areasOf(2) == a);
  CHECK(feedback.areasOf(9) && *feedback.areasOf(9) == b);
  for (uint64_t g = 4; g < 4 + 2 * FrameFeedback::kEntries; g++) feedback.begin(g, g % 2 ? a : b, {}, {});
  CHECK(feedback.entries() == FrameFeedback::kEntries);
  CHECK(!feedback.areasOf(3));
}

TEST(what_moves_waits_while_the_window_cannot_be_seen) {
  for (const bool apart : {false, true}) {
    std::unique_ptr<test::TestBackend> owned;
    if (apart) owned = std::make_unique<test::StallingBackend>(6, 40);
    else owned = std::make_unique<test::TestBackend>(6, 40);
    auto * backend = owned.get();
    auto app = Application::adopt(std::move(owned));
    int steps = 0;
    bool by_invalidation = false;
    auto moves = app->frame_started.connect([&](double) {
      steps++;
      if (by_invalidation) app->widgets().post(Invalidated{});
      else if (steps % 2) app->requestFrame();
      else app->requestAutonomousFrame();
    });
    const auto run = [&](milliseconds time) {
      const int before = steps;
      for (const auto end = steady_clock::now() + time; steady_clock::now() < end; std::this_thread::sleep_for(milliseconds(1))) app->step();
      return steps - before;
    };
    app->requestFrame();
    CHECK(run(milliseconds(200)) > 2);
    for (const bool invalidation : {false, true}) {
      by_invalidation = invalidation;
      run(milliseconds(50));
      backend->push(BackendEvent::makeVisible(false));
      run(milliseconds(50));  // what was asked for before
      CHECK(run(milliseconds(200)) == 0);
      // News is drawn all the same, once.
      app->requestFrame();
      CHECK(run(milliseconds(100)) == 1);
      backend->push(BackendEvent::makeVisible(true));
      CHECK(run(milliseconds(200)) > 2);
    }
    // Nothing that waited: seeing the window again makes no frame.
    moves.disconnect();
    run(milliseconds(50));
    auto counts = app->frame_started.connect([&](double) { steps++; });
    backend->push(BackendEvent::makeVisible(false));
    backend->push(BackendEvent::makeVisible(true));
    CHECK(run(milliseconds(100)) == 0);
  }
}

TEST(what_was_on_the_screen_at_a_time_is_every_frame_it_may_have_been) {
  FrameFeedback feedback;
  const auto t = [](int ms) { return FrameFeedback::TimePoint{} + seconds(10) + milliseconds(ms); };
  const auto frame = [&](uint64_t generation, double row, int begun, int done) {
    feedback.begin(generation, {{static_cast<int>(generation), 0, 1, 1, 7}}, {{3, row, 1}}, t(begun));
    feedback.shown({generation, t(begun), milliseconds(10)}, t(done));
  };
  const auto rows = [&](int ms) {
    std::vector<double> out;
    for (const auto & scrolls : feedback.at(t(ms)).scrolls) out.push_back(scrolls->at(0).row);
    return out;
  };
  CHECK(feedback.at(t(0)).scrolls.empty() && !feedback.at(t(0)).areas);
  frame(1, 1, 0, 2);
  frame(2, 2, 100, 102);
  CHECK(rows(50) == std::vector<double>{1});
  CHECK(rows(101) == (std::vector<double>{2, 1}));  // on its way
  CHECK(feedback.at(t(101)).areas->at(0).row == 1);
  CHECK(rows(110) == (std::vector<double>{2, 1}));  // handed over, perhaps not visible yet
  CHECK(feedback.at(t(110)).areas->at(0).row == 2);
  CHECK(rows(130) == std::vector<double>{2});
  CHECK(rows(-5).empty());  // before the first
  // One that is held stays in doubt.
  feedback.begin(3, {}, {{3, 3, 1}}, t(200));
  CHECK(rows(5000) == (std::vector<double>{3, 2}));
  // And what is forgotten is not guessed.
  for (uint64_t g = 4; g < 4 + FrameFeedback::kEntries; g++) frame(g, static_cast<double>(g), 6000 + static_cast<int>(g), 6000 + static_cast<int>(g));
  CHECK(feedback.at(t(50)).scrolls.empty() && !feedback.at(t(50)).areas);
}

// It moves between the press and the release, and the release is made before a frame has shown that.
TEST(a_button_that_moved_is_clicked_by_a_release_where_it_was) {
  auto owned = std::make_unique<test::TestBackend>(6, 40);
  test::TestBackend * backend = owned.get();
  auto app = Application::adopt(std::move(owned));
  Button button{ChildOf(app->screen()), "Press"};
  button.move(1, 2);
  int clicks = 0;
  auto clicked = button.clicked.connect([&] { clicks++; });
  app->setInputHook([&](const Input & in) {
    if (in.getId() != 'x') return false;
    button.move(4, 20);
    app->present();
    return true;
  });
  app->settle();
  const auto click = [&](bool held, int row, int col) {
    if (held) backend->pushMouse(1, 4, Key::Button1);
    backend->pushKey('x');
    backend->pushMouse(row, col, Key::Button1, 0, Input::Kind::RELEASE);
    app->settle();
  };
  click(true, 1, 4);
  CHECK(clicks == 1);
  // Let go beside it, where it is now: the person did not see it there.
  button.move(1, 2);
  app->present();
  app->settle();
  click(true, 4, 22);
  CHECK(clicks == 1);
  // Shown there, it is clicked there.
  backend->pushMouse(4, 22, Key::Button1);
  backend->pushMouse(4, 22, Key::Button1, 0, Input::Kind::RELEASE);
  app->settle();
  CHECK(clicks == 2);
  // And by a drag that left it and came back.
  backend->pushMouse(4, 22, Key::Button1);
  backend->pushMotion(1, 4);
  app->settle();
  CHECK(!button.pressed());
  backend->pushMouse(4, 22, Key::Button1, 0, Input::Kind::RELEASE);
  app->settle();
  CHECK(clicks == 2);
}

TEST(a_press_goes_to_what_was_on_the_screen_when_it_was_made) {
  auto owned = std::make_unique<test::TestBackend>(6, 40);
  test::TestBackend * backend = owned.get();
  auto app = Application::adopt(std::move(owned));
  Widget first{ChildOf(app->screen())}, second{ChildOf(app->screen())};
  std::string pressed;
  auto one = first.on<MouseDown>([&](const MouseDown &, EventContext &) { return pressed += '1', Handled::yes; });
  auto two = second.on<MouseDown>([&](const MouseDown &, EventContext &) { return pressed += '2', Handled::yes; });
  auto put = [](Widget & widget, int row) {
    widget.resize(1, 10);
    widget.move(row, 2);
  };
  put(first, 1);
  put(second, 3);
  app->setInputHook([&](const Input & in) {
    if (in.getId() != 'x') return false;
    put(first, 3);
    put(second, 1);
    app->present();
    return true;
  });
  app->settle();
  // The key swaps them, and the frame with that is shown before the press that came after it is handled.
  backend->pushKey('x');
  backend->pushMouse(1, 4, Key::Button1);
  backend->pushMouse(1, 4, Key::Button1, 0, Input::Kind::RELEASE);
  app->settle();
  CHECK(pressed == "1");
  // One made after that frame goes to what it shows.
  backend->pushMouse(1, 4, Key::Button1);
  app->settle();
  CHECK(pressed == "12");
}

TEST(an_even_scroll_is_even_where_frames_are_made_apart) {
  constexpr double kSpeed = 1000;  // a second
  for (const double hz : {59.94, 60.0, 74.97, 119.88, 143.86, 165.0}) {
    for (const CadenceDivisor divisor : {1u, 2u, 3u}) {
      Apart f(hz, divisor);
      double position = 0;
      auto moved = f.app->frame_started.connect([&](double seconds) {
        position += kSpeed * seconds;
        f.app->root().putstr(0, 0, std::to_string(position) + "        ");
        f.app->requestAutonomousFrame();
      });
      f.app->requestFrame();
      size_t frames = f.backend->frameCount();
      std::vector<std::pair<double, double>> shown;  // the time and the position of each frame
      const double span = 40 * divisor / hz;
      f.run(duration_cast<steady_clock::duration>(duration<double>(span)), [&] {
        if (f.backend->frameCount() == frames) return;
        frames = f.backend->frameCount();
        shown.emplace_back(duration<double>(f.clock->now().time_since_epoch()).count(), number(f.backend->text()));
      });
      CHECK(shown.size() >= 36 && shown.size() <= 42);
      if (shown.size() < 10) return;
      // The first few settle the phase.
      double worst = 0;
      for (size_t i = 5; i < shown.size(); i++) {
        const double d = (shown[i].second - shown[i - 1].second) / (kSpeed * (shown[i].first - shown[i - 1].first));
        worst = std::max(worst, std::abs(d - 1));
      }
      CHECK(worst < 0.03);
      const double total = (shown.back().second - shown[4].second) / (kSpeed * (shown.back().first - shown[4].first));
      CHECK(std::abs(total - 1) < 0.01);
    }
  }
}

TEST(steps_go_on_when_frames_do_not) {
  Apart f;
  f.backend->setMinFrameInterval(hours(1));
  int steps = 0;
  auto stepped = f.app->frame_started.connect([&](double) {
    f.app->root().putstr(0, 0, std::to_string(++steps));
    f.app->requestAutonomousFrame();
  });
  f.app->requestFrame();
  f.run(milliseconds(500));
  CHECK(f.backend->frameCount() <= 1);
  CHECK(steps >= 27 && steps <= 33);
}

TEST(a_stream_of_input_leaves_half_of_the_time) {
  Apart f;
  int steps = 0;
  f.app->setBeforeRefresh([&] {
    f.app->root().putstr(0, 0, std::to_string(++steps));
    f.clock->advance(milliseconds(6));
  });
  f.run(milliseconds(1000), [&] { f.app->requestFrame(); });
  CHECK(steps * 6 <= 510);
  CHECK(steps * 6 >= 400);
  CHECK(f.backend->frameCount() >= 40);
}

TEST(each_cost_changes_what_it_is_made_of) {
  Apart f;
  bool slow = true;
  int steps = 0;
  auto stepped = f.app->frame_started.connect([&](double) {
    f.app->root().putstr(0, 0, std::to_string(++steps));
    if (slow) f.clock->advance(milliseconds(60));
    f.app->requestAutonomousFrame();
  });
  f.app->requestFrame();
  std::optional<double> first_longer, first_lower;
  const auto start = f.clock->now();
  f.run(seconds(12), [&] {
    const double at = duration<double>(f.clock->now() - start).count();
    if (!first_longer && f.app->linkStatus().cadence.physical_swap_interval.value_or(1) > 1) first_longer = at;
    if (!first_lower && f.app->linkStatus().quality_level != QualityLevel::FULL) first_lower = at;
  });
  // Rarer first, and then with less.
  CHECK(first_longer && first_lower && *first_longer < *first_lower);
  CHECK(f.app->renderingBudget().quality.decorative_update_interval.count() > 0);
  CHECK(f.app->renderingBudget().quality.backdrop_mode == BackdropMode::LIVE);
  CHECK(f.backend->linkStatus().quality_level == QualityLevel::FULL);

  Apart g;
  LinkStatus status = g.backend->linkStatus();
  status.quality_level = QualityLevel::LOW;
  g.backend->setLinkStatus(status);
  g.app->settle();
  CHECK(g.app->linkStatus().quality_level == QualityLevel::LOW);
  CHECK(g.app->renderingBudget().quality.backdrop_mode == BackdropMode::STATIC);
  CHECK(g.app->renderingBudget().quality.chart_update_interval.count() == 0);
  CHECK(!g.app->renderingBudget().quality.reduced_motion);
}

TEST(a_frame_shows_what_was_selected_though_the_scene_is_the_same) {
  for (const bool apart : {false, true}) {
    DisplayInfo display;
    display.toolkit_selection = true;
    auto owned = std::make_unique<test::TestBackend>(10, 40, display);
    auto * backend = owned.get();
    backend->setFramesApart(apart);
    auto app = Application::adopt(std::move(owned));
    auto card = app->root().createChild();
    card->setElevation(2);
    card->resize(4, 12);
    card->move(2, 5);
    card->putstr(0, 1, "alpha beta");
    app->setNativeSelection(true);
    auto run = [&] {
      for (int i = 0; i < 10; i++) {
        app->settle();
        std::this_thread::sleep_for(milliseconds(10));
      }
    };
    run();
    const auto plain = backend->frame().at(2, 8).bg;
    backend->pushMouse(2, 6, Key::Button1);
    backend->pushMotion(2, 10);
    backend->pushMouse(2, 10, Key::Button1, 0, Input::Kind::RELEASE);
    run();
    CHECK(backend->frame().at(2, 8).bg != plain);
    app->setNativeSelection(false);
    run();
    CHECK(backend->frame().at(2, 8).bg == plain);
  }
}
