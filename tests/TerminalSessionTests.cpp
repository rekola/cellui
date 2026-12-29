#include "TestFramework.h"

#include <cellui/SurfacePlane.h>
#include <cellui/term/TerminalSession.h>

#include <atomic>
#include <chrono>
#include <csignal>
#include <fcntl.h>
#include <fstream>
#include <mutex>
#include <poll.h>
#include <sstream>
#include <sys/ioctl.h>
#include <termios.h>
#include <thread>
#include <sys/wait.h>
#include <unistd.h>

using namespace cellui;
using namespace cellui::term;

namespace {

std::string readFixture(const std::string & name) {
  std::ifstream in(std::string(CELLUI_TEST_DIR) + "/fixtures/startup/" + name + ".bin", std::ios::binary);
  std::stringstream s;
  s << in.rdbuf();
  return s.str();
}

// A pseudo-terminal whose far end plays a recorded terminal: it answers the
// start-up queries with that terminal's replies and records the rest.
class FakeTerminal {
 public:
  explicit FakeTerminal(std::string replies) : replies_(std::move(replies)) {
    master_ = posix_openpt(O_RDWR | O_NOCTTY);
    grantpt(master_);
    unlockpt(master_);
    slave_ = ::open(ptsname(master_), O_RDWR | O_NOCTTY);
    struct winsize ws = {30, 100, 1000, 600};
    ioctl(master_, TIOCSWINSZ, &ws);
    reader_ = std::thread([this] { run(); });
  }
  ~FakeTerminal() {
    stop_ = true;
    reader_.join();
    ::close(slave_);
    ::close(master_);
  }
  int slave() const { return slave_; }
  void type(const std::string & bytes) {
    ssize_t n = ::write(master_, bytes.data(), bytes.size());
    (void)n;
  }
  std::string output() {
    std::lock_guard<std::mutex> lock(mutex_);
    return output_;
  }
  // Waits until the output contains `s`, up to a second.
  bool waitFor(const std::string & s) {
    for (int i = 0; i < 100; i++) {
      if (output().find(s) != std::string::npos) return true;
      usleep(10000);
    }
    return false;
  }

 private:
  void run() {
    bool answered = false;
    char buf[4096];
    while (!stop_) {
      struct pollfd p = {master_, POLLIN, 0};
      if (::poll(&p, 1, 10) <= 0) continue;
      ssize_t n = ::read(master_, buf, sizeof buf);
      if (n <= 0) continue;
      bool sentinel;
      {
        std::lock_guard<std::mutex> lock(mutex_);
        output_.append(buf, static_cast<size_t>(n));
        sentinel = output_.find("\x1b[c") != std::string::npos;
      }
      if (sentinel && !answered) {
        answered = true;
        type(replies_);
      }
    }
  }

  std::string replies_;
  int master_ = -1, slave_ = -1;
  std::thread reader_;
  std::atomic<bool> stop_{false};
  std::mutex mutex_;
  std::string output_;
};

SessionOptions testOptions(int fd) {
  SessionOptions o;
  o.fd = fd;
  o.install_signal_handlers = false;
  o.env = Environment();
  o.env.term = "xterm-256color";
  return o;
}

std::vector<TermEvent> pollFor(TerminalSession & s, size_t count) {
  std::vector<TermEvent> got;
  for (int i = 0; i < 100 && got.size() < count; i++) {
    std::vector<Wait> waits;
    s.prepareWait(waits);
    struct pollfd p = {waits[0].handle, POLLIN, 0};
    ::poll(&p, 1, 10);
    for (auto & e : s.pollTerm()) got.push_back(e);
  }
  return got;
}

}  // namespace

TEST(session_negotiates_draws_reads_and_restores) {
  FakeTerminal term(readFixture("kitty"));
  struct termios before;
  tcgetattr(term.slave(), &before);
  std::string error;
  auto session = TerminalSession::open(testOptions(term.slave()), &error);
  CHECK(session != nullptr);
  if (!session) return;
  CHECK(session->capabilities().answered);
  CHECK(session->capabilities().terminal == "kitty");
  CHECK(session->rows() == 30 && session->cols() == 100);
  CHECK(session->capabilities().display.cell_px_height == 20);
  CHECK(term.waitFor("\x1b[?2004h"));
  std::string out = term.output();
  CHECK(out.compare(0, 8, "\x1b[?1049h") == 0);

  struct termios during;
  tcgetattr(term.slave(), &during);
  CHECK(!(during.c_lflag & ICANON) && !(during.c_lflag & ECHO) && !(during.c_lflag & ISIG) && !(during.c_iflag & IXON));

  // The recording ends with a key typed after the replies.
  term.type("\x1b[97;5u");
  auto events = pollFor(*session, 2);
  CHECK(events.size() == 2);
  if (events.size() == 2) {
    CHECK(describe(events[0]) == "n");
    CHECK(describe(events[1]) == "Ctrl+A press");
  }

  CellBuffer frame(30, 100);
  frame.write(0, 0, "hello", {});
  session->present(frame);
  CHECK(term.waitFor("hello"));

  std::string restore = session->restoreSequence();
  CHECK(restore.find("\x1b[<u") < restore.find("\x1b[?1049l"));
  session->close();
  CHECK(term.waitFor("\x1b[?1049l"));
  struct termios after;
  tcgetattr(term.slave(), &after);
  CHECK(after.c_lflag == before.c_lflag && after.c_iflag == before.c_iflag);
}

