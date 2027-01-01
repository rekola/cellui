#include "FakeTerminal.h"
#include "Gate.h"
#include "TestFramework.h"

#include <cellui/Application.h>
#include <cellui/ImageSlot.h>

#include <algorithm>
#include <chrono>
#include <csignal>
#include <cstdlib>
#include <optional>
#include <sys/wait.h>

using namespace cellui;
using namespace cellui::term;
using namespace cellui::test;
using namespace std::chrono_literals;
using Clock = std::chrono::steady_clock;

namespace {

// An application on a terminal, its frames made by the worker.
struct WorkerTerminal {
  std::shared_ptr<Gate> gate = std::make_shared<Gate>();
  FakeTerminal terminal;
  TerminalSession * session = nullptr;
  std::unique_ptr<Application> app;
  std::unique_ptr<Widget> area;  // over the whole screen
  std::string seen;              // what it was told, in order
  Clock::time_point key_time{};
  std::vector<Connection> hears;

  explicit WorkerTerminal(const std::string & kind = "minimal", bool signals = false) : terminal(readFixture(kind)) {
    SessionOptions options = testOptions(terminal.slave());
    options.may_use_worker = true;
    options.install_signal_handlers = signals;
    options.in_present = [gate = gate] { gate->pass(); };
    auto opened = TerminalSession::open(options);
    CHECK(opened != nullptr && opened->framesOnWorker());
    terminal.answerFences();
    session = opened.get();
    app = Application::adopt(std::move(opened));
    area = std::make_unique<Widget>(ChildOf(app->screen()));
    area->resize(app->rows(), app->cols());
    hears.push_back(area->on<KeyDown>([this](const KeyDown & e, EventContext &) {
      key_time = e.timestamp;
      return seen += static_cast<char>(e.key), Handled::yes;
    }));
    hears.push_back(area->on<MouseDown>([this](const MouseDown & e, EventContext &) { return seen += "[" + std::to_string(e.col), Handled::yes; }));
    hears.push_back(area->on<MouseMove>([this](const MouseMove & e, EventContext &) { return seen += "-" + std::to_string(e.col), Handled::yes; }));
    hears.push_back(area->on<MouseUp>([this](const MouseUp & e, EventContext &) { return seen += "]" + std::to_string(e.col), Handled::yes; }));
    app->input().setFocus(area.get());
  }
  ~WorkerTerminal() {
    gate->open();
    terminal.hold(false);
  }
  void put(const std::string & text) {
    app->root().putstr(0, 0, text);
    app->present();
  }
  template <class F>
  bool turnUntil(F done) {
    const auto end = Clock::now() + 10s;
    while (!done()) {
      if (Clock::now() > end) return false;
      app->settle();
      std::this_thread::sleep_for(1ms);
    }
    return true;
  }
  bool ready() {
    put("ready");
    const bool shown = turnUntil([this] { return terminal.output().find("ready") != std::string::npos; });
    run(200ms);
    seen.clear();
    return shown;
  }
  int run(std::chrono::milliseconds time) {
    EventLoop & loop = app->eventLoop();
    int turns = 0;
    loop.setAfter([&](bool) { turns++; });
    auto end = loop.addTimer(EventLoop::Clock::now() + time, [&] { loop.quit(); });
    loop.run();
    loop.setAfter({});
    return turns;
  }
};

// More than a pseudo-terminal holds.
void fillWithPicture(Plane & plane, unsigned seed) {
  constexpr int kWidth = 300, kHeight = 200;
  std::vector<uint32_t> pixels(kWidth * kHeight);
  for (uint32_t & p : pixels) {
    seed = seed * 1664525u + 1013904223u;
    p = Image::pack(static_cast<uint8_t>(seed >> 24), static_cast<uint8_t>(seed >> 16), static_cast<uint8_t>(seed >> 8));
  }
  plane.drawImage(pixels, kWidth, kHeight);
}

}  // namespace

TEST(terminal_worker_can_be_disabled) {
  FakeTerminal terminal(readFixture("minimal"));
  setenv("CELLUI_TERMINAL_WORKER", "0", 1);
  SessionOptions options = testOptions(terminal.slave());
  options.may_use_worker = true;
  auto session = TerminalSession::open(options);
  unsetenv("CELLUI_TERMINAL_WORKER");
  CHECK(session != nullptr && !session->framesOnWorker() && !session->framesApart());
  auto app = Application::adopt(std::move(session));
  app->root().putstr(0, 0, "alone");
  app->present();
  for (int i = 0; i < 100 && terminal.output().find("alone") == std::string::npos; i++) {
    app->settle();
    std::this_thread::sleep_for(10ms);
  }
  CHECK(terminal.output().find("alone") != std::string::npos);
}

