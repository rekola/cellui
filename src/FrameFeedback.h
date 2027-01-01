#pragma once

#include <cellui/Glide.h>
#include <cellui/scene/VisualTypes.h>

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <memory>
#include <mutex>
#include <optional>
#include <vector>

namespace cellui {

class ComposedText;

// The frame shown last. Frames are numbered from 1, the generation.
struct FrameReport {
  uint64_t generation = 0;
  std::chrono::steady_clock::time_point time;  // when the backend let it start
  std::chrono::steady_clock::duration refresh{};  // the display's period, zero where it has none
  std::chrono::steady_clock::duration pace{};  // Backend::framePace()
};

// What comes back from the side that makes frames: the last report, the last text to select from, and where the widgets were in each frame, for as long as
// an event may ask. A fixed number of entries, and one only where the areas or the scrolls changed. Any thread.
class FrameFeedback {
 public:
  using TimePoint = std::chrono::steady_clock::time_point;
  using Areas = std::shared_ptr<const std::vector<HitArea>>;
  using Scrolls = std::shared_ptr<const std::vector<ShownScroll>>;
  // What the screen may have shown at a time: nobody says when a frame became visible, only that it was not before the backend let
  // it start, and hardly later than two refreshes after it was handed over.
  struct Shown {
    Areas areas;  // null where they are forgotten or nothing was shown yet
    std::vector<Scrolls> scrolls;  // of each frame it may have been; none when not all of them are known
  };
  static constexpr size_t kEntries = 1024;

  // Before the frame is shown, so that no event can carry a generation that is not here.
  void begin(uint64_t generation, std::vector<HitArea> areas, std::vector<ShownScroll> scrolls, TimePoint now) {
    std::lock_guard<std::mutex> lock(mutex_);
    const bool same_areas = !entries_.empty() && *entries_.back().areas == areas;
    const bool same_scrolls = !entries_.empty() && *entries_.back().scrolls == scrolls;
    if (same_areas && same_scrolls) return;
    Entry entry{generation, {}, {}, now, {}};
    entry.areas = same_areas ? entries_.back().areas : std::make_shared<const std::vector<HitArea>>(std::move(areas));
    entry.scrolls = same_scrolls ? entries_.back().scrolls : std::make_shared<const std::vector<ShownScroll>>(std::move(scrolls));
    if (entries_.size() == kEntries) {
      entries_.pop_front();
      forgotten_ = true;
    }
    entries_.push_back(std::move(entry));
  }
  void shown(const FrameReport & report, TimePoint now) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!entries_.empty() && !entries_.back().done) entries_.back().done = now;
    report_ = report;
  }
  FrameReport report() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return report_;
  }
  // Before the frame is shown, and null while nothing is selected.
  void setText(std::shared_ptr<const ComposedText> text) {
    std::lock_guard<std::mutex> lock(mutex_);
    text_.swap(text);
  }
  std::shared_ptr<const ComposedText> text() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return text_;
  }
  // Null for a generation before the first, or one so old that its areas are forgotten: nothing is hit then.
  Areas areasOf(uint64_t generation) const {
    std::lock_guard<std::mutex> lock(mutex_);
    for (auto entry = entries_.rbegin(); entry != entries_.rend(); ++entry) {
      if (entry->from <= generation) return entry->areas;
    }
    return nullptr;
  }
  Shown at(TimePoint time) const {
    using namespace std::chrono;
    std::lock_guard<std::mutex> lock(mutex_);
    const auto visible_within = 2 * (report_.refresh.count() > 0 ? report_.refresh : duration_cast<steady_clock::duration>(microseconds(16667)));
    Shown shown;
    bool on_screen = false;
    for (auto entry = entries_.rbegin(); entry != entries_.rend(); ++entry) {
      if (entry->begun > time) continue;
      shown.scrolls.push_back(entry->scrolls);
      if (!on_screen) shown.areas = entry->areas;
      on_screen |= entry->done && *entry->done <= time;
      if (entry->done && *entry->done + visible_within <= time) return shown;  // in place of any before it
    }
    if (forgotten_) return {};
    return shown;
  }
  size_t entries() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return entries_.size();
  }

 private:
  struct Entry {
    uint64_t from;  // the first generation with these areas; they hold until the next entry's
    Areas areas;
    Scrolls scrolls;
    TimePoint begun;
    std::optional<TimePoint> done;  // handed to the display
  };
  mutable std::mutex mutex_;
  std::deque<Entry> entries_;
  bool forgotten_ = false;
  FrameReport report_;
  std::shared_ptr<const ComposedText> text_;
};

}  // namespace cellui
