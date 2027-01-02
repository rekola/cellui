#pragma once

#include <cellui/Backend.h>
#include <cellui/Plane.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <memory>
#include <optional>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

namespace cellui {

// A stretch of text within one raised area, in reading order from where the press was to where the pointer is.
struct TextRange {
  struct Area {
    int row, col, rows, cols;
    uint64_t node;
    bool operator==(const Area &) const = default;
  };
  Area area;
  std::pair<int, int> start, end;
  bool operator==(const TextRange &) const = default;

  template <class F>
  void rows(F fn) const {
    const auto [first, last] = std::minmax(start, end);
    for (int r = first.first; r <= last.first; ++r)
      fn(r, r == first.first ? first.second : area.col, r == last.first ? last.second : area.col + area.cols - 1);
  }
};

// The text a composed frame shows, and the raised areas it stands in: an immutable copy, which the side that makes frames
// hands to the side that selects from them.
class ComposedText {
 public:
  ComposedText(const CellBuffer & frame, const FrameInfo & info) : cells_(frame), areas_(info.elevations), runs_(info.text_runs) {
    // A scroll layer carries its own cells. Only layers above the last
    // backdrop can contribute selectable text.
    for (auto it = info.backdrops.rbegin(); it != info.backdrops.rend(); ++it) {
      if (it->backdrop.active()) break;
      auto add = [&](const CellBuffer & source, int y, int x, int rows, int cols, int dy, int dx) {
        for (int r = std::max(0, y); r < std::min(y + rows, frame.rows()); ++r) {
          for (int c = std::max(0, x); c < std::min(x + cols, frame.cols()); ++c) {
            int sr = r - y + dy, sc = c - x + dx;
            if (sr < 0 || sc < 0 || sr >= source.rows() || sc >= source.cols()) continue;
            const auto & existing = cells_.at(r, c);
            if (existing.text_run || existing.text != " ") continue;
            auto cell = source.at(sr, sc);
            if (!cell.text_run && cell.text == " ") continue;
            cells_.put(r, c, cell);
          }
        }
      };
      if (it->scroll) {
        const auto & s = *it->scroll;
        scroll_.emplace_back(s.row, s.col, s.shift_rows, s.shift_cols);
        add(s.cells, s.row, s.col, s.rows, s.cols, int(std::floor(s.shift_rows + .5)), int(std::floor(s.shift_cols + .5)));
      }
      add(it->cells, 0, 0, frame.rows(), frame.cols(), 0, 0);
    }
  }

  // The uppermost raised area at a cell.
  std::optional<TextRange::Area> top(int r, int c) const {
    if (r < 0 || c < 0 || r >= cells_.rows() || c >= cells_.cols()) return {};
    const ElevatedArea * best = nullptr;
    for (const auto & a : areas_) {
      if (!a.node_id || a.scrim || !a.shadow || r < a.row || c < a.col || r >= a.row + a.rows || c >= a.col + a.cols) continue;
      if (!best || a.elevation >= best->elevation) best = &a;
    }
    if (!best) return {};
    int y = std::max(0, best->row), x = std::max(0, best->col);
    return TextRange::Area{y, x, std::min(cells_.rows(), best->row + best->rows) - y,
                           std::min(cells_.cols(), best->col + best->cols) - x, best->node_id};
  }

  // The first row that shows of the box a cell belongs to: a box of several rows is one line of text.
  int lineOf(int r, int c) const {
    if (r < 0 || c < 0 || r >= cells_.rows() || c >= cells_.cols()) return r;
    while (r > 0 && inBoxBelow(r, c)) --r;
    return r;
  }
  // Whether the cell is of the same box as the cell above it.
  bool inBoxBelow(int r, int c) const {
    const int id = cells_.at(r, c).text_run;
    return r > 0 && id > 0 && size_t(id) <= runs_.size() && runs_[size_t(id) - 1].box_rows > 1 && cells_.at(r - 1, c).text_run == id;
  }