TEST(terminal_worker_keys_reach_the_application_while_a_frame_is_made) {
  WorkerTerminal t;
  CHECK(t.ready());
  t.gate->close();
  t.put("HELD!");
  CHECK(t.gate->waitHeld());
  const auto typed = Clock::now();
  t.terminal.type("abc");
  CHECK(t.turnUntil([&] { return t.seen.size() == 3; }));
  CHECK(t.seen == "abc");
  CHECK(Clock::now() - typed < 1s);
  CHECK(t.terminal.output().find("HELD!") == std::string::npos);
  t.gate->open();
  CHECK(t.terminal.waitFor("HELD!"));
}

TEST(terminal_worker_output_not_read_holds_up_nothing_and_shows_the_newest_state_later) {
  WorkerTerminal t("kitty");
  CHECK(t.ready());
  auto picture = t.app->root().createChild();
  picture->resize(10, 30);
  picture->move(2, 0);
  t.terminal.hold(true);
  fillWithPicture(*picture, 1);
  t.put("first");
  CHECK(t.turnUntil([&] { return t.app->linkStatus().stalled; }));
  // Nothing of this is kept for the terminal but the last.
  for (int i = 0; i < 1000; i++) {
    t.app->setClipboardText("copy " + std::to_string(i));
    t.put("<" + std::to_string(i) + ">");
  }
  const auto typed = Clock::now();
  t.terminal.type("k");
  CHECK(t.turnUntil([&] { return t.seen == "k"; }));
  CHECK(Clock::now() - typed < 1s);
  t.terminal.hold(false);
  CHECK(t.turnUntil([&] { return !t.app->linkStatus().stalled; }));
  CHECK(t.turnUntil([&] { return t.terminal.output().find("<999>") != std::string::npos; }));
  const std::string out = t.terminal.output();
  size_t copies = 0;
  for (size_t at = out.find("\x1b]52;c;"); at != std::string::npos; at = out.find("\x1b]52;c;", at + 1)) copies++;
  CHECK(copies == 1);
  CHECK(out.find("<500>") == std::string::npos);
}

TEST(terminal_worker_shows_a_writers_picture_while_the_application_is_busy) {
  WorkerTerminal t("kitty");
  CHECK(t.ready());
  ImageSlot slot(t.app->root(), 3, 3, 2, 4, t.app->frameRequester());
  slot.setAllowed(true);
  ImageSlotWriter writer = slot.writer();
  t.put("slot");
  CHECK(t.turnUntil([&] { return writer.wanted(); }));
  Picture picture;
  picture.width = picture.height = 8;
  picture.pixels.assign(64, Image::pack(200, 10, 10));
  CHECK(writer.publish(std::move(picture)));
  // This thread turns no loop from here on.
  CHECK(t.terminal.waitFor("a=t,"));
}

TEST(terminal_worker_input_for_a_busy_application_keeps_its_order_and_the_last_motion) {
  WorkerTerminal t;
  CHECK(t.ready());
  const auto typed = Clock::now();
  t.terminal.type("\x1b[<0;5;5M");
  for (int x = 6; x <= 60; x++) t.terminal.type("\x1b[<32;" + std::to_string(x) + ";5M");
  t.terminal.type("\x1b[<0;60;5m");
  t.terminal.type("z");
  std::this_thread::sleep_for(300ms);  // busy
  CHECK(t.turnUntil([&] { return !t.seen.empty() && t.seen.back() == 'z'; }));
  CHECK(t.seen == "[4-59]59z");
  CHECK(t.key_time >= typed && t.key_time < typed + 250ms);
}

TEST(terminal_worker_follows_a_new_size_and_a_new_font) {
  WorkerTerminal t("kitty", true);
  CHECK(t.ready());
  const int height = t.app->display().cell_px_height;
  t.terminal.resize(20, 70);
  kill(getpid(), SIGWINCH);
  CHECK(t.turnUntil([&] { return t.app->rows() == 20 && t.app->cols() == 70; }));
  CHECK(t.terminal.waitFor("\x1b[16t"));
  int told = 0;
  auto changed = t.app->display_changed.connect([&] { told++; });
  t.terminal.type("\x1b[6;" + std::to_string(height * 2) + ";24t");
  CHECK(t.turnUntil([&] { return t.app->display().cell_px_height == height * 2; }));
  CHECK(told == 1);
  t.terminal.type("\x1b[6;" + std::to_string(height * 2) + ";24t");
  t.run(100ms);
  CHECK(told == 1);
}

