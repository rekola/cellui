#include <cellui/Charts.h>

#include "HeatmapGrid.h"

#include <cellui/HeatmapImage.h>
#include <cellui/StyleProvider.h>
#include <cellui/Plane.h>
#include <cellui/SparklineImage.h>
#include <cellui/WaveformImage.h>
#include <cellui/Utf8.h>

#include <algorithm>
#include <functional>
#include <map>
#include <set>
#include <utility>
#include <vector>

namespace cellui {

using namespace heatmap_grid;

namespace {

// The heatmap as the plane's image, drawn with canvas at the plane's size
// in pixels.
class PixelHeatmapChart : public HeatmapChart {
public:
  PixelHeatmapChart(Plane & parent, int grid_cols, int grid_rows)
    : HeatmapChart(parent, grid_cols, grid_rows) { }

  void setGrid(const std::vector<float> & brightness, const std::vector<float> & saturation) override {
    brightness_ = brightness;
    saturation_ = saturation;
  }

  void setMarkers(std::vector<Marker> markers) override {
    markers_ = std::move(markers);
  }

  void setLabels(std::vector<Label> labels) override {
    labels_ = std::move(labels);
  }

  void commit() override {
    if (brightness_.empty()) return;

    int px_h = 0, px_w = 0;
    if (!getPlane().pixelSize(px_h, px_w)) return;

    unsigned pxy = static_cast<unsigned>(px_h), pxx = static_cast<unsigned>(px_w);
    unsigned celldimy = std::max(1u, pxy / static_cast<unsigned>(std::max(1, getDim().first)));

    // Labels are drawn into the image itself: text in the plane's cells would
    // be hidden under the bitmap. Small, unobtrusive marks: a bit over half
    // the cell's height.
    drawPicture(getPlane(), heatmap_image::renderPicture(brightness_, saturation_, gridCols(), gridRows(), markers_, labels_, pxx, pxy,
                                                         getPlane().getStyles(), static_cast<float>(celldimy) * 0.6f, getPlane().hdrPictures()));
  }

private:
  std::vector<float> brightness_, saturation_;
  std::vector<Marker> markers_;
  std::vector<Label> labels_;
};

class PixelCharts : public Charts {
 public:
  int sparklineSteps(const Plane & plane, int rows) const override {
    int h = 0, w = 0;
    return rows * (plane.cellPixelSize(h, w) && h > 0 ? h : 1);
  }
  std::shared_ptr<HeatmapChart> heatmap(Plane & parent, int grid_cols, int grid_rows) const override {
    return std::make_shared<PixelHeatmapChart>(parent, grid_cols, grid_rows);
  }
  void drawSparkline(Plane & plane, int row, int col, int rows, const std::vector<SparklineReading> & readings, const SparklineLook & look,
                     int clip_top, int clip_bottom, uint64_t id) const override {
    int cell_h = 0, cell_w = 0;
    int top = std::max(row, clip_top), bottom = std::min(row + rows, clip_bottom);
    if (rows <= 0 || top >= bottom || readings.empty()) return;
    if (!plane.cellPixelSize(cell_h, cell_w) || cell_h <= 0 || cell_w <= 0) return;
    // Pixels are made lazily: a meter that has never sounded is only its
    // background in text cells. Once it has pixels it keeps them, even at
    // zero.
    auto key = std::make_pair(&plane, id);
    if (!drawn_.count(key)) {
      bool silent = std::all_of(readings.begin(), readings.end(), [](const SparklineReading & r) { return r.fraction <= 0.0f && r.peak <= 0.0f; });
      if (silent) {
        // The silent state needs only a background and the optional legend.
        // Do not allocate a bitmap until the first nonzero reading.
        plane.setBgColor(look.background);
        const auto bg = look.background.toSrgb8();
        uint8_t r, g, b;
        labelForegroundColor({static_cast<float>(bg[0]), static_cast<float>(bg[1]), static_cast<float>(bg[2])}, r, g, b);
        plane.setFgColor(r, g, b);
        const auto label = utf8::clusters(look.label);
        const int cols = static_cast<int>((readings.size() + 1) / 2);
        for (int y = top; y < bottom; ++y)
          for (int c = 0; c < cols; ++c)
            plane.putstr(y, col + c, y == row + rows - 1 && static_cast<size_t>(c) < label.size() ? label[static_cast<size_t>(c)] : " ");
        return;
      }
      drawn_.insert(key);
    }
    // The whole meter, wherever it is scrolled to; the plane shows the rows
    // from clip_top to clip_bottom.
    // A lone bar in a cell's right slot, otherwise two to a cell.
    std::vector<std::optional<SparklineReading>> slots;
    if (readings.size() == 1) slots = {std::nullopt, readings[0]};
    else slots.assign(readings.begin(), readings.end());
    if (slots.size() % 2) slots.push_back(std::nullopt);
    unsigned width = static_cast<unsigned>(slots.size() / 2 * static_cast<size_t>(cell_w)), height = static_cast<unsigned>(rows * cell_h);
    drawPictureAt(plane, row, col,
                  sparkline_image::renderPicture(slots, look, width, height, plane.getStyles(), static_cast<float>(plane.displayScale()), plane.hdrPictures(),
                                                   static_cast<float>(cell_h)),
                  id, clip_top, clip_bottom);
  }
  void drawTrace(Plane & plane, int row, int col, int rows, int cols, std::span<const float> values, const TraceLook & look, int clip_top,
                 int clip_bottom, uint64_t id) const override {
    int cell_h = 0, cell_w = 0;
    if (rows <= 0 || cols <= 0 || !plane.cellPixelSize(cell_h, cell_w) || cell_h <= 0 || cell_w <= 0) return;
    const unsigned width = static_cast<unsigned>(cols * cell_w), height = static_cast<unsigned>(rows * cell_h);
    const float scale = static_cast<float>(plane.displayScale());
    const bool hdr = plane.hdrPictures();
    // A table redraws on every scroll step; a trace whose series and look have not changed keeps its picture.
    if (id == 0) {
      drawPictureAt(plane, row, col, trace_image::renderPicture(values, look, width, height, scale, hdr), id, clip_top, clip_bottom);
      return;
    }
    size_t print = std::hash<unsigned>()(width * 31u + height) ^ std::hash<float>()(scale) ^ std::hash<bool>()(hdr);
    auto mix = [&](float v) { print = print * 1099511628211ull + std::hash<float>()(v); };
    for (float v : values) mix(v);
    for (float v : look.light) mix(v);
    // The time axis and the dashed stretches are part of what the picture is (a gap that closes is another picture).
    auto mixWide = [&](double v) { print = print * 1099511628211ull + std::hash<double>()(v); };  // seconds do not fit a float
    for (double a : look.at) mixWide(a);
    mixWide(look.domain ? look.domain->first : -3.0);
    mixWide(look.domain ? look.domain->second : -4.0);
    for (uint8_t b : look.broken) mix(b ? 1.0f : 0.0f);
    mix(static_cast<float>(look.at.size()) + 0.25f * static_cast<float>(look.broken.size()));
    mix(look.line_width);
    mix(look.light_from == LightFrom::HEIGHT ? 1.0f : 0.0f);
    for (const Color * c : {&look.background, &look.line}) {
      mix(c->r());
      mix(c->g());
      mix(c->b());
    }
    mix(look.fill ? look.fill->r() + 1.0f : 0.0f);
    mix(look.hdr_gain);
    mix(look.range ? look.range->first : -1.0f);
    mix(look.range ? look.range->second : -2.0f);
    mix(look.cursor ? *look.cursor : -1.0f);
    for (const auto & mark : look.marks) {
      for (float v : {mark.x, mark.y, mark.radius}) mix(v);
      for (const Color * c : {&mark.color, &mark.ink}) {
        mix(c->r());
        mix(c->g());
        mix(c->b());
      }
      print = print * 1099511628211ull + std::hash<std::string>()(mark.label);
    }
    auto key = std::make_pair(&plane, id);
    auto found = traces_.find(key);
    if (found == traces_.end() || found->second.print != print) {
      if (traces_.size() > 2048) traces_.clear();
      found = traces_.insert_or_assign(key, CachedTrace{print, trace_image::renderPicture(values, look, width, height, scale, hdr)}).first;
    }
    drawPictureAt(plane, row, col, found->second.picture, id, clip_top, clip_bottom);
  }
  void drawWaveformRow(Plane & plane, int row, int col, int width, const std::vector<float> & slices, const WaveformLook & look) const override {
    int cell_h = 0, cell_w = 0;
    if (width <= 0 || !plane.cellPixelSize(cell_h, cell_w) || cell_h <= 0 || cell_w <= 0) return;
    unsigned pixel_w = static_cast<unsigned>(width * cell_w), pixel_h = static_cast<unsigned>(cell_h);
    drawPictureAt(plane, row, col,
                  waveform_image::renderPicture(slices, look.fg, look.bg, look.guide, pixel_w, pixel_h, static_cast<float>(plane.displayScale()), plane.hdrPictures()));
  }
  void drawGraph(Plane & plane, const GraphDrawing & graph, const GraphLook & look) const override {
    int cell_h = 0, cell_w = 0;
    const auto [rows, cols] = plane.getDim();
    if (rows <= 0 || cols <= 0 || !plane.cellPixelSize(cell_h, cell_w) || cell_h <= 0 || cell_w <= 0) return;
    const float scale = static_cast<float>(plane.displayScale());
    // Always the same picture of the plane, whatever is in it and wherever it lies.
    constexpr uint64_t kPicture = 1;
    if (graph.rows <= 0 || graph.cols <= 0) {
      const Picture picture = graph_image::renderPicture(graph, look, cols, rows, cell_w, cell_h, scale);
      if (!picture.pixels.empty()) drawPicture(plane, picture, kPicture);
      return;
    }
    std::vector<GraphPoint> positions(graph.positions.begin(), graph.positions.end());
    for (GraphPoint & p : positions) {
      p.x -= static_cast<float>(graph.col);
      p.y -= static_cast<float>(graph.row);
    }
    GraphDrawing part = graph;
    part.positions = positions;
    const Picture picture = graph_image::renderPicture(part, look, graph.cols, graph.rows, cell_w, cell_h, scale);
    if (!picture.pixels.empty()) drawPictureAt(plane, graph.row, graph.col, picture, kPicture);
  }

 private:
  // The meters (plane, id) that have been drawn as pixels.
  mutable std::set<std::pair<const Plane *, uint64_t>> drawn_;
  // The traces' last pictures by (plane, id), with a print of what they were drawn from.
  struct CachedTrace {
    size_t print = 0;
    Picture picture;
  };
  mutable std::map<std::pair<const Plane *, uint64_t>, CachedTrace> traces_;
};

}  // namespace

std::unique_ptr<Charts> pixelCharts() { return std::make_unique<PixelCharts>(); }

}  // namespace cellui
