#include "TestFramework.h"

#include <cellui/CurveView.h>
#include <cellui/TraceImage.h>
#include <cellui/Fader.h>
#include <cellui/Knob.h>
#include <cellui/Graphics.h>
#include <cellui/LevelBar.h>
#include <cellui/PolarPad.h>
#include <cellui/RangeBar.h>
#include <cellui/SegmentedControl.h>
#include <cellui/Stepper.h>
#include <cellui/SurfacePlane.h>
#include <cellui/ToggleControl.h>
#include <cellui/testing/Driver.h>

#include <cmath>

using namespace cellui;
using namespace cellui::testing;

namespace {

MouseDown pressAt(float x, float y, int button = 1) { return {x, y, static_cast<int>(y), static_cast<int>(x), button, {}}; }
MouseMove dragTo(float x, float y, bool shift = false) { return {x, y, static_cast<int>(y), static_cast<int>(x), 1u, {.shift = shift}}; }
MouseUp releaseAt(float x, float y) { return {x, y, static_cast<int>(y), static_cast<int>(x), 1, {}}; }

// A knob on a screen, with what it says.
struct KnobFixture {
  Driver driver;
  Knob knob{driver.app().screen(), "Decay", ValueScale::seconds(0.1f, 20.0f)};
  std::vector<float> heard;
  int began = 0, ended = 0;
  Connection a = knob.changed.connect([this](float v) { heard.push_back(v); });
  Connection b = knob.turn_began.connect([this] { began++; });
  Connection c = knob.turn_ended.connect([this] { ended++; });
  KnobFixture() {
    knob.setDefaultValue(1.8f);
    knob.setValue(1.8f);
    knob.place(2, 4);
    driver.settle();
  }
  Target target() { return driver.find(Role::SpinButton, "Decay"); }
};

double number(const SemanticInfo & info) {
  auto range = std::get_if<RangeValue>(&info.value);
  return range ? range->value : NAN;
}

}  // namespace

TEST(value_scale_goes_there_and_back) {
  for (auto & scale : {ValueScale::seconds(0.1f, 20.0f), ValueScale::hertz(20.0f, 20000.0f), ValueScale::decibels(-24.0f, 24.0f), ValueScale::percent(),
                       ValueScale::gain(), ValueScale::number(0.0f, 2.0f, 2, "", ValueScale::Taper::SQUARE)}) {
    for (float at : {0.0f, 0.1f, 0.5f, 0.9f, 1.0f}) CHECK_NEAR(scale.fraction(scale.value(at)), at, 1e-4f);
    CHECK(scale.fraction(1e9f) == 1.0f && scale.fraction(-1e9f) == 0.0f);
  }
}

TEST(value_scale_says_and_reads_units) {
  auto seconds = ValueScale::seconds(0.001f, 20.0f);
  CHECK(seconds.text(1.8f) == "1.80 s");
  CHECK(seconds.text(0.02f) == "20 ms");
  CHECK_NEAR(*seconds.read("250 ms"), 0.25f, 1e-6f);
  CHECK_NEAR(*seconds.read("2,5"), 2.5f, 1e-6f);
  auto hertz = ValueScale::hertz(20.0f, 20000.0f);
  CHECK(hertz.text(2400.0f) == "2.40 kHz");
  CHECK_NEAR(*hertz.read("2.4k"), 2400.0f, 1e-2f);
  CHECK_NEAR(*hertz.read("99 kHz"), 20000.0f, 1e-2f);  // kept within the ends
  CHECK(!hertz.read("loud"));
  CHECK(!hertz.read(""));
  auto gain = ValueScale::gain();
  CHECK(gain.text(0.0f) == "off");
  CHECK(gain.text(1.0f) == "0.0 dB");
  CHECK_NEAR(*gain.read("-6 dB"), 0.501f, 1e-3f);
  CHECK(*gain.read("off") == 0.0f);
  CHECK_NEAR(*ValueScale::percent().read("40"), 0.4f, 1e-6f);
  CHECK(ValueScale::decibels(-12.0f, 12.0f).text(-0.01f) == "0.0 dB");
}

