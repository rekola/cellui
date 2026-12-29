#include <cellui/EventLoop.h>

#include <algorithm>
#include <cstdint>
#include <optional>
#include <utility>

namespace cellui {

struct EventLoop::Slot {
  uint64_t id;
  std::shared_ptr<EventSource> source;
  bool alive = true;
  bool ready = false;  // the last check() said so, and no turn has dispatched it since
  int running = 0;     // dispatch()es under way
};

struct EventLoop::Sources : detail::SignalCore {
  std::vector<std::shared_ptr<Slot>> slots;
  uint64_t last_id = 0;
  void disconnect(uint64_t id) override {
    for (auto it = slots.begin(); it != slots.end(); ++it) {
      if ((*it)->id != id) continue;
      // Held until the list is whole again: a source's destructor may remove others.
      std::shared_ptr<Slot> slot = std::move(*it);
      slots.erase(it);
      slot->alive = false;
      return;
    }
  }
  bool isConnected(uint64_t id) const override {
    return std::any_of(slots.begin(), slots.end(), [&](const auto & slot) { return slot->id == id; });
  }
};

// The sources of one turn, and what they wait on. However the turn ends, each that was prepared is checked or cancelled.
class EventLoop::Turn {
 public:
  explicit Turn(const Sources & sources) {
    entries_.reserve(sources.slots.size());
    for (const auto & slot : sources.slots) entries_.emplace_back().slot = slot;
  }
  ~Turn() {
    for (Entry & entry : entries_) settle(entry);
  }
  Turn(const Turn &) = delete;
  Turn & operator=(const Turn &) = delete;

  // The last source added goes first and the first last: the display's, which every program has, is prepared when nothing
  // else of the turn will run before the wait, and is checked at once after it.
  // Returns whether a source was removed meanwhile.
  bool prepare() {
    std::vector<Wait> own;
    for (size_t i = entries_.size(); i-- > 0;) {
      Entry & entry = entries_[i];
      Slot & slot = *entry.slot;
      if (!slot.alive || (slot.running && !slot.source->reentrant())) continue;
      own.clear();
      entry.prepared = entry.taking_part = true;
      entry.due = slot.source->prepare(own);
      entry.first = waits_.size();
      entry.count = own.size();
      for (Wait & wait : own) wait.ready = Ready::NONE;
      waits_.insert(waits_.end(), own.begin(), own.end());
    }
    return dropRemoved();
  }
  // When the wait must end at the latest.
  std::optional<Clock::time_point> due() const {
    std::optional<Clock::time_point> first;
    for (const Entry & entry : entries_) {
      if (entry.prepared && entry.due && (!first || *entry.due < *first)) first = entry.due;
    }
    return first;
  }
  std::span<Wait> waits() { return waits_; }
  void check() {
    for (Entry & entry : entries_) {
      Slot & slot = *entry.slot;
      if (!entry.prepared) continue;
      if (!slot.alive) {
        settle(entry);
        continue;
      }
      entry.prepared = false;
      slot.ready = slot.source->check(std::span<const Wait>(waits_).subspan(entry.first, entry.count));
    }
  }
  // The platform's callbacks have run: a source may have been given something by them.
  void askAgain() {
    for (Entry & entry : entries_) {
      Slot & slot = *entry.slot;
      if (entry.taking_part && slot.alive && !slot.ready) slot.ready = slot.source->pending();
    }
  }
  bool dispatch() {
    bool any = false;
    for (Entry & entry : entries_) {
      Slot & slot = *entry.slot;
      // Asked now: a handler before this one may have removed the source, or run a turn that served it.
      if (!entry.taking_part || !slot.alive || !slot.ready) continue;
      slot.ready = false;
      any = true;
      struct Running {
        int & count;
        explicit Running(int & c) : count(c) { ++count; }
        ~Running() { --count; }
      } running(slot.running);
      slot.source->dispatch();
    }
    return any;
  }

