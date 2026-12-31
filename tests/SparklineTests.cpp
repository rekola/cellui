#include "TestFramework.h"

#include <cellui/SurfacePlane.h>

#include <cmath>
#include <set>
#include <cellui/term/CellCharts.h>
#include <cellui/term/GlyphMeter.h>
#include <cellui/Charts.h>
#include <algorithm>
#include <cellui/SparklineImage.h>
#include <cellui/WaveformImage.h>

using namespace cellui;

namespace {

struct Rgb { int r, g, b; };

Rgb at(const std::vector<uint32_t> & img, unsigned width, unsigned x, unsigned y) {
  uint32_t p = img[y * width + x];
  return {int(p & 0xff), int((p >> 8) & 0xff), int((p >> 16) & 0xff)};
}

bool same(Rgb a, const Color & c) { return a.r == c.getRed() && a.g == c.getGreen() && a.b == c.getBlue(); }

}  // namespace

TEST(sparkline_image_fills_its_slot_from_the_bottom) {
  StyleProvider styles;
  SparklineLook look{Color(10, 20, 30), Color(200, 100, 50), {}};
  // One cell's two dot columns, the bar in the right one, half full.
  auto img = sparkline_image::render({std::nullopt, SparklineReading{0.5f, 0.0f}}, look, 20, 40, styles);
  CHECK(img.size() == 800u);
  CHECK(same(at(img, 20, 15, 39), *look.color));    // low in the right slot
  CHECK(same(at(img, 20, 15, 12), look.background));  // above the level
  CHECK(same(at(img, 20, 5, 39), look.background));   // the empty left slot
  // A peak line.
  img = sparkline_image::render({SparklineReading{0.0f, 0.75f}}, look, 10, 40, styles);
  CHECK(same(at(img, 10, 5, 10), *look.color) && same(at(img, 10, 5, 4), look.background) && same(at(img, 10, 5, 30), look.background));
}

TEST(sparkline_image_the_bar_is_one_hue_shaded_by_height) {
  StyleProvider styles;
  SparklineLook look{Color(10, 20, 30), std::nullopt};
  auto img = sparkline_image::render({SparklineReading{1.0f, 1.0f}}, look, 10, 40, styles);
  // Green all the way up: never another hue, loud brighter than quiet.
  for (unsigned y : {unsigned(38), unsigned(28), unsigned(18), unsigned(8), unsigned(1)}) {
    Rgb p = at(img, 10, 5, y);
    CHECK(p.g >= p.r && p.g >= p.b);
  }
  CHECK(at(img, 10, 5, 38).g < at(img, 10, 5, 20).g);
  CHECK(at(img, 10, 5, 20).g < at(img, 10, 5, 8).g + 1);
}

TEST(sparkline_image_float_picture_lights_the_loud_end_of_the_bar_past_white) {
  StyleProvider styles;
  SparklineLook look{Color(10, 20, 30), std::nullopt};
  auto pic = sparkline_image::renderPicture({SparklineReading{1.0f, 1.0f}}, look, 10, 40, styles, 1.0f, true);
  if (!pic.isHdr()) return;  // no float surfaces here; the 8-bit picture is the same colours mapped
  CHECK(pic.hdr.size() == 10u * 40u * 4u);
  // Past white is judged in linear sRGB, where Color::toSrgb8() maps it.
  auto peak = [&](unsigned x, unsigned y) {
    const float * p = &pic.hdr[(y * 10 + x) * 4];  // as stored: the light is the colour channels times hdr_scale
    auto v = Color::linear(p[0] * pic.hdr_scale, p[1] * pic.hdr_scale, p[2] * pic.hdr_scale).linearSrgb();
    return std::max({v[0], v[1], v[2]});
  };
  auto green_share = [&](unsigned y) {
    const float * p = &pic.hdr[(y * 10 + 5) * 4];
    auto v = Color::linear(p[0] * pic.hdr_scale, p[1] * pic.hdr_scale, p[2] * pic.hdr_scale).linearSrgb();
    return v[1] / std::max(v[0] + v[1] + v[2], 1e-6f);
  };
  CHECK(peak(5, 1) > 1.5f);  // the top
  for (unsigned y = 30; y < 40; y++) CHECK(peak(5, y) <= 1.0f);  // the quiet end is not
  CHECK(green_share(1) > 0.6f && green_share(35) > 0.6f);  // one hue
}

