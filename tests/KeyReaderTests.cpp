#include "TestFramework.h"

#include <cellui/KeyReader.h>

#include <vector>

using namespace cellui;

namespace {

Input key(int id, Input::Kind kind = Input::Kind::UNKNOWN) { return Input(id, -1, -1, false, false, false, false, kind); }

std::vector<Input> drain(KeyReader & r) {
  std::vector<Input> out;
  Input in(0, -1, -1, false, false, false, false);
  while (r.next(&in)) out.push_back(in);
  return out;
}

}  // namespace

TEST(key_reader_escape_then_key_is_only_the_shortcut) {
  KeyReader r;
  r.push(key(Key::Escape));
  CHECK(drain(r).empty() && r.escapePending() && r.indicatorDue());
  r.push(key('x'));
  auto out = drain(r);
  CHECK(out.size() == 1 && out[0].getId() == 'x' && out[0].hasAlt());
  CHECK(!r.escapePending() && !r.indicatorDue());
}

TEST(key_reader_escape_then_unfoldable_key_delivers_both) {
  KeyReader r;
  r.push(key(Key::Escape));
  r.push(key('g', Input::Kind::UNKNOWN));
  r.push(Input('[', -1, -1, false, false, false, false));
  auto out = drain(r);
  CHECK(out.size() == 2 && out[0].getId() == 'g' && out[0].hasAlt() && out[1].getId() == '[');
  r.push(key(Key::Escape));
  r.push(Input('g', -1, -1, false, false, true, false));  // Ctrl-g: never folded
  out = drain(r);
  CHECK(out.size() == 2 && out[0].getId() == Key::Escape && out[1].getId() == 'g' && out[1].hasCtrl());
}

TEST(key_reader_kitty_releases_and_mouse_do_not_decide) {
  KeyReader r;
  r.push(key(Key::Escape, Input::Kind::PRESS));
  r.push(key(Key::Escape, Input::Kind::RELEASE));
  r.push(key(Key::Button1, Input::Kind::PRESS));
  r.push(key('x', Input::Kind::PRESS));
  r.push(key('x', Input::Kind::RELEASE));
  auto out = drain(r);
  CHECK(out.size() == 3);
  CHECK(out[0].getId() == Key::Button1);
  CHECK(out[1].getId() == 'x' && out[1].hasAlt() && out[1].getKind() == Input::Kind::PRESS);
  CHECK(out[2].getId() == 'x' && out[2].hasAlt() && out[2].getKind() == Input::Kind::RELEASE);
}

TEST(key_reader_a_taken_escape_is_not_delivered_again) {
  KeyReader r;
  int asked = 0;
  r.takeEscape = [&](const Input &) {
    asked++;
    return true;
  };
  r.push(key(Key::Escape));
  r.push(key(Key::Down));
  auto out = drain(r);
  CHECK(asked == 1 && out.size() == 1 && out[0].getId() == Key::Down);
  // Taken, it can still be a prefix.
  r.push(key(Key::Escape));
  r.push(key('x'));
  out = drain(r);
  CHECK(asked == 2 && out.size() == 1 && out[0].getId() == 'x' && out[0].hasAlt());
}

TEST(key_reader_without_escape_as_meta_delivers_escape_at_once) {
  KeyReader r;
  r.setEscapeAsMeta(false);
  r.push(key(Key::Escape));
  auto out = drain(r);
  CHECK(out.size() == 1 && out[0].getId() == Key::Escape && !r.escapePending() && !r.indicatorDue());
  r.push(key('x'));
  out = drain(r);
  CHECK(out.size() == 1 && out[0].getId() == 'x' && !out[0].hasAlt());
}

TEST(key_reader_without_escape_as_meta_still_offers_escape_to_take) {
  KeyReader r;
  r.setEscapeAsMeta(false);
  r.takeEscape = [](const Input &) { return true; };
  r.push(key(Key::Escape, Input::Kind::PRESS));
  r.push(key(Key::Escape, Input::Kind::RELEASE));
  CHECK(drain(r).empty());
}

namespace {

struct FakeClock {
  KeyReader::Clock::time_point t{};
  void install(KeyReader & r) {
    r.now = [this] { return t; };
  }
  void advance(int ms) { t += std::chrono::milliseconds(ms); }
};

}  // namespace

TEST(key_reader_a_pending_escape_is_delivered_alone_after_the_deadline) {
  KeyReader r;
  FakeClock clock;
  clock.install(r);
  r.push(key(Key::Escape));
  CHECK(drain(r).empty() && r.escapePending());
  CHECK(r.escapeDue() && *r.escapeDue() == clock.t + KeyReader::kDefaultEscapeDeadline);
  clock.advance(999);
  CHECK(drain(r).empty() && r.escapePending());
  clock.advance(1);
  auto out = drain(r);
  CHECK(out.size() == 1 && out[0].getId() == Key::Escape && !r.escapePending() && !r.escapeDue());
  // The next key is an ordinary one.
  r.push(key('x'));
  out = drain(r);
  CHECK(out.size() == 1 && out[0].getId() == 'x' && !out[0].hasAlt());
}

TEST(key_reader_a_key_inside_the_deadline_is_still_meta) {
  KeyReader r;
  FakeClock clock;
  clock.install(r);
  r.push(key(Key::Escape));
  drain(r);
  clock.advance(900);
  r.push(key('x'));
  auto out = drain(r);
  CHECK(out.size() == 1 && out[0].getId() == 'x' && out[0].hasAlt());
}