TEST(value_scale_validates_the_entire_number_and_its_unit) {
  auto hertz = ValueScale::hertz(20.0f, 20000.0f);
  CHECK(hertz.read("1e3 Hz") == 1000.0f);
  CHECK(hertz.read(" 2,5 kHz ") == 2500.0f);
  CHECK(!hertz.read("1 kittens"));
  CHECK(!hertz.read("440 ms"));
  CHECK(!hertz.read("440 Hz more"));
  CHECK(!hertz.read("1e Hz"));
  CHECK(!hertz.read("1e37 kHz"));
  CHECK(!hertz.read("+-440 Hz"));
  CHECK(!ValueScale::gain().read("10000 dB"));
  auto seconds = ValueScale::seconds(0.001f, 20.0f);
  CHECK_NEAR(*seconds.read("2.5e2 ms"), 0.25f, 1e-6f);
  CHECK(!seconds.read("2 milliseconds"));
  CHECK(!seconds.read("2 kHz"));
  CHECK(!ValueScale::percent().read("40 Hz"));
  CHECK(!ValueScale::gain().read("-6 bananas"));
  CHECK(!ValueScale::whole(0, 100).read("12 elephants"));
  CHECK(ValueScale::number(0, 180, 0, "°").read("90°") == 90.0f);
  CHECK(!ValueScale::number(0, 180, 0, "°").read("90 rad"));
}

TEST(value_scale_steps_by_its_stops_and_whole_numbers) {
  auto scale = ValueScale::number(0.0625f, 4.0f);
  scale.stops = {0.125f, 0.1875f, 0.25f};
  CHECK(scale.stepped(0.1875f, 1, false) == 0.25f);
  CHECK(scale.stepped(0.2f, -1, false) == 0.1875f);
  CHECK(scale.stepped(0.25f, 1, false) == 0.25f);
  auto whole = ValueScale::whole(1, 8);
  CHECK(whole.stepped(3.0f, 1, true) == 4.0f);
  CHECK(whole.snap(2.6f) == 3.0f && whole.snap(99.0f) == 8.0f);
}

TEST(value_control_keeps_a_value_past_its_end_until_it_is_turned) {
  KnobFixture f;
  f.knob.setValue(45.0f);
  CHECK(f.knob.value() == 45.0f);
  CHECK(f.heard.empty());
  f.knob.post(KeyDown{.key = Key::Down});
  CHECK(f.knob.value() < 20.0f);
}

TEST(value_control_turns_by_a_drag_between_begin_and_end) {
  KnobFixture f;
  f.knob.post(pressAt(6, 4));
  CHECK(f.began == 0);  // a press alone turns nothing
  f.knob.post(dragTo(6, 3));
  f.knob.post(dragTo(6, 2));
  CHECK(f.began == 1 && f.ended == 0);
  CHECK(f.knob.value() > 1.8f);
  const float coarse = f.knob.value();
  f.knob.post(dragTo(6, 1, true));
  CHECK(f.knob.value() > coarse && f.knob.value() < coarse * 1.2f);  // finely
  f.knob.post(releaseAt(6, 1));
  CHECK(f.ended == 1);
  CHECK(f.heard.size() == 3);
}

TEST(value_control_escape_takes_a_drag_back) {
  KnobFixture f;
  f.knob.post(pressAt(6, 4));
  f.knob.post(dragTo(6, 1));
  CHECK(f.knob.wantsBareEscape());
  f.knob.post(KeyDown{.key = Key::Escape});
  CHECK(f.knob.value() == 1.8f);
  CHECK(f.ended == 1);
  f.knob.post(dragTo(6, 0));  // the button is still held
  CHECK(f.knob.value() == 1.8f);
}

TEST(value_control_resets_by_double_click_and_delete) {
  KnobFixture f;
  f.knob.setValue(5.0f);
  for (int i = 0; i < 2; i++) {
    f.knob.post(pressAt(6, 4));
    f.knob.post(releaseAt(6, 4));
  }
  CHECK(f.knob.value() == 1.8f);
  f.knob.setValue(5.0f);
  f.driver.advance(std::chrono::milliseconds(2000));
  f.knob.post(pressAt(6, 4));
  f.knob.post(releaseAt(6, 4));
  CHECK(f.knob.value() == 5.0f);
  f.knob.post(KeyDown{.key = Key::Delete});
  CHECK(f.knob.value() == 1.8f);
}

