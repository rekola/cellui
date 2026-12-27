#pragma once

#include <cellui/GraphImage.h>
#include <cellui/HeatmapChart.h>
#include <cellui/SparklineImage.h>
#include <cellui/TraceImage.h>

#include <memory>
#include <vector>

namespace cellui {

// A waveform is drawn a pattern row at a time from this many time slices of
// the row.
constexpr int kWaveformSlices = 12;

// How a waveform looks: the bar's colour, what it is drawn on, and the
// neutral colour of its guide lines.
struct WaveformLook {
  Color fg;
  Color bg;
  Color guide;
};

// The charts - a heatmap, sparklines, traces (the one line chart, see LineChart and ChartModal) and a waveform - in the versions a backend can show. An application asks its
// backend's Charts for a chart and never knows how it is drawn.
class Charts {
 public:
  virtual ~Charts() = default;

  // Number of distinguishable vertical steps, for callers suppressing
  // redraws of visually unchanged readings. Independent of audio ballistics.
  virtual int sparklineSteps(const Plane & plane, int rows) const = 0;
  virtual int traceSteps(const Plane & plane, int rows) const { return sparklineSteps(plane, rows); }

  // A heatmap of a grid_cols x grid_rows grid.
  virtual std::shared_ptr<HeatmapChart> heatmap(Plane & parent, int grid_cols, int grid_rows) const = 0;
  // A sparkline drawn into a widget's own plane: a compact bar chart `rows` cells tall from
  // (row, col), a bar for each reading showing a value and a mark above it - one bar
  // fills a cell's right half, more are two to a cell from the left, so n bars are
  // (n + 1) / 2 cells wide - drawn only
  // in the plane rows from clip_top up to clip_bottom (one partly scrolled out
  // of view). `id` names the sparkline for the plane's images (see
  // Plane::drawImageAt()); 0 for none.
  virtual void drawSparkline(Plane & plane, int row, int col, int rows, const std::vector<SparklineReading> & readings, const SparklineLook & look,
                             int clip_top, int clip_bottom, uint64_t id = 0) const = 0;
  void drawSparkline(Plane & plane, int row, int col, int rows, const SparklineReading & reading, const SparklineLook & look, int clip_top,
                     int clip_bottom, uint64_t id = 0) const {
    drawSparkline(plane, row, col, rows, std::vector<SparklineReading>{reading}, look, clip_top, clip_bottom, id);
  }
  // A line through `values` from the left of a box of `rows` x `cols` cells at (row, col), scaled
  // from the lowest value to the highest, or between the ends of look.range (a price history, in a table cell;
  // a spectrum or a larger chart with a cursor, TraceLook::cursor), drawn only in the plane
  // rows from clip_top up to clip_bottom (one partly scrolled out of view). `id` names it for
  // the plane's images (see Plane::drawImageAt()); 0 for none.
  virtual void drawTrace(Plane & plane, int row, int col, int rows, int cols, std::span<const float> values, const TraceLook & look,
                         int clip_top, int clip_bottom, uint64_t id = 0) const = 0;
  // One pattern row's slice of a sample clip's waveform across `width` cells
  // from (row, col): kWaveformSlices amplitudes (0..1) over the row's time,
  // each a bar centred in the row's width.
  virtual void drawWaveformRow(Plane & plane, int row, int col, int width, const std::vector<float> & slices,
                               const WaveformLook & look) const = 0;
  // The part of a graph in `rows` x `cols` of the plane's cells from (row, col), its background included: a line for each edge, a mark for
  // each node (see GraphDrawing). Parts side by side join as one. Where it is a picture it has the id `id` (Plane::drawImageAt()).
  virtual void drawGraph(Plane & plane, int row, int col, int rows, int cols, const GraphDrawing & graph, const GraphLook & look, uint64_t id) const = 0;
};

// The graphical implementation, used by backends that render pictures.
std::unique_ptr<Charts> pixelCharts();

}  // namespace cellui
