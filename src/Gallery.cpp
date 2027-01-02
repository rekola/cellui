#include <cellui/Gallery.h>

#include <cellui/CurveView.h>
#include <cellui/Fader.h>
#include <cellui/Gauge.h>
#include <cellui/Knob.h>
#include <cellui/LevelBar.h>
#include <cellui/PolarPad.h>
#include <cellui/RangeBar.h>
#include <cellui/SegmentedControl.h>
#include <cellui/Stepper.h>
#include <cellui/ToggleControl.h>
#include <cellui/Lamp.h>

#include <cellui/ChoiceList.h>
#include <cellui/InfoDialog.h>
#include <cellui/Markdown.h>

#include "MarkdownLayout.h"
#include <cellui/Charts.h>
#include <cellui/Utf8.h>

#include <format>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

namespace cellui {

namespace {

class Page {
 public:
  Page(Plane & plane, const Theme & theme) : plane_(plane), theme_(theme) { }

  int row() const { return row_; }
  void skip(int rows = 1) { row_ += rows; }

  void plain() {
    colors(theme_.text_primary, theme_.surface_base);
    style(false, false, false);
  }

  void style(bool bold, bool italic, bool underline) {
    face_ = TextFace{ bold ? kWeightBold : kWeightNormal, italic ? TextSlant::ITALIC : TextSlant::UPRIGHT };
    plane_.setUnderline(underline);
  }

  void colors(const Color & fg, const Color & bg) {
    plane_.setFgColor(fg);
    plane_.setBgColor(bg);
  }

  void text(int col, const std::string & s) { plane_.putstr(row_, col, s, face_); }

  void heading(const std::string & title) {
    plain();
    colors(theme_.accent, theme_.surface_base);
    style(true, false, false);
    text(0, title);
    plain();
    skip();
  }

  void fillRow(const Color & bg) {
    plane_.setBgColor(bg);
    text(0, std::string(static_cast<size_t>(plane_.getDim().second), ' '));
  }

 private:
  Plane & plane_;
  TextFace face_;
  const Theme & theme_;
  int row_ = 0;
};

std::string hex(const Color & c) {
  char buf[8];
  auto rgb = c.toSrgb8();
  std::snprintf(buf, sizeof buf, "#%02x%02x%02x", rgb[0], rgb[1], rgb[2]);
  return buf;
}

// A graph with a node in the middle, two colours and edges of different strengths, its nodes in fixed places.
class SampleGraph : public GraphModel {
 public:
  static constexpr int kRows = 9, kCols = 44;
  std::shared_ptr<const GraphTopology> topology() const override { return topology_; }
  std::string label(uint32_t node) const override {
    static constexpr const char * kLabels[] = {"hub", "one", "two", "three", "four", "alone"};
    return kLabels[node];
  }
  std::shared_ptr<const std::vector<uint8_t>> nodeColors() const override { return colors_; }
  std::vector<Paint> palette() const override { return {&StyleProvider::window_fg_color, &StyleProvider::emphasis_color}; }