TEST(value_control_types_a_value) {
  KnobFixture f;
  CHECK(f.driver.act(f.target(), Action::Focus) == ActionResult::Applied);
  f.driver.key(Key::Enter);
  CHECK(f.knob.entering());
  f.driver.type("350 ms");
  f.driver.key(Key::Enter);
  CHECK(!f.knob.entering());
  CHECK_NEAR(f.knob.value(), 0.35f, 1e-5f);
  f.driver.key(Key::Enter);
  f.driver.type("nonsense");
  f.driver.key(Key::Enter);
  CHECK_NEAR(f.knob.value(), 0.35f, 1e-5f);
  f.driver.key(Key::Enter);
  f.driver.type("9");
  f.driver.key(Key::Escape);
  CHECK(!f.knob.entering());
  CHECK_NEAR(f.knob.value(), 0.35f, 1e-5f);
}

TEST(value_control_is_operated_by_meaning_and_not_while_disabled) {
  KnobFixture f;
  CHECK(f.driver.act(f.target(), Action::SetValue, 4.0) == ActionResult::Applied);
  CHECK_NEAR(number(f.driver.read(f.target())), 4.0, 1e-5);
  CHECK(f.driver.act(f.target(), Action::SetValue, std::string("x")) == ActionResult::InvalidArgument);
  f.knob.setEnabled(false);
  CHECK(f.driver.act(f.target(), Action::SetValue, 5.0) == ActionResult::Unavailable);
  CHECK(!f.driver.read(f.target()).state.enabled);
}

TEST(knob_says_its_value_with_and_without_pictures) {
  for (bool pictures : {false, true}) {
    Options options;
    options.display.pictures = pictures;
    options.display.cell_px_height = 20;
    options.display.cell_px_width = 10;
    Driver driver(options);
    Knob knob(driver.app().screen(), "Size", ValueScale::number(0.1f, 3.0f));
    knob.setValue(1.25f);
    driver.settle();
    CHECK(driver.frameText().find("1.25") != std::string::npos);
    CHECK(driver.frameText().find("Size") != std::string::npos);
    knob.resize(1, 30);
    driver.settle();
    CHECK(driver.frameText().find("1.25") != std::string::npos);
  }
}

TEST(fader_goes_where_it_is_pressed) {
  Driver driver;
  Fader fader(driver.app().screen(), "Return", ValueScale::percent());
  fader.resize(12, 6);  // ten rows of line, from row 1
  driver.settle();
  fader.post(pressAt(2, 6));
  fader.post(releaseAt(2, 6));
  CHECK_NEAR(fader.value(), 0.5f, 0.01f);
  fader.setValue(0.0f);
  driver.advance(std::chrono::milliseconds(2000));
  fader.post(pressAt(2, 0));  // on the name
  fader.post(releaseAt(2, 0));
  CHECK(fader.value() == 0.0f);
}

TEST(stepper_arrows_go_to_the_next_stop) {
  Driver driver;
  auto scale = ValueScale::number(0.0f, 4.0f);
  scale.stops = {1.0f, 2.0f, 3.0f};
  Stepper stepper(driver.app().screen(), "Time", scale);
  stepper.setValue(2.0f);
  driver.settle();
  stepper.post(pressAt(13, 1));
  stepper.post(releaseAt(13, 1));
  CHECK(stepper.value() == 3.0f);
  stepper.post(pressAt(0, 1));
  CHECK(stepper.value() == 2.0f);
}