TEST(key_reader_a_second_escape_restarts_the_deadline) {
  KeyReader r;
  FakeClock clock;
  clock.install(r);
  r.push(key(Key::Escape));
  drain(r);
  clock.advance(800);
  r.push(key(Key::Escape));
  auto out = drain(r);
  CHECK(out.size() == 1 && out[0].getId() == Key::Escape && r.escapePending());
  clock.advance(800);
  CHECK(drain(r).empty() && r.escapePending());
  clock.advance(200);
  out = drain(r);
  CHECK(out.size() == 1 && out[0].getId() == Key::Escape && !r.escapePending());
}

TEST(key_reader_deadline_zero_waits_for_ever) {
  KeyReader r;
  FakeClock clock;
  clock.install(r);
  r.setEscapeDeadline(std::chrono::milliseconds(0));
  r.push(key(Key::Escape));
  drain(r);
  clock.advance(3600 * 1000);
  CHECK(drain(r).empty() && r.escapePending() && !r.escapeDue());
}

TEST(key_reader_a_taken_escape_expires_without_being_delivered) {
  KeyReader r;
  FakeClock clock;
  clock.install(r);
  r.takeEscape = [](const Input &) { return true; };
  r.push(key(Key::Escape));
  drain(r);
  clock.advance(1000);
  CHECK(drain(r).empty() && !r.escapePending());
  r.push(key('x'));
  auto out = drain(r);
  CHECK(out.size() == 1 && !out[0].hasAlt());
}

TEST(key_reader_says_when_a_taken_escape_became_meta) {
  KeyReader r;
  int folded_into = 0;
  r.takeEscape = [](const Input &) { return true; };
  r.escapeFolded = [&](const Input & in) { folded_into = in.getId(); };
  r.push(key(Key::Escape));
  r.push(key('x'));
  auto out = drain(r);
  CHECK(folded_into == 'x' && out.size() == 1 && out[0].hasAlt());
  // A key that does not fold says nothing.
  folded_into = 0;
  r.push(key(Key::Escape));
  r.push(Input('g', -1, -1, false, false, true, false));
  drain(r);
  CHECK(folded_into == 0);
}

TEST(key_reader_a_held_escape_waits_and_its_key_is_meta_without_the_escape_being_taken) {
  KeyReader r;
  FakeClock clock;
  clock.install(r);
  int asked = 0;
  r.takeEscape = [&](const Input &) {
    asked++;
    return true;
  };
  r.takeEscapeOnRelease = [](const Input &) { return true; };
  r.push(key(Key::Escape, Input::Kind::PRESS));
  CHECK(drain(r).empty());
  clock.advance(5000); // held for long: no deadline while it is down
  CHECK(drain(r).empty() && r.escapePending() && !r.escapeDue());
  r.push(key('x', Input::Kind::PRESS));
  auto out = drain(r);
  CHECK(out.size() == 1 && out[0].getId() == 'x' && out[0].hasAlt() && asked == 0);
  r.push(key('x', Input::Kind::RELEASE));
  r.push(key(Key::Escape, Input::Kind::RELEASE));
  drain(r);
  CHECK(asked == 0 && !r.escapePending());
}

TEST(key_reader_a_tapped_escape_is_taken_on_release_and_the_deadline_counts_from_there) {
  KeyReader r;
  FakeClock clock;
  clock.install(r);
  int asked = 0;
  r.takeEscape = [&](const Input &) {
    asked++;
    return true;
  };
  r.takeEscapeOnRelease = [](const Input &) { return true; };
  r.push(key(Key::Escape, Input::Kind::PRESS));
  drain(r);
  clock.advance(3000);
  r.push(key(Key::Escape, Input::Kind::RELEASE));
  drain(r);
  CHECK(asked == 1 && r.escapePending());
  CHECK(r.escapeDue() && *r.escapeDue() == clock.t + KeyReader::kDefaultEscapeDeadline);
  clock.advance(900);
  r.push(key('x', Input::Kind::PRESS));
  auto out = drain(r);
  CHECK(out.size() == 1 && out[0].hasAlt()); // ESC then x in time is still Meta
}

TEST(key_reader_an_arrow_after_escape_is_not_meta) {
  KeyReader r;
  r.push(key(Key::Escape));
  r.push(key(Key::Down));
  auto out = drain(r);
  CHECK(out.size() == 2 && out[0].getId() == Key::Escape && out[1].getId() == Key::Down && !out[1].hasAlt());
  // Enter and Backspace still are.
  r.push(key(Key::Escape));
  r.push(key(Key::Backspace));
  out = drain(r);
  CHECK(out.size() == 1 && out[0].getId() == Key::Backspace && out[0].hasAlt());
}

TEST(key_reader_says_when_a_taken_escape_stood_alone) {
  KeyReader r;
  FakeClock clock;
  clock.install(r);
  int stood = 0, folded = 0;
  r.takeEscape = [](const Input &) { return true; };
  r.escapeStood = [&] { stood++; };
  r.escapeFolded = [&](const Input &) { folded++; };
  r.push(key(Key::Escape));
  drain(r);
  clock.advance(1000);
  drain(r);
  CHECK(stood == 1 && folded == 0);
  r.push(key(Key::Escape));
  r.push(key(Key::Down)); // an arrow ends the wait without being Meta
  drain(r);
  CHECK(stood == 2 && folded == 0);
  r.push(key(Key::Escape));
  r.push(key('x'));
  drain(r);
  CHECK(stood == 2 && folded == 1);
}