TEST(sparkline_image_spaces_its_bars_evenly_with_the_rest_at_the_edges) {
  StyleProvider styles;
  SparklineLook look{Color(10, 20, 30), Color(200, 100, 50)};
  // 27 pixels don't divide into 4 slots: the bars stay evenly spaced.
  std::vector<std::optional<SparklineReading>> full(4, SparklineReading{1.0f, 0.0f});
  auto img = sparkline_image::render(full, look, 27, 8, styles);
  std::vector<unsigned> starts, ends;
  for (unsigned x = 0; x < 27; x++) {
    bool on = same(at(img, 27, x, 4), *look.color);
    bool before = x > 0 && same(at(img, 27, x - 1, 4), *look.color);
    if (on && !before) starts.push_back(x);
    if (!on && before) ends.push_back(x);
  }
  if (same(at(img, 27, 26, 4), *look.color)) ends.push_back(27);
  CHECK(starts.size() == 4 && ends.size() == 4);
  for (size_t i = 1; i < starts.size() && i < ends.size(); i++) {
    CHECK(starts[i] - starts[i - 1] == starts[1] - starts[0]);
    CHECK(ends[i] - starts[i] == ends[0] - starts[0]);
  }
  if (starts.size() == 4 && ends.size() == 4) {
    unsigned left = starts[0], right = 27 - ends[3];
    CHECK(left <= right + 1 && right <= left + 1);
  }
}

TEST(sparkline_cell_version_is_the_braille_bar_clipped_to_its_rows) {
  StyleProvider styles;
  CellBuffer b(6, 2);
  SurfacePlane root(b, styles);
  SparklineReading reading{0.6f, 0.9f};
  // Five rows from row 0, the top one clipped away.
  term::drawCellSparkline(root, 0, 1, 5, {reading}, SparklineLook{styles.window_bg_color, std::nullopt}, 1, 6);
  root.refresh();
  auto bar = term::glyph_meter::verticalBar(reading.fraction, 5, reading.peak);
  CHECK(b.at(0, 1).text == " ");
  for (int i = 1; i < 5; i++) CHECK(b.at(i, 1).text == bar[static_cast<size_t>(i)]);
}

TEST(sparkline_pixel_version_shows_only_its_visible_rows) {
  auto scopes = pixelCharts();
  if (!scopes) return;  // no pixel backend in this build
  StyleProvider styles;
  CellBuffer b(6, 3);
  SurfacePlane root(b, styles);
  root.setCellPixelSize(8, 4);
  // A five-row meter from row -2: rows 0-2 show, of the whole picture.
  scopes->drawSparkline(root, -2, 2, 5, SparklineReading{0.5f, 0.0f}, SparklineLook{styles.window_bg_color, std::nullopt}, 0, 6);
  root.refresh();
  CHECK(root.images().size() == 1);
  CHECK(root.images()[0].row == -2 && root.images()[0].col == 2 && root.images()[0].image->height == 5 * 8);
  CHECK(b.at(0, 2).image && b.at(2, 2).image && !b.at(3, 2).image && !b.at(0, 1).image);
  // Scrolled, it is the same picture, placed elsewhere.
  uint64_t version = 0;
  for (int row = -1; row <= 3; row++) {
    root.erase();
    scopes->drawSparkline(root, row, 2, 5, SparklineReading{0.5f, 0.0f}, SparklineLook{styles.window_bg_color, std::nullopt}, 0, 6, 9);
    root.refresh();
    CHECK(root.images().size() == 1 && root.images()[0].row == row);
    if (row == -1) version = root.images()[0].image->version;
    CHECK(root.images()[0].image->version == version);
  }
  // Clipped to rows 1-2 of the plane: the cells outside stay text.
  root.erase();
  scopes->drawSparkline(root, 0, 2, 5, SparklineReading{0.5f, 0.0f}, SparklineLook{styles.window_bg_color, std::nullopt}, 1, 3, 9);
  root.refresh();
  CHECK(!b.at(0, 2).image && b.at(1, 2).image && b.at(2, 2).image && !b.at(3, 2).image);
  // Without pixel geometry the graphical renderer never substitutes glyphs.
  CellBuffer c(5, 1);
  SurfacePlane plain(c, styles);
  scopes->drawSparkline(plain, 0, 0, 5, SparklineReading{1.0f, 0.0f}, SparklineLook{styles.window_bg_color, std::nullopt}, 0, 5);
  plain.refresh();
  CHECK(plain.images().empty() && c.at(4, 0).text == " ");
}

