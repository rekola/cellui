#include <cellui/PlaneScroll.h>

#include <algorithm>
#include <cmath>

namespace cellui {

// How many rows beyond the view are drawn ahead of a movement, at least: the view's own height where that is more.
static constexpr int kAhead = 8;
// How many changes of the rows a click may come after.
static constexpr size_t kRemembered = 16;

void PlaneScroll::advance(const Plane & plane, ScrollAxis & axis, double seconds) {
  axis.setTimed(plane.glides());
  axis.advance(plane.uiNow(), seconds);
}

PlaneScroll::Rows PlaneScroll::place(Plane & plane, ScrollAxis & axis, double cols, int rows, const Key & key) {
  const int view = axis.view();
  if (!plane.glides() || !axis.smooth()) {
    last_ = first_ - 1;
    plane.setScrollOffset(axis.fraction(), cols);
    return {axis.firstShown(), view + (axis.smooth() ? 1 : 0)};
  }
  // A movement begun since the last advance() starts here.
  axis.setTimed(true);
  axis.advance(plane.uiNow(), 0);
  const double at = axis.shown(), end = axis.glide().to;
  const int here = static_cast<int>(std::floor(at)), ahead = std::max(view, kAhead);
  if (at == end) {
    first_ = here;
    last_ = static_cast<int>(std::ceil(at));
  } else {
    // The rows stay as they are until half of those ahead have passed.
    const bool down = end > at;
    const double left = down ? last_ - at : at - first_;
    const bool all = down ? last_ >= end : first_ <= end;
    if (at < first_ || at > last_ || (!all && left < ahead / 2)) {
      first_ = down ? here : std::max(static_cast<int>(std::floor(end)), here - ahead);
      last_ = down ? std::min(static_cast<int>(std::ceil(end)), here + ahead) : static_cast<int>(std::ceil(at));
    }
  }
  const Rows drawn{first_, last_ - first_ + view + 1};
  if (key) {
    Keys now{revision_, first_, {}};
    for (int row = first_; row < std::min(rows, first_ + drawn.count); row++) now.keys.push_back(key(row));
    if (keys_.empty() || keys_.back().first != now.first || keys_.back().keys != now.keys) {
      now.revision = ++revision_;
      keys_.push_back(std::move(now));
      if (keys_.size() > kRemembered) keys_.pop_front();
    }
  }
  axis.setReach(first_, last_);
  plane.setScrollGlide({axis.glide(), static_cast<double>(first_), static_cast<double>(last_), revision_}, drawn.count, cols);
  return drawn;
}

std::optional<int> PlaneScroll::nowAt(const ShownScroll & shown, int cell) const {
  const int row = static_cast<int>(std::floor(shown.row + cell + 0.5));
  if (shown.revision == revision_) return row;
  const auto then = std::find_if(keys_.begin(), keys_.end(), [&](const Keys & k) { return k.revision == shown.revision; });
  if (then == keys_.end()) return std::nullopt;
  const Keys & now = keys_.back();
  const int i = row - then->first;
  if (i < 0 || i >= static_cast<int>(then->keys.size())) return std::nullopt;
  const auto found = std::find(now.keys.begin(), now.keys.end(), then->keys[static_cast<size_t>(i)]);
  if (found == now.keys.end()) return std::nullopt;
  return now.first + static_cast<int>(found - now.keys.begin());
}

std::optional<int> PlaneScroll::indexAt(const Plane & plane, const ScrollAxis & axis, int cell) const {
  const auto shown = plane.shownScrolls();
  if (!shown) return axis.indexAt(cell);
  std::optional<int> index;
  for (const ShownScroll & s : *shown) {
    const auto row = nowAt(s, cell);
    if (!row || (index && *index != *row)) return std::nullopt;
    index = row;
  }
  return index;
}

std::optional<int> PlaneScroll::pressAt(const Plane & plane, ScrollAxis & axis, int cell) const {
  const auto index = indexAt(plane, axis, cell);
  if (!index && axis.animating()) axis.scrollTo(static_cast<int>(std::lround(axis.shown())));
  return index;
}

}  // namespace cellui
