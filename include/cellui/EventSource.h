#pragma once

#include <chrono>
#include <optional>
#include <span>
#include <vector>

namespace cellui {

// What a loop waits on: a descriptor, or on Windows a HANDLE (an event).
#ifdef _WIN32
using WaitHandle = void *;
#else
using WaitHandle = int;
#endif

// What a handle is ready for, a set of bits.
//
// READ and WRITE are reported only where asked for, the others always:
// - HANGUP: the other end is gone. What it sent before may still be there to read (READ is then set too): read until the
//   end of the stream, then remove the source.
// - FAILED: the descriptor has failed; reading or writing it says how.
// - INVALID: it cannot be waited on: a closed or foreign number, or on Windows one more handle than a wait takes.
// These three last, so a source that neither clears them nor is removed runs in every turn, and the loop never sleeps.
// On Windows a signalled handle is READ, and only READ can be asked for.
enum class Ready : unsigned { NONE = 0, READ = 1, WRITE = 2, HANGUP = 4, FAILED = 8, INVALID = 16 };
constexpr Ready operator|(Ready a, Ready b) { return static_cast<Ready>(static_cast<unsigned>(a) | static_cast<unsigned>(b)); }
constexpr Ready operator&(Ready a, Ready b) { return static_cast<Ready>(static_cast<unsigned>(a) & static_cast<unsigned>(b)); }
constexpr Ready & operator|=(Ready & a, Ready b) { return a = a | b; }
constexpr bool any(Ready r) { return r != Ready::NONE; }

// One handle to wait on, and what came of it. A negative descriptor (a null handle) is passed over and is never ready.
struct Wait {
  WaitHandle handle;
  Ready wanted = Ready::READ;
  Ready ready = Ready::NONE;
};

// Something a loop waits for and then runs: descriptors, a deadline, a library with a protocol of its own for waiting.
// EventLoop::addSource() and addTimer() make the usual ones. Every call is on the loop's thread.
//
// In each turn: prepare(); one wait for all the sources; check(); and dispatch() if check() said so. Each prepare() is
// followed by exactly one check() or cancel(), and between them only other sources' are called: no handler, of the
// application's or the platform's. None of prepare(), check() and cancel() may run the loop.
class EventSource {
 public:
  using TimePoint = std::chrono::steady_clock::time_point;

  virtual ~EventSource() = default;

  // Before the wait. Adds to `waits`, which is empty, what to wait on; returns when the wait must end at the latest, on the
  // system's steady clock: a time that has passed for "ready now", none for "whenever a handle is ready".
  virtual std::optional<TimePoint> prepare(std::vector<Wait> & waits) = 0;
  // After every wait, whatever ended it: a signal or a failed wait look like one in which nothing became ready. `waits` are
  // this source's entries, in the order prepare() added them. Says whether to dispatch, by the state of things and not by
  // what is new: a turn nested in a handler asks again, and its answer replaces this one.
  virtual bool check(std::span<const Wait> waits) = 0;
  // Instead of check(), when the turn is given up or the source was removed before it: undo what prepare() began.
  virtual void cancel() { }
  // Asked of a source that check() found not ready, once the platform has run handlers of its own (EventLoop::serve()): whether
  // these have given it something, which is then dispatched in the same turn.
  virtual bool pending() const { return false; }
  virtual void dispatch() = 0;

  // Whether the source takes part in the turns of a loop run from inside its own dispatch() (a modal dialog its handler
  // opened). The display's input does, or the dialog would get none; for the others it is false: a handler is never
  // entered again while it runs, and what comes meanwhile waits for it to return.
  virtual bool reentrant() const { return false; }
};

}  // namespace cellui