 private:
  struct Entry {
    std::shared_ptr<Slot> slot;
    size_t first = 0, count = 0;
    std::optional<Clock::time_point> due;
    bool taking_part = false;
    bool prepared = false;  // and neither checked nor cancelled yet
  };
  void settle(Entry & entry) {
    if (std::exchange(entry.prepared, false)) entry.slot->source->cancel();
  }
  // Sources that were removed by the prepare() of another: the turn must not wait for them, and their handles may be closed
  // already, or be something else's by now.
  bool dropRemoved() {
    const auto removed = [](const Entry & entry) { return entry.prepared && !entry.slot->alive; };
    if (std::none_of(entries_.begin(), entries_.end(), removed)) return false;
    // Again from the start after each: a cancel() may remove others.
    for (auto it = entries_.begin(); (it = std::find_if(entries_.begin(), entries_.end(), removed)) != entries_.end();) settle(*it);
    std::vector<Wait> kept;
    for (Entry & entry : entries_) {
      if (!entry.prepared) continue;
      const auto own = std::span<const Wait>(waits_).subspan(entry.first, entry.count);
      entry.first = kept.size();
      kept.insert(kept.end(), own.begin(), own.end());
    }
    waits_ = std::move(kept);
    return true;
  }
  std::vector<Entry> entries_;
  std::vector<Wait> waits_;
};

// What wake() raises. A post's handler may open a dialog, whose turns take the posts that follow.
struct EventLoop::WakeSource final : EventSource {
  EventLoop & loop;
  explicit WakeSource(EventLoop & l) : loop(l) { }
  std::optional<TimePoint> prepare(std::vector<Wait> & waits) override {
    waits.push_back({loop.wakeup_.waitHandle()});
    return std::nullopt;
  }
  bool check(std::span<const Wait> waits) override { return any(waits[0].ready); }
  void dispatch() override {
    // Cleared first: a post after this raises it again, for the next turn.
    loop.wakeup_.drain();
    loop.woken_.emit();
  }
  bool reentrant() const override { return true; }
};

namespace {

struct HandleSource final : EventSource {
  std::vector<Wait> waits;
  EventLoop::WaitHandler handler;
  std::optional<TimePoint> prepare(std::vector<Wait> & out) override {
    out = waits;
    return std::nullopt;
  }
  bool check(std::span<const Wait> checked) override {
    waits.assign(checked.begin(), checked.end());
    return std::any_of(waits.begin(), waits.end(), [](const Wait & wait) { return any(wait.ready); });
  }
  void dispatch() override { handler(waits); }
};

struct TimerSource final : EventSource {
  EventLoop & loop;
  const std::shared_ptr<UiClock> & clock;
  EventLoop::Clock::time_point due;
  EventLoop::Clock::duration interval;  // zero: once
  EventLoop::Handler handler;
  bool done = false;
  TimerSource(EventLoop & l, const std::shared_ptr<UiClock> & c, EventLoop::Clock::time_point at, EventLoop::Clock::duration every, EventLoop::Handler fn)
      : loop(l), clock(c), due(at), interval(every), handler(std::move(fn)) { }
  std::optional<TimePoint> prepare(std::vector<Wait> &) override {
    if (done) return std::nullopt;
    return loop.systemTime(due);
  }
  bool check(std::span<const Wait>) override { return !done && clock->now() >= due; }
  void dispatch() override {
    if (interval == EventLoop::Clock::duration::zero()) done = true;
    else due += interval * ((clock->now() - due) / interval + 1);
    handler();
  }
};

}  // namespace

EventLoop::EventLoop() : clock_(std::make_shared<UiClock>()), sources_(std::make_shared<Sources>()) {
  wake_source_ = add(std::make_shared<WakeSource>(*this));
}

EventLoop::~EventLoop() {
  // Out of the list first: a source going may remove others.
  auto slots = std::move(sources_->slots);
  sources_->slots.clear();
}

Connection EventLoop::add(std::shared_ptr<EventSource> source) {
  const uint64_t id = ++sources_->last_id;
  auto slot = std::make_shared<Slot>();
  slot->id = id;
  slot->source = std::move(source);
  sources_->slots.push_back(std::move(slot));
  return detail::ConnectionAccess::make(sources_, id);
}

Connection EventLoop::addSource(std::vector<Wait> waits, WaitHandler handler) {
  auto source = std::make_shared<HandleSource>();
  source->waits = std::move(waits);
  source->handler = std::move(handler);
  return add(std::move(source));
}

Connection EventLoop::addTimer(Clock::time_point due, Handler handler) {
  return add(std::make_shared<TimerSource>(*this, clock_, due, Clock::duration::zero(), std::move(handler)));
}

Connection EventLoop::addTimer(Clock::duration interval, Handler handler) {
  interval = std::max(interval, Clock::duration(1));
  return add(std::make_shared<TimerSource>(*this, clock_, clock_->now() + interval, interval, std::move(handler)));
}

void EventLoop::setClock(std::shared_ptr<UiClock> clock) { clock_ = std::move(clock); }

bool EventLoop::iterate(bool block) {
  struct Under {
    int & turns;
    explicit Under(int & t) : turns(t) { ++turns; }
    ~Under() { --turns; }
  } under(turns_);
  frame_.emit();
  int limit = before_ ? before_() : -1;
  bool ran = false;
  {
    Turn turn(*sources_);
    const uint64_t last = sources_->last_id;
    const bool changed = turn.prepare() || sources_->last_id != last;
    const auto due = turn.due();
    // Asked after the hooks: one of them may have ended the run, and the turn then does not wait. Nor does it when a prepare()
    // added or removed a source: the next turn waits for those there are.
    if (!block || quitting() || changed) {
      limit = 0;
    } else if (due) {
      using std::chrono::milliseconds;
      const auto until = std::chrono::ceil<milliseconds>(*due - Clock::now());
      const int ms = static_cast<int>(std::clamp(until, milliseconds(0), milliseconds(3'600'000)).count());
      limit = limit < 0 ? ms : std::min(limit, ms);
    }
    wait(turn.waits(), limit);
    turn.check();
    // Only now that nothing is prepared: what the platform calls may use what a source had taken hold of, or run the loop.
    if (serve()) turn.askAgain();
    ran = turn.dispatch();
  }
  if (after_) after_(ran);
  // Outside run() the outermost turn is the last that can be using what was given up in it.
  if (depth() > 0 || turns_ == 1) releaseDeferred(depth());
  return ran;
}

void EventLoop::run(const void * opener) {
  stops_.push_back(quit_all_ ? 1 : 0);
  openers_.push_back(opener);
  size_t level = stops_.size();
  while (!stops_[level - 1]) iterate(true);
  stops_.pop_back();
  openers_.pop_back();
  if (stops_.empty()) quit_all_ = false;
  // What was given up in the run is only still wanted by the turn that
  // opened it.
  releaseDeferred(static_cast<int>(level));
}

void EventLoop::quit() {
  if (!stops_.empty()) stops_.back() = 1;
}

void EventLoop::quitAll() {
  if (stops_.empty()) return;
  quit_all_ = true;
  std::fill(stops_.begin(), stops_.end(), char(1));
  wake();  // a run waiting in another thread's turn sees its flag
}

void EventLoop::defer(std::shared_ptr<void> object, const void * identity) {
  size_t level = stops_.size();
  if (level == 0 && turns_ == 0) return;  // no turn to wait for: destroyed on return
  if (deferred_.size() <= level) deferred_.resize(level + 1);
  deferred_[level].push_back({ std::move(object), identity });
}

void EventLoop::releaseDeferred(int level) {
  if (level < 0 || static_cast<size_t>(level) >= deferred_.size()) return;
  // Taken out first: a destructor may defer more, or run a loop.
  std::vector<Deferred> items = std::move(deferred_[static_cast<size_t>(level)]);
  deferred_[static_cast<size_t>(level)].clear();
  std::vector<Deferred> kept;
  for (Deferred & item : items) {
    bool opener = item.identity && std::find(openers_.begin(), openers_.end(), item.identity) != openers_.end();
    if (opener) kept.push_back(std::move(item));
    else item.object.reset();
  }
  if (kept.empty()) return;
  // Out a level, to be seen by the turn that called the run() it opened.
  size_t out = level > 0 ? static_cast<size_t>(level) - 1 : 0;
  if (deferred_.size() <= out) deferred_.resize(out + 1);
  for (Deferred & item : kept) deferred_[out].push_back(std::move(item));
}

}  // namespace cellui
