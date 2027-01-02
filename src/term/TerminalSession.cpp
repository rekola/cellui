#include "Restoration.h"
#include "TerminalInput.h"
#include "TerminalOutput.h"

#include <cellui/term/CellCharts.h>
#include <cellui/term/CellGraphics.h>
#include <cellui/term/Discovery.h>
#include <cellui/term/TerminalSession.h>

#include <algorithm>
#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <poll.h>
#include <string_view>
#include <sys/ioctl.h>
#include <termios.h>
#include <tuple>
#include <unistd.h>
#include <utility>

#ifdef __linux__
#include <linux/kd.h>
#endif

namespace cellui::term {

std::unique_ptr<Charts> TerminalSession::createCharts() const { return terminalCharts(caps_.sextants, caps_.octants); }
CellGraphicsRenderer TerminalSession::createCellGraphicsRenderer() const { return cellGraphicsRenderer(caps_.sextants); }

namespace {

int openControllingTerminal() {
  constexpr int flags = O_RDWR | O_NOCTTY | O_CLOEXEC;
#ifdef __APPLE__
  // poll() refuses /dev/tty there, and a loop would never sleep: the terminal is opened by its own name. Only the controlling
  // terminal tells its foreground process group.
  for (int fd : { STDIN_FILENO, STDOUT_FILENO, STDERR_FILENO }) {
    char name[1024];
    if (tcgetpgrp(fd) < 0 || ttyname_r(fd, name, sizeof name) != 0) continue;
    if (int own = ::open(name, flags); own >= 0) return own;
  }
#endif
  return ::open("/dev/tty", flags);
}

// The pointer moving with the same buttons and modifiers: only where it got to matters.
bool continuesMotion(const TermEvent & last, const TermEvent & next) {
  const auto moves = [](const TermEvent & e) {
    return e.type == TermEvent::Type::MOUSE && (e.kind == TermEvent::Kind::MOVE || e.kind == TermEvent::Kind::DRAG);
  };
  return moves(last) && moves(next) && last.kind == next.kind && last.key == next.key && last.mods == next.mods;
}

}  // namespace

// The worker's loop: it ends its wait for the output's deadlines and for room in the descriptor.
class TerminalSession::OutputSource final : public EventSource {
 public:
  explicit OutputSource(TerminalSession & session) : session_(session) { }
  std::optional<TimePoint> prepare(std::vector<Wait> & waits) override {
    if (!session_.output_->empty()) waits.push_back({session_.fd_, Ready::WRITE});
    return session_.output_->deadline();
  }
  bool check(std::span<const Wait>) override { return false; }
  void dispatch() override { }

