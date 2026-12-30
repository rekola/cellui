#include <cellui/NoScreenBackend.h>

#include <algorithm>
#include <atomic>
#include <csignal>
#include <cerrno>

#ifdef _WIN32
#include <windows.h>
#include <io.h>
#include <condition_variable>
#include <deque>
#include <iostream>
#include <mutex>
#include <thread>
#else
#include <poll.h>
#include <unistd.h>
#endif

namespace cellui {

namespace {

volatile std::sig_atomic_t g_shutdown = 0;
Wakeup * g_wakeup = nullptr;

#ifdef _WIN32

// Ctrl-C, Ctrl-Break, the console closing, logoff and shutdown arrive on a thread of the system's own.
BOOL WINAPI onConsoleControl(DWORD) {
  g_shutdown = 1;
  if (g_wakeup) g_wakeup->signal();
  return TRUE;
}

#else

struct sigaction g_previous[3];
const int kSignals[3] = {SIGINT, SIGTERM, SIGHUP};

void onSignal(int) {
  g_shutdown = 1;
  if (g_wakeup) g_wakeup->signal();
}

#endif

}  // namespace

#ifdef _WIN32

// What the reader thread and the backend share; the thread may outlive the backend (it waits in a read nothing can
// cancel), so it is held by both and the wakeup is only touched under the lock.
struct NoScreenBackend::Channel {
  std::mutex mutex;
  std::deque<std::string> lines;
  bool eof = false;
  Wakeup * wake = nullptr;
};

NoScreenBackend::NoScreenBackend(bool command_channel, int input_fd, bool signals) : command_channel_(command_channel), fd_(input_fd) {
  display_.palette_colours = 1;  // no colour, no pictures, nothing smooth
  input_is_tty_ = command_channel_ && _isatty(0) != 0;
  signals_ = signals;
  if (!signals_) return;
  g_shutdown = 0;
  g_wakeup = &wake_;
  SetConsoleCtrlHandler(onConsoleControl, TRUE);
  if (command_channel_) {
    channel_ = std::make_shared<Channel>();
    channel_->wake = &wake_;
    std::thread([channel = channel_] {
      std::string line;
      while (std::getline(std::cin, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        std::lock_guard<std::mutex> lock(channel->mutex);
        channel->lines.push_back(std::move(line));
        line.clear();
        if (channel->wake) channel->wake->signal();
      }
      std::lock_guard<std::mutex> lock(channel->mutex);
      channel->eof = true;
      if (channel->wake) channel->wake->signal();
    }).detach();
  }
}

NoScreenBackend::~NoScreenBackend() {
  if (signals_) {
    SetConsoleCtrlHandler(onConsoleControl, FALSE);
    g_wakeup = nullptr;
  }
  if (channel_) {
    std::lock_guard<std::mutex> lock(channel_->mutex);
    channel_->wake = nullptr;
  }
}

void NoScreenBackend::requestClose() {
  g_shutdown = 1;
  wake_.signal();
}

std::optional<Backend::TimePoint> NoScreenBackend::prepareWait(std::vector<Wait> & waits) {
  waits.push_back({wake_.waitHandle()});
  return std::nullopt;
}

bool NoScreenBackend::checkWait(std::span<const Wait> waits) { return !waits.empty() && any(waits[0].ready); }

std::vector<BackendEvent> NoScreenBackend::readEvents() {
  std::vector<BackendEvent> events;
  wake_.drain();
  if (g_shutdown) {
    if (!closed_) events.push_back(BackendEvent::makeClose());
    closed_ = true;
    return events;
  }
  if (!channel_ || closed_) return events;
  std::lock_guard<std::mutex> lock(channel_->mutex);
  for (std::string & line : channel_->lines) events.push_back(BackendEvent::makeLine(std::move(line)));
  channel_->lines.clear();
  if (channel_->eof) {
    events.push_back(BackendEvent::makeClose());
    closed_ = true;
  }
  return events;
}

#else

NoScreenBackend::NoScreenBackend(bool command_channel, int input_fd, bool signals) : command_channel_(command_channel), fd_(input_fd) {
  display_.palette_colours = 1;  // no colour, no pictures, nothing smooth
  input_is_tty_ = command_channel_ && isatty(fd_);
  signals_ = signals;
  if (!signals_) return;
  g_shutdown = 0;
  g_wakeup = &wake_;
  struct sigaction action {};
  action.sa_handler = onSignal;
  sigemptyset(&action.sa_mask);
  for (int i = 0; i < 3; i++) sigaction(kSignals[i], &action, &g_previous[i]);
}

NoScreenBackend::~NoScreenBackend() {
  if (signals_) {
    for (int i = 0; i < 3; i++) sigaction(kSignals[i], &g_previous[i], nullptr);
    g_wakeup = nullptr;
  }
}

void NoScreenBackend::requestClose() {
  g_shutdown = 1;
  wake_.signal();
}

std::optional<Backend::TimePoint> NoScreenBackend::prepareWait(std::vector<Wait> & waits) {
  waits.push_back({wake_.waitHandle()});
  // At its end the input is readable for ever.
  if (command_channel_ && !closed_) waits.push_back({fd_});
  return inputDeadline();
}

bool NoScreenBackend::checkWait(std::span<const Wait> waits) {
  const auto due = inputDeadline();
  return std::any_of(waits.begin(), waits.end(), [](const Wait & wait) { return any(wait.ready); }) || (due && std::chrono::steady_clock::now() >= *due);
}

void NoScreenBackend::consume(const char * data, size_t size, std::vector<BackendEvent> & events) {
  pending_.append(data, size);
  size_t start = 0;
  for (size_t at; (at = pending_.find('\n', start)) != std::string::npos; start = at + 1) {
    std::string line = pending_.substr(start, at - start);
    if (!line.empty() && line.back() == '\r') line.pop_back();
    events.push_back(BackendEvent::makeLine(std::move(line)));
  }
  pending_.erase(0, start);
}

void NoScreenBackend::inputEnded(std::vector<BackendEvent> & events) {
  // A last line with no newline still counts.
  if (!pending_.empty()) events.push_back(BackendEvent::makeLine(std::move(pending_)));
  pending_.clear();
}

std::vector<BackendEvent> NoScreenBackend::readEvents() {
  std::vector<BackendEvent> events;
  wake_.drain();
  if (g_shutdown) {
    if (!closed_) events.push_back(BackendEvent::makeClose());
    closed_ = true;
    return events;
  }
  if (!command_channel_ || fd_ < 0 || closed_) return events;
  // poll() may be called for a deadline with nothing to read: only what is ready is read.
  struct pollfd ready {};
  ready.fd = fd_;
  ready.events = POLLIN;
  if (::poll(&ready, 1, 0) > 0) {
    char buffer[4096];
    ssize_t n = ::read(fd_, buffer, sizeof buffer);
    if (n < 0 && errno == EINTR) return events;
    if (n <= 0) {
      // The end of the input, then the program ends.
      inputEnded(events);
      events.push_back(BackendEvent::makeClose());
      closed_ = true;
      return events;
    }
    consume(buffer, static_cast<size_t>(n), events);
  }
  settle(events);
  return events;
}

#endif

}  // namespace cellui
