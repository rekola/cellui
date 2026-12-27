#include <cellui/term/CellCharts.h>

#include "HeatmapGrid.h"

#include <cellui/Plane.h>
#include <cellui/StyleProvider.h>
#include <cellui/Utf8.h>
#include <cellui/term/GlyphMeter.h>
#include <cellui/term/SubcellGlyphs.h>

#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

namespace cellui {

using namespace heatmap_grid;

namespace term {

namespace {

// The heatmap in cells, no pixel graphics needed: paints one Unicode block glyph per character cell - a sextant
// (2x3 sub-cells, SubcellGlyphs.h's sextantCodepoint()) when
// the display reports it supports Unicode
// 13's sextant range, else a quadrant (2x2 sub-cells, kQuadrantCodepoints),
// read once at construction (the terminal's capabilities don't change
// mid-session) - tripling (sextants) or doubling (quadrants) the
// effective vertical resolution over a flat one-color-per-cell approach.
// Each cell's foreground/background pair is the optimal 2-color
// quantization (quantizeToTwoColors) of its real sub-samples, not a naive
// corner pick or a fixed brightness threshold. 24-bit truecolor is
// near-universally supported even on terminals without sixel/Kitty image
// support, unlike the braille dot glyphs TerminalChart uses for 1D bars -
// a heatmap wants a genuine 2D color field, not a thresholded on/off
// pattern along one axis. Resamples (resampleGrid(), above) from the
// logical gridCols()xgridRows() grid to however many sub-cells this
// widget actually has (2x the character-cell count horizontally always,
// 3x or 2x vertically depending on sextant support).
class CellHeatmapChart : public HeatmapChart {
public:
  CellHeatmapChart(Plane & parent, int grid_cols, int grid_rows, bool sextants)
    : HeatmapChart(parent, grid_cols, grid_rows), use_sextants_(sextants) { }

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
    auto & background = getPlane().getStyles().window_bg_color;
    auto [rows, cols] = getDim();
    if (rows <= 0 || cols <= 0) return;

    int sub_rows = use_sextants_ ? 3 : 2;
    int vcols = cols * 2, vrows = rows * sub_rows; // sextant/quadrant sub-cell resolution
    std::vector<float> agg_brightness, agg_saturation;
    resampleGrid(brightness_, saturation_, gridCols(), gridRows(), vcols, vrows, agg_brightness, agg_saturation);

    std::vector<term::SubcellRgb> samples(static_cast<size_t>(sub_rows * 2));
    for (int sy = 0; sy < rows; sy++) {
      for (int sx = 0; sx < cols; sx++) {
        // Gather this character cell's sub-samples (row-major - top-left
        // first, matching kQuadrantCodepoints'/sextantCodepoint()'s own bit
        // order) from the resampled sub-grid. Screen row 0 is the TOP of
        // the widget, but sub-grid row 0 is the BOTTOM (resampleGrid()'s
        // contract, inherited from HeatmapChart.h's own setGrid()) - flip
        // vertically.
        int bit = 0;
        for (int qy = 0; qy < sub_rows; qy++) {
          int vy_from_top = sy * sub_rows + qy;
          int vy = vrows - 1 - vy_from_top;
          for (int qx = 0; qx < 2; qx++) {
            int vx = sx * 2 + qx;
            size_t idx = static_cast<size_t>(vy * vcols + vx);
            samples[static_cast<size_t>(bit)] = heatmapCellColor(background, agg_saturation[idx], agg_brightness[idx]);
            bit++;
          }
        }

        term::SubcellRgb on_color, off_color;
        int mask = quantizeToTwoColors(samples, on_color, off_color);

        setFgColor(static_cast<int>(on_color.r), static_cast<int>(on_color.g), static_cast<int>(on_color.b));
        setBgColor(static_cast<int>(off_color.r), static_cast<int>(off_color.g), static_cast<int>(off_color.b));
        putstr(sy, sx, utf8::encodeCodepoint(use_sextants_ ? sextantCodepoint(mask) : kQuadrantCodepoints[mask]));
      }
    }
    setFgColor(getPlane().getStyles().window_fg_color);
    setBgColor(background); // don't leave the last cell's colors "stuck" for whatever draws next (e.g. the footer label below)

