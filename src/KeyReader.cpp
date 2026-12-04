#include <cellui/KeyReader.h>

namespace cellui {

bool KeyReader::next(Input * input) {
  if (!escape_as_meta_) {
    // Escape is an ordinary key: delivered at once unless something took it.
    while (source_.next(input)) {
      bool bare_escape = input->getId() == Key::Escape && !input->hasAlt();
      if (bare_escape && input->getKind() == Input::Kind::RELEASE) {
        if (escape_taken_) {
          escape_taken_ = false;
          continue;
        }
      } else if (bare_escape && input->getKind() != Input::Kind::RELEASE) {
        escape_taken_ = takeEscape && takeEscape(*input);
        if (escape_taken_) continue;
      }
      return true;
    }
    return false;
  }
  if (auto due = escapeDue(); due && held_ && now() >= *due) {
    // Nothing followed in time: a lone Escape, and the next key is an ordinary one.
    coalescer_.cancelPending();
    if (!taken_) out_.push_back(*held_);
    else if (escapeStood) escapeStood();
    held_.reset();
    taken_ = false;
    pending_since_.reset();
  }
  while (out_.empty()) {
    Input in(0, -1, -1, false, false, false, false);
    bool was_pending = coalescer_.escapePending();
    if (!coalescer_.next(&in)) return false;
    bool now_pending = coalescer_.escapePending();
    if (now_pending && !was_pending) pending_since_ = now();
    else if (!now_pending) pending_since_.reset();

    // A release, a mouse event or a resize says nothing about the held
    // Escape; Escape's own release belongs to it.
    bool undeciding = in.getKind() == Input::Kind::RELEASE || in.getId() == Key::Resize ||
                      (in.getId() >= Key::Motion && in.getId() <= Key::Button11);
    if (held_ && undeciding) {
      if (in.getId() == Key::Escape && in.getKind() == Input::Kind::RELEASE && escape_down_) {
        // Where releases are reported the Escape is let go: the deadline counts from here, and the
        // Escape is only now offered to be taken, having had no key held with it.
        escape_down_ = false;
        pending_since_ = now();
        if (take_when_released_) {
          take_when_released_ = false;
          taken_ = takeEscape && takeEscape(*held_);
        }
      }
      if (in.getId() != Key::Escape) out_.push_back(in);
      continue;
    }
    if (held_) {
      // The held Escape goes ahead of what followed it, unless it was taken
      // or became that input's Alt prefix.
      escape_down_ = false;
      take_when_released_ = false;
      if (!taken_ && !coalescer_.lastFolded()) out_.push_back(*held_);
      else if (taken_ && coalescer_.lastFolded() && escapeFolded) escapeFolded(in);
      else if (taken_ && !coalescer_.lastFolded() && escapeStood) escapeStood();
      held_.reset();
      taken_ = false;
    }
    if (in.getId() == Key::Escape && !in.hasAlt() && in.getKind() != Input::Kind::RELEASE) {
      held_ = in;
      pending_since_ = now();  // another Escape restarts the wait, the deadline included
      // A display that reports releases (a PRESS, not an unknown kind): the Escape may be held while
      // a key is pressed, which makes that key a Meta key with nothing done for the Escape itself.
      escape_down_ = in.getKind() == Input::Kind::PRESS;
      take_when_released_ = escape_down_ && takeEscapeOnRelease && takeEscapeOnRelease(in);
      taken_ = !take_when_released_ && takeEscape && takeEscape(in);
      continue;
    }
    out_.push_back(in);
  }
  *input = out_.front();
  out_.pop_front();
  return true;
}

}  // namespace cellui
