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

// The cells stay as they are until half of those ahead have passed.
ScrollGlide::Axis PlaneScroll::Reach::follow(ScrollAxis & axis, Glide::TimePoint now) {
  // A movement begun since the last advance() starts here.
  axis.setTimed(true);
  axis.advance(now, 0);
  const double at = axis.shown(), end = axis.glide().to;
  const int here = static_cast<int>(std::floor(at)), ahead = std::max(axis.view(), kAhead);
  if (at == end) {
    first = here;
    last = static_cast<int>(std::ceil(at));
  } else {
    const bool down = end > at;
    const double left = down ? last - at : at - first;
    const bool all = down ? last >= end : first <= end;
    if (at < first || at > last || (!all && left < ahead / 2)) {
      first = down ? here : std::max(static_cast<int>(std::floor(end)), here - ahead);
      last = down ? std::min(static_cast<int>(std::ceil(end)), here + ahead) : static_cast<int>(std::ceil(at));
    }
  }
  axis.setReach(first, last);
  return {axis.glide(), first, static_cast<double>(first), static_cast<double>(last)};
}

PlaneScroll::Rows PlaneScroll::place(Plane & plane, ScrollAxis & axis, int rows, const Key & key) {
  const int view = axis.view();
  if (!plane.glides() || !axis.smooth()) {
    rows_ = {};
    plane.setScrollOffset(axis.fraction(), 0);
    return {axis.firstShown(), view + (axis.smooth() ? 1 : 0)};
  }
  const auto glide = rows_.follow(axis, plane.uiNow());
  const Rows drawn{rows_.first, rows_.count(view)};
  if (key) {
    Keys now{revision_, drawn.first, {}};
    for (int row = drawn.first; row < std::min(rows, drawn.first + drawn.count); row++) now.keys.push_back(key(row));
    if (keys_.empty() || keys_.back().first != now.first || keys_.back().keys != now.keys) {
      now.revision = ++revision_;
      keys_.push_back(std::move(now));
      if (keys_.size() > kRemembered) keys_.pop_front();
    }
  }
  plane.setScrollGlide({glide, {}, revision_}, drawn.count, 0);
  return drawn;
}

PlaneScroll::Cells PlaneScroll::place(Plane & plane, Viewport & viewport) {
  ScrollAxis & rows = viewport.rows, & cols = viewport.cols;
  if (!plane.glides() || !rows.smooth() || !cols.smooth()) {
    rows_ = cols_ = {};
    plane.setScrollOffset(rows.fraction(), cols.fraction());
    return {{rows.firstShown(), rows.view() + (rows.smooth() ? 1 : 0)}, cols.firstShown(), cols.view() + (cols.smooth() ? 1 : 0)};
  }
  const auto now = plane.uiNow();
  const ScrollGlide glide{rows_.follow(rows, now), cols_.follow(cols, now), revision_};
  const Cells drawn{{rows_.first, rows_.count(rows.view())}, cols_.first, cols_.count(cols.view())};
  plane.setScrollGlide(glide, drawn.rows.count, drawn.cols);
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