TEST(terminal_chart_renderer_selects_its_representation_for_the_target) {
  StyleProvider styles;
  CellBuffer b(3, 4);
  SurfacePlane root(b, styles);
  auto charts = term::terminalCharts(false, false);
  SparklineReading reading{0.6f, 0.9f};
  SparklineLook look{styles.window_bg_color, std::nullopt};
  charts->drawSparkline(root, 0, 0, 3, reading, look, 0, 3);
  root.refresh();
  CHECK(root.images().empty());
  CHECK(b.at(2, 0).text != " ");
  CHECK(charts->sparklineSteps(root, 3) == 12);
  root.erase();
  root.setCellPixelSize(16, 8);
  charts->drawSparkline(root, 0, 0, 3, reading, look, 0, 3);
  root.refresh();
  CHECK(root.images().size() == 1);
  CHECK(charts->sparklineSteps(root, 3) == 48);
}

TEST(graphical_charts_without_pixel_geometry_do_not_emit_chart_glyphs) {
  auto charts = pixelCharts();
  StyleProvider styles;
  CellBuffer b(5, 6);
  SurfacePlane root(b, styles);
  charts->drawSparkline(root, 0, 0, 3, SparklineReading{1.0f, 0.9f}, {styles.window_bg_color, std::nullopt}, 0, 5);
  charts->drawTrace(root, 0, 1, 3, 4, std::vector<float>{0.0f, 1.0f}, {styles.window_bg_color, styles.window_fg_color}, 0, 5);
  charts->drawWaveformRow(root, 4, 0, 6, std::vector<float>(kWaveformSlices, 1.0f), {styles.window_fg_color, styles.window_bg_color, styles.window_fg_color});
  root.refresh();
  CHECK(root.images().empty());
  for (int r = 0; r < b.rows(); ++r)
    for (int c = 0; c < b.cols(); ++c)
      CHECK(b.at(r, c).text == " ");
}

TEST(waveform_row_cell_version_fills_loud_slices_and_dots_quiet_ones) {
  StyleProvider styles;
  CellBuffer b(1, 16);
  SurfacePlane root(b, styles);
  WaveformLook look{styles.window_fg_color, styles.window_bg_color, styles.window_border_color};
  auto scopes = cellui::term::cellCharts();
  // A full-width bar in every slice fills the row; silence leaves guide lines and dots.
  scopes->drawWaveformRow(root, 0, 0, 16, std::vector<float>(kWaveformSlices, 1.0f), look);
  root.refresh();
  for (int c = 0; c < 16; c++) {
    CHECK(b.at(0, c).text != "·" && b.at(0, c).text != "│");
    // Covered cells take the bar's colour (to within the quantizer's rounding).
    CHECK(b.at(0, c).bg && std::abs(b.at(0, c).bg->toSrgb8()[0] - styles.window_fg_color.toSrgb8()[0]) <= 2);
  }
  scopes->drawWaveformRow(root, 0, 0, 16, std::vector<float>(kWaveformSlices, 0.0f), look);
  root.refresh();
  CHECK(b.at(0, 8).text == "│");
  CHECK(b.at(0, 1).text == "·");
}

TEST(waveform_row_pixel_version_is_a_row_wide_image) {
  auto image = waveform_image::render(std::vector<float>(kWaveformSlices, 0.5f), Color(255, 255, 255), Color(0, 0, 0), Color(128, 128, 128), 40, 10);
  CHECK(image.size() == 400u);
  // Centre column is covered by the bar; the outer edge is the background.
  CHECK((image[5 * 40 + 20] & 0xffffffu) != 0u);
  CHECK((image[5 * 40 + 0] & 0xffffffu) == 0u);
}

