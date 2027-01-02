#include "TestFramework.h"

#include "StallingBackend.h"

#include <cellui/Application.h>
#include <cellui/Gallery.h>
#include <cellui/ImageSlot.h>
#include <cellui/InfoModal.h>
#include <cellui/StageStats.h>
#include <cellui/term/CellCharts.h>

#include <atomic>
#include <chrono>
#include <optional>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

using namespace cellui;
using namespace std::chrono;

namespace {

const DisplayInfo kPictures = [] {
  DisplayInfo display;
  display.pictures = true;
  display.cell_px_height = 16;
  display.cell_px_width = 8;
  return display;
}();

Picture picture() {
  Picture p;
  p.width = p.height = 32;
  p.pixels.assign(32 * 32, 0xff00ff00u);
  return p;
}

struct Threaded {
  test::StallingBackend * backend;
  std::unique_ptr<Application> app;
  explicit Threaded(int rows = 6, int cols = 40, DisplayInfo display = {}, std::function<void(const CellBuffer &)> on_frame = {}) {
    auto owned = std::make_unique<test::StallingBackend>(rows, cols, std::move(display));
    backend = owned.get();
    backend->on_frame = std::move(on_frame);
    app = Application::adopt(std::move(owned));
  }
  ~Threaded() {
    if (app) backend->release();
  }
  void put(const std::string & text) {
    app->root().putstr(0, 0, text);
    app->present();
  }
  // Turns until `done`, for ten seconds at most.
  template <class F>
  bool turnUntil(F done) {
    const auto end = steady_clock::now() + seconds(10);
    while (!done()) {
      if (steady_clock::now() > end) return false;
      app->settle();
      std::this_thread::sleep_for(milliseconds(1));
    }
    return true;
  }
};

}  // namespace

TEST(a_worker_makes_the_frames_on_a_thread_of_its_own) {
  Threaded f;
  f.put("hello");
  CHECK(f.backend->waitText("hello"));
  CHECK(f.backend->frameThread() != std::this_thread::get_id());
}

TEST(a_worker_shows_nothing_before_the_first_commit) {
  std::atomic<int> empty = 0;
  Threaded f(6, 40, {}, [&](const CellBuffer & frame) { empty += frame.rows() == 0; });
  std::this_thread::sleep_for(milliseconds(50));  // the application is still starting
  CHECK(f.backend->shownFrames() == 0);
  f.put("hello");
  CHECK(f.backend->waitText("hello"));
  CHECK(empty == 0);
}

TEST(input_reaches_the_application_in_order_while_a_frame_is_held) {
  Threaded f;
  std::string got;
  steady_clock::duration worst{};
  f.app->setInputHook([&](const Input & in) {
    const int id = in.getId();
    got += id == Key::Button1 ? (in.getKind() == Input::Kind::RELEASE ? '^' : 'v') : static_cast<char>(id);
    f.app->root().putstr(0, 0, got.substr(got.size() > 30 ? got.size() - 30 : 0));
    return true;
  });
  f.backend->hold();
  f.put("first");
  CHECK(f.backend->waitInFrame());
  std::string sent;
  for (int i = 0; i < 200; i++) {
    const char key = static_cast<char>('a' + i % 26);
    const auto begun = steady_clock::now();
    f.backend->pushKey(key);
    f.backend->pushMouse(1, 1, Key::Button1);
    f.backend->pushMouse(1, 1, Key::Button1, 0, Input::Kind::RELEASE);
    f.app->step();
    worst = std::max(worst, steady_clock::now() - begun);
    sent += key;
    sent += "v^";
  }
  CHECK(got == sent);
  // Far less than the hold, which has no end here.
  CHECK(worst < milliseconds(500));
  CHECK(f.backend->shownFrames() == 0);
  f.app->present();
  f.backend->release();
  CHECK(f.backend->waitText(sent.substr(sent.size() - 30)));
}

