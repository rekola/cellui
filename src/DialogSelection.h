#pragma once

#include <cellui/Backend.h>
#include <cellui/Plane.h>

#include <algorithm>
#include <cmath>
#include <tuple>

namespace cellui {

// Owned by the application only while it is selecting. Keep the text of the
// visible layers, never a pointer into a frame that has been handed off.
class DialogSelection {
 public:
  bool input(const Input & in, Backend & backend, const Plane & plane) {
    const int id = in.getId();
    if (id == Key::Button4 || id == Key::Button5) {
      area_.reset();
      dragging_ = false;
      return false;
    }
    if (id == Key::Button1 || id == Key::Motion) {
      if (id == Key::Button1 && in.getKind() != Input::Kind::RELEASE) {
        area_ = top(in.getY(), in.getX());
        dragging_ = area_.has_value();
        start_ = end_ = {in.getY(), in.getX()};
      } else if (dragging_) {
        end_ = {std::clamp(in.getY(), area_->row, area_->row + area_->rows - 1),
                std::clamp(in.getX(), area_->col, area_->col + area_->cols - 1)};
        if (id == Key::Button1) dragging_ = false;
        if (top(end_.first, end_.second) != area_) { area_.reset(); dragging_ = false; }
      }
      return true;
    }
    if ((id == 'c' || id == 'C') && in.hasCtrl() && !in.hasAlt() && !in.hasMeta() && selected()) {
      if (in.getKind() != Input::Kind::RELEASE) backend.send(SetClipboardText{copy(plane)});
      return true;
    }
    return false;
  }

  // The caller can still submit the original buffer if no highlight is needed.
  bool update(const CellBuffer & frame, const FrameInfo & info) {
    auto previous = std::move(cells_);
    auto old_runs = std::move(runs_);
    auto old_scroll = std::move(scroll_);
    scroll_.clear();
    cells_ = frame;
    areas_ = info.elevations;
    runs_ = info.text_runs;
    if (area_ && top(start_.first, start_.second) != area_) {
      area_.reset();
      dragging_ = false;
    }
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
    // Never let an old drag select the new contents of the same rectangle.
    if (area_) {
      bool stale = scroll_ != old_scroll;
      rows([&](int r, int a, int b) {
        for (int c = a; !stale && c <= b; ++c) {
          const auto & before = previous.at(r, c);
          const auto & after = cells_.at(r, c);
          stale = before.text != after.text || before.continuation != after.continuation ||
                  before.text_run != after.text_run || top(r, c) != area_;
          const size_t id = size_t(after.text_run);
          if (!stale && id)
            stale = id > runs_.size() || id > old_runs.size() || runs_[id-1] != old_runs[id-1];
        }
      });
      if (stale) {
        area_.reset();
        dragging_ = false;
      }
    }
    return selected();
  }

  void highlight(CellBuffer & frame, const Color & tint) const {
    rows([&](int r, int a, int b) {
      for (int c = a; c <= b; ++c) {
        auto cell = frame.at(r, c);
        cell.bg = cell.bg ? cell.bg->mix(tint, .55f) : tint;
        frame.put(r, c, cell);
      }
    });
  }

 private:
  struct Area {
    int row, col, rows, cols;
    uint64_t node;
    bool operator==(const Area &) const = default;
  };
  std::optional<Area> top(int r, int c) const {
    if (r < 0 || c < 0 || r >= cells_.rows() || c >= cells_.cols()) return {};
    const ElevatedArea * best = nullptr;
    for (const auto & a : areas_) {
      if (!a.node_id || a.scrim || !a.shadow || r < a.row || c < a.col || r >= a.row + a.rows || c >= a.col + a.cols) continue;
      if (!best || a.elevation >= best->elevation) best = &a;
    }
    if (!best) return {};
    int y = std::max(0, best->row), x = std::max(0, best->col);
    return Area{y, x, std::min(cells_.rows(), best->row + best->rows) - y,
                std::min(cells_.cols(), best->col + best->cols) - x, best->node_id};
  }
  bool selected() const { return area_ && start_ != end_; }
  template<class F> void rows(F fn) const {
    auto [first, last] = std::minmax(start_, end_);
    for (int r = first.first; r <= last.first; ++r)
      fn(r, r == first.first ? first.second : area_->col, r == last.first ? last.second : area_->col + area_->cols - 1);
  }

  static std::string piece(const Plane & plane, const TextRun & run, int width, int a, int b) {
    if (a <= 0 && b >= width) return run.text;
    TextFace face{run.weight, run.italic ? TextSlant::ITALIC : TextSlant::UPRIGHT};
    auto measure = [&](const std::string & text) {
      return run.font == TextFont::PROPORTIONAL ? plane.textWidth(text, face) : double(utf8::displayWidth(text));
    };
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

  std::string copy(const Plane & plane) const {
    std::string result;
    bool first = true;
    rows([&](int r, int a, int b) {
      if (!first) result += '\n';
      first = false;
      for (int c = a; c <= b; ++c) {
        const auto & cell = cells_.at(r, c);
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

  CellBuffer cells_{0, 0};
  std::vector<ElevatedArea> areas_;
  std::vector<TextRun> runs_;
  std::vector<std::tuple<int, int, double, double>> scroll_;
  std::optional<Area> area_;
  std::pair<int, int> start_, end_;
  bool dragging_ = false;
};

}  // namespace cellui
