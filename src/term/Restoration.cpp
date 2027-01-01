#include "Restoration.h"

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <csignal>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <poll.h>
#include <pthread.h>
#include <unistd.h>

namespace cellui::term::restoration {

namespace {

// What a signal handler needs, kept where it can reach it without locks.
struct Global {
  std::atomic<bool> active{false};
  int fd = -1;
  int wake_fd = -1;
  bool handlers = false;
  struct termios saved;
  char sequence[1024];
  std::atomic<size_t> sequence_size{0};
  // The session's kitty image ids, deleted ahead of the restoration.
  std::atomic<const KittyImageRegistry *> images{nullptr};
  std::atomic<bool> resized{false};
  std::atomic<bool> continued{false};
  // The writer's flag is its thread's mark, so that a handler on that same thread does not wait for it.
  std::atomic<const char *> writer{nullptr};
  std::atomic<bool> restoring{false};
};
Global g;

static_assert(std::atomic<const char *>::is_always_lock_free && std::atomic<bool>::is_always_lock_free);

const int kFatalSignals[] = {SIGSEGV, SIGBUS, SIGFPE, SIGILL, SIGABRT};
const int kTerminationSignals[] = {SIGINT, SIGTERM, SIGHUP, SIGQUIT};
struct sigaction g_previous[NSIG];

// CAN and ST end a sequence that was left open: a write may have handed over only a part of one.
constexpr char kEndSequence[] = "\x18\x1b\\";

const char * threadMark() {
  static thread_local char mark;
  return &mark;
}

// Async-signal-safe. A terminal that takes nothing is given half a second in all.
void writeAll(const char * bytes, size_t size, int & patience_ms) {
  size_t done = 0;
  while (done < size) {
    const ssize_t n = ::write(g.fd, bytes + done, size - done);
    if (n > 0) {
      done += static_cast<size_t>(n);
      continue;
    }
    if (n < 0 && errno == EINTR) continue;
    if (n == 0 || errno != EAGAIN || patience_ms <= 0) return;
    constexpr int kSlice = 20;
    struct pollfd p = {g.fd, POLLOUT, 0};
    if (::poll(&p, 1, kSlice) <= 0) patience_ms -= kSlice;
  }
}

void notify(char what) {
  const int saved_errno = errno;
  if (g.wake_fd >= 0) {
    const ssize_t n = ::write(g.wake_fd, &what, 1);
    (void)n;
  }
  errno = saved_errno;
}

void onResize(int) {
  g.resized = true;
  notify('r');
}

void onContinue(int) {
  g.continued = true;
  notify('c');
}

void onFatal(int sig) {
  now();
  sigaction(sig, &g_previous[sig], nullptr);
  raise(sig);
}

void onTermination(int sig) {
  const struct sigaction & prev = g_previous[sig];
  const bool handled = (prev.sa_flags & SA_SIGINFO) ? prev.sa_sigaction != nullptr
                                                    : prev.sa_handler != SIG_DFL && prev.sa_handler != SIG_IGN;
  if (handled) {
    // The program ends the session itself.
    if (prev.sa_flags & SA_SIGINFO) prev.sa_sigaction(sig, nullptr, nullptr);
    else prev.sa_handler(sig);
    return;
  }
  onFatal(sig);
}

void install(int sig, void (*handler)(int), bool reset) {
  struct sigaction sa;
  std::memset(&sa, 0, sizeof sa);
  sa.sa_handler = handler;
  sigemptyset(&sa.sa_mask);
  sa.sa_flags = reset ? static_cast<int>(SA_RESETHAND) : SA_RESTART;
  sigaction(sig, &sa, &g_previous[sig]);
}

void uninstall(int sig) { sigaction(sig, &g_previous[sig], nullptr); }

class TerminationBlocked {
 public:
  TerminationBlocked() {
    sigset_t set;
    sigemptyset(&set);
    // Parenthesised to call the function: where sigaddset is a macro (macOS) it
    // does int arithmetic on an unsigned sigset_t.
    for (int s : kTerminationSignals) (sigaddset)(&set, s);
    pthread_sigmask(SIG_BLOCK, &set, &before_);
  }
  ~TerminationBlocked() { pthread_sigmask(SIG_SETMASK, &before_, nullptr); }