TEST(a_held_renderer_piles_nothing_up_and_the_next_frame_is_the_newest) {
  Threaded f;
  f.backend->hold();
  f.put("start");
  CHECK(f.backend->waitInFrame());
  const size_t nodes = f.app->root().sceneOwner().nodeCount();
  for (int i = 0; i < 20000; i++) {
    auto plane = f.app->root().createChild();
    plane->resize(1, 10);
    plane->move(2, i % 20);
    plane->putstr(0, 0, "gone");
    f.app->present();
    f.app->setQualityPin(i % 2 ? std::optional(QualityLevel::LOW) : std::nullopt);
    plane.reset();
    f.put("n" + std::to_string(i) + "        ");
  }
  CHECK(f.app->root().sceneOwner().nodeCount() == nodes);
  f.backend->release();
  CHECK(f.backend->waitText("n19999"));
  // The held one, and the newest.
  CHECK(f.backend->shownFrames() == 2);
  CHECK(f.backend->shownText().find("gone") == std::string::npos);
  CHECK(f.turnUntil([&] { return f.app->linkStatus().quality_level == QualityLevel::LOW; }));
}

TEST(the_newest_size_is_shown_after_a_thousand) {
  Threaded f;
  f.backend->hold();
  f.put("start");
  CHECK(f.backend->waitInFrame());
  for (int i = 1; i <= 1000; i++) {
    f.backend->resize(5 + i % 7, 30 + i % 11);
    f.app->settle();
  }
  f.put("end");
  f.backend->release();
  CHECK(f.backend->waitText("end"));
  const CellBuffer shown = f.backend->shownFrame();
  CHECK(shown.rows() == 5 + 1000 % 7 && shown.cols() == 30 + 1000 % 11);
  CHECK(f.backend->shownFrames() == 2);
}

TEST(a_commit_while_a_frame_is_shown_is_in_the_next) {
  Threaded f;
  f.backend->hold();
  f.put("one");
  CHECK(f.backend->waitInFrame());
  f.put("two");
  f.backend->release();
  CHECK(f.backend->waitText("two"));
  CHECK(f.backend->shownFrames() == 2);
}

TEST(no_frame_shows_a_plane_at_its_new_place_with_its_old_cells) {
  // The plane's text names its row, and every frame is looked at. A writer's commits make the worker copy the scene at any
  // moment, also between the move and the writing.
  std::atomic<int> torn{0}, seen{0};
  Threaded f(12, 20, kPictures, [&](const CellBuffer & frame) {
    for (int r = 0; r < frame.rows(); r++) {
      const std::string & cell = frame.at(r, 3).text;
      if (cell == " " || cell.empty()) continue;
      seen++;
      if (cell[0] != 'a' + r) torn++;
    }
  });
  ImageSlot slot(f.app->root(), 0, 10, 2, 4, f.app->frameRequester());
  slot.setAllowed(true);
  auto plane = f.app->root().createChild();
  plane->resize(1, 5);
  plane->putstr(0, 0, "aaaaa");
  plane->move(0, 3);
  f.app->present();
  std::atomic<bool> stop{false};
  std::thread draws([&stop, writer = slot.writer()]() mutable {
    while (!stop) writer.publish(picture());
  });
  for (int i = 0; i < 2000; i++) {
    const int row = i % 12;
    plane->move(row, 3);
    std::this_thread::sleep_for(microseconds(100));
    plane->putstr(0, 0, std::string(5, static_cast<char>('a' + row)));
    f.app->requestFrame();
    f.app->step();
  }
  stop = true;
  draws.join();
  CHECK(seen > 100);
  CHECK(torn == 0);
}

TEST(a_frame_that_did_not_reach_the_screen_comes_without_another_commit) {
  Threaded f;
  f.put("one");
  CHECK(f.backend->waitText("one"));
  f.backend->lose(true);
  f.put("two");
  std::this_thread::sleep_for(milliseconds(50));
  CHECK(f.backend->shownText().find("two") == std::string::npos);
  f.backend->lose(false);
  f.app->frameRequester().request();
  CHECK(f.backend->waitText("two"));
}