TEST(toggle_controls_turn_by_click_key_and_meaning) {
  Driver driver;
  PowerButton power(driver.app().screen(), "Reverb on");
  LatchButton freeze(driver.app().screen(), "Freeze");
  freeze.place(3, 0);
  std::vector<bool> heard;
  auto connection = power.toggled.connect([&](bool on) { heard.push_back(on); });
  power.setOn(true);
  driver.settle();
  CHECK(heard.empty());
  auto target = driver.find(Role::CheckBox, "Reverb on");
  CHECK(driver.read(target).state.checked.value_or(false));
  power.post(pressAt(1, 0));
  power.post(releaseAt(1, 0));
  CHECK(!power.on());
  power.post(pressAt(1, 0));
  power.post(releaseAt(20, 9));  // let go elsewhere
  CHECK(!power.on());
  CHECK(driver.act(target, Action::Toggle) == ActionResult::Applied);
  CHECK((heard == std::vector<bool>{false, true}));
  CHECK(driver.act(driver.find(Role::CheckBox, "Freeze"), Action::Focus) == ActionResult::Applied);
  driver.key(Key::Enter);
  CHECK(freeze.on());
}

TEST(segmented_control_chooses_and_opens_a_list_where_it_has_no_room) {
  Driver driver;
  SegmentedControl shape(driver.app().screen(), "Shape", {"Tanh", "Asym", "Soft", "Fold"});
  std::vector<int> heard;
  auto connection = shape.changed.connect([&](int i) { heard.push_back(i); });
  driver.settle();
  shape.post(pressAt(9, 0));
  CHECK(shape.selected() == 1);
  shape.post(KeyDown{.key = Key::End});
  CHECK(shape.selected() == 3);
  auto target = driver.find(Role::SpinButton, "Shape");
  CHECK(driver.act(target, Action::SetValue, std::string("Soft")) == ActionResult::Applied);
  CHECK((heard == std::vector<int>{1, 3, 2}));
  shape.resize(1, 9);
  driver.settle();
  CHECK(driver.frameText().find("Soft") != std::string::npos);
  driver.nextTurn([&] {
    auto menu = driver.modal();
    CHECK(driver.read(menu).role == Role::Menu);
    driver.press(driver.findPart(menu, Role::MenuItem, "Tanh"));
  });
  shape.post(pressAt(2, 0));
  CHECK(shape.selected() == 0);
}

TEST(curve_view_moves_the_handle_that_is_dragged) {
  Driver driver;
  CurveView view(driver.app().screen(), "Response", driver.app().charts(), ValueScale::hertz(20.0f, 20000.0f), ValueScale::decibels(-24.0f, 24.0f));
  view.resize(9, 60);
  view.setCurve([](float) { return 0.0f; });
  view.setHandles({{"1", "Freq", "Gain", 100.0f, 0.0f}, {"2", "Freq", "Gain", 2000.0f, 0.0f}, {"3", "Freq", "", 12000.0f, 0.0f}});
  std::vector<std::tuple<int, float, float>> heard;
  auto connection = view.moved.connect([&](int i, float x, float y) { heard.push_back({i, x, y}); });
  driver.settle();
  view.post(pressAt(40, 4.5f));
  CHECK(view.selected() == 1);
  CHECK(heard.empty());
  view.post(dragTo(40, 3.0f));  // straight up leaves the frequency
  CHECK(heard.size() == 1 && std::get<1>(heard[0]) == 2000.0f && std::get<2>(heard[0]) > 5.0f);
  view.post(KeyDown{.key = Key::Escape});
  CHECK(view.handles()[1].y == 0.0f);
  view.post(releaseAt(40, 3.0f));
  view.post(KeyDown{.key = Key::End});
  CHECK(view.selected() == 2);
  view.post(KeyDown{.key = Key::Up});  // it has only the one way to go
  CHECK(view.handles()[2].y == 0.0f && view.handles()[2].x > 12000.0f);

  auto target = driver.find(Role::Group, "Response");
  CHECK(driver.act(driver.findPart(target, Role::SpinButton, "1 Gain"), Action::SetValue, 6.0) == ActionResult::Applied);
  CHECK_NEAR(view.handles()[0].y, 6.0f, 1e-5f);
  CHECK(driver.parts(target).size() == 5);
}