  // Calls fn(row, col) for every cell the range marks: its own, and the lower rows of the boxes among them.
  template <class F>
  void cells(const TextRange & range, F fn) const {
    range.rows([&](int r, int a, int b) {
      for (int c = a; c <= b; ++c) {
        fn(r, c);
        for (int below = r + 1; below < range.area.row + range.area.rows && inBoxBelow(below, c); ++below) {
          // The range's own rows are gone over anyway.
          const auto [first, last] = std::minmax(range.start, range.end);
          if (std::pair{below, c} < first || std::pair{below, c} > last) fn(below, c);
        }
      }
    });
  }

  // Whether `range` has the same text here as in `before`: an old drag never selects the new contents of its rectangle.
  bool sameIn(const TextRange & range, const ComposedText & before) const {
    if (top(range.start.first, range.start.second) != range.area || scroll_ != before.scroll_ ||
        cells_.rows() != before.cells_.rows() || cells_.cols() != before.cells_.cols()) return false;
    bool same = true;
    range.rows([&](int r, int a, int b) {
      for (int c = a; same && c <= b; ++c) {
        const auto & old = before.cells_.at(r, c);
        const auto & now = cells_.at(r, c);
        same = old.text == now.text && old.continuation == now.continuation && old.text_run == now.text_run && top(r, c) == range.area;
        const size_t id = size_t(now.text_run);
        if (same && id) same = id <= runs_.size() && id <= before.runs_.size() && runs_[id - 1] == before.runs_[id - 1];
      }
    });
    return same;
  }

  std::string copy(const TextRange & range, const Plane & plane) const {
    std::string result;
    bool first = true;
    range.rows([&](int r, int a, int b) {
      // A row that holds nothing but the lower part of a box is no line of its own.
      bool below = false, own = false;
      for (int c = a; c <= b; ++c) {
        if (inBoxBelow(r, c)) below = true;
        else if (cells_.at(r, c).text_run || cells_.at(r, c).text != " ") own = true;
      }
      if (below && !own) return;
      if (!first) result += '\n';
      first = false;
      for (int c = a; c <= b; ++c) {
        const auto & cell = cells_.at(r, c);
        // Its text was copied on the box's first row.
        if (inBoxBelow(r, c)) continue;
        auto id = size_t(cell.text_run);
        if (id && id <= runs_.size()) {
          int left = c, right = c;
          while (left && cells_.at(r, left-1).text_run == cell.text_run) --left;
          while (right+1 < cells_.cols() && cells_.at(r, right+1).text_run == cell.text_run) ++right;
          const auto & run = runs_[id-1];
          int origin = run.box_cols ? run.box_col : left;
          result += piece(plane, run, run.box_cols ? run.box_cols : right-left+1, c-origin, std::min(b, right)+1-origin);
          c = right;
        } else if (!cell.continuation) result += cell.text;
      }
      while (!result.empty() && result.back() == ' ') result.pop_back();
    });
    return result;
  }

 private:
  static std::string piece(const Plane & plane, const TextRun & run, int width, int a, int b) {
    if (a <= 0 && b >= width) return run.text;
    // Measured with the run's parts, as it is drawn.
    TextStyle style;
    style.font = run.font;
    style.face = {run.weight, run.italic ? TextSlant::ITALIC : TextSlant::UPRIGHT};
    TextEmphasis emphasis;
    emphasis.ranges = run.emphasis;
    emphasis.italic = run.italic_ranges;
    emphasis.bold = run.emphasis_bold;
    auto measure = [&](const std::string & text) { return plane.textWidth(text, style, emphasis, run.font_scale); };
    double slack = std::max(0., width - measure(run.text));
    double offset = run.align == TextAlign::RIGHT ? slack : run.align == TextAlign::CENTER ? slack / 2 : 0;
    std::string prefix, result;
    double left = offset;
    for (const auto & cluster : utf8::clusters(run.text)) {
      prefix += cluster;
      double right = offset + measure(prefix);
      double middle = (left + right) / 2;
      if (middle >= b) break;
      if (middle >= a) result += cluster;
      left = right;
    }
    return result;
  }