    for (auto & marker : markers_) {
      int sx = static_cast<int>(marker.u * static_cast<float>(cols));
      int sy = rows - 1 - static_cast<int>(marker.v * static_cast<float>(rows));
      if (sx < 0 || sx >= cols || sy < 0 || sy >= rows) continue;
      putstr(sy, sx, '+');
    }

    for (auto & requested : labels_) {
      CellLabel label = cellLabel(requested, cols, rows);
      int sx = label.col - 1;
      for (const std::string & glyph : utf8::clusters(label.text)) {
        sx += 1;
        if (sx < 0 || sx >= cols) continue;

        // This character's own sub-samples, collapsed to a single mean
        // color - the exception to the normal two-color sextant/quadrant
        // blend that a label-covered cell gets (see labelForegroundColor()).
        term::SubcellRgb sum{0, 0, 0};
        for (int qy = 0; qy < sub_rows; qy++) {
          int vy_from_top = label.row * sub_rows + qy;
          int vy = vrows - 1 - vy_from_top;
          for (int qx = 0; qx < 2; qx++) {
            int vx = sx * 2 + qx;
            size_t idx = static_cast<size_t>(vy * vcols + vx);
            term::SubcellRgb rgb = heatmapCellColor(background, agg_saturation[idx], agg_brightness[idx]);
            sum.r += rgb.r; sum.g += rgb.g; sum.b += rgb.b;
          }
        }
        float sample_count = static_cast<float>(sub_rows * 2);
        term::SubcellRgb mean{sum.r / sample_count, sum.g / sample_count, sum.b / sample_count};

        uint8_t fr, fg, fb;
        labelForegroundColor(mean, fr, fg, fb);
        setFgColor(fr, fg, fb);
        setBgColor(static_cast<int>(mean.r), static_cast<int>(mean.g), static_cast<int>(mean.b));
        putstr(label.row, sx, glyph);
      }
    }
  }

private:
  bool use_sextants_;
  std::vector<float> brightness_, saturation_;
  std::vector<Marker> markers_;
  std::vector<Label> labels_;
};

}  // namespace

void drawCellSparkline(Plane & plane, int row, int col, int rows, const std::vector<SparklineReading> & readings, const SparklineLook & look,
                       int clip_top, int clip_bottom, glyph_meter::Glyphs glyphs) {
  if (rows <= 0 || readings.empty()) return;
  auto & styles = plane.getStyles();
  plane.setBgColor(look.background);
  const int per_cell = glyph_meter::stepsPerCell(glyphs);
  auto column = [&](const SparklineReading & r) {
    // The peak marker is a braille dot; a block glyph's step is too coarse for it to read as one, so it is left out.
    const bool peaks = glyphs == glyph_meter::Glyphs::BRAILLE;
    return glyph_meter::BarColumn{glyph_meter::barSteps(r.fraction, rows, glyphs), peaks ? glyph_meter::barSteps(r.peak, rows, glyphs) : 0};
  };
  // The bar's colour at a height, a fraction of the meter.
  auto barColor = [&](float height) { return look.color ? *look.color : styles.levelColor(height); };
  auto rgb = [](const Color & c) {
    auto v = c.toSrgb8();
    return term::SubcellRgb{static_cast<float>(v[0]), static_cast<float>(v[1]), static_cast<float>(v[2])};
  };
  // The label's characters, one to a cell of the bottom row.
  const std::vector<std::string> label = utf8::clusters(look.label);
  // A lone bar stands in a cell's right dot column; more are two to a cell.
  const bool lone = readings.size() == 1;
  const int cells_wide = lone ? 1 : static_cast<int>((readings.size() + 1) / 2);
  for (int c = 0; c < cells_wide; c++) {
    SparklineReading none;
    const SparklineReading & left = lone ? none : readings[static_cast<size_t>(2 * c)];
    const SparklineReading & right = lone ? readings[0] : (static_cast<size_t>(2 * c + 1) < readings.size() ? readings[static_cast<size_t>(2 * c + 1)] : none);
    const glyph_meter::BarColumn left_bar = lone ? glyph_meter::BarColumn{} : column(left), right_bar = column(right);
    auto glyph_rows = glyph_meter::verticalBar(glyphs, rows, left_bar, right_bar);
    for (int i = 0; i < rows; i++) {
      int y = row + i;
      if (y < clip_top || y >= clip_bottom) continue;
      // A space in the label leaves the bars as they are.
      if (i == rows - 1 && static_cast<size_t>(c) < label.size() && label[static_cast<size_t>(c)] != " ") {
        // Text over the bars: the cell's background is the colour its bars
        // average to (the background where silent, the bar's where full), as in
        // the heatmap, and the glyph is laid over it.
        term::SubcellRgb sum{0, 0, 0};
        for (int sub = 0; sub < per_cell; sub++) {
          int step = per_cell - sub;  // 1-based from the bottom of this cell
          for (const glyph_meter::BarColumn * bar : {&left_bar, &right_bar}) {
            bool lit = step <= bar->steps || step == bar->peak_steps;
            term::SubcellRgb sample = rgb(lit ? barColor(static_cast<float>(step) / static_cast<float>(per_cell * rows)) : look.background);
            sum.r += sample.r;
            sum.g += sample.g;
            sum.b += sample.b;
          }
        }
        const float samples = static_cast<float>(2 * per_cell);
        term::SubcellRgb mean{sum.r / samples, sum.g / samples, sum.b / samples};
        uint8_t fr, fg, fb;
        heatmap_grid::labelForegroundColor(mean, fr, fg, fb);
        plane.setFgColor(fr, fg, fb);
        plane.setBgColor(static_cast<int>(mean.r), static_cast<int>(mean.g), static_cast<int>(mean.b));
        plane.putstr(y, col + c, label[static_cast<size_t>(c)]);
        plane.setBgColor(look.background);
        continue;
      }
      // Shaded by the height of this cell; i = 0 is the top one.
      plane.setFgColor(barColor((static_cast<float>(rows - i) - 0.5f) / static_cast<float>(rows)));
      plane.putstr(y, col + c, glyph_rows[static_cast<size_t>(i)]);
    }
  }
}

void drawCellTrace(Plane & plane, int row, int col, int rows, int cols, std::span<const float> values, const TraceLook & look, int clip_top,
                   int clip_bottom) {
  if (rows <= 0 || cols <= 0) return;
  // A dot column for each half cell, a level for each quarter of a row; level 0 is the bottom one.
  const int dot_cols = 2 * cols, levels = 4 * rows;
  // The same sampling as the picture's (a time axis, a dashed stretch), so the two versions agree.
  const trace_image::Samples samples = trace_image::sampleTrace(values, look, static_cast<size_t>(dot_cols));
  const std::vector<float> & points = samples.level;
  // No cursor in cells: a terminal shows the reading beside the title, and a mark in the line would only read as part of the series.
  // Each column's dots run from its point toward the middle of the way to
  // each neighbour, so a steep stretch is a connected line, not scattered dots. A column with no line (before the first value or after the last) has
  // no dots; a dashed stretch has dots in two columns of every four, counted from where it starts, and the cell is drawn dim.
  std::vector<int> low(static_cast<size_t>(dot_cols), 1), high(static_cast<size_t>(dot_cols), 0);  // empty: low > high
  if (!points.empty()) {
    std::vector<int> y(points.size());
    for (size_t i = 0; i < points.size(); i++) y[i] = std::clamp(static_cast<int>(std::lround(points[i] * static_cast<float>(levels - 1))), 0, levels - 1);
    size_t run = 0;  // columns into the dashed stretch
    for (size_t i = 0; i < y.size(); i++) {
      if (!samples.present[i]) continue;
      run = samples.dashed[i] ? run + 1 : 0;
      if (samples.dashed[i] && ((run - 1) / 2) % 2 == 1) continue;  // the gap between two dashes
      low[i] = high[i] = y[i];
      if (i > 0 && samples.present[i - 1]) {
        int mid = (y[i] + y[i - 1]) / 2;
        low[i] = std::min(low[i], mid);
        high[i] = std::max(high[i], mid);
      }
      if (i + 1 < y.size() && samples.present[i + 1]) {
        int mid = (y[i] + y[i + 1]) / 2;
        low[i] = std::min(low[i], mid);
        high[i] = std::max(high[i], mid);
      }
    }
    // A lone point, the end of a dashed stretch: a mark three dots tall and two wide, so it is seen between the dashes.
    if (samples.lone) {
      for (size_t i = y.size(); i-- > 0;) {
        if (!samples.present[i]) continue;
        for (size_t k = i >= 1 ? i - 1 : i; k <= i; k++) {
          if (low[k] > high[k]) low[k] = high[k] = y[i];
          low[k] = std::min(low[k], std::max(0, y[i] - 1));
          high[k] = std::max(high[k], std::min(levels - 1, y[i] + 1));
        }
        break;
      }
    }
  }
  const std::vector<float> & light = samples.light;
  plane.setBgColor(look.background);
  for (int i = 0; i < rows; i++) {
    int y = row + i;
    if (y < clip_top || y >= clip_bottom) continue;
    for (int c = 0; c < cols; c++) {
      int mask = 0;
      for (int sub = 0; sub < 4; sub++) {
        int level = (rows - 1 - i) * 4 + (3 - sub);  // sub 0 is the cell's top dot row
        for (int dx = 0; dx < 2; dx++) {
          size_t x = static_cast<size_t>(2 * c + dx);
          if ((level >= low[x] && level <= high[x])) mask |= 1 << (sub * 2 + dx);
        }
      }
      // A cell has one colour: the brighter of its two dot columns. Light past white is kept in it: the display's tone map
      // (Color::toSrgb8()) washes it toward white, as it does a picture's.
      const size_t x = static_cast<size_t>(2 * c);
      const float bright = look.light_from == LightFrom::HEIGHT ? (static_cast<float>(rows - i) - 0.5f) / static_cast<float>(rows)
                                                                : std::max(light[x], light[x + 1]);
      // A cell that holds only a dashed stretch is dim, as the picture's dashes are.
      const bool dim = (samples.dashed[x] || samples.dashed[x + 1]) && !(samples.present[x] && !samples.dashed[x]) && !(samples.present[x + 1] && !samples.dashed[x + 1]);
      plane.setFgColor(dim ? look.background.blend(trace_image::kDashedLine, look.line) : trace_image::lineColorAt(look, bright, true));
      plane.putstr(y, col + c, utf8::encodeCodepoint(brailleCodepoint(mask)));
    }
  }
}

// Each sub-row of a cell gets its own centred, symmetric fill across the
// whole row's width, antialiased from the amplitudes' real values: a bar's
// edge is a fractional position, so the half-column slot it lands in is
// shaded by its overlap, and each sub-row averages the coverage of the
// slices that fall in it. A cell shows only two colours, so the best-fitting
// pair for its blended sub-samples picks the glyph.
void drawCellWaveformRow(Plane & plane, int row, int col, int width, const std::vector<float> & slices, const WaveformLook & look,
                         bool sextants) {
  if (width <= 0 || slices.empty()) return;
  const int sub_rows = sextants ? 3 : 2;
  const int per_sub_row = std::max<int>(1, static_cast<int>(slices.size()) / sub_rows);
  auto bg8 = look.bg.toSrgb8(), fg8 = look.fg.toSrgb8();
  term::SubcellRgb bg_rgb{static_cast<float>(bg8[0]), static_cast<float>(bg8[1]), static_cast<float>(bg8[2])};
  term::SubcellRgb fg_rgb{static_cast<float>(fg8[0]), static_cast<float>(fg8[1]), static_cast<float>(fg8[2])};
  const int total_slots = width * 2;
  auto slotCoverage = [&](float value, int gc) {
    value = std::clamp(value, 0.0f, 1.0f);
    double fill_count = static_cast<double>(value) * total_slots;
    double fill_start = (total_slots - fill_count) / 2.0;
    double fill_end = fill_start + fill_count;
    double overlap = std::min(static_cast<double>(gc + 1), fill_end) - std::max(static_cast<double>(gc), fill_start);
    return std::clamp(overlap, 0.0, 1.0);
  };
  std::vector<term::SubcellRgb> samples(static_cast<size_t>(sub_rows * 2));
  for (int c = 0; c < width; c++) {
    float max_coverage = 0.0f;
    for (int s = 0; s < sub_rows; s++) {
      for (int h = 0; h < 2; h++) {
        int gc = c * 2 + h;
        double coverage_sum = 0.0;
        for (int m = 0; m < per_sub_row; m++) {
          size_t index = std::min(slices.size() - 1, static_cast<size_t>(s * per_sub_row + m));
          coverage_sum += slotCoverage(slices[index], gc);
        }
        auto coverage = static_cast<float>(coverage_sum / per_sub_row);
        max_coverage = std::max(max_coverage, coverage);
        samples[static_cast<size_t>(s * 2 + h)] = term::SubcellRgb{
          bg_rgb.r * (1.0f - coverage) + fg_rgb.r * coverage,
          bg_rgb.g * (1.0f - coverage) + fg_rgb.g * coverage,
          bg_rgb.b * (1.0f - coverage) + fg_rgb.b * coverage,
        };
      }
    }
    // No coverage anywhere in the cell: checked against the coverage itself,
    // not the quantizer's mask, which ties at 0 for a fully covered cell too.
    constexpr float kQuietCoverageThreshold = 0.05f;
    if (max_coverage < kQuietCoverageThreshold) {
      // Guide lines at the centre (zero amplitude) and the quarter columns
      // (half amplitude, about -6 dBFS), only where nothing real is drawn.
      if (c == width / 2) {
        plane.setFgColor(look.guide);
        plane.setBgColor(look.bg);
        plane.putstr(row, col + c, "│");
        continue;
      }
      if (c == width / 4 || c == 3 * width / 4) {
        // Secondary to the centre line: half its strength, tinted with the clip's colour.
        auto tinted = look.guide.blend(0.5f, look.fg);
        plane.setFgColor(look.bg.blend(0.5f, tinted));
        plane.setBgColor(look.bg);
        plane.putstr(row, col + c, "│");
        continue;
      }
      // A faint dot tinted toward the clip's colour, so a quiet stretch still
      // reads as "the clip is here".
      constexpr float kQuietDotTint = 0.35f;
      auto darkened = look.fg.blend(0.5f, Color());
      plane.setFgColor(look.bg.blend(kQuietDotTint, darkened));
      plane.setBgColor(look.bg);
      plane.putstr(row, col + c, "·");
      continue;
    }
    term::SubcellRgb on_color, off_color;
    int mask = quantizeToTwoColors(samples, on_color, off_color);
    plane.setFgColor(Color(static_cast<int>(on_color.r), static_cast<int>(on_color.g), static_cast<int>(on_color.b)));
    plane.setBgColor(Color(static_cast<int>(off_color.r), static_cast<int>(off_color.g), static_cast<int>(off_color.b)));
    unsigned codepoint = sextants ? sextantCodepoint(mask) : kQuadrantCodepoints[mask];
    plane.putstr(row, col + c, utf8::encodeCodepoint(codepoint));
  }
}

void drawCellGraph(Plane & plane, int top, int left, int rows, int cols, const GraphDrawing & graph, const GraphLook & look) {
  if (rows <= 0 || cols <= 0) return;
  struct Dots {
    int mask = 0;
    float strength = 0.0f;
    bool of_cursor = false;
  };
  std::vector<Dots> cells(static_cast<size_t>(rows) * static_cast<size_t>(cols));
  auto place = [&](uint32_t node) {
    return GraphPoint{graph.positions[node].x - static_cast<float>(left), graph.positions[node].y - static_cast<float>(top)};
  };
  if (graph.topology) {
    const int dot_cols = 2 * cols, dot_rows = 4 * rows;
    const auto edges = graph.topology->edges();
    const uint32_t count = static_cast<uint32_t>(graph.edges ? graph.edges->size() : edges.size());
    for (uint32_t k = 0; k < count; k++) {
      const uint32_t i = graph.edges ? (*graph.edges)[k] : k;
      const auto [from, to] = edges[i];
      if (from == to) continue;
      const GraphPoint a = place(from), b = place(to);
      float x0 = a.x * 2.0f, y0 = a.y * 4.0f;
      float x1 = b.x * 2.0f, y1 = b.y * 4.0f;
      const float from_x = x0, from_y = y0, dx = x1 - x0, dy = y1 - y0;
      if (!graph_image::clipLine(x0, y0, x1, y1, static_cast<float>(dot_cols), static_cast<float>(dot_rows))) continue;
      const bool of_cursor = graph.cursor && (from == *graph.cursor || to == *graph.cursor);
      const float strength = graph_image::edgeStrength(graph.topology->weight(i));
      // A dot for each column (or row, in a steep line), where the whole line crosses its middle: the same dots wherever the
      // view cuts the line, so that they do not shimmer as it scrolls.
      const bool steep = std::fabs(dy) > std::fabs(dx);
      const float low = steep ? std::min(y0, y1) : std::min(x0, x1), high = steep ? std::max(y0, y1) : std::max(x0, x1);
      for (int s = static_cast<int>(low); s <= static_cast<int>(high); s++) {
        const float middle = static_cast<float>(s) + 0.5f;
        const float along = steep ? (dy == 0.0f ? 0.0f : (middle - from_y) / dy) : (dx == 0.0f ? 0.0f : (middle - from_x) / dx);
        const float t = std::clamp(along, 0.0f, 1.0f);
        const int x = steep ? static_cast<int>(std::floor(from_x + dx * t)) : s;
        const int y = steep ? s : static_cast<int>(std::floor(from_y + dy * t));
        if (x < 0 || x >= dot_cols || y < 0 || y >= dot_rows) continue;
        Dots & cell = cells[static_cast<size_t>(y / 4) * static_cast<size_t>(cols) + static_cast<size_t>(x / 2)];
        cell.mask |= 1 << ((y % 4) * 2 + x % 2);
        if (of_cursor != cell.of_cursor) cell.strength = of_cursor ? strength : cell.strength;
        else cell.strength = std::max(cell.strength, strength);
        cell.of_cursor |= of_cursor;
      }
    }
  }
  plane.setSeeThrough(look.transparent);
  if (look.transparent) plane.setBgDefault();
  else plane.setBgColor(look.background);
  for (int row = 0; row < rows; row++) {
    for (int col = 0; col < cols; col++) {
      const Dots & cell = cells[static_cast<size_t>(row) * static_cast<size_t>(cols) + static_cast<size_t>(col)];
      plane.setFgColor(look.background.blend(cell.strength, cell.of_cursor ? look.cursor_edge : look.edge));
      plane.putstr(top + row, left + col, utf8::encodeCodepoint(brailleCodepoint(cell.mask)));
    }
  }
  if (!graph.topology) return;
  auto mark = [&](uint32_t node, const char * glyph, const Color & color) {
    const GraphPoint at = place(node);
    if (!(at.x >= 0.0f && at.x < static_cast<float>(cols) && at.y >= 0.0f && at.y < static_cast<float>(rows))) return;
    plane.setFgColor(color);
    plane.putstr(top + static_cast<int>(at.y), left + static_cast<int>(at.x), glyph);
  };
  const uint32_t count = graph.nodes ? static_cast<uint32_t>(graph.nodes->size()) : graph.topology->nodeCount();
  for (uint32_t k = 0; k < count; k++) {
    const uint32_t i = graph.nodes ? (*graph.nodes)[k] : k;
    mark(i, "●", graph.colors[i]);
  }
  if (graph.cursor) mark(*graph.cursor, "◉", look.cursor);
  if (graph.pressed) mark(*graph.pressed, "◉", look.pressed);
  else if (graph.hovered) mark(*graph.hovered, graph.hovered == graph.cursor ? "◉" : "◎", look.hovered);
}

namespace {

class CellCharts : public Charts {
 public:
  CellCharts(bool sextants, bool octants)
    : sextants_(sextants), meter_glyphs_(octants ? glyph_meter::Glyphs::OCTANTS : sextants ? glyph_meter::Glyphs::BLOCKS : glyph_meter::Glyphs::BRAILLE) { }