TEST(a_writers_picture_is_shown_while_the_application_is_busy) {
  Threaded f(8, 40, kPictures);
  ImageSlot slot(f.app->root(), 1, 1, 2, 4, f.app->frameRequester());
  slot.setAllowed(true);
  f.app->present();
  ImageSlotWriter writer = slot.writer();
  // The application does not turn its loop from here on.
  bool published = false;
  size_t taken = 0;
  std::thread draws([&] {
    for (int i = 0; i < 5; i++) {
      const auto end = steady_clock::now() + seconds(10);
      while (!writer.wanted() && steady_clock::now() < end) std::this_thread::sleep_for(milliseconds(1));
      if (!writer.wanted()) return;
      published = writer.publish(picture());
      taken++;
    }
  });
  draws.join();
  CHECK(published);
  CHECK(taken == 5);
  CHECK(f.backend->waitFrames(2));
  CHECK(f.backend->shownImages() == 1);
}

TEST(a_press_goes_to_what_was_on_the_screen_while_a_new_layout_waits) {
  Threaded f;
  Widget first{ChildOf(f.app->screen())}, second{ChildOf(f.app->screen())};
  std::string pressed;
  auto one = first.on<MouseDown>([&](const MouseDown &, EventContext &) { return pressed += '1', Handled::yes; });
  auto two = second.on<MouseDown>([&](const MouseDown &, EventContext &) { return pressed += '2', Handled::yes; });
  first.resize(1, 10);
  second.resize(1, 10);
  first.move(1, 2);
  second.move(3, 2);
  f.app->present();
  CHECK(f.backend->waitFrames(1));
  auto click = [&] {
    f.backend->pushMouse(1, 4, Key::Button1);
    f.backend->pushMouse(1, 4, Key::Button1, 0, Input::Kind::RELEASE);
    f.app->settle();
  };
  CHECK(f.turnUntil([&] { return click(), pressed == std::string(pressed.size(), '1') && !pressed.empty(); }));
  pressed.clear();
  f.backend->hold();
  first.move(3, 2);
  second.move(1, 2);
  f.app->present();
  CHECK(f.backend->waitInFrame());
  click();
  CHECK(pressed == "1");
  const size_t frames = f.backend->shownFrames();
  f.backend->release();
  CHECK(f.backend->waitFrames(frames + 1));
  // The number of the frame is told right after it was shown.
  CHECK(f.turnUntil([&] { return click(), pressed.back() == '2'; }));
}

TEST(a_frame_hook_that_refuses_commits_nothing_and_it_comes_with_the_next) {
  Threaded f;
  bool ready = true;
  f.app->setFrameHook([&] { return ready; });
  f.app->root().putstr(0, 0, "one");
  f.app->requestFrame();
  CHECK(f.turnUntil([&] { return f.backend->shownText().find("one") != std::string::npos; }));
  ready = false;
  f.app->root().putstr(0, 0, "two");
  f.app->requestFrame();
  f.app->settle();
  std::this_thread::sleep_for(milliseconds(50));
  CHECK(f.backend->shownText().find("one") != std::string::npos);
  ready = true;
  f.app->requestFrame();
  CHECK(f.turnUntil([&] { return f.backend->shownText().find("two") != std::string::npos; }));
}

TEST(a_display_that_takes_no_frame_for_a_second_is_reported_and_recovers) {
  Threaded f;
  int told = 0;
  auto changed = f.app->link_changed.connect([&](const LinkStatus &) { told++; });
  f.backend->hold();
  f.put("one");
  CHECK(f.backend->waitInFrame());
  CHECK(!f.app->linkStatus().stalled);
  CHECK(f.turnUntil([&] { return f.app->linkStatus().stalled; }));
  CHECK(told == 1);
  f.backend->release();
  CHECK(f.turnUntil([&] { return !f.app->linkStatus().stalled; }));
  CHECK(told == 2);
}

TEST(nothing_to_show_lets_both_threads_sleep) {
  Threaded f;
  int turns = 0;
  f.app->setAfterTurn([&](bool) { turns++; });
  auto end = f.app->eventLoop().addTimer(steady_clock::now() + milliseconds(1500), [&] { f.app->quit(); });
  f.app->root().putstr(0, 0, "one");
  f.app->run();
  // The first frame, the look a second later whether it was taken, the end, and a few for the wakes at the start.
  CHECK(turns < 15);
  CHECK(f.backend->shownFrames() == 1);
}