TEST(session_asks_the_terminal_to_copy_text_with_osc_52) {
  FakeTerminal term(readFixture("kitty"));
  std::string error;
  auto session = TerminalSession::open(testOptions(term.slave()), &error);
  CHECK(session != nullptr);
  if (!session) return;
  // Every padding case of base64: one, two and three bytes.
  session->setClipboardText("a");
  CHECK(term.waitFor("\x1b]52;c;YQ==\x07"));
  session->setClipboardText("ab");
  CHECK(term.waitFor("\x1b]52;c;YWI=\x07"));
  session->setClipboardText("abc\n");
  CHECK(term.waitFor("\x1b]52;c;YWJjCg==\x07"));
  session->close();
}

TEST(session_does_not_wait_for_a_silent_terminal_past_the_deadline) {
  FakeTerminal term("");
  auto start = std::chrono::steady_clock::now();
  auto session = TerminalSession::open(testOptions(term.slave()));
  auto waited = std::chrono::steady_clock::now() - start;
  CHECK(session != nullptr);
  if (!session) return;
  CHECK(!session->capabilities().answered);
  CHECK(waited < std::chrono::milliseconds(1500));
  CHECK(session->restoreSequence().find("\x1b[>4m") != std::string::npos);
}

TEST(session_refuses_what_is_not_a_terminal) {
  int fds[2];
  CHECK(pipe(fds) == 0);
  std::string error;
  CHECK(TerminalSession::open(testOptions(fds[0]), &error) == nullptr);
  CHECK(!error.empty());
  ::close(fds[0]);
  ::close(fds[1]);
  SessionOptions dumb = testOptions(-1);
  dumb.env.term = "dumb";
  CHECK(TerminalSession::open(dumb) == nullptr);
}

TEST(session_takes_part_in_its_loop_and_a_wake_or_a_key_ends_the_wait) {
  FakeTerminal term(readFixture("minimal"));
  auto session = TerminalSession::open(testOptions(term.slave()));
  CHECK(session != nullptr);
  if (!session) return;
  std::vector<int> keys;
  session->setEventHandler([&](const BackendEvent & e) {
    if (e.type == BackendEvent::Type::INPUT) keys.push_back(e.input.getId());
  });
  EventLoop & loop = session->eventLoop();
  while (loop.iterate(false)) { }
  keys.clear();  // the recording ends with the key typed to stop it
  session->wake();
  CHECK(loop.iterate(true));
  CHECK(!loop.iterate(false));
  term.type("k");
  for (int turn = 0; turn < 10 && keys.empty(); turn++) loop.iterate(true);
  CHECK(keys == std::vector<int>{ 'k' });
  // A byte that may be the start of a sequence is settled by the clock, with nothing more to read.
  term.type("\x1b");
  for (int turn = 0; turn < 10 && keys.size() < 2; turn++) loop.iterate(true);
  CHECK(keys.size() == 2);
}

TEST(session_sleeps_when_idle_on_the_terminal_it_opened_itself) {
  FakeTerminal term(readFixture("xterm"));
  pid_t child = fork();
  if (child == 0) {
    // The pty is the child's controlling terminal and its standard input, as under a shell.
    if (setsid() < 0 || ioctl(term.slave(), TIOCSCTTY, 0) != 0 || dup2(term.slave(), 0) < 0) _exit(2);
    auto session = TerminalSession::open(testOptions(-1));
    if (!session) _exit(3);
    session->setEventHandler([](const BackendEvent &) { });
    EventLoop & loop = session->eventLoop();
    for (int turn = 0; turn < 100 && loop.iterate(false); turn++) { }
    loop.setBefore([] { return 200; });
    const auto start = std::chrono::steady_clock::now();
    loop.iterate(true);
    const bool slept = std::chrono::steady_clock::now() - start >= std::chrono::milliseconds(150);
    session.reset();
    _exit(slept ? 0 : 4);
  }
  int status = 0;
  waitpid(child, &status, 0);
  CHECK(WIFEXITED(status));
  CHECK(WEXITSTATUS(status) == 0);
}