  int sparklineSteps(const Plane &, int rows) const override { return rows * glyph_meter::stepsPerCell(meter_glyphs_); }
  int traceSteps(const Plane &, int rows) const override { return rows * 4; }
  std::shared_ptr<HeatmapChart> heatmap(Plane & parent, int grid_cols, int grid_rows) const override {
    return std::make_shared<CellHeatmapChart>(parent, grid_cols, grid_rows, sextants_);
  }
  void drawSparkline(Plane & plane, int row, int col, int rows, const std::vector<SparklineReading> & readings, const SparklineLook & look,
                     int clip_top, int clip_bottom, uint64_t) const override {
    drawCellSparkline(plane, row, col, rows, readings, look, clip_top, clip_bottom, meter_glyphs_);
  }
  void drawTrace(Plane & plane, int row, int col, int rows, int cols, std::span<const float> values, const TraceLook & look, int clip_top,
                 int clip_bottom, uint64_t) const override {
    drawCellTrace(plane, row, col, rows, cols, values, look, clip_top, clip_bottom);
  }
  void drawWaveformRow(Plane & plane, int row, int col, int width, const std::vector<float> & slices, const WaveformLook & look) const override {
    drawCellWaveformRow(plane, row, col, width, slices, look, sextants_);
  }
  void drawGraph(Plane & plane, int row, int col, int rows, int cols, const GraphDrawing & graph, const GraphLook & look, uint64_t) const override {
    drawCellGraph(plane, row, col, rows, cols, graph, look);
  }

