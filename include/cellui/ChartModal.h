#pragma once

#include <cellui/Charts.h>
#include <cellui/ModalDialog.h>

#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace cellui {

// What a ChartModal shows: one series and what it is called.
struct ChartData {
  std::string title;
  // The values, oldest first. A value that is not a number is left out (with its label).
  std::vector<float> values;
  // What each value is at (a date, a time), one for each value, or none. They are the chart's x axis: the first and the
  // last under its ends, and the one the cursor is at beside the title.
  std::vector<std::string> labels;
  // What else to say of each value, one for each value, or none (the volume traded, say): shown after the value in the reading under
  // the cursor, and nowhere else. A value left out takes its note with it.
  std::vector<std::string> notes;
  // How bright the line is at each value, 0 to 1, one for each value (TraceLook::light: the volume traded at each point, say), or none
  // for an even line. A value left out takes its brightness with it.
  std::vector<float> light;
  // Where each value is along x, one number for each value, in any unit and never decreasing (UTC seconds, say), or none for values
  // spaced evenly by index. With it the line is drawn at those places (TraceLook::at), so a gap in the data is as wide as the time it
  // spans, the cursor and the pointer go by place, and the x labels stand under the places of their values. Not one for each value, or not in
  // order: ignored.
  std::vector<double> at;
  // The x at the left and the right edge of the chart (TraceLook::domain), where the line is not to fill the width: a history of a month in a
  // year starts a twelfth of the way in, and ends at the right edge. Only with `at`. Default: the first and the last of `at`.
  std::optional<std::pair<double, double>> domain;
  // For each value, from the second on: not 0 where the line from the value before it is not known and is not drawn solid (TraceLook::broken):
  // dashed and dim, and a lone dot where it ends at the last value. What counts as a gap is the owner's to say; the chart only draws it. One for each
  // value, or none.
  std::vector<uint8_t> broken;
  // A line of its own about the series, drawn quietly under the chart's middle ("Loading history..."): where it is not all there, or still
  // coming. With no values it is all the chart shows.
  std::string status;
  // A value as text, for the axis and the reading under the cursor; a short number by default. The chart knows no unit.
  std::function<std::string(float)> format;
  // The line's colour (the theme's by default).
  std::optional<Color> color;
};

// A series drawn large over the dimmed screen, and nothing else: no window around it, only the line with its axis labels, the
// title and a cursor with a reading (where the display draws pictures the cursor is a hairline and a dot on the line; in cells only the reading shows it). It is drawn by the display's Charts::drawTrace(), the same line a table's trace
// column draws, using the renderer supplied by the backend. The cursor starts at the latest
// value, undrawn until the pointer is over the box or a key moves it; Left and Right (Ctrl+B, Ctrl+F) move it, Page Up and Page Down by a tenth, Home and End to the ends, and the pointer
// moves it over the chart. Up and Down are the owner's (they leave the cursor alone, drawn or not): they call onStep(-1) and onStep(+1), which may give the modal another series
// with setData() (to move on to the next instrument, say). Escape, Enter, q or Ctrl+G close it, and so does a click outside the chart.
// showModal() returns 0.
class ChartModal : public ModalDialog {
 public:
  ChartModal(Widget & root, Plane & screen, EventLoop & loop, const Charts & charts, ChartData data);

  // The value the cursor is on, as the series is now (after values that are not numbers are left out).
  size_t cursor() const { return cursor_; }
  size_t size() const { return values_.size(); }
  void setCursor(size_t index);
  // Shows another series in place of this one: the cursor keeps its place along the chart (the same fraction of its length), or goes under the pointer if that is over the chart,
  // and the chart is drawn again.
  void setData(ChartData data);
  // The same series brought up to date (more values, a later last one): the cursor stays on the moment it was on (the value nearest in `at`, or in
  // its fraction of the chart without `at`), and on the latest value if it was there.
  void update(ChartData data);
  // Called with -1 for Up and +1 for Down; without it they do nothing.
  std::function<void(int)> onStep;
  // Whether the cursor is drawn: not while the pointer is outside the box.
  bool cursorShown() const { return !pointer_away_; }
  // The reading under the cursor as the chart shows it: "2026-11-20  4.52", and a note after the value ("2026-11-20  4.52  vol 1.2M").
  std::string reading() const;

  // A Dialog named by the title (its description the status line), with a SpinButton "Cursor" (its value the range of values and
  // where the cursor is; SetValue with a number moves it) where there are values, a Text "Reading" (the reading under the cursor)
  // and a "close" button (Press is Escape). The line itself is a picture and has no parts.
  SemanticInfo semantics() const override;
  std::vector<SemanticPart> semanticParts() const override;
  ActionResult performPart(const std::string & id, const ActionRequest & request) override;

 protected:
  void layout(Plane & screen, int rows, int cols) override;
  void keyDown(const KeyDown & e) override;
  void mouseDown(const MouseDown & e) override;
  void mouseMove(const MouseMove & e) override;
  void close() override { plane_.reset(); }

 private:
  void assign(ChartData data);
  // The x at the chart's left and right edge, for values with a place; false where the values are evenly spaced.
  bool placed(double & left, double & right) const;
  // The value nearest to place `x` (fraction of the chart for values without a place).
  size_t nearest(double x) const;
  std::string formatted(float v) const;
  // The value under a screen column of the chart, or -1 where the chart is not.
  int indexAt(int screen_row, int screen_col, float screen_x) const;
  bool inside(int screen_row, int screen_col) const;
  // Draws the cursor again after the pointer was away from the box (or a key moved it).
  void showCursor();

  const Charts & charts_;
  std::string title_;
  std::vector<float> values_;
  std::vector<std::string> labels_;
  std::vector<std::string> notes_;  // as many as the values, or empty
  std::vector<double> at_;  // as many as the values, or empty
  std::optional<std::pair<double, double>> domain_;
  std::vector<uint8_t> broken_;  // as many as the values, or empty
  std::string status_;
  std::vector<float> light_;  // as bright as the values are long, or empty; the chart draws from it while it is up
  std::function<std::string(float)> format_;
  std::optional<Color> color_;
  size_t cursor_ = 0;
  bool pointer_known_ = false;  // the pointer has been over the dialog: where it last was, for a series that is given while it rests
  int pointer_row_ = 0, pointer_col_ = 0;
  float pointer_x_ = 0;
  bool pointer_away_ = true;  // the pointer is not over the box (it is not known to be at first): the cursor is not drawn until it is, or a key moves it
  std::unique_ptr<Plane> plane_;
  // Where it is on the screen, and the chart's box in it, as the last layout left them.
  int top_ = 0, left_ = 0, rows_ = 0, cols_ = 0;
  int chart_row_ = 0, chart_col_ = 0, chart_rows_ = 0, chart_cols_ = 0;
};

}  // namespace cellui