 private:
  sigset_t before_;
};

}  // namespace

bool active() { return g.active; }

void begin(int fd, int wake_fd, const termios & saved, const KittyImageRegistry * images, bool signal_handlers) {
  g.fd = fd;
  g.wake_fd = wake_fd;
  g.saved = saved;
  g.handlers = signal_handlers;
  g.resized = g.continued = false;
  g.sequence_size = 0;
  g.images = images;
  g.restoring = false;
  g.active = true;
  if (!signal_handlers) return;
  install(SIGWINCH, onResize, false);
  install(SIGCONT, onContinue, false);
  for (int s : kFatalSignals) install(s, onFatal, true);
  for (int s : kTerminationSignals) install(s, onTermination, true);
  static bool registered = false;
  if (!registered) {
    std::atexit([] { now(); });
    registered = true;
  }
}

void setSequence(const std::string & sequence) {
  const size_t n = std::min(sequence.size(), sizeof g.sequence);
  std::memcpy(g.sequence, sequence.data(), n);
  g.sequence_size = n;
}

bool end() {
  if (g.handlers) {
    uninstall(SIGWINCH);
    uninstall(SIGCONT);
    for (int s : kFatalSignals) uninstall(s);
    for (int s : kTerminationSignals) uninstall(s);
  }
  g.handlers = false;
  const bool first = g.active.exchange(false);
  g.images = nullptr;
  g.wake_fd = -1;
  return first;
}

void restoreModes(int fd) { tcsetattr(fd, TCSAFLUSH, &g.saved); }

void now() noexcept {
  if (!g.active.exchange(false)) return;
  const int saved_errno = errno;
  g.restoring = true;
  // At most a tenth of a second: a write to a non-blocking descriptor is over long before.
  for (int i = 0; i < 100; i++) {
    const char * writer = g.writer;
    if (!writer || writer == threadMark()) break;
    const struct timespec ms = {0, 1000000};
    nanosleep(&ms, nullptr);
  }
  int patience_ms = 500;
  writeAll(kEndSequence, sizeof kEndSequence - 1, patience_ms);
  if (const KittyImageRegistry * images = g.images.exchange(nullptr)) {
    char buf[2048];
    size_t from = 0;
    while (from < KittyImageRegistry::kCapacity) {
      const size_t n = images->formatCleanup(buf, sizeof buf, from);
      if (n > 0) writeAll(buf, n, patience_ms);
    }
  }
  writeAll(g.sequence, g.sequence_size, patience_ms);
  tcsetattr(g.fd, TCSAFLUSH, &g.saved);
  errno = saved_errno;
}

bool takeResized() { return g.resized.exchange(false); }
bool takeContinued() { return g.continued.exchange(false); }

ssize_t write(int fd, const char * bytes, size_t size) {
  const TerminationBlocked blocked;
  // First the mark, then the look: a handler does the two the other way round, so one of them sees the other.
  g.writer = threadMark();
  ssize_t n = -1;
  int error = EIO;
  if (!g.restoring || fd != g.fd) {
    n = ::write(fd, bytes, size);
    error = errno;
  }
  g.writer = nullptr;
  errno = error;
  return n;
}

void writeBlocking(int fd, const std::string & bytes, bool cut) {
  if (fd < 0) return;
  const std::string all = cut ? kEndSequence + bytes : bytes;
  size_t done = 0;
  while (done < all.size()) {
    const ssize_t n = write(fd, all.data() + done, all.size() - done);
    if (n > 0) {
      done += static_cast<size_t>(n);
    } else if (n < 0 && (errno == EAGAIN || errno == EINTR)) {
      struct pollfd p = {fd, POLLOUT, 0};
      ::poll(&p, 1, 100);
    } else {
      return;  // the terminal is gone
    }
  }
}

}  // namespace cellui::term::restoration
