#pragma once

#include <cellui/term/TerminalSession.h>

#include <atomic>
#include <fcntl.h>
#include <fstream>
#include <mutex>
#include <poll.h>
#include <sstream>
#include <string>
#include <sys/ioctl.h>
#include <termios.h>
#include <thread>
#include <unistd.h>

namespace cellui::test {

inline std::string readFixture(const std::string & name) {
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
  // It reads nothing while held, as one on a link that is stuck.
  void hold(bool on) { held_ = on; }
  // It answers cursor position queries, those after the start-up's.
  void answerFences() { fences_ = true; }
  void resize(int rows, int cols) {
    struct winsize ws = {static_cast<unsigned short>(rows), static_cast<unsigned short>(cols), 0, 0};
    ioctl(master_, TIOCSWINSZ, &ws);
  }
  void type(const std::string & bytes) {
    ssize_t n = ::write(master_, bytes.data(), bytes.size());
    (void)n;
  }
  std::string output() {
    std::lock_guard<std::mutex> lock(mutex_);
    return output_;
  }
  // Waits until the output contains `s`, up to ten seconds.
  bool waitFor(const std::string & s) {
    for (int i = 0; i < 1000; i++) {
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
      if (held_) {
        usleep(1000);
        continue;
      }
      struct pollfd p = {master_, POLLIN, 0};
      if (::poll(&p, 1, 10) <= 0) continue;
      ssize_t n = ::read(master_, buf, sizeof buf);
      if (n <= 0) continue;
      bool sentinel;
      std::string answers;
      {
        std::lock_guard<std::mutex> lock(mutex_);
        output_.append(buf, static_cast<size_t>(n));
        sentinel = answered || output_.find("\x1b[c") != std::string::npos;
        // Both kinds, in order.
        for (size_t at; answered && fences_ && (at = output_.find("6n", fences_from_)) != std::string::npos;) {
          fences_from_ = at + 2;
          if (at < 3) continue;
          if (output_.compare(at - 2, 2, "\x1b[") == 0) answers += "\x1b[30;1R";
          else if (output_.compare(at - 3, 3, "\x1b[?") == 0) answers += "\x1b[?30;1R";
        }
      }
      if (sentinel && !answered) {
        answered = true;
        fences_from_ = output_.size();
        type(replies_);
      }
      if (!answers.empty()) type(answers);
    }
  }

  std::string replies_;
  int master_ = -1, slave_ = -1;
  std::thread reader_;
  std::atomic<bool> stop_{false}, held_{false}, fences_{false};
  size_t fences_from_ = 0;
  std::mutex mutex_;
  std::string output_;
};

inline term::SessionOptions testOptions(int fd) {
  term::SessionOptions o;
  o.fd = fd;
  o.install_signal_handlers = false;
  o.env = term::Environment();
  o.env.term = "xterm-256color";
  return o;
}

}  // namespace cellui::test