TEST(a_trace_draws_its_marks_into_the_picture) {
  const std::vector<float> flat(32, 0.0f);
  TraceLook look;
  look.background = Color(0, 0, 0);
  look.line = Color(0, 0, 255);
  look.range = std::pair{0.0f, 1.0f};
  const auto plain = trace_image::render(flat, look, 80, 40);
  const std::vector<TraceMark> marks{{0.5f, 0.5f, 6.0f, Color(255, 0, 0), "", Color(255, 255, 255)}, {1.0f, 1.0f, 6.0f, Color(255, 0, 0), "", Color(255, 255, 255)}};
  look.marks = marks;
  const auto marked = trace_image::render(flat, look, 80, 40);
  CHECK(plain.size() == marked.size() && marked.size() == 80 * 40);
  CHECK(plain[20 * 80 + 40] != marked[20 * 80 + 40]);
  CHECK(plain[20 * 80 + 20] == marked[20 * 80 + 20]);  // nothing cleared round it
  CHECK(marked[7 * 80 + 72] == marked[20 * 80 + 40]);  // one in a corner is whole
}

TEST(curve_view_enter_asks_for_its_values) {
  Driver driver;
  CurveView view(driver.app().screen(), "Decay", driver.app().charts(), ValueScale::seconds(0.1f, 20.0f), ValueScale::percent());
  view.resize(6, 40);
  view.setHandles({{"", "Decay", "", 1.0f, 0.5f}, {"", "Pre-delay", "", 0.123456f, 0.5f}});
  driver.settle();
  driver.nextTurn([&] {
    auto form = driver.modal();
    CHECK(driver.read(form).name == "Decay");
    CHECK(driver.act(driver.findPart(form, Role::TextInput, "Decay"), Action::SetValue, std::string("4 s")) == ActionResult::Applied);
    CHECK(driver.press(driver.findPart(form, Role::Button, "OK")) == ActionResult::Applied);
  });
  view.post(KeyDown{.key = Key::Enter});
  CHECK_NEAR(view.handles()[0].x, 4.0f, 1e-5f);
  CHECK(view.handles()[1].x == 0.123456f);  // not rounded to what the form showed
}

TEST(polar_pad_points_and_opens_a_form) {
  Driver driver;
  PolarPad pad(driver.app().screen(), "Direction");
  pad.resize(9, 18);
  pad.setHandle("Azimuth", "Spread", ValueScale::number(0.0f, 180.0f, 0, "°"), true);
  driver.settle();
  pad.post(pressAt(15.5f, 4.5f));  // to the right of the middle
  pad.post(releaseAt(15.5f, 4.5f));
  CHECK_NEAR(pad.angle(), 90.0f, 0.5f);
  CHECK(pad.second() > 90.0f && pad.second() < 180.0f);
  driver.nextTurn([&] {
    auto form = driver.modal();
    driver.act(driver.findPart(form, Role::TextInput, "Azimuth"), Action::SetValue, std::string("-45"));
    driver.press(driver.findPart(form, Role::Button, "OK"));
  });
  pad.post(KeyDown{.key = Key::Enter});
  CHECK(pad.angle() == -45.0f);
  auto target = driver.find(Role::Group, "Direction");
  CHECK(driver.act(driver.findPart(target, Role::SpinButton, "Spread"), Action::SetValue, 30.0) == ActionResult::Applied);
  CHECK(pad.second() == 30.0f);
}

TEST(polar_pad_without_a_handle_takes_no_focus) {
  Driver driver;
  PolarPad pad(driver.app().screen(), "Echoes");
  pad.resize(7, 14);
  pad.setMarks({{.angle = 90.0f, .label = "1"}, {.angle = -90.0f, .strength = 0.4f, .label = "2"}});
  driver.settle();
  CHECK(!pad.focusable());
  CHECK(driver.frameText().find('1') != std::string::npos);
}

TEST(range_bar_drags_an_end_or_the_whole) {
  Driver driver;
  RangeBar bar(driver.app().screen(), "Scan", driver.app().charts(), ValueScale::seconds(0.0f, 5.0f, ValueScale::Taper::LINEAR), "From", "To");
  bar.resize(2, 50);
  bar.setRange(1.0f, 3.0f);
  driver.settle();
  bar.post(pressAt(20, 0));  // the middle
  bar.post(dragTo(30, 0));
  bar.post(releaseAt(30, 0));
  CHECK_NEAR(bar.low(), 2.0f, 1e-3f);
  CHECK_NEAR(bar.high(), 4.0f, 1e-3f);
  bar.post(pressAt(40, 0));
  bar.post(dragTo(49, 0));
  bar.post(releaseAt(49, 0));
  CHECK_NEAR(bar.low(), 2.0f, 1e-3f);
  CHECK_NEAR(bar.high(), 4.9f, 1e-3f);
  auto target = driver.find(Role::Group, "Scan");
  CHECK(driver.act(driver.findPart(target, Role::SpinButton, "From"), Action::SetValue, 4.95) == ActionResult::Applied);
  CHECK(bar.low() <= bar.high());
}

