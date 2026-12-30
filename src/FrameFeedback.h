#pragma once

#include <cellui/scene/VisualTypes.h>

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <memory>
#include <mutex>
#include <vector>

namespace cellui {

class ComposedText;

// The frame shown last. Frames are numbered from 1, the generation.
struct FrameReport {
  uint64_t generation = 0;
  std::chrono::steady_clock::time_point time;  // when the backend let it start
  std::chrono::steady_clock::duration refresh{};  // the display's period, zero where it has none
};

// What comes back from the side that makes frames: the last report, the last text to select from, and where the widgets were in each frame, for as long as
// an event may ask. A fixed number of entries, and one only where the areas changed. Any thread.
class FrameFeedback {
 public:
  using Areas = std::shared_ptr<const std::vector<HitArea>>;
  static constexpr size_t kEntries = 1024;

  // Before the frame is shown, so that no event can carry a generation that is not here.
  void setAreas(uint64_t generation, std::vector<HitArea> areas) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!entries_.empty() && *entries_.back().areas == areas) return;
    if (entries_.size() == kEntries) entries_.pop_front();
    entries_.push_back({generation, std::make_shared<const std::vector<HitArea>>(std::move(areas))});
  }
  void shown(const FrameReport & report) {
    std::lock_guard<std::mutex> lock(mutex_);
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
  size_t entries() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return entries_.size();
  }

 private:
  struct Entry {
    uint64_t from;  // the first generation with these areas; they hold until the next entry's
    Areas areas;
  };
  mutable std::mutex mutex_;
  std::deque<Entry> entries_;
  FrameReport report_;
  std::shared_ptr<const ComposedText> text_;
};

}  // namespace cellui