TEST(terminal_worker_and_its_application_sleep_while_nothing_changes) {
  WorkerTerminal t;
  CHECK(t.ready());
  t.run(500ms);
  const size_t before = t.terminal.output().size();
  CHECK(t.run(500ms) <= 2);
  CHECK(t.terminal.output().size() == before);
}

TEST(terminal_worker_gives_the_modes_back_when_a_program_ends_with_the_output_held) {
  WorkerTerminal t("kitty");
  CHECK(t.ready());
  auto picture = t.app->root().createChild();
  picture->resize(10, 30);
  t.terminal.hold(true);
  fillWithPicture(*picture, 7);
  t.app->present();
  std::this_thread::sleep_for(50ms);
  std::thread later([&] {
    std::this_thread::sleep_for(700ms);
    t.terminal.hold(false);
  });
  picture.reset();
  t.app.reset();
  later.join();
  CHECK(t.terminal.waitFor("\x1b[?1049l"));
  // What was given up left a sequence open, which is ended first.
  const std::string out = t.terminal.output();
  CHECK(out.find("\x18\x1b\\") != std::string::npos && out.find("\x18\x1b\\") < out.rfind("\x1b[?1049l"));
  struct termios modes;
  tcgetattr(t.terminal.slave(), &modes);
  CHECK((modes.c_lflag & ICANON) && (modes.c_lflag & ECHO));
}

TEST(terminal_worker_text_copied_just_before_the_end_reaches_the_terminal) {
  WorkerTerminal t;
  CHECK(t.ready());
  // The worker is inside a frame when the text is copied, and ends with it.
  t.gate->close();
  t.put("other");
  CHECK(t.gate->waitHeld());
  t.session->setClipboardText("bye");
  std::thread later([&] {
    std::this_thread::sleep_for(50ms);
    t.gate->open();
  });
  t.app.reset();
  later.join();
  CHECK(t.terminal.waitFor("\x1b[?1049l"));
  const std::string out = t.terminal.output();
  CHECK(out.find("\x1b]52;c;Ynll\x07") < out.rfind("\x1b[?1049l"));
}

TEST(terminal_worker_a_signal_while_it_writes_restores_the_terminal_last_of_all) {
#if defined(__SANITIZE_THREAD__)
  std::printf("SKIP (ThreadSanitizer defers the signal in the forked child): terminal_worker_a_signal_while_it_writes_restores_the_terminal_last_of_all\n");
  return;
#endif
  for (int round = 0; round < 12; round++) {
    FakeTerminal terminal(readFixture("kitty"));
    terminal.answerFences();
    const pid_t child = fork();
    if (child == 0) {
      SessionOptions options = testOptions(terminal.slave());
      options.may_use_worker = true;
      options.install_signal_handlers = true;
      options.pacer.min_frame_interval = std::chrono::microseconds(0);
      auto session = TerminalSession::open(options);
      if (!session) _exit(2);
      auto app = Application::adopt(std::move(session));
      auto picture = app->root().createChild();
      picture->resize(10, 30);
      picture->move(2, 0);
      for (unsigned i = 1;; i++) {
        fillWithPicture(*picture, i);
        app->present();
        app->settle();
      }
    }
    CHECK(terminal.waitFor("a=t,"));
    usleep(static_cast<useconds_t>(20000 + 3700 * round));
    kill(child, SIGTERM);
    int status = 0;
    waitpid(child, &status, 0);
    CHECK(WIFSIGNALED(status) && WTERMSIG(status) == SIGTERM);
    CHECK(terminal.waitFor("\x1b[?1049l"));
    usleep(20000);
    const std::string out = terminal.output();
    const size_t end = out.rfind("\x18\x1b\\");
    CHECK(end != std::string::npos);
    // Nothing of a frame comes behind it.
    CHECK(out.find("a=t,", end) == std::string::npos && out.find("6n", end) == std::string::npos);
    CHECK(out.rfind("\x1b[?1049l") > end);
    struct termios modes;
    tcgetattr(terminal.slave(), &modes);
    CHECK((modes.c_lflag & ICANON) && (modes.c_lflag & ECHO));
  }
}