TEST(level_bar_reads_its_level) {
  Driver driver;
  LevelBar bar(driver.app().screen(), "Reduction", true);
  bar.resize(1, 40);
  bar.setLevel(0.5f, "-6.0 dB");
  driver.settle();
  CHECK(std::get<std::string>(driver.read(driver.find(Role::Status, "Reduction")).value) == "-6.0 dB");
  CHECK(driver.frameText().find("-6.0 dB") != std::string::npos);
}

TEST(level_bar_keeps_pixel_span_geometry_from_either_end) {
  StyleProvider styles;
  CellBuffer b(3, 40);
  SurfacePlane root(b, styles);
  root.setCellPixelSize(20, 10);
  LevelBar left(root, "Level"), right(root, "Level", true);
  left.resize(1, 40);
  right.resize(1, 40);
  right.move(1, 0);
  ControlSkin skin;
  skin.accent = Color(255, 255, 255);
  skin.track = Color(0, 0, 0);
  left.setSkin(skin);
  right.setSkin(skin);
  left.setLevel(0.25f, "25%");
  right.setLevel(0.25f, "25%");
  root.refresh();
  CHECK(root.images().size() == 2);
  if (root.images().size() != 2) return;
  for (const auto & placement : root.images()) {
    const auto & image = *placement.image;
    CHECK(image.width == 240 && image.height == 20 && image.pixels.size() == 4800);
    if (image.pixels.size() != 4800) continue;
    CHECK(placement.shared.valid());
    // The white span covers exactly one quarter of the image, at the end
    // determined by the widget, even though its labels are separate cells.
    for (int x = 0; x < image.width; x++) {
      const auto pixel = image.pixels[static_cast<size_t>(x)];
      const bool filled = placement.row == 0 ? x < 60 : x >= 180;
      CHECK(filled ? Image::red(pixel) > 240 : Image::red(pixel) < 16);
    }
  }
}


TEST(panel_controls_publish_only_graphics_and_share_the_same_look) {
  StyleProvider styles;
  SurfacePlane root(14, 50, styles); // publication only: no canvas or compositor
  root.setCellPixelSize(20, 10);
  root.setHdrPictures(true);
  Knob left(root, "A", ValueScale::percent()), right(root, "B", ValueScale::percent());
  right.move(0, 10);
  ControlSkin skin;
  skin.cap_shape = ControlSkin::Cap::POINTER;
  left.setSkin(skin);
  right.setSkin(skin);
  left.setValue(0.5f);
  right.setValue(0.5f);
  PowerButton power(root, "On");
  power.move(5, 0);
  Fader fader(root, "Gain", ValueScale::percent());
  fader.resize(12, 6);
  fader.move(0, 21);
  fader.setValue(0.5f);
  fader.setLevel(0.25f);

  auto drawings = [&](std::string_view kind) {
    std::vector<std::shared_ptr<const Graphics>> result;
    for (const auto & node : root.sceneOwner().describe()) {
      if (!node.effects.picture) continue;
      const auto * drawing = std::get_if<scene::GraphicsContent>(&node.content);
      CHECK(drawing && drawing->recording && !node.effects.hit);
      if (!drawing || !drawing->recording) continue;
      CHECK(drawing->recording->colorRange() == graphics::ColorRange::SDR);
      if (node.effects.picture->shared.kind && kind == node.effects.picture->shared.kind) result.push_back(drawing->recording);
    }
    return result;
  };
  root.refresh();
  auto knobs = drawings("knob"), powers = drawings("power"), faders = drawings("fader");
  CHECK(knobs.size() == 2 && powers.size() == 1 && faders.size() == 1);
  if (knobs.size() != 2 || powers.size() != 1 || faders.size() != 1) return;
  CHECK(knobs[0] == knobs[1]);
  CHECK(knobs[0]->width() == 90 && knobs[0]->height() == 40);
  bool has_pointer_polygon = false;
  for (const auto & cmd : knobs[0]->commands()) {
    if (const auto * path = std::get_if<graphics::DrawPath>(&cmd);
        path && path->path.size() == 5 && std::holds_alternative<graphics::ClosePath>(path->path.back()))
      has_pointer_polygon = std::holds_alternative<graphics::LineTo>(path->path[1]);
  }
  CHECK(has_pointer_polygon);
  const auto old_power = powers[0], old_fader = faders[0];
  CHECK(old_fader->width() == 60 && old_fader->height() == 200);
  const auto & fill = std::get<graphics::FillRect>(old_fader->commands()[2]);
  CHECK(fill.y == 100 && fill.height == 100);
  power.setOn(true);
  fader.setLevel(0.75f);
  root.refresh();
  faders = drawings("fader");
  powers = drawings("power");
  CHECK(faders.size() == 1 && faders[0] != old_fader);
  CHECK(powers.size() == 1 && powers[0] != old_power);
  power.setOn(false);
  root.refresh();
  powers = drawings("power");
  CHECK(powers.size() == 1 && powers[0] == old_power);

  // The same physical extent, but a different UI scale, changes the ring
  // geometry (the old shared picture key did not include this for knobs).
  root.setDisplayScale(2.0);
  left.setSkin(skin);
  right.setSkin(skin);
  root.refresh();
  const auto larger = drawings("knob");
  CHECK(larger.size() == 2 && larger[0] == larger[1] && larger[0] != knobs[0]);
}