TEST(dialog_text_is_selected_from_what_the_worker_showed) {
  DisplayInfo display;
  display.toolkit_selection = true;
  Threaded f(10, 40, display);
  auto card = f.app->root().createChild();
  card->setElevation(2);
  card->resize(4, 12);
  card->move(2, 5);
  card->putstr(0, 1, "alpha beta");
  f.app->setNativeSelection(true);
  f.app->present();
  CHECK(f.backend->waitText("alpha"));
  const auto plain = f.backend->shownFrame().at(2, 8).bg;
  auto drag = [&] {
    f.backend->pushMouse(2, 6, Key::Button1);
    f.backend->pushMotion(2, 10);
    f.backend->pushMouse(2, 10, Key::Button1, 0, Input::Kind::RELEASE);
    f.app->settle();
  };
  auto copied = [&] {
    f.backend->setClipboardText("");
    f.backend->pushKey('c', kModCtrl);
    f.app->settle();
    return f.backend->clipboardText();
  };
  drag();
  CHECK(copied() == "alpha");
  CHECK(f.turnUntil([&] { return f.backend->shownFrame().at(2, 8).bg != plain; }));
  // Other text in its place is not selected, neither tinted nor copied.
  card->putstr(0, 1, "other text");
  f.app->present();
  CHECK(f.backend->waitText("other"));
  CHECK(f.backend->shownFrame().at(2, 8).bg == plain);
  CHECK(f.turnUntil([&] { return copied().empty(); }));
}

TEST(the_last_frame_is_the_one_a_single_thread_makes) {
  auto page = [](Application & app) {
    return std::make_unique<Gallery>(app.root(), Theme::dark(), term::cellCharts());
  };
  auto owned = std::make_unique<test::TestBackend>(70, 120);
  test::TestBackend * single = owned.get();
  auto app = Application::adopt(std::move(owned));
  auto expected = page(*app);
  app->present();
  Threaded f(70, 120);
  auto shown = page(*f.app);
  f.app->present();
  CHECK(f.backend->waitFrames(1));
  CHECK(single->text() == f.backend->shownText());
}

TEST(an_application_ends_whatever_its_worker_is_doing) {
  { Threaded idle; }
  {
    Threaded drawing;
    drawing.put("one");
  }
  {
    // Let go while the application is waiting for it.
    Threaded stalled;
    stalled.backend->hold();
    stalled.put("one");
    CHECK(stalled.backend->waitInFrame());
    std::thread later([backend = stalled.backend] {
      std::this_thread::sleep_for(milliseconds(100));
      backend->release();
    });
    int stuck = 0;
    stalled.app->setStuckRendererHandler([&] { stuck++; });
    later.detach();
    std::this_thread::sleep_for(milliseconds(1));
    stalled.app.reset();
    CHECK(stuck == 0);
  }
  {
    Threaded dialog;
    dialog.backend->pushKey('q');
    dialog.app->setInputHook([&](const Input & in) {
      if (in.getId() != 'q') return false;
      auto end = dialog.app->eventLoop().addTimer(steady_clock::now() + milliseconds(30), [&] { dialog.app->quit(3); });
      InfoModal(dialog.app->widgets(), dialog.app->root(), dialog.app->eventLoop(), "Title", "Text").showModal();
      return true;
    });
    CHECK(dialog.app->run() == 3);
  }
  bool caught = false;
  try {
    Threaded thrown;
    thrown.app->setInputHook([](const Input &) -> bool { throw std::runtime_error("out"); });
    thrown.backend->pushKey('x');
    thrown.app->run();
  } catch (const std::runtime_error &) {
    caught = true;
  }
  CHECK(caught);
}

