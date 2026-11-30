#include <cellui/NoScreenBackend.h>

#include <atomic>
#include <csignal>
#include <cerrno>
#include <unistd.h>

namespace cellui {

namespace {

volatile std::sig_atomic_t g_shutdown = 0;
Wakeup * g_wakeup = nullptr;
std::atomic<bool> g_alive{false};
struct sigaction g_previous[3];
const int kSignals[3] = {SIGINT, SIGTERM, SIGHUP};

void onSignal(int) {
  g_shutdown = 1;
  if (g_wakeup) g_wakeup->signal();
}

}  // namespace

NoScreenBackend::NoScreenBackend(bool command_channel, int input_fd) : command_channel_(command_channel), fd_(input_fd) {
  display_.palette_colours = 1;  // no colour, no pictures, nothing smooth
  input_is_tty_ = command_channel_ && isatty(fd_);
  g_shutdown = 0;
  g_wakeup = &wake_;
  g_alive = true;
  struct sigaction action {};
  action.sa_handler = onSignal;
  sigemptyset(&action.sa_mask);
  for (int i = 0; i < 3; i++) sigaction(kSignals[i], &action, &g_previous[i]);
}

NoScreenBackend::~NoScreenBackend() {
  for (int i = 0; i < 3; i++) sigaction(kSignals[i], &g_previous[i], nullptr);
  g_wakeup = nullptr;
  g_alive = false;
}

void NoScreenBackend::requestClose() {
  g_shutdown = 1;
  wake_.signal();
}

std::vector<BackendEvent> NoScreenBackend::poll() {
  std::vector<BackendEvent> events;
  wake_.drain();
  if (g_shutdown) {
    if (!closed_) events.push_back(BackendEvent::makeClose());
    closed_ = true;
    return events;
  }
  if (!command_channel_ || fd_ < 0 || closed_) return events;
  // Only what is ready is read: a terminal in cooked mode gives one line at a time, a pipe whatever it holds.
  char buffer[4096];
  ssize_t n = ::read(fd_, buffer, sizeof buffer);
  if (n < 0 && errno == EINTR) return events;
  if (n <= 0) {
    // The end of the input: a last line with no newline still counts, then the program ends.
    if (!pending_.empty()) events.push_back(BackendEvent::makeLine(std::move(pending_)));
    pending_.clear();
    events.push_back(BackendEvent::makeClose());
    closed_ = true;
    return events;
  }
  pending_.append(buffer, static_cast<size_t>(n));
  size_t start = 0;
  for (size_t at; (at = pending_.find('\n', start)) != std::string::npos; start = at + 1) {
    std::string line = pending_.substr(start, at - start);
    if (!line.empty() && line.back() == '\r') line.pop_back();
    events.push_back(BackendEvent::makeLine(std::move(line)));
  }
  pending_.erase(0, start);
  return events;
}

}  // namespace cellui