TEST(polar_pad_records_its_sector_and_label_as_independent_drawing_calls) {
  StyleProvider styles;
  SurfacePlane root(9, 18, styles);
  root.setCellPixelSize(20, 10);
  PolarPad pad(root, "Direction");
  pad.resize(9, 18);
  pad.setHandle("Azimuth", "Spread", ValueScale::number(0.0f, 180.0f), true);
  pad.setValues(90.0f, 20.0f);
  pad.setMarks({{.angle = 0.0f, .distance = 0.5f, .label = "A"}});
  auto recording = [&]() -> std::shared_ptr<const Graphics> {
    root.refresh();
    for (const auto & node : root.sceneOwner().describe()) {
      if (!node.effects.picture) continue;
      CHECK(!node.effects.hit && !node.effects.picture->shared.valid());
      if (const auto * drawing = std::get_if<scene::GraphicsContent>(&node.content)) return drawing->recording;
    }
    return {};
  };
  const auto first = recording();
  CHECK(first && first->width() == 180 && first->height() == 180);
  if (!first) return;
  bool sector = false, label = false;
  for (const auto & cmd : first->commands()) {
    if (const auto * path = std::get_if<graphics::DrawPath>(&cmd);
        path && path->path.size() == 3 && !path->strokeWidth)
      sector = std::holds_alternative<graphics::MoveTo>(path->path[0]) &&
               std::holds_alternative<graphics::Arc>(path->path[1]) &&
               std::holds_alternative<graphics::ClosePath>(path->path[2]) &&
               std::get<graphics::Ink>(path->paint).alpha == 0.28f;
    if (const auto * text = std::get_if<graphics::FillText>(&cmd)) {
      label = text->text == "A" && text->font.weight == "bold" && text->align == graphics::TextAlign::CENTER &&
              text->baseline == graphics::TextBaseline::MIDDLE && text->x == 90.0 && text->y == 47.5;
    }
  }
  CHECK(sector && label);
  pad.render();
  CHECK(recording() == first); // ordinary equal recording keeps its identity
  pad.setMarks({{.angle = 0.0f, .distance = 0.5f, .label = "B"}});
  const auto next = recording();
  CHECK(next && next != first);
  // A commit still holding first has the old immutable label.
  CHECK(std::any_of(first->commands().begin(), first->commands().end(), [](const auto & cmd) {
    const auto * text = std::get_if<graphics::FillText>(&cmd);
    return text && text->text == "A";
  }));
}