 private:
  TerminalSession & session_;
};

TerminalSession::TerminalSession() : modes_(std::make_unique<PointerModes>()), news_(std::make_unique<OutputNews>()) { }

std::unique_ptr<TerminalSession> TerminalSession::open(SessionOptions options, std::string * error) {
  std::unique_ptr<TerminalSession> session(new TerminalSession());
  if (!session->start(options, error)) return nullptr;
  if (!session->on_worker_) session->frames_hook_ = session->loop_.onFrame([s = session.get()] {
    if (s->open_) s->output_->pump();
  });
  return session;
}

bool TerminalSession::start(SessionOptions & options, std::string * error) {
  auto fail = [&](const std::string & why) {
    if (error) *error = why;
    input_.reset();
    if (own_fd_ && fd_ >= 0) ::close(fd_);
    fd_ = -1;
    return false;
  };
  if (restoration::active()) return fail("a terminal session is already open");
  const std::string & term = options.env.term;
  if (term == "dumb") return fail("TERM=dumb cannot address the cursor");
  if (options.fd >= 0) {
    fd_ = options.fd;
  } else {
    fd_ = openControllingTerminal();
    own_fd_ = true;
    if (fd_ < 0) return fail(std::string("no terminal: ") + std::strerror(errno));
  }
  if (!isatty(fd_)) return fail("not a terminal");
#ifdef KDGETMODE
  int kd_mode = 0;
  if (ioctl(fd_, KDGETMODE, &kd_mode) == 0) options.env.linux_console = true;
#endif
  struct termios saved;
  if (tcgetattr(fd_, &saved) != 0) return fail(std::string("tcgetattr: ") + std::strerror(errno));
  input_ = std::make_unique<TerminalInput>();
  if (!input_->open(fd_, options.line_signals)) return fail(std::string("pipe: ") + std::strerror(errno));
  if (const int flags = fcntl(fd_, F_GETFL); flags >= 0) fcntl(fd_, F_SETFL, flags | O_NONBLOCK);
  input_->parser().setGrace(options.grace);
  mouse_ = options.mouse;
  in_present_ = options.in_present;
  const char * worker = std::getenv("CELLUI_TERMINAL_WORKER");
  on_worker_ = options.may_use_worker && !(worker && std::string_view(worker) == "0");
  if (!input_->setRaw()) return fail(std::string("tcsetattr: ") + std::strerror(errno));

  restoration::begin(fd_, input_->wakeWriteHandle(), saved, kitty_ids_.get(), options.install_signal_handlers);
  open_ = true;
  if (const auto size = input_->readSize(caps_.display)) {
    std::tie(rows_, cols_) = *size;
    size_known_ = true;
  }
  input_->parser().setScreenSize(rows_, cols_);
  negotiate(options.env);
  output_ = std::make_unique<TerminalOutput>(fd_, options, caps_, input_->parser(), kitty_ids_);
  caps_.display.precise_mouse = mouse_ && pixelMouse(caps_);
  restoration::writeBlocking(fd_, output_->setup());
  output_->redraw();
  makeRestoration();
  return true;
}

void TerminalSession::negotiate(const Environment & env) {
  InputParser & parser = input_->parser();
  Discovery discovery(env);
  // The alternate screen first, so whatever a terminal fails to consume
  // lands there.
  parser.expectCursorReport();
  for (int i = 0; i < discovery.decCursorReports(); i++) parser.expectDecCursorReport();
  restoration::writeBlocking(fd_, "\x1b[?1049h" + discovery.queries());
  auto deadline = std::chrono::steady_clock::now() + discovery.timeout();
  char buf[4096];
  while (!discovery.complete()) {
    auto now = std::chrono::steady_clock::now();
    if (now >= deadline) break;
    struct pollfd p = {fd_, POLLIN, 0};
    int ms = static_cast<int>(std::chrono::duration_cast<std::chrono::milliseconds>(deadline - now).count()) + 1;
    int r = ::poll(&p, 1, ms);
    if (r < 0 && errno != EINTR) break;
    if (r <= 0) continue;
    ssize_t n = ::read(fd_, buf, sizeof buf);
    if (n <= 0) {
      if (n < 0 && (errno == EAGAIN || errno == EINTR)) continue;
      break;
    }
    parser.feed(buf, static_cast<size_t>(n), std::chrono::steady_clock::now());
    while (parser.hasEvents()) {
      TermEvent e = parser.pop();
      if (e.type == TermEvent::Type::REPLY) discovery.ingest(e);
      else events_.push_back({std::move(e), 0});
    }
  }
  discovery.setWindowCellPixels(caps_.display.cell_px_height, caps_.display.cell_px_width);
  caps_ = discovery.result();
  if (caps_.rows > 0 && caps_.cols > 0 && !size_known_) {
    rows_ = caps_.rows;
    cols_ = caps_.cols;
  }
  caps_.rows = rows_;
  caps_.cols = cols_;
  parser.setScreenSize(rows_, cols_);
  parser.setKittyKeyboard(caps_.kitty_keyboard);
  parser.setRxvt(caps_.rxvt);
  parser.forgetExpectedReports();
  input_->setDisplay(caps_, mouse_);
}

void TerminalSession::makeRestoration() {
  restore_ = "\x1b[?2026l";
  restore_ += "\x1b[0m";
  restore_ += "\x1b]22;default\x1b\\";
  if (mouse_) restore_ += kMouseOff;
  restore_ += "\x1b>\x1b[?1004l\x1b[?2004l\x1b[?7h\x1b[?12l\x1b[?25h";
  restore_ += caps_.kitty_keyboard ? "\x1b[<u" : "\x1b[<u\x1b[>4m\x1b[>2m";
  // Kitty images are deleted by id ahead of this; a Sixel or iTerm2
  // picture is pixels in the alternate screen, which is wiped before the main screen comes back.
  if (caps_.pixels == PixelProtocol::SIXEL || caps_.pixels == PixelProtocol::ITERM2) restore_ += "\x1b[2J";
  restore_ += "\x1b[?1049l";
  restoration::setSequence(restore_);
}

TerminalSession::~TerminalSession() { close(); }

void TerminalSession::close() {
  if (!open_) return;
  open_ = false;
  frames_hook_.disconnect();
  input_->stop();
  if (restoration::end()) {
    constexpr std::chrono::milliseconds kPatience(500);
    bool cut = output_->drain(kPatience);
    if (!cut) {
      // What the worker had not taken yet, such as text copied just before the end.
      takeNews();
      cut = output_->drain(kPatience);
    }
    restoration::writeBlocking(fd_, kitty_ids_->cleanupSequence() + restore_, cut);
    restoration::restoreModes(fd_);
  }
  input_->close();
  if (own_fd_) ::close(fd_);
  fd_ = -1;
}

void TerminalSession::beginFrames(EventLoop & loop) {
  {
    std::lock_guard<std::mutex> lock(mutex_);
    frames_loop_ = &loop;
  }
  output_source_ = loop.add(std::make_shared<OutputSource>(*this));
  frames_hook_ = loop.onFrame([this] {
    takeNews();
    output_->pump();
  });
  // Started from here, as signals are blocked on the worker's thread and a thread begins with its maker's mask.
  input_->start([this](InputRead && collected) { deliver(std::move(collected)); });
}

void TerminalSession::endFrames() {
  input_->stop();
  {
    std::lock_guard<std::mutex> lock(mutex_);
    frames_loop_ = nullptr;
  }
  frames_hook_.disconnect();
  output_source_.disconnect();
}

void TerminalSession::leaveBehind() { restoration::now(); }

void TerminalSession::deliver(InputRead && collected) {
  OutputNews news;
  news.resumed = collected.resumed;
  std::vector<TermEvent> events;
  for (TermEvent & e : collected.events) {
    // A new size and the cell's size are for both.
    DisplayInfo ignored;
    const bool reply = e.type == TermEvent::Type::REPLY;
    if (e.type == TermEvent::Type::RESIZE || reply) news.replies.push_back(e);
    if (e.type == TermEvent::Type::MOUSE) news.pointer = {e.y, e.x};
    if (!reply || setCellSize(ignored, e)) events.push_back(std::move(e));
  }
  if (!events.empty()) {
    {
      std::lock_guard<std::mutex> lock(mutex_);
      const uint64_t generation = shownGeneration();
      for (TermEvent & e : events) {
        if (on_worker_ && !events_.empty() && continuesMotion(events_.back().event, e)) events_.pop_back();
        events_.push_back({std::move(e), generation});
      }
    }
    if (on_worker_) loop_.wake();
  }
  if (news.resumed || news.pointer || !news.replies.empty()) tell(std::move(news));
}

void TerminalSession::tell(OutputNews && news) {
  if (!on_worker_) {
    if (open_) output_->take(std::move(news));
    return;
  }
  std::lock_guard<std::mutex> lock(mutex_);
  news_->replies.insert(news_->replies.end(), std::make_move_iterator(news.replies.begin()), std::make_move_iterator(news.replies.end()));
  if (news.pointer) news_->pointer = news.pointer;
  if (news.modes) news_->modes = news.modes;
  if (news.clipboard) news_->clipboard = std::move(news.clipboard);
  news_->resumed |= news.resumed;
  if (frames_loop_) frames_loop_->wake();
}

void TerminalSession::takeNews() {
  OutputNews news;
  {
    std::lock_guard<std::mutex> lock(mutex_);
    std::swap(news, *news_);
  }
  output_->take(std::move(news));
}

void TerminalSession::setClipboardText(const std::string & text) {
  if (text.empty()) return;
  OutputNews news;
  news.clipboard = text;
  tell(std::move(news));
}

void TerminalSession::setNativeSelection(bool native) {
  if (!mouse_ || native == !modes_->reported) return;
  modes_->reported = !native;
  caps_.display.precise_mouse = modes_->reported && pixelMouse(caps_);
  tellModes();
}

void TerminalSession::setPointerDetail(bool hover, bool shapes) {
  modes_->hover = hover;
  modes_->shapes = shapes;
  tellModes();
}

void TerminalSession::tellModes() {
  OutputNews news;
  news.modes = *modes_;
  tell(std::move(news));
}

void TerminalSession::requestFrame() { output_->requestFrame(); }
void TerminalSession::setFrameHandler(FrameHandler handler) { output_->setFrameHandler(std::move(handler)); }
std::chrono::steady_clock::duration TerminalSession::framePace() const { return output_->framePace(); }
double TerminalSession::estimatedBytesPerSec() const { return output_->estimatedBytesPerSec(); }
PacerStats TerminalSession::pacerStats() const { return output_->pacerStats(); }
LinkStatus TerminalSession::linkStatus() const { return output_->link().status(); }
void TerminalSession::setLinkHandler(LinkHandler handler) { output_->link().setHandler(std::move(handler)); }
void TerminalSession::setQualityPin(std::optional<QualityLevel> pin) { output_->link().pinQuality(pin); }
void TerminalSession::redraw() { output_->redraw(); }
MouseCursor TerminalSession::mouseCursor() const { return output_->mouseCursor(); }

void TerminalSession::present(const CellBuffer & frame, const CursorRequest & cursor, const std::vector<ImagePlacement> & images,
                              const FrameInfo * info) {
  if (in_present_) in_present_();
  if (open_) output_->present(frame, cursor, images, info);
}

void TerminalSession::write(const std::string & bytes) {
  if (open_ && !bytes.empty()) output_->write(bytes);
}

void TerminalSession::wake() {
  if (input_) input_->wake();
}

std::optional<TerminalSession::TimePoint> TerminalSession::prepareWait(std::vector<Wait> & waits) {
  if (!on_worker_ && open_) {
    // A terminal that has gone is readable for ever, and says nothing more.
    if (!input_->ended()) waits.push_back({fd_, output_->empty() ? Ready::READ : Ready::READ | Ready::WRITE});
    waits.push_back({input_->wakeHandle()});
  }
  if (hasEvents()) return TimePoint{};
  if (on_worker_ || !open_) return std::nullopt;
  const auto a = input_->deadline(), b = output_->deadline();
  return a && b ? std::min(*a, *b) : a ? a : b;
}

bool TerminalSession::checkWait(std::span<const Wait> waits) {
  bool input = hasEvents();
  if (on_worker_ || !open_) return input;
  for (const Wait & wait : waits) {
    // Room for more output is the session's own business, and nothing for the application. A terminal that cannot be waited on
    // never says there is room, so output is tried whatever came.
    if (wait.handle == fd_ && any(wait.ready) && !output_->empty()) output_->flush();
    if (any(wait.ready & (Ready::READ | Ready::HANGUP | Ready::FAILED | Ready::INVALID))) input = true;
  }
  const auto due = input_->deadline();
  return input || (due && InputParser::Clock::now() >= *due);
}

bool TerminalSession::hasEvents() const {
  std::lock_guard<std::mutex> lock(mutex_);
  return !events_.empty();
}

std::deque<TerminalSession::Read> TerminalSession::takeEvents() {
  if (!on_worker_ && open_) deliver(input_->collect());
  std::deque<Read> read;
  {
    std::lock_guard<std::mutex> lock(mutex_);
    read.swap(events_);
  }
  return read;
}

// What an event says of the display is so from here on. False for one that says nothing else.
bool TerminalSession::follow(const TermEvent & e) {
  if (e.type == TermEvent::Type::RESIZE) {
    rows_ = e.rows;
    cols_ = e.cols;
  }
  if (e.type != TermEvent::Type::REPLY) return true;
  setCellSize(caps_.display, e);
  caps_.display.precise_mouse = mouse_ && modes_->reported && pixelMouse(caps_);
  return false;
}

std::vector<BackendEvent> TerminalSession::readEvents() {
  std::vector<BackendEvent> out;
  for (const Read & read : takeEvents()) {
    const DisplayInfo & display = caps_.display;
    const auto cell = std::pair(display.cell_px_height, display.cell_px_width);
    if (!follow(read.event)) {
      if (cell != std::pair(display.cell_px_height, display.cell_px_width)) out.push_back(BackendEvent::makeDisplay());
      continue;
    }
    // A move with no button held is the pointer hovering (DisplayInfo::hover): a widget hears it, as in a window. A program
    // that cannot afford it says so with setPointerDetail(false, ...), and the terminal then sends none.
    auto event = toBackendEvent(read.event);
    if (!event) continue;
    event->generation = read.generation;
    if (read.event.at != TimePoint{}) event->input.withTimestamp(read.event.at);
    out.push_back(std::move(*event));
  }
  return out;
}

std::vector<TermEvent> TerminalSession::pollTerm() {
  std::vector<TermEvent> out;
  for (Read & read : takeEvents()) if (follow(read.event)) out.push_back(std::move(read.event));
  return out;
}

}  // namespace cellui::term