TEST(session_restores_the_terminal_when_killed) {
#if defined(__SANITIZE_THREAD__)
  // The forked child raises SIGTERM and ThreadSanitizer defers the signal's handler past the child's _exit(3); the
  // session is not at fault, and the test passes in every other configuration.
  std::printf("SKIP (ThreadSanitizer defers the signal in the forked child): session_restores_the_terminal_when_killed\n");
  return;
#endif
  FakeTerminal term(readFixture("xterm"));
  pid_t child = fork();
  if (child == 0) {
    SessionOptions o = testOptions(term.slave());
    o.install_signal_handlers = true;
    auto session = TerminalSession::open(o);
    if (!session) _exit(2);
    raise(SIGTERM);
    _exit(3);
  }
  int status = 0;
  waitpid(child, &status, 0);
  CHECK(WIFSIGNALED(status) && WTERMSIG(status) == SIGTERM);
  CHECK(term.waitFor("\x1b[?1049l"));
  std::string out = term.output();
  CHECK(out.find("\x1b[?2004l") != std::string::npos && out.find("\x1b[>4m") != std::string::npos);
  struct termios t;
  tcgetattr(term.slave(), &t);
  CHECK((t.c_lflag & ICANON) && (t.c_lflag & ECHO));
}

namespace {

// Shows one picture through `session` and returns the ids the terminal was sent.
void showPicture(TerminalSession & session) {
  StyleProvider styles;
  CellBuffer frame(30, 100);
  SurfacePlane root(frame, styles);
  const auto & d = session.capabilities().display;
  root.setCellPixelSize(d.cell_px_height, d.cell_px_width);
  auto chart = root.createChild();
  chart->resize(2, 3);
  chart->drawImage(std::vector<uint32_t>(6 * 12, Image::pack(10, 20, 30)), 6, 12);
  root.refresh();
  session.present(frame, {}, root.images());
}

size_t countOf(const std::string & s, const std::string & part) {
  size_t n = 0;
  for (size_t at = s.find(part); at != std::string::npos; at = s.find(part, at + 1)) n++;
  return n;
}

}  // namespace

TEST(session_deletes_the_images_it_sent_by_id_when_it_closes_and_never_all) {
  FakeTerminal term(readFixture("kitty"));
  auto session = TerminalSession::open(testOptions(term.slave()));
  CHECK(session != nullptr);
  if (!session) return;
  CHECK(session->capabilities().pixels == PixelProtocol::KITTY);
  showPicture(*session);
  CHECK(term.waitFor("a=t,"));
  session->close();
  CHECK(term.waitFor("\x1b[?1049l"));
  std::string out = term.output();
  // The picture's data and placements are deleted, ahead of leaving the screen, and no delete-all is sent.
  size_t del = out.find("a=d,d=I,i=1,q=1");
  CHECK(del != std::string::npos && del < out.rfind("\x1b[?1049l"));
  CHECK(out.find("a=d,q=1") == std::string::npos && out.find("d=A") == std::string::npos && out.find("d=a") == std::string::npos);
  CHECK(countOf(out, "a=d,d=I,i=1,") == 1);
}

TEST(session_in_tmux_sends_no_kitty_graphics_and_clears_its_pictures_on_close) {
  // A terminal that answers the kitty query (it would not under tmux) and Sixel; tmux still gets Sixel.
  std::string replies = readFixture("xterm");
  replies.insert(replies.rfind("\x1b[?"), "\x1b_Gi=31;OK\x1b\\");
  FakeTerminal term(replies);
  SessionOptions o = testOptions(term.slave());
  o.env.tmux = true;
  auto session = TerminalSession::open(o);
  CHECK(session != nullptr);
  if (!session) return;
  CHECK(session->capabilities().pixels == PixelProtocol::SIXEL);
  showPicture(*session);
  CHECK(term.waitFor("\x1bP0;"));
  session->close();
  CHECK(term.waitFor("\x1b[?1049l"));
  std::string out = term.output();
  CHECK(out.find("\x1b_G") == std::string::npos);
  // The Sixel picture is wiped with the alternate screen.
  CHECK(out.rfind("\x1b[2J") != std::string::npos && out.rfind("\x1b[2J") < out.rfind("\x1b[?1049l"));
}

TEST(session_in_tmux_without_sixel_has_no_pictures_and_writes_none) {
  FakeTerminal term(readFixture("kitty"));
  SessionOptions o = testOptions(term.slave());
  o.env.term = "screen-256color";
  auto session = TerminalSession::open(o);
  CHECK(session != nullptr);
  if (!session) return;
  CHECK(session->capabilities().pixels == PixelProtocol::NONE && !session->capabilities().display.pictures);
  showPicture(*session);
  session->close();
  CHECK(term.waitFor("\x1b[?1049l"));
  std::string out = term.output();
  CHECK(out.find("\x1b_G") == std::string::npos && out.find("\x1bP0;") == std::string::npos);
}