TEST(waveform_row_float_picture_lights_only_the_loud_slices_past_white) {
  std::vector<float> slices(kWaveformSlices, 0.5f);
  slices[0] = 1.0f;  // the first band: full scale
  auto pic = waveform_image::renderPicture(slices, Color(200, 200, 200), Color(0, 0, 0), Color(128, 128, 128), 40, 40, 1.0f, true);
  if (!pic.isHdr()) return;  // no float surfaces here; the 8-bit picture is checked above
  CHECK(pic.hdr.size() == 40u * 40u * 4u);
  auto peak = [&](unsigned x, unsigned y) {
    const float * p = &pic.hdr[(y * 40 + x) * 4];  // stored: times hdr_scale is the light
    return std::max({p[0], p[1], p[2]}) * pic.hdr_scale;
  };
  // The first band's bar is past white; a half-amplitude band's is the colour as given, under it.
  CHECK(peak(20, 0) > 1.5f);
  CHECK(peak(20, 20) <= 1.0f && peak(20, 20) > 0.3f);
}

TEST(sparkline_with_several_bars_puts_two_to_a_cell_from_the_left) {
  StyleProvider styles;
  CellBuffer b(4, 4);
  SurfacePlane root(b, styles);
  SparklineLook look{styles.window_bg_color, std::nullopt};
  // Three bars: two cells, the second with only its left bar.
  term::drawCellSparkline(root, 0, 1, 4, {{1.0f, 0.0f}, {1.0f, 0.0f}, {1.0f, 0.0f}}, look, 0, 4);
  root.refresh();
  CHECK(b.at(3, 1).text == "\xe2\xa3\xbf");  // both columns full
  CHECK(b.at(3, 2).text == "\xe2\xa1\x87");  // only the left column
  CHECK(b.at(3, 3).text == " ");
}

TEST(octant_codepoints_are_the_standard_blocks) {
  using term::octantCodepoint;
  CHECK(octantCodepoint(0x00) == 0x0020u && octantCodepoint(0xFF) == 0x2588u);
  CHECK(octantCodepoint(0x04) == 0x1CD00u);  // octant 3, the first of the new block
  CHECK(octantCodepoint(0x06) == 0x1CD01u && octantCodepoint(0x07) == 0x1CD02u);
  CHECK(octantCodepoint(0xFE) == 0x1CDE5u);  // all but octant 1, the last
  CHECK(octantCodepoint(0x0F) == 0x2580u && octantCodepoint(0xF0) == 0x2584u);
  // Every mask gets its own glyph.
  std::set<unsigned> seen;
  for (int m = 0; m < 256; m++) seen.insert(octantCodepoint(m));
  CHECK(seen.size() == 256u);
}

TEST(sparkline_label_is_text_over_the_bottom_row_on_the_bars_colour) {
  StyleProvider styles;
  CellBuffer b(4, 3);
  SurfacePlane root(b, styles);
  SparklineLook look{styles.window_bg_color, std::nullopt, "AB"};
  // Two full bars, then two silent ones.
  term::drawCellSparkline(root, 0, 0, 3, {{1.0f, 0.0f}, {1.0f, 0.0f}, {0.0f, 0.0f}, {0.0f, 0.0f}}, look, 0, 3, term::glyph_meter::Glyphs::OCTANTS);
  root.refresh();
  CHECK(b.at(2, 0).text == "A" && b.at(2, 1).text == "B");
  auto red = [&](int c) { return b.at(2, c).bg->toSrgb8()[1]; };
  // Full: the bar's colour; silent: the plain background.
  CHECK(red(0) > styles.window_bg_color.toSrgb8()[1] + 40);
  CHECK(b.at(2, 1).bg->toSrgb8()[1] == styles.window_bg_color.toSrgb8()[1]);
  CHECK(b.at(1, 0).text != "A");
}

