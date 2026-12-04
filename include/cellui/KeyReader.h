#pragma once

#include <cellui/EscapeCoalescer.h>
#include <cellui/Input.h>

#include <chrono>
#include <deque>
#include <functional>
#include <optional>

namespace cellui {

// What widgets see of the keyboard and mouse: the terminal's inputs, with
// Escape as Meta (EscapeCoalescer.h). A bare Escape press is held until the
// next input shows whether it began an Alt shortcut: if it did, only the shortcut
// is delivered; if not, the Escape goes first and then that input. Releases
// (Escape's own included) and mouse events don't decide it.
//
// Something on screen may want a bare Escape at once rather than when the
// next key arrives, to close a popup: takeEscape() is asked on every bare
// Escape press, and when it takes it the Escape is never delivered again,
// though it can still become an Alt shortcut's prefix (escapeFolded() says so).
//
// The wait ends at a deadline (setEscapeDeadline(), 1 s): an Escape no key
// followed is a lone Escape, delivered then unless taken, and the key after it
// is an ordinary one. Where the display reports key releases the Escape may be
// held while the key is pressed (that key is a Meta key); the deadline counts
// from the Escape's release. takeEscapeOnRelease() puts the take off to then.
class KeyReader {
 public:
  using Clock = std::chrono::steady_clock;
  // How long a pending Escape waits before the "ESC-" indicator shows: short, so the echo line says an
  // Escape is waiting almost as soon as it is pressed, but a quick Meta shortcut hardly flashes it.
  static constexpr std::chrono::milliseconds kIndicatorDelay{100};
  // How long a pending Escape waits for its key before it counts as a lone Escape: an
  // `ESC x` typed as two strokes is well inside it, and a note pressed after one Escape is
  // an ordinary key again.
  static constexpr std::chrono::milliseconds kDefaultEscapeDeadline{1000};

  KeyReader() : coalescer_(source_) { }
  KeyReader(const KeyReader &) = delete;
  KeyReader & operator=(const KeyReader &) = delete;

  // Asked on each bare Escape press; returns whether it took the Escape.
  std::function<bool(const Input &)> takeEscape;

  // Asked first on each bare Escape press where the display reports releases: whether takeEscape() waits until
  // the Escape is let go, for something that does its own thing on a tapped Escape and so must not on one
  // held while a key is pressed. Unset, takeEscape() is asked at the press.
  std::function<bool(const Input &)> takeEscapeOnRelease;
  // Told when an Escape that takeEscape() took became the prefix of a Meta key: the key
  // it folded into, which follows at once. What the Escape did can be undone here.
  std::function<void(const Input &)> escapeFolded;
  // Told when an Escape that takeEscape() took stood alone after all: the deadline passed, or a key came that is
  // no Meta key (an arrow).
  std::function<void()> escapeStood;
  // The clock the deadline reads (a test sets it).
  std::function<Clock::time_point()> now = [] { return Clock::now(); };

  // How long a bare Escape waits for a key to fold into; 0 waits for ever. Expiry is
  // noticed by next() (call it when escapeDue() has passed): the Escape is then delivered
  // unless it was taken, and the next key is an ordinary one.
  void setEscapeDeadline(std::chrono::milliseconds deadline) { escape_deadline_ = deadline; }
  std::chrono::milliseconds escapeDeadline() const { return escape_deadline_; }
  // When the pending Escape expires; none while nothing is pending or with no deadline.
  std::optional<Clock::time_point> escapeDue() const {
    if (!pending_since_ || escape_deadline_.count() <= 0 || escape_down_) return std::nullopt;
    return *pending_since_ + escape_deadline_;
  }

  // Queues an input from the terminal.
  void push(const Input & input) { source_.queue.push_back(input); }
  // Whether Escape can be an Alt prefix (on by default). A display that sends
  // Alt as a modifier has no use for the wait, and Escape is just Escape.
  void setEscapeAsMeta(bool on) { escape_as_meta_ = on; }
  // Text arriving as a paste is data: an Escape in it is no prefix.
  void setInPaste(bool in_paste) { coalescer_.setInPaste(in_paste); }

  // The next input for the widgets, or false when there is none yet.
  bool next(Input * input);

  // Whether a bare Escape is waiting for its next key, and since when.
  bool escapePending() const { return coalescer_.escapePending(); }
  std::optional<Clock::time_point> escapePendingSince() const { return pending_since_; }
  // When the "ESC-" indicator is due, while an Escape is pending.
  std::optional<Clock::time_point> indicatorDue() const {
    if (!pending_since_) return std::nullopt;
    return *pending_since_ + kIndicatorDelay;
  }

 private:
  struct Queue : InputEventSource {
    std::deque<Input> queue;
    bool next(Input * input) override {
      if (queue.empty()) return false;
      *input = queue.front();
      queue.pop_front();
      return true;
    }
  };

  Queue source_;
  EscapeSequenceCoalescer coalescer_;
  std::deque<Input> out_;
  std::optional<Input> held_;  // the bare Escape waiting for its next input
  bool taken_ = false;         // takeEscape() took the held Escape
  bool escape_down_ = false;   // the held Escape's key is still down (releases are reported)
  bool take_when_released_ = false;  // takeEscape() is asked when the key is let go, not when it goes down
  bool escape_as_meta_ = true;
  std::chrono::milliseconds escape_deadline_ = kDefaultEscapeDeadline;
  bool escape_taken_ = false;  // without Escape as Meta: the press was taken
  std::optional<Clock::time_point> pending_since_;
};

}  // namespace cellui