TEST(a_worker_that_never_comes_back_is_left_behind_and_said_so_once) {
  auto owned = std::make_unique<test::StallingBackend>(6, 40);
  test::StallingBackend * backend = owned.get();
  auto app = Application::adopt(std::move(owned));
  int stuck = 0;
  app->setStuckRendererHandler([&] { stuck++; });
  backend->hold();
  app->root().putstr(0, 0, "one");
  app->present();
  CHECK(backend->waitInFrame());
  const auto begun = steady_clock::now();
  app.reset();
  const auto took = steady_clock::now() - begun;
  CHECK(stuck == 1);
  CHECK(took >= milliseconds(1900) && took < seconds(4));
  // The backend is still there for the thread, which ends by itself if the display does come back.
  backend->release();
  CHECK(backend->waitFrames(1));
}

TEST(everything_at_once_with_a_renderer_that_stalls_now_and_then) {
  Threaded f(20, 60, kPictures);
  ImageSlot slot(f.app->root(), 1, 1, 2, 4, f.app->frameRequester());
  slot.setAllowed(true);
  std::atomic<bool> stop{false};
  std::thread draws([&stop, writer = slot.writer()]() mutable {
    while (!stop) {
      if (writer.wanted()) {
        writer.publish(picture());
      } else {
        std::this_thread::sleep_for(microseconds(200));
      }
    }
  });
  int steps = 0;
  auto moves = f.app->frame_started.connect([&](double) {
    f.app->root().putstr(0, 0, "step " + std::to_string(++steps));
    f.app->requestAutonomousFrame();
  });
  f.app->requestFrame();
  std::vector<std::unique_ptr<SurfacePlane>> planes;
  const auto end = steady_clock::now() + seconds(1);
  for (int i = 0; steady_clock::now() < end; i++) {
    if (i % 50 == 10) f.backend->hold();
    if (i % 50 == 30) f.backend->release();
    if (i % 7 == 0) f.backend->pushMouse(i % 20, i % 60, Key::Button1);
    if (i % 7 == 1) f.backend->pushMouse(i % 20, i % 60, Key::Button1, 0, Input::Kind::RELEASE);
    if (i % 40 == 5) f.backend->resize(18 + i % 5, 58 + i % 5);
    if (i % 30 == 0) f.app->setCadencePin(i % 60 ? std::optional<CadenceDivisor>(2) : std::nullopt);
    if (i % 90 == 0) f.app->redrawScreen();
    f.app->settle();
    std::this_thread::sleep_for(microseconds(300));
  }
  stop = true;
  draws.join();
  moves.disconnect();
  f.backend->release();
  f.put("the end      ");
  CHECK(f.backend->waitText("the end"));
  CHECK(steps > 10);
}

TEST(graphics_commits_do_not_rasterise_while_the_render_worker_is_stalled) {
  Threaded f(6, 40, kPictures);
  struct StatsScope {
    bool was_enabled = StageStats::enabled();
    StatsScope() { StageStats::enable(); }
    ~StatsScope() { StageStats::enable(was_enabled); }
  } stats;
  f.backend->hold();
  f.put("held");
  if (!f.backend->waitInFrame()) {
    CHECK(false);
    return;
  }
  constexpr auto stage = static_cast<size_t>(Stage::PICTURE_RENDER);
  const auto before = StageStats::totals()[stage];
  const auto render_before = StageStats::renderTotals()[stage];
  for (int i = 0; i < 10; ++i) {
    graphics::Context ctx(32, 16);
    ctx.fillStyle = Color(10 + i, 20, 30);
    ctx.fillRect(0, 0, 32, 16);
    auto list = std::move(ctx).finish();
    f.app->root().drawGraphicsAt(1, 1, list, 5);
    f.app->root().putstr(0, 0, std::to_string(i) + " latest");
    f.app->present();
  }
  CHECK(StageStats::totals()[stage] == before);
  f.backend->release();
  CHECK(f.turnUntil([&] { return f.backend->shownText().find("9 latest") != std::string::npos && f.backend->shownImages() == 1; }));
  CHECK(StageStats::renderTotals()[stage] > render_before);
  CHECK(StageStats::totals()[stage] - StageStats::renderTotals()[stage] == before - render_before);
}