  CellBuffer cells_;
  std::vector<ElevatedArea> areas_;
  std::vector<TextRun> runs_;
  std::vector<std::tuple<int, int, double, double>> scroll_;
};

// What a commit says of the selection, while there may be one.
struct SelectionState {
  uint64_t serial = 0;  // another one for each change of the range
  std::optional<TextRange> range;
  std::shared_ptr<const ComposedText> basis;  // the text the range was chosen in
  Color tint;
  bool operator==(const SelectionState & o) const { return serial == o.serial && tint == o.tint; }
};

// Marks the selection in composed frames: the half of the side that makes them.
class SelectionTint {
 public:
  // Tints `cells`, whose text is `text`, unless something else stands in the range by now. False when nothing is tinted.
  bool apply(const SelectionState & selection, const std::shared_ptr<const ComposedText> & text, CellBuffer & cells) {
    if (std::exchange(serial_, selection.serial) != selection.serial) basis_ = selection.basis;
    const bool holds = selection.range && basis_ && text->sameIn(*selection.range, *basis_);
    basis_ = holds ? text : nullptr;
    if (!holds) return false;
    text->cells(*selection.range, [&](int r, int c) {
      auto cell = cells.at(r, c);
      cell.bg = cell.bg ? cell.bg->mix(selection.tint, .55f) : selection.tint;
      cells.put(r, c, cell);
    });
    return true;
  }

 private:
  uint64_t serial_ = 0;
  std::shared_ptr<const ComposedText> basis_;
};

// Selects text with the pointer and copies it: the application's half, which it has only while it is selecting.
class DialogSelection {
 public:
  // The text on the screen now.
  void shown(std::shared_ptr<const ComposedText> text) {
    if (!text || text == text_) return;
    if (range_ && !(text_ && text->sameIn(*range_, *text_))) drop();
    text_ = std::move(text);
  }

  // Whether the input was the selection's.
  bool input(const Input & in, Backend & backend, const Plane & plane) {
    const int id = in.getId();
    if (id == Key::Button4 || id == Key::Button5) {
      drop();
      return false;
    }
    if (id == Key::Button1 || id == Key::Motion) {
      // A press on any row of a box is one on its first row.
      const std::pair<int, int> at{text_ ? text_->lineOf(in.getY(), in.getX()) : in.getY(), in.getX()};
      if (id == Key::Button1 && in.getKind() != Input::Kind::RELEASE) {
        drop();
        if (const auto area = text_ ? text_->top(at.first, at.second) : std::nullopt) {
          range_ = TextRange{*area, at, at};
          dragging_ = true;
        }
      } else if (dragging_) {
        const TextRange::Area & area = range_->area;
        const std::pair<int, int> end{std::clamp(at.first, area.row, area.row + area.rows - 1),
                                      std::clamp(at.second, area.col, area.col + area.cols - 1)};
        if (end != range_->end) serial_ = nextSerial();
        range_->end = end;
        if (id == Key::Button1) dragging_ = false;
        if (text_->top(end.first, end.second) != area) drop();
      }
      return true;
    }
    if ((id == 'c' || id == 'C') && in.hasCtrl() && !in.hasAlt() && !in.hasMeta() && selected()) {
      if (in.getKind() != Input::Kind::RELEASE) backend.send(SetClipboardText{text_->copy(*range_, plane)});
      return true;
    }
    return false;
  }

  SelectionState state(const Color & tint) const { return {serial_, selected() ? range_ : std::nullopt, text_, tint}; }

 private:
  // Not used again by the next selection, which the side that makes frames may see right after this one.
  static uint64_t nextSerial() {
    static std::atomic<uint64_t> next{1};
    return next.fetch_add(1, std::memory_order_relaxed);
  }
  bool selected() const { return range_ && range_->start != range_->end; }
  void drop() {
    if (range_) serial_ = nextSerial();
    range_.reset();
    dragging_ = false;
  }

  std::shared_ptr<const ComposedText> text_;
  std::optional<TextRange> range_;
  bool dragging_ = false;
  uint64_t serial_ = nextSerial();
};

}  // namespace cellui
