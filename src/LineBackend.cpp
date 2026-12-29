#include <cellui/LineBackend.h>

#include <cellui/InputDispatcher.h>
#include <cellui/PlainText.h>
#include <cellui/Utf8.h>
#include <cellui/term/TermEvent.h>

#include <sys/ioctl.h>
#include <unistd.h>

#include <algorithm>

namespace cellui {

namespace {
// Pasted text arrives whole instead of as typed keys, so a newline in it is not an Enter.
constexpr const char * kPasteOn = "\x1b[?2004h";
constexpr const char * kPasteOff = "\x1b[?2004l";
}  // namespace

LineBackend::LineBackend(std::FILE * out, int input_fd) : NoScreenBackend(true, input_fd), out_(out) {
  // The terminal's character set: UTF-8 as it is, anything else through iconv (no set named is ASCII).
  if (!environmentIsUtf8()) {
    const std::string charset = environmentCharset();
    charset_ = std::make_unique<CharsetConverter>(charset.empty() ? "ANSI_X3.4-1968" : charset);
    if (charset_->ok()) {
      encoding_ = charset.empty() ? Encoding::ASCII : Encoding::OTHER;
    } else {
      charset_ = std::make_unique<CharsetConverter>("ANSI_X3.4-1968");
      encoding_ = Encoding::ASCII;
      if (!charset_->ok()) charset_.reset();
    }
  }
  if (!isatty(input_fd)) return;
  if (tcgetattr(input_fd, &saved_) != 0) return;
  struct termios t = saved_;
  // As the full-screen terminal does, but with Ctrl-C a key (it clears the line) and the output left alone, so
  // a newline is still a carriage return and a line feed.
  t.c_lflag &= ~static_cast<tcflag_t>(ICANON | ECHO | IEXTEN | ISIG);
  t.c_iflag &= ~static_cast<tcflag_t>(ICRNL | IXON);
  t.c_cc[VMIN] = 1;
  t.c_cc[VTIME] = 0;
  if (tcsetattr(input_fd, TCSANOW, &t) != 0) return;
  raw_ = true;
  put(kPasteOn);
}

LineBackend::~LineBackend() {
  if (!raw_) return;
  if (active_) put("\r\x1b[J");
  put(kPasteOff);
  tcsetattr(inputDescriptor(), TCSAFLUSH, &saved_);
}

std::string LineBackend::encode(const std::string & utf8) const { return charset_ ? charset_->fromUtf8(utf8) : utf8; }

void LineBackend::put(const std::string & bytes) {
  // The escape sequences are ASCII and pass as they are; the text in them is turned into the terminal's set.
  const std::string text = encode(bytes);
  std::fwrite(text.data(), 1, text.size(), out_);
  std::fflush(out_);
}

int LineBackend::columns() const {
  struct winsize size {};
  if (ioctl(fileno(out_), TIOCGWINSZ, &size) == 0 && size.ws_col > 0) return size.ws_col;
  return 0;
}

void LineBackend::draw() {
  const int w = width();
  const LinePrompt::Screen s = prompt_.screen(w);
  // From the start of the line, clear it and what hangs under it, then the prompt (bold), the text, the note
  // (dim) and, on a row below, the choices (dim), the cursor back on the text.
  std::string o = "\r\x1b[J\x1b[1m" + s.prompt + "\x1b[0m" + s.text;
  if (!s.note.empty()) o += " \x1b[2m" + s.note + "\x1b[0m";
  if (!s.choices.empty()) o += "\r\n\x1b[2m" + utf8::truncateToWidth(s.choices, w - 1) + "\x1b[0m\x1b[A";
  o += "\x1b[" + std::to_string(s.cursor_column + 1) + "G";
  put(o);
}

void LineBackend::suspend() {
  if (!raw_ || !active_ || suspended_) return;
  suspended_ = true;
  put("\r\x1b[J");
}

void LineBackend::resume() {
  if (!raw_ || !active_ || !suspended_) return;
  suspended_ = false;
  draw();
}

void LineBackend::show() {
  if (!raw_) {
    put(std::string(prompt_.screen(width()).prompt));
    return;
  }
  active_ = true;
  suspended_ = false;
  draw();
}

void LineBackend::handle(const term::TermEvent & e, std::vector<BackendEvent> & events) {
  switch (e.type) {
    case term::TermEvent::Type::KEY:
      // A release (never reported without the kitty protocol) is no keystroke.
      if (e.kind != term::TermEvent::Kind::RELEASE) keys_.push(term::toInput(e));
      break;
    case term::TermEvent::Type::PASTE:
      prompt_.paste(e.text);
      if (active_ && !suspended_) draw();
      break;
    case term::TermEvent::Type::END:
      events.push_back(BackendEvent::makeClose());
      break;
    default: break;
  }
}

void LineBackend::drain(std::vector<BackendEvent> & events) {
  for (term::TermEvent & e : parser_.takeAll()) handle(e, events);
  Input input{Key::Invalid, -1, -1, false, false, false, false};
  bool changed = false;
  while (keys_.next(&input)) {
    if (input.getKind() == Input::Kind::RELEASE || input.getId() == Key::Resize || input.getId() == Key::Eof) continue;
    switch (prompt_.key(InputDispatcher::keyDownFor(input))) {
      case LinePrompt::Result::SUBMIT:
        if (active_ && !suspended_) put("\r\x1b[J" + prompt_.screen(1 << 20).prompt + prompt_.submitted() + "\r\n");
        // The line is the program's now; the prompt comes back when it asks (PlainConsole::showPrompt()).
        active_ = false;
        suspended_ = false;
        events.push_back(BackendEvent::makeLine(prompt_.submitted()));
        changed = false;
        break;
      case LinePrompt::Result::END:
        if (active_ && !suspended_) put("\r\x1b[J");
        active_ = false;
        events.push_back(BackendEvent::makeClose());
        break;
      case LinePrompt::Result::NONE: changed = true; break;
    }
  }
  if (changed && active_ && !suspended_) draw();
}

void LineBackend::consume(const char * data, size_t size, std::vector<BackendEvent> & events) {
  // The parser reads UTF-8: what the terminal sends in its own set is turned into it first.
  if (charset_) {
    const std::string utf8 = charset_->toUtf8(std::string_view(data, size));
    parser_.feed(utf8, term::InputParser::Clock::now());
  } else {
    parser_.feed(data, size, term::InputParser::Clock::now());
  }
  drain(events);
}

void LineBackend::inputEnded(std::vector<BackendEvent> & events) {
  parser_.finish();
  drain(events);
}

void LineBackend::settle(std::vector<BackendEvent> & events) {
  parser_.expire(term::InputParser::Clock::now());
  drain(events);
}

std::optional<Backend::TimePoint> LineBackend::inputDeadline() const {
  std::optional<TimePoint> due = parser_.nextDeadline();
  if (auto escape = keys_.escapeDue(); escape && (!due || *escape < *due)) due = *escape;
  return due;
}

}  // namespace cellui