TEST(sparkline_label_space_shows_the_bars_and_block_glyphs_have_no_peak) {
  StyleProvider styles;
  CellBuffer b(4, 3);
  SurfacePlane root(b, styles);
  SparklineLook look{styles.window_bg_color, std::nullopt, " B"};
  // Half-full bars with a peak well above: no peak step in octants.
  term::drawCellSparkline(root, 0, 0, 3, {{0.5f, 0.9f}, {0.5f, 0.9f}, {0.5f, 0.9f}, {0.5f, 0.9f}}, look, 0, 3, term::glyph_meter::Glyphs::OCTANTS);
  root.refresh();
  CHECK(b.at(2, 0).text == "\xe2\x96\x88");  // a full block: the bars, not a blank
  CHECK(b.at(2, 1).text == "B");
  CHECK(b.at(0, 0).text == " ");  // no peak marker up top
}

TEST(pixel_charts_publish_graphics_and_only_changed_lists_are_rasterised) {
  StyleProvider styles;
  CellBuffer cells(6, 12);
  SurfacePlane root(cells, styles);
  root.setCellPixelSize(16, 8);
  root.setDisplayScale(1.5);
  auto charts = pixelCharts();
  SparklineLook meter{styles.window_bg_color, std::nullopt, "VU"};
  WaveformLook wave{styles.window_fg_color, styles.window_bg_color, styles.window_border_color};
  charts->drawSparkline(root, 0, 0, 3, SparklineReading{0.6f, 0.9f}, meter, 0, 3, 10);
  charts->drawWaveformRow(root, 4, 0, 6, {0.5f, 1.0f}, wave);
  root.refresh();
  int graphics_nodes = 0;
  for (const auto & node : root.sceneOwner().describe())
    if (std::holds_alternative<scene::GraphicsContent>(node.content)) ++graphics_nodes;
  CHECK(graphics_nodes == 2);
  CHECK(root.images().size() == 2);
  if (root.images().size() != 2) return;
  const auto meter_image = root.images()[0].image;
  const auto wave_image = root.images()[1].image;
  // A placement-only change with equivalent content keeps the picture,
  // even when a sibling list changes in the very same frame.
  root.erase();
  charts->drawSparkline(root, 1, 0, 3, SparklineReading{0.6f, 0.9f}, meter, 0, 4, 10);
  charts->drawWaveformRow(root, 4, 0, 6, {0.1f, 0.5f}, wave);
  root.refresh();
  CHECK(root.images().size() == 2);
  if (root.images().size() != 2) return;
  CHECK(root.images()[0].image == meter_image);
  CHECK(root.images()[1].image != wave_image);
  CHECK(root.images()[1].image->pixels != wave_image->pixels);
  // A format change invalidates the raster, not the recording.
  root.setHdrPictures(true);
  root.refresh();
  CHECK(root.images().size() == 2);
  if (root.images().size() == 2) CHECK(root.images()[0].image != meter_image);
}

TEST(graphics_replay_applies_coordinate_scale_and_drawing_order) {
  StyleProvider styles;
  CellBuffer cells(2, 2);
  SurfacePlane root(cells, styles);
  root.setCellPixelSize(8, 8);
  const Color bg(20, 40, 60), fg(80, 120, 160);
  graphics::Context ctx(16, 16, 2.0);
  ctx.fillStyle = bg;
  ctx.fillRect(0, 0, 8, 8);
  ctx.fillStyle = fg;
  ctx.fillRect(2, 1, 3, 4);
  root.drawGraphicsAt(0, 0, std::move(ctx).finish());
  root.refresh();
  CHECK(root.images().size() == 1);
  if (root.images().size() != 1) return;
  const auto & image = *root.images().front().image;
  CHECK(image.width == 16 && image.height == 16);
  if (image.pixels.size() != 256) { CHECK(false); return; }
  CHECK(same(at(image.pixels, 16, 3, 5), bg));
  CHECK(same(at(image.pixels, 16, 4, 2), fg));
  CHECK(same(at(image.pixels, 16, 9, 9), fg));
  CHECK(same(at(image.pixels, 16, 10, 9), bg));
  CHECK(same(at(image.pixels, 16, 4, 10), bg));
}

