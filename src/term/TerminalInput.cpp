#include "TerminalInput.h"

#include "Restoration.h"
#include "TerminalOutput.h"

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <fcntl.h>
#include <poll.h>
#include <sys/ioctl.h>
#include <tuple>
#include <unistd.h>

namespace cellui::term {

bool TerminalInput::open(int fd, bool line_signals) {
  int fds[2];
  if (pipe(fds) != 0) return false;
  fd_ = fd;
  line_signals_ = line_signals;
  wake_read_ = fds[0];
  wake_write_ = fds[1];
  for (int end : fds) {
    fcntl(end, F_SETFL, fcntl(end, F_GETFL) | O_NONBLOCK);
    fcntl(end, F_SETFD, FD_CLOEXEC);
  }
  return true;
}

void TerminalInput::close() {
  stop();
  if (wake_read_ >= 0) ::close(wake_read_);
  if (wake_write_ >= 0) ::close(wake_write_);
  fd_ = wake_read_ = wake_write_ = -1;
}

// cbreak, plus what an Emacs-style key map needs: Ctrl-S/Q (flow
// control), Ctrl-V/O (the line discipline's own) and, unless kept,
// Ctrl-C/Z/\ as keys rather than signals.
bool TerminalInput::setRaw() const {
  struct termios t;
  if (tcgetattr(fd_, &t) != 0) return false;
  t.c_lflag &= ~static_cast<tcflag_t>(ICANON | ECHO | IEXTEN);
  if (!line_signals_) t.c_lflag &= ~static_cast<tcflag_t>(ISIG);
  t.c_iflag &= ~static_cast<tcflag_t>(ICRNL | IXON);
  t.c_cc[VMIN] = 1;
  t.c_cc[VTIME] = 0;
  return tcsetattr(fd_, TCSANOW, &t) == 0;
}

std::optional<std::pair<int, int>> TerminalInput::readSize(DisplayInfo & display) const {
  struct winsize ws;
  if (ioctl(fd_, TIOCGWINSZ, &ws) != 0 || ws.ws_row == 0 || ws.ws_col == 0) return std::nullopt;
  if (ws.ws_ypixel > 0 && ws.ws_xpixel > 0 && display.cell_px_height == 0) {
    display.cell_px_height = ws.ws_ypixel / ws.ws_row;
    display.cell_px_width = ws.ws_xpixel / ws.ws_col;
  }
  return std::pair<int, int>(ws.ws_row, ws.ws_col);
}

void TerminalInput::setDisplay(const Capabilities & caps, bool mouse) {
  pixel_mouse_ = mouse && caps.pixel_mouse;
  parser_.setPixelMouse(mouse && pixelMouse(caps), caps.display.cell_px_height, caps.display.cell_px_width);
}

InputRead TerminalInput::collect() {
  InputRead out;
  char buf[4096];
  while (::read(wake_read_, buf, sizeof buf) > 0) { }
  const auto now = std::chrono::steady_clock::now();
  if (restoration::takeContinued()) {
    setRaw();
    out.resumed = true;
  }
  if (restoration::takeResized() || out.resumed) {
    DisplayInfo ignored;
    if (const auto size = readSize(ignored)) {
      TermEvent e;
      e.type = TermEvent::Type::RESIZE;
      e.at = now;
      std::tie(e.rows, e.cols) = *size;
      parser_.setScreenSize(e.rows, e.cols);
      out.events.push_back(std::move(e));
    }
  }
  while (!ended_) {
    const ssize_t n = ::read(fd_, buf, sizeof buf);
    if (n > 0) {
      parser_.feed(buf, static_cast<size_t>(n), std::chrono::steady_clock::now());
      continue;
    }
    if (n < 0 && errno == EINTR) continue;
    if (n < 0 && errno == EAGAIN) break;
    parser_.finish();  // end of input or hang-up
    ended_ = true;
  }
  parser_.expire(std::chrono::steady_clock::now());
  while (parser_.hasEvents()) {
    TermEvent e = parser_.pop();
    DisplayInfo display;
    if (e.type == TermEvent::Type::REPLY && setCellSize(display, e)) {
      parser_.setPixelMouse(pixel_mouse_, display.cell_px_height, display.cell_px_width);
    }
    out.events.push_back(std::move(e));
  }
  return out;
}

void TerminalInput::wake() {
  const char c = 'w';
  const ssize_t n = ::write(wake_write_, &c, 1);
  (void)n;
}

void TerminalInput::start(std::function<void(InputRead &&)> deliver) {
  stopping_ = false;
  thread_ = std::thread([this, deliver = std::move(deliver)] { run(deliver); });
}

void TerminalInput::stop() {
  if (!thread_.joinable()) return;
  stopping_ = true;
  wake();
  thread_.join();
}

void TerminalInput::run(const std::function<void(InputRead &&)> & deliver) {
  while (!stopping_) {
    InputRead collected = collect();
    if (!collected.events.empty() || collected.resumed) deliver(std::move(collected));
    int timeout = -1;
    if (const auto due = deadline()) {
      const auto left = std::chrono::ceil<std::chrono::milliseconds>(*due - InputParser::Clock::now());
      timeout = static_cast<int>(std::max<int64_t>(left.count(), 0));
    }
    // A terminal that has gone is readable for ever, and says nothing more.
    struct pollfd p[] = {{wake_read_, POLLIN, 0}, {fd_, POLLIN, 0}};
    ::poll(p, ended_ ? 1 : 2, timeout);
  }
}

}  // namespace cellui::term
