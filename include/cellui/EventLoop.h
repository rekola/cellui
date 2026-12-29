#pragma once

#include <cellui/EventSource.h>
#include <cellui/Signal.h>
#include <cellui/UiClock.h>
#include <cellui/Wakeup.h>

#include <functional>
#include <memory>
#include <span>
#include <vector>

namespace cellui {

// What an application waits with. Everything that can wake it is an EventSource: the display's input, descriptors, timers,
// posts from other threads, and whatever a program adds. A backend owns the loop that suits its platform; the program's code
// is the same with any.
//
// Sources: add() and the calls built on it return a Connection, which owns the registration: destroying it removes the
// source, at any time, also from inside a handler (the source's own included). A removed source is not called again, even if
// this turn had found it ready; the object itself is let go when no turn is using it any more. A source added in a turn joins
// the next one, nested ones included. A Connection may outlive the loop, and then does nothing. The loop never closes a
// handle: remove the source first and close the handle after, since the system may give the number out again.
//
// A turn finds out which sources are ready before it runs any, then runs each of them once, in the order they were added:
// however busy one is, the others have their go. They are level-triggered: a handler that leaves something unread runs again
// in the next turn. A handler holds up everything else until it returns; long work belongs on a thread that posts its result
// (ThreadInbox, UiPoster).
//
// Re-entrant: a handler may call run() again (a modal dialog waiting for its answer), and quit() ends the innermost run().
// Nested turns serve every source except those whose own handler is running (EventSource::reentrant()). A source that a
// nested turn has served is not run a second time for the same readiness by the turn outside.
//
// All of it is for one thread, except wake().
class EventLoop {
 public:
  using Handler = std::function<void()>;
  using WaitHandler = std::function<void(std::span<const Wait>)>;
  using Clock = UiClock::Clock;

  virtual ~EventLoop();
  EventLoop();
  EventLoop(const EventLoop &) = delete;
  EventLoop & operator=(const EventLoop &) = delete;

  [[nodiscard]] Connection add(std::shared_ptr<EventSource> source);

  // `handler` runs, in a turn, when any of `waits` is ready, with all of them in the order given. Several sources may wait on
  // one handle: each runs. The handler must take what made it ready (or, for WRITE, remove the source when it has nothing
  // more to write).
  [[nodiscard]] Connection addSource(std::vector<Wait> waits, WaitHandler handler);
  // The same for one handle that is to be read. It also runs for a handle that has failed (see Ready).
  [[nodiscard]] Connection addSource(WaitHandle handle, Handler handler) {
    return addSource(std::vector<Wait>{ { handle } }, [fn = std::move(handler)](std::span<const Wait>) { fn(); });
  }

  // `handler` runs once, in the first turn at or after `due`.
  [[nodiscard]] Connection addTimer(Clock::time_point due, Handler handler);
  // `handler` runs every `interval` (more than zero), first one interval from now. The times are fixed when the timer is
  // added: a late call does not move the later ones, and where one or more were missed it runs once and goes on with the next
  // that is still to come.
  [[nodiscard]] Connection addTimer(Clock::duration interval, Handler handler);
  // The clock the timers go by: the UI's (Application::setClock()), the system's to begin with.
  void setClock(std::shared_ptr<UiClock> clock);
  // A time on that clock as the time of the system's, which is what a wait goes by (EventSource::prepare()).
  Clock::time_point systemTime(Clock::time_point ui) const { return Clock::now() + (ui - clock_->now()); }

  // Called at the start of every turn; returns the longest the turn may
  // wait in milliseconds (negative: as long as it takes).
  void setBefore(std::function<int()> before) { before_ = std::move(before); }
  // Called at the end of every turn, with whether any source ran.
  void setAfter(std::function<void(bool)> after) { after_ = std::move(after); }

  // One turn: waits for a source (only for what is already ready when
  // `block` is false), runs the ready ones, and returns whether any ran.
  bool iterate(bool block);

  // Turns until quit() is called. `opener` is the object whose handler
  // makes the call (a dialog running its own loop): it is kept alive while
  // the run lasts, see deleteLater().
  void run(const void * opener = nullptr);
  // Ends the innermost run() after the turn it is in. Does nothing outside
  // run().
  void quit();
  // Ends every active run(), the outermost included, each after the turn it is in; a run() begun
  // before the outermost one has ended returns at once. Does nothing outside run().
  void quitAll();
  // How many run()s are active.
  int depth() const { return static_cast<int>(stops_.size()); }
  // Whether the innermost run() ends with this turn.
  bool quitting() const { return !stops_.empty() && stops_.back(); }

  // Ends the wait of the turn in progress, or starts the next turn at once.
  // Any thread; allocates nothing.
  void wake() { wakeup_.signal(); }

  // `fn` runs once per turn, before the turn waits, in nested runs too, until
  // the Connection is destroyed or disconnected. UI thread only.
  [[nodiscard]] Connection onFrame(std::function<void()> fn) { return frame_.connect(std::move(fn)); }

  // `fn` runs in the turn a wake() ended the wait of (or started), before the
  // other sources and the after hook, so what another thread posted is
  // handled in the turn it woke. UI thread only.
  [[nodiscard]] Connection onWake(std::function<void()> fn) { return woken_.connect(std::move(fn)); }

  // Destroys `object` once nothing running can still be using it: a handler
  // may delete the widget it is called from, or one a handler further out of
  // a nested run() is in. Outside any turn it is destroyed at once. Inside
  // one it lives until the end of that turn - and, if it is the opener of a
  // run() still active (the same pointer value), until that run has ended and
  // the turn that called it too. Whatever the loop still holds when it is
  // destroyed goes with it.
  template <class T>
  void deleteLater(std::unique_ptr<T> object) {
    const void * identity = object.get();
    defer(std::shared_ptr<void>(std::shared_ptr<T>(std::move(object))), identity);
  }

 protected:
  // The platform's wait: until one of `waits` is ready or `timeout_ms` has passed (negative: no limit), setting `ready` in
  // each entry; entries may name the same handle. Where the platform has a queue of its own (a toolkit's events, window
  // messages) the wait ends for that too, but calls none of its handlers: the sources are prepared. A wait that a signal ends
  // or that fails leaves every entry NONE.
  virtual void wait(std::span<Wait> waits, int timeout_ms) = 0;
  // Serves that queue, after every source was checked and before any is dispatched. Its handlers may do what a source's may,
  // running the loop included. Returns whether there was anything.
  virtual bool serve() { return false; }

 private:
  struct Slot;
  struct Sources;
  class Turn;
  struct WakeSource;

  std::function<int()> before_;
  std::function<void(bool)> after_;
  std::shared_ptr<UiClock> clock_;
  std::shared_ptr<Sources> sources_;
  int turns_ = 0;  // under way, nested ones included
  // One flag per active run(), the innermost last.
  std::vector<char> stops_;
  // quitAll() was called: set until the outermost run() has ended.
  bool quit_all_ = false;
  // The opener each active run() was given, the innermost last.
  std::vector<const void *> openers_;

  struct Deferred {
    std::shared_ptr<void> object;
    const void * identity;
  };
  void defer(std::shared_ptr<void> object, const void * identity);
  // Destroys what was deferred at `level` that no active run() has as its
  // opener; the rest moves out a level.
  void releaseDeferred(int level);
  // By the depth the object was given up at.
  std::vector<std::vector<Deferred>> deferred_;

  Wakeup wakeup_;
  Signal<> frame_;
  Signal<> woken_;
  Connection wake_source_;
};

}  // namespace cellui