TEST(pixel_traces_keep_recordings_when_scrolled_and_repaint_a_changed_fill) {
  StyleProvider styles;
  CellBuffer cells(6, 12);
  SurfacePlane root(cells, styles);
  root.setCellPixelSize(16, 8);
  auto charts = pixelCharts();
  std::vector<float> values{0.25f, 0.75f, 0.5f}, light{0.0f, 1.0f, 0.5f};
  TraceLook look{Color(10, 10, 10), Color(200, 200, 200), Color::linear(0.1f, 0.1f, 0.1f), 4.0f, light};
  auto draw = [&](int row) {
    root.erase();
    charts->drawTrace(root, row, 0, 3, 10, values, look, 1, 5, 42);
    root.refresh();
  };
  auto recording = [&]() -> std::shared_ptr<const Graphics> {
    for (const auto & node : root.sceneOwner().describe())
      if (const auto * list = std::get_if<scene::GraphicsContent>(&node.content)) return list->recording;
    return {};
  };
  draw(0);
  auto first = recording();
  CHECK(first && first->commands().size() == 1 && root.images().size() == 1);
  if (!first || root.images().size() != 1) return;
  const auto * trace = std::get_if<graphics::PlainTrace>(&first->commands().front());
  CHECK(trace && trace->level.size() == 80 && trace->light.size() == 80 && trace->present.size() == 80);
  if (!trace) return;
  auto initial = root.images().front().image;
  CHECK(!cells.at(0, 0).image && cells.at(1, 0).image && cells.at(2, 0).image);
  draw(2);
  CHECK(recording() == first && root.images().size() == 1);
  if (root.images().size() != 1) return;
  CHECK(root.images().front().image == initial);
  CHECK(!cells.at(1, 0).image && cells.at(2, 0).image && cells.at(4, 0).image);
  // Only green and blue have changed in linear Rec.2020. The former hash
  // cache considered these fills identical.
  look.fill = Color::linear(0.1f, 0.7f, 0.3f);
  draw(2);
  auto changed = recording();
  CHECK(root.images().size() == 1);
  if (root.images().size() != 1) return;
  CHECK(changed != first && root.images().front().image != initial);
  CHECK(root.images().front().image->pixels != initial->pixels);
  root.setHdrPictures(true);
  root.refresh();
  CHECK(recording() == changed && root.images().size() == 1);
  if (root.images().size() != 1) return;
  CHECK(root.images().front().image->isHdr());
  values.assign(3, 0.0f);
  light.assign(3, 0.0f);
  draw(2);
  CHECK(recording() != changed && trace->light[40] > 0.9f);
}

TEST(decorated_trace_recording_owns_its_time_axis_marks_and_paths) {
  StyleProvider styles;
  SurfacePlane root(6, 12, styles); // no compositor: only drawing data on the app thread
  root.setCellPixelSize(16, 8);
  auto charts = pixelCharts();
  {
    const std::vector<float> values{1, 2, 3, 2};
    const std::vector<double> at{2, 4, 7, 9};
    const std::vector<uint8_t> broken{0, 0, 1, 0};
    const std::vector<TraceMark> marks{{0.5f, 0.5f, 5, Color(200, 40, 30), "M", Color(255, 255, 255)}};
    TraceLook look{Color(10, 10, 10), Color(60, 180, 80), Color(60, 180, 80)};
    look.at = at;
    look.domain = {{0, 10}};
    look.broken = broken;
    look.marks = marks;
    look.cursor = 0.4f;
    charts->drawTrace(root, 1, 0, 3, 10, values, look, 0, 6);
  }
  root.refresh();
  bool found = false;
  for (const auto & node : root.sceneOwner().describe()) {
    if (!node.effects.picture) continue;
    const auto * list = std::get_if<scene::GraphicsContent>(&node.content);
    CHECK(list && list->recording && !node.effects.hit);
    if (!list || !list->recording) continue;
    found = true;
    int strokes = 0, fills = 0, labels = 0;
    for (const auto & command : list->recording->commands()) {
      CHECK(!std::holds_alternative<graphics::PlainTrace>(command));
      if (const auto * path = std::get_if<graphics::DrawPath>(&command)) {
        if (path->strokeWidth) ++strokes;
        else ++fills;
      }
      if (const auto * label = std::get_if<graphics::FillText>(&command)) {
        CHECK(label->text == "M" && label->align == graphics::TextAlign::CENTER);
        ++labels;
      }
    }
    CHECK(strokes > 2 && fills > 2 && labels == 1);
  }
  CHECK(found);
}