 private:
  std::shared_ptr<const GraphTopology> topology_ =
    GraphTopology::make(6, {{0, 1}, {0, 2}, {0, 3}, {0, 4}, {1, 2}, {2, 3}}, {1.0f, 0.7f, 0.4f, 0.1f, 0.5f, 0.5f});
  std::shared_ptr<const std::vector<uint8_t>> colors_ = std::make_shared<const std::vector<uint8_t>>(std::vector<uint8_t>{0, 0, 0, 1, 1, 0});
};

class SampleLayout : public GraphLayout {
 public:
  void start(std::shared_ptr<const GraphTopology>, std::span<GraphPoint> positions) override {
    static constexpr GraphPoint kAt[] = {{0, 0}, {-3, -1}, {-1, 1.5f}, {2, 1.5f}, {3, -1}, {5, 0.5f}};
    std::copy_n(kAt, std::min(positions.size(), std::size(kAt)), positions.begin());
  }
  bool step(std::span<GraphPoint>, const std::atomic<bool> &) override { return false; }
};

// Black or white, whichever reads better on `bg`.
Color readableOn(const Color & bg) {
  return bg.luminance() > 0.26f ? Color(0, 0, 0) : Color(255, 255, 255);
}

}  // namespace

Gallery::Gallery(Plane & plane, const Theme & theme, std::unique_ptr<Charts> renderer) : charts_(std::move(renderer)) {
  const Charts & charts = *charts_;
  const StyleProvider & styles = plane.getStyles();
  int width = plane.getDim().second;

  plane.erase();
  {
    Page fill(plane, theme);
    fill.plain();
    for (int r = 0; r < plane.getDim().first; r++) {
      fill.fillRow(theme.surface_base);
      fill.skip();
    }
  }
  Page page(plane, theme);
  page.heading("cellui gallery");
  page.skip();

  page.heading("Text styles");
  page.plain();
  page.text(0, "normal");
  page.style(true, false, false);
  page.text(8, "bold");
  page.style(false, true, false);
  page.text(15, "italic");
  page.style(false, false, true);
  page.text(23, "underline");
  page.style(true, true, false);
  page.text(34, "bold italic");
  page.plain();
  page.skip(2);

  page.heading("Surfaces and text");
  const std::pair<const char *, const Color *> surfaces[] = {
    {"surface.base", &theme.surface_base}, {"surface.panel", &theme.surface_panel},
    {"surface.raised", &theme.surface_raised}, {"surface.overlay", &theme.surface_overlay},
  };
  for (auto & [name, color] : surfaces) {
    page.colors(theme.text_primary, *color);
    page.text(0, utf8::padToWidth(std::string(" ") + name, 20));
    page.colors(theme.text_secondary, *color);
    page.text(20, utf8::padToWidth(" secondary text", 20));
    page.colors(theme.text_disabled, *color);
    page.text(40, utf8::padToWidth(" disabled text", 20));
    page.colors(theme.text_primary, theme.surface_base);
    page.text(61, hex(*color));
    page.skip();
  }
  page.plain();
  page.skip();

  page.heading("Accent");
  const std::pair<const char *, const Color *> tokens[] = {
    {"accent", &theme.accent}, {"accent.dim", &theme.accent_dim}, {"focus", &theme.focus},
  };
  for (auto & [name, color] : tokens) {
    page.colors(readableOn(*color), *color);
    page.text(0, utf8::padToWidth(std::string(" ") + name, 24));
    page.colors(theme.text_primary, theme.surface_base);
    page.text(25, hex(*color));
    page.skip();
  }
  page.plain();
  page.skip();

  // A colour and what a display that only shows sRGB makes of it: the hue is
  // kept, a colour above SDR white is scaled down.
  page.heading("Wide colours and their clip");
  const std::pair<const char *, Color> wide[] = {
    {"srgb green", Color(0, 255, 0)},
    {"display-p3 green", Color("color(display-p3 0 1 0)")},
    {"rec2020 green", Color("color(rec2020 0 1 0)")},
    {"red LED, 6x", Color("oklch(0.7 0.2 25)") * 6.0f},
    {"white, 3x", Color(255, 255, 255) * 3.0f},
  };
  for (auto & [name, color] : wide) {
    page.colors(readableOn(color), color);
    page.text(0, utf8::padToWidth(std::string(" ") + name, 24));
    page.colors(theme.text_primary, theme.surface_base);
    page.text(25, hex(color) + "  " + std::format("Y {:.2f}", static_cast<double>(color.luminance())));
    page.skip();
  }
  page.plain();
  page.skip();

  page.heading("Level meter ramp");
  for (int i = 0; i < 32; i++) {
    Color c = styles.levelColor(static_cast<float>(i) / 31.0f);
    page.colors(c, theme.surface_base);
    page.text(i, "█");
  }
  page.plain();
  page.skip(2);

  page.heading("Proportional text");
  // In the display's own face where it has one, cells otherwise; the box is 36 cells.
  page.plain();
  plane.putText(page.row(), 0, 36, "Proportional text in its box.");
  page.skip();
  plane.putText(page.row(), 0, 36, "Cut with an ellipsis when it is too long for the box it is given", {TextFont::PROPORTIONAL, TextOverflow::ELLIPSIS});
  page.skip();
  plane.putText(page.row(), 0, 36, "Cut where the box ends, with no ellipsis to say there is more of it", {TextFont::PROPORTIONAL, TextOverflow::CLIP});
  page.skip();
  plane.putText(page.row(), 0, 36, "The same text in the monospace face, one cell to a character", {TextFont::MONOSPACE, TextOverflow::ELLIPSIS});
  page.skip();
  // What covers a part of a box leaves the rest of its text where it is.
  plane.putText(page.row(), 0, 36, "Text with something over its end here");
  page.text(26, "[covers]");
  page.skip();
  plane.putText(page.row(), 0, 36, "Text with something over its middle part");
  page.text(12, "[covers]");
  page.skip();
  plane.putText(page.row(), width - 16, 36, "Text cut by the edge of the page");
  page.skip(2);

  page.heading("Width and truncation");
  const std::vector<std::string> samples = {"plain text", "caf\xc3\xa9", "e\xcc\x81 (combining)", "\xe6\xbc\xa2\xe5\xad\x97 (wide)", "\xf0\x9d\x84\xaa sharp"};
  for (auto & sample : samples) {
    page.text(0, utf8::padToWidth(sample, 24));
    page.text(25, std::to_string(utf8::displayWidth(sample)) + " columns, cut to 6: [" + utf8::truncateToWidth(sample, 6) + "]");
    page.skip();
  }
  page.skip();

  page.heading("Markdown");
  auto doc = markdown::parse("# Heading\n\nA paragraph with *italic* and **bold** words that wraps at the width of the box.\n\n## Second\n\n"
                             "### Third\n\n#### Fourth\n\n##### Fifth\n\n###### Sixth\n\nAnd a last paragraph.");
  int box = std::min(36, width - 2);
  for (auto & line : markdown::layout(doc, box, plane)) {
    page.plain();
    markdown::drawLine(plane, line, page.row(), 0, box, {theme.text_primary, theme.accent, theme.text_secondary});
    page.skip(line.rows);
  }
  page.plain();
  page.skip();

  page.heading("Choice list");
  ChoiceList list;
  list.reset(8, 5);
  const int visible = 4;
  int first = list.firstVisible(visible);
  for (int i = 0; i < visible; i++) {
    bool selected = first + i == list.selected();
    page.colors(selected ? theme.text_on_accent : theme.text_primary, selected ? theme.accent : theme.surface_panel);
    page.text(0, utf8::padToWidth(" Device " + std::to_string(first + i + 1), 24));
    page.skip();
  }
  page.plain();
  page.text(0, "entry " + std::to_string(list.selected() + 1) + " of " + std::to_string(list.count()));
  page.skip();

  page.skip();
  page.heading("Info dialog");
  dialog_.show(plane, "About", "# cellui\n\nA small *toolkit* for **text** interfaces, drawn here from Markdown.", 44, 10);
  dialog_.move(page.row(), 0);
  page.skip(dialog_.rows());

  page.skip();
  page.heading("Choice dialog");
  choice_.open("Devices", {"Built-in Audio", "USB Interface (port 2-1)", "HDMI Output", "Bluetooth Speaker"}, 1);
  // Centred on a 44-column strip that starts at this row.
  choice_.show(plane, 2 * page.row() + 6, 44);
  page.skip(6);

  page.skip();
  page.heading("Meters");
  {
    // A curve falling off to the right, with a few peaks.
    std::vector<float> values(80);
    for (size_t i = 0; i < values.size(); i++) {
      float t = static_cast<float>(i) / static_cast<float>(values.size());
      values[i] = std::clamp(0.85f - 0.7f * std::sqrt(t) + 0.1f * std::sin(static_cast<float>(i) * 0.9f), 0.0f, 1.0f);
    }
    spectrum_ = std::make_shared<LineChart>(plane, charts);
    spectrum_->resize(4, 40);
    spectrum_->move(page.row(), 0);
    spectrum_->setValues(values);

    // Sparklines side by side, each with a peak marker; the last two at full scale.
    SparklineLook look{plane.getStyles().window_bg_color, std::nullopt, {}};
    const std::vector<SparklineReading> readings = {
      { 0.7f, 0.8f }, { 0.3f, 0.5f }, { 0.12f, 0.2f }, { 0.5f, 0.6f }, { 0.02f, 0.05f }, { 1.0f, 1.0f }, { 0.0f, 0.0f } };
    charts.drawSparkline(plane, page.row(), 44, 5, readings, look, 0, plane.getDim().first, 0);
    // A lamp, off and lit, to the right of them.
    drawLamp(plane, page.row(), 50, false, plane.getStyles().window_bg_color, 0, plane.getDim().first);
    drawLamp(plane, page.row(), 53, true, plane.getStyles().window_bg_color, 0, plane.getDim().first);
    // Under them the gauges: a pie at each quarter, and a bar.
    const auto & s = plane.getStyles();
    const GaugeLook gauge{s.level_active_color, s.window_bg_color.blend(0.3f, s.window_fg_color), s.window_bg_color};
    for (int i = 0; i <= 4; i++) drawPieGauge(plane, page.row() + 2, 50 + 3 * i, static_cast<float>(i) / 4.0f, gauge);
    drawBarGauge(plane, page.row() + 4, 50, 14, 0.4f, gauge);
  }
  page.skip(5);

  page.skip();
  page.heading("Spinner");
  spin_ = std::make_unique<Spinner>(plane, Spinner::Form::COMPACT, "Octave", 0, 8, [this] { return octave_; },
                                    [this](int v) { octave_ = v; }, theme.surface_panel, theme.text_primary);
  spin_->resize(1, spin_->preferredWidth());
  spin_->move(page.row(), 0);
  spin_->render(plane.getStyles(), true);
  // The same spinner in its wide form, over names.
  spin_wide_ = std::make_unique<Spinner>(plane, Spinner::Form::WIDE, "", std::vector<std::string>{"C", "D", "E", "F", "G", "A", "B"},
                                         [this] { return key_; }, [this](int v) { key_ = v; }, theme.surface_panel, theme.text_primary);
  spin_wide_->resize(1, 30);
  spin_wide_->move(page.row() + 1, 0);
  spin_wide_->setAnimated(false);
  spin_wide_->render(plane.getStyles(), true);
  page.skip(3);

  page.skip();
  page.heading("Dials");
  {
    // Each in a look of its own: idle, under the cursor, pressed, and below its lowest step.
    struct Sample { const char * name; const char * letter; float value; float selected; bool pressed; };
    const Sample dial_samples[] = {
      {"idle", "A", -20.0f, 0.0f, false}, {"selected", "B", -10.5f, 1.0f, false},
      {"pressed", "M", -6.0f, 0.0f, true}, {"off", "A", -100.0f, 0.0f, false},
    };
    int col = 0;
    for (auto & sample : dial_samples) {
      page.plain();
      page.text(col, sample.name);
      DialSpec spec;
      spec.letter = sample.letter;
      auto dial = std::make_unique<Dial>(plane, spec);
      dial->setPosition(page.row() + 1, col);
      dial->setLook(theme.text_primary, theme.surface_base);
      dial->setValue(sample.value);
      dial->setSelected(sample.selected);
      dial->setPressed(sample.pressed);
      dial->draw();
      dials_.push_back(std::move(dial));
      col += 10;
    }
    page.skip(1 + Dial::kRows);
  }

  page.skip();
  page.heading("Panel controls");
  {
    auto keep = [&](std::unique_ptr<Widget> widget, int row, int col) {
      widget->place(page.row() + row, col);
      controls_.push_back(std::move(widget));
    };
    // The caps and the sizes of a knob.
    struct Sample { const char * name; ControlSkin::Cap cap; Knob::Size size; float value; };
    const Sample knob_samples[] = {
      {"Size", ControlSkin::Cap::LINE, Knob::Size::SMALL, 0.3f}, {"Time", ControlSkin::Cap::SKIRT, Knob::Size::MEDIUM, 0.6f},
      {"Grain", ControlSkin::Cap::DOT, Knob::Size::SMALL, 0.8f}, {"Drive", ControlSkin::Cap::POINTER, Knob::Size::LARGE, 0.45f},
    };
    int col = 0;
    for (auto & sample : knob_samples) {
      auto knob = std::make_unique<Knob>(plane, sample.name, ValueScale::percent(), sample.size);
      ControlSkin skin;
      skin.cap_shape = sample.cap;
      skin.ticks = sample.cap == ControlSkin::Cap::SKIRT;
      knob->setSkin(skin);
      knob->setValue(sample.value);
      keep(std::move(knob), 0, col);
      col += Knob::colsOf(sample.size) + 1;
    }
    auto tilt = std::make_unique<Knob>(plane, "Tilt", ValueScale::decibels(-12.0f, 12.0f));
    tilt->setValue(-4.0f);
    keep(std::move(tilt), 0, col);
    auto fader = std::make_unique<Fader>(plane, "Return", ValueScale::gain());
    fader->resize(7, 8);
    fader->setValue(0.5f);
    fader->setLevel(0.4f);
    keep(std::move(fader), 0, col + 11);
    auto power = std::make_unique<PowerButton>(plane, "On");
    power->setOn(true);
    keep(std::move(power), 5, col);
    keep(std::make_unique<PowerButton>(plane, "Off"), 5, col + 4);

    auto shape = std::make_unique<SegmentedControl>(plane, "Shape", std::vector<std::string>{"Tanh", "Asym", "Soft", "Fold"});
    shape->setSelected(1);
    keep(std::move(shape), 8, 0);
    auto freeze = std::make_unique<LatchButton>(plane, "Freeze");
    freeze->setOn(true);
    keep(std::move(freeze), 8, 30);
    auto level = std::make_unique<LevelBar>(plane, "Reduction", true);
    level->resize(1, 30);
    level->setLevel(0.3f, "-6 dB");
    keep(std::move(level), 8, 42);
    auto stepper = std::make_unique<Stepper>(plane, "Time", ValueScale::number(0.0f, 4.0f));
    stepper->setValue(0.75f);
    keep(std::move(stepper), 10, 0);
    auto lying = std::make_unique<Fader>(plane, "Gain", ValueScale::decibels(-24.0f, 24.0f), Fader::Way::LYING);
    lying->resize(1, 30);
    lying->setValue(6.0f);
    keep(std::move(lying), 11, 16);

    auto curve = std::make_unique<CurveView>(plane, "Decay", charts, ValueScale::seconds(0.0f, 5.0f, ValueScale::Taper::LINEAR), ValueScale::percent());
    curve->resize(6, 34);
    curve->setCurve([](float t) { return t < 0.4f ? 0.0f : std::exp(-(t - 0.4f)); });
    curve->setHandles({{"", "Pre-delay", "", 0.4f, 0.98f, false}, {"", "Decay", "", 3.0f, 0.1f, false}});
    curve->setMarks({{0.0f, "0"}, {2.5f, "2.5 s"}, {5.0f, "5 s"}});
    keep(std::move(curve), 13, 0);
    auto pad = std::make_unique<PolarPad>(plane, "Direction");
    pad->resize(6, 14);
    pad->setHandle("Azimuth", "Spread", ValueScale::number(0.0f, 180.0f, 0, "\u00b0"), true);
    pad->setValues(40.0f, 50.0f);
    keep(std::move(pad), 13, 36);
    auto range = std::make_unique<RangeBar>(plane, "Scan", charts, ValueScale::seconds(0.0f, 5.0f, ValueScale::Taper::LINEAR), "From", "To");
    range->resize(5, 24);
    range->setRange(1.0f, 2.5f);
    std::vector<float> wave(60);
    for (size_t i = 0; i < wave.size(); i++) wave[i] = 0.5f + 0.4f * std::sin(static_cast<float>(i) * 0.5f) * std::cos(static_cast<float>(i) * 0.11f);
    range->setWave(std::move(wave));
    keep(std::move(range), 13, 52);
  }
  page.skip(20);
  page.heading("Graph");
  {
    graph_ = std::make_unique<Graph>(plane, charts);
    graph_->setLayout(std::make_unique<SampleLayout>());
    graph_->resize(SampleGraph::kRows, SampleGraph::kCols);
    graph_->move(page.row(), 0);
    graph_->setModel(std::make_shared<SampleGraph>());
    graph_->setCursor(0u);
    page.skip(SampleGraph::kRows);
  }

  page.skip();
  page.heading("Cell borders");
  {
    // A band's border drawn on the edges of the cells it reaches: whole, with a span left out at a
    // side or in the middle (a display that has pictures draws each edge as a line over the cells).
    struct Sample { const char * name; double skip_col, skip_cols; };
    const Sample border_samples[] = {
      {"all edges", 0, 0}, {"no left", 0, 3}, {"no right", 7, 3}, {"gap", 3, 4},
    };
    int col = 0;
    for (auto & sample : border_samples) {
      auto sample_plane = plane.createChild();
      sample_plane->resize(3, 10);
      sample_plane->move(page.row(), col);
      sample_plane->setFgColor(theme.text_primary);
      sample_plane->setBgColor(theme.surface_panel);
      sample_plane->putstr(1, 0, utf8::padToWidth(std::string(" ") + sample.name, 10));
      sample_plane->setBand(Band{ 0.0, 3.0, 0, 10, theme.accent, 0.0f, BlendMode::NORMAL, 0.0f, theme.accent, 1.0f, 1.0, sample.skip_col, sample.skip_cols });
      border_planes_.push_back(std::move(sample_plane));
      col += 12;
    }
    page.skip(3);
  }

  rows_ = page.row();
}

}  // namespace cellui