 private:
  bool sextants_;
  glyph_meter::Glyphs meter_glyphs_;
};

// Only the terminal renderer may choose glyph charts when the target has no
// picture geometry (including private planes used by background producers).
class TerminalCharts : public Charts {
 public:
  TerminalCharts(bool sextants, bool octants) : cells_(sextants, octants), pixels_(pixelCharts()) {}

  int sparklineSteps(const Plane & plane, int rows) const override { return forPlane(plane).sparklineSteps(plane, rows); }
  int traceSteps(const Plane & plane, int rows) const override { return forPlane(plane).traceSteps(plane, rows); }
  std::shared_ptr<HeatmapChart> heatmap(Plane & parent, int grid_cols, int grid_rows) const override {
    return forPlane(parent).heatmap(parent, grid_cols, grid_rows);
  }
  void drawSparkline(Plane & plane, int row, int col, int rows, const std::vector<SparklineReading> & readings, const SparklineLook & look,
                     int clip_top, int clip_bottom, uint64_t id) const override {
    forPlane(plane).drawSparkline(plane, row, col, rows, readings, look, clip_top, clip_bottom, id);
  }
  void drawTrace(Plane & plane, int row, int col, int rows, int cols, std::span<const float> values, const TraceLook & look,
                 int clip_top, int clip_bottom, uint64_t id) const override {
    forPlane(plane).drawTrace(plane, row, col, rows, cols, values, look, clip_top, clip_bottom, id);
  }
  void drawWaveformRow(Plane & plane, int row, int col, int width, const std::vector<float> & slices, const WaveformLook & look) const override {
    forPlane(plane).drawWaveformRow(plane, row, col, width, slices, look);
  }
  void drawGraph(Plane & plane, int row, int col, int rows, int cols, const GraphDrawing & graph, const GraphLook & look, uint64_t id) const override {
    forPlane(plane).drawGraph(plane, row, col, rows, cols, graph, look, id);
  }

 private:
  const Charts & forPlane(const Plane & plane) const {
    int h = 0, w = 0;
    if (pixels_ && plane.cellPixelSize(h, w) && h > 0 && w > 0) return *pixels_;
    return cells_;
  }
  CellCharts cells_;
  std::unique_ptr<Charts> pixels_;
};

}  // namespace

std::unique_ptr<Charts> cellCharts(bool sextants, bool octants) { return std::make_unique<CellCharts>(sextants, octants); }
std::unique_ptr<Charts> terminalCharts(bool sextants, bool octants) { return std::make_unique<TerminalCharts>(sextants, octants); }

}  // namespace term
}  // namespace cellui
