#include "TestFramework.h"

#include <cellui/SurfacePlane.h>
#include <cellui/Dial.h>
#include <cellui/Graphics.h>

#include "scene/GraphicsRasterizer.h"

using namespace cellui;

namespace {

struct Rgb { int r, g, b; };

Rgb at(const std::vector<uint32_t> & img, unsigned width, unsigned x, unsigned y) {
  uint32_t p = img[y * width + x];
  return {int(p & 0xff), int((p >> 8) & 0xff), int((p >> 16) & 0xff)};
}

bool same(Rgb a, const Color & c) { return a.r == c.getRed() && a.g == c.getGreen() && a.b == c.getBlue(); }

}  // namespace

TEST(dial_image_has_a_ring_open_at_the_bottom_and_a_pointer_that_follows_the_value) {
  DialLook look{Color(10, 20, 30), Color(250, 250, 250)};
  const unsigned size = 40;
  // Without a letter, so that nothing but the ring and pointer is drawn.
  auto img = rasterizeGraphics(*dial_image::record(DialReading{"", 0.5f, ""}, look, size, size), false).pixels;
  if (img.empty()) return;  // no pixel backend in this build
  CHECK(img.size() == size * size);
  // The ring: its left, top and right are foreground; the bottom is open.
  CHECK(same(at(img, size, 5, 20), look.foreground));
  CHECK(same(at(img, size, 34, 20), look.foreground));
  CHECK(same(at(img, size, 20, 34), look.background));
  // Half way, the pointer points straight up: foreground above the centre,
  // background beside it (its outline) and below.
  CHECK(same(at(img, size, 20, 10), look.foreground));
  CHECK(same(at(img, size, 24, 10), look.background));
  CHECK(same(at(img, size, 20, 30), look.background));
  // At 0 it points to the bottom left, at 1 to the bottom right.
  auto low = rasterizeGraphics(*dial_image::record(DialReading{"", 0.0f, ""}, look, size, size), false).pixels;
  auto high = rasterizeGraphics(*dial_image::record(DialReading{"", 1.0f, ""}, look, size, size), false).pixels;
  CHECK(same(at(low, size, 13, 29), look.foreground));
  CHECK(same(at(high, size, 27, 29), look.foreground));
  CHECK(same(at(low, size, 20, 10), look.background));
}

TEST(dial_draws_a_picture_where_the_plane_shows_pictures_and_text_otherwise) {
  StyleProvider styles;
  DialLook look{styles.window_bg_color, styles.window_accent_fg_color};
  DialReading reading{"A", 0.5f, "-12"};
  CellBuffer pictured(4, 9);
  SurfacePlane with_pictures(pictured, styles);
  with_pictures.setCellPixelSize(16, 8);
  drawDial(with_pictures, 0, 2, 3, 6, reading, look, 0, 4, 7);
  with_pictures.refresh();
  if (with_pictures.images().empty()) return;  // no pixel backend in this build
  CHECK(with_pictures.images().size() == 1);
  CHECK(with_pictures.images()[0].row == 0 && with_pictures.images()[0].col == 2);
  CHECK(with_pictures.images()[0].image->width == 6 * 8 && with_pictures.images()[0].image->height == 3 * 16);

  // The same cells in text: a rounded box with the value, the letter in its bottom border.
  CellBuffer plain(4, 9);
  SurfacePlane text(plain, styles);
  drawDial(text, 0, 2, 3, 6, reading, look, 0, 4, 7);
  text.refresh();
  CHECK(text.images().empty());
  CHECK(plain.at(0, 2).text == "╭" && plain.at(0, 7).text == "╮");
  CHECK(plain.at(1, 2).text == "│" && plain.at(1, 3).text == "-" && plain.at(1, 4).text == "1" && plain.at(1, 5).text == "2");
  CHECK(plain.at(2, 2).text == "╰" && plain.at(2, 4).text == "A" && plain.at(2, 7).text == "╯");
}

TEST(dial_text_version_is_clipped_to_the_plane_rows_it_is_given) {
  StyleProvider styles;
  DialLook look{styles.window_bg_color, styles.window_accent_fg_color};
  CellBuffer plain(3, 6);
  SurfacePlane text(plain, styles);
  drawDial(text, 0, 0, 3, 6, DialReading{"B", 0.0f, "off"}, look, 1, 3);
  text.refresh();
  CHECK(plain.at(0, 0).text != "╭"); // above the rows it is given
  CHECK(plain.at(1, 1).text == "o");
  CHECK(plain.at(2, 2).text == "B" || plain.at(2, 3).text == "B");
}

namespace {

bool press(Dial & d, int y, int x, bool shift = false) { return d.press(static_cast<float>(y), y, x, shift); }
bool wheel(Dial & d, int y, int x, bool up) { return d.wheel(y, x, up, false); }
bool key(Dial & d, int k) { return d.key(k, Modifiers{}); }

struct DialFixture {
  StyleProvider styles;
  CellBuffer buffer{12, 30};
  SurfacePlane plane{buffer, styles};
  Dial dial{plane, DialSpec{"A"}};
  std::vector<float> changes;
  int begun = 0, ended = 0, clicks = 0;
  DialFixture() {
    dial.setPosition(2, 3);
    dial.setValue(-20.0f);
    dial.on_change = [this](float v) { changes.push_back(v); };
    dial.on_turn_begin = [this] { begun++; };
    dial.on_turn_end = [this] { ended++; };
    dial.on_click = [this] { clicks++; };
  }
};

}  // namespace

TEST(dial_widget_drag_turns_it_up_and_down_and_ends_without_opening_the_editor) {
  DialFixture f;
  CHECK(!press(f.dial, 0, 0));  // a press elsewhere is not its own
  CHECK(press(f.dial, 3, 5));
  CHECK(f.dial.isDragging() && f.dial.isPressed());
  // Two rows up, a drag that moves with the pointer anywhere, outside the dial too.
  CHECK(press(f.dial, 1, 25));
  CHECK(f.dial.value() > -20.0f && f.begun == 1);
  CHECK(press(f.dial, 9, 5));
  CHECK(f.dial.value() < -20.0f);
  CHECK(f.dial.release());
  CHECK(f.ended == 1 && f.clicks == 0 && !f.dial.isEditing() && !f.dial.isPressed() && !f.dial.isDragging());
}

TEST(dial_widget_drag_below_its_lowest_step_is_off_and_shift_is_fine) {
  DialFixture f;
  press(f.dial, 3, 5);
  press(f.dial, 11, 5);
  CHECK(f.dial.value() < -99.0f);
  f.dial.release();
  DialFixture g;
  press(g.dial, 3, 5);
  press(g.dial, 1, 5, true);
  CHECK(g.dial.value() > -20.0f && g.dial.value() < -19.0f);
}

TEST(dial_widget_wheel_turns_it_only_over_it) {
  DialFixture f;
  CHECK(!wheel(f.dial, 0, 0, true));
  CHECK(wheel(f.dial, 3, 5, true));
  CHECK_NEAR(f.dial.value(), -19.0f, 0.01f);
  CHECK(wheel(f.dial, 3, 5, false));
  CHECK(wheel(f.dial, 3, 5, false));
  CHECK_NEAR(f.dial.value(), -21.0f, 0.01f);
}

TEST(dial_widget_click_opens_the_editor_on_its_value_and_typing_sets_it) {
  DialFixture f;
  press(f.dial, 3, 5);
  f.dial.release();
  CHECK(f.clicks == 1 && f.dial.isEditing());
  key(f.dial, '-');
  key(f.dial, '6');
  key(f.dial, Key::Enter);
  CHECK(!f.dial.isEditing());
  CHECK_NEAR(f.dial.value(), -6.0f, 0.001f);
}

TEST(dial_widget_escape_closes_the_editor_and_keeps_the_value) {
  DialFixture f;
  f.dial.startEdit();
  CHECK(f.dial.isEditing());
  key(f.dial, '9');
  key(f.dial, Key::Escape);
  CHECK(!f.dial.isEditing());
  CHECK_NEAR(f.dial.value(), -20.0f, 0.001f);
  CHECK(f.changes.empty());
}

TEST(dial_widget_pressed_and_selected_look_different_from_idle) {
  DialFixture f;
  f.dial.setLook(Color(255, 255, 255), Color(10, 10, 10));
  f.dial.draw();
  f.plane.refresh();
  auto idle = f.buffer.at(2, 3);
  f.dial.setSelected(1.0f);
  f.dial.draw();
  f.plane.refresh();
  auto selected = f.buffer.at(2, 3);
  f.dial.setSelected(0.0f);
  f.dial.setPressed(true);
  f.dial.draw();
  f.plane.refresh();
  auto pressed = f.buffer.at(2, 3);
  f.dial.setPressed(false);
  f.dial.setHover(true);
  f.dial.draw();
  f.plane.refresh();
  auto hover = f.buffer.at(2, 3);
  CHECK(!(hover.fg == idle.fg) && !(hover.fg == selected.fg) && !(hover.fg == pressed.fg) && hover.bg == idle.bg);
  // Easing the selection in does not make a look of its own.
  f.dial.setHover(false);
  f.dial.setSelected(0.4f);
  f.dial.draw();
  f.plane.refresh();
  CHECK(f.buffer.at(2, 3).fg == idle.fg);
  // Each changes the lines, not the slot, and differently.
  CHECK(!(idle.fg == selected.fg) && idle.bg == selected.bg);
  CHECK(!(pressed.fg == idle.fg) && !(pressed.fg == selected.fg) && pressed.bg == idle.bg);
}

TEST(dial_widget_shows_what_is_typed_with_a_caret_and_closing_removes_it) {
  DialFixture f;
  f.dial.startEdit();
  key(f.dial, '7');
  f.dial.draw();
  f.plane.refresh();
  std::string row;
  for (int c = 3; c < 9; c++) row += f.buffer.at(3, c).text;
  CHECK(row.find("7") != std::string::npos && row.find("▏") != std::string::npos);
  f.dial.cancelEdit();
  f.dial.draw();
  f.plane.refresh();
  row.clear();
  for (int c = 3; c < 9; c++) row += f.buffer.at(3, c).text;
  CHECK(row.find("▏") == std::string::npos);
}

TEST(dial_widget_wheel_steps_land_on_whole_values_and_committing_off_keeps_it_off) {
  DialFixture f;
  f.dial.setValue(-15.46f);
  wheel(f.dial, 3, 5, true);
  CHECK_NEAR(f.dial.value(), -15.0f, 0.001f);
  f.dial.setValue(-15.46f);
  wheel(f.dial, 3, 5, false);
  CHECK_NEAR(f.dial.value(), -16.0f, 0.001f);
  for (int i = 0; i < 60; i++) wheel(f.dial, 3, 5, false);
  CHECK(f.dial.value() < -99.0f);
  f.dial.startEdit();
  key(f.dial, Key::Enter);  // committing the opening text keeps it off
  CHECK(f.dial.value() < -99.0f);
  wheel(f.dial, 3, 5, true);
  CHECK_NEAR(f.dial.value(), -35.0f, 0.001f);  // the first step up from off
}

TEST(dial_with_steps_rests_only_on_them_by_drag_wheel_and_typing) {
  StyleProvider styles;
  CellBuffer buffer{12, 30};
  SurfacePlane plane{buffer, styles};
  DialSpec spec{"A"};
  spec.min = -45.0f;
  spec.step = 3.0f;
  spec.wheel_step = 3.0f;
  spec.typed_max = 0.0f;
  Dial dial{plane, spec};
  dial.setPosition(2, 3);
  dial.setValue(-21.0f);
  // A row dragged is one step, Shift or not.
  press(dial, 3, 5);
  press(dial, 2, 5, true);
  CHECK_NEAR(dial.value(), -18.0f, 1e-4f);
  dial.release();
  dial.setValue(-21.0f);
  wheel(dial, 3, 5, true);
  CHECK_NEAR(dial.value(), -18.0f, 1e-4f);
  dial.setValue(-42.0f);
  wheel(dial, 3, 5, false);
  CHECK(dial.value() < -99.0f);  // the step below the lowest is off
  wheel(dial, 3, 5, true);
  CHECK_NEAR(dial.value(), -42.0f, 1e-4f);
  dial.setValue(-21.0f);
  dial.startEdit();
  for (char c : std::string("-19.4")) key(dial, c);
  key(dial, Key::Enter);
  CHECK_NEAR(dial.value(), -18.0f, 1e-4f);  // rounded to the nearest step
  dial.setValue(-21.0f);
  dial.startEdit();
  for (char c : std::string("5")) key(dial, c);
  key(dial, Key::Enter);
  CHECK_NEAR(dial.value(), 0.0f, 1e-4f);  // nothing above unity
}

TEST(dial_widget_a_paste_into_the_editor_replaces_the_value_and_enter_sets_it) {
  DialFixture f;
  CHECK(!f.dial.paste("-6"));
  press(f.dial, 3, 5);
  f.dial.release();
  CHECK(f.dial.paste("  -6,5 \nignored"));
  key(f.dial, Key::Enter);
  CHECK_NEAR(f.dial.value(), -6.5f, 0.001f);
}

TEST(dial_widget_typed_text_is_a_layer_over_the_picture_not_part_of_it) {
  StyleProvider styles;
  CellBuffer buffer{12, 30};
  SurfacePlane plane{buffer, styles};
  plane.setCellPixelSize(16, 8);
  Dial dial{plane, DialSpec{"A"}};
  dial.setPosition(2, 3);
  dial.setValue(-20.0f);
  dial.startEdit();
  key(dial, '7');
  dial.draw();
  plane.refresh();
  if (plane.images().empty()) return;  // no pixel backend in this build
  const auto before = plane.images()[0].image->pixels;
  std::string row;
  for (int c = 3; c < 8; c++) row += buffer.at(3, c).text;
  CHECK(row.find("7") != std::string::npos && row.find("▏") != std::string::npos);
  // More typed changes the text layer, not the picture.
  key(dial, '8');
  dial.draw();
  plane.refresh();
  CHECK(plane.images().size() == 1 && plane.images()[0].image->pixels == before);
}


TEST(dial_records_dimming_and_bold_letter_without_the_entry_text) {
  const DialLook look{Color(10, 20, 30), Color(250, 250, 250)};
  const auto drawing = dial_image::record(DialReading{"A", 0.5f, "12", true, "typed"}, look, 40, 40, 2.0f);
  CHECK(drawing && drawing->colorRange() == graphics::ColorRange::SDR && drawing->commands().size() == 5);
  if (!drawing || drawing->commands().size() != 5) return;
  CHECK(std::get<graphics::Ink>(std::get<graphics::FillRect>(drawing->commands()[0]).paint).alpha == 1.0f);
  const auto & ring = std::get<graphics::DrawPath>(drawing->commands()[1]);
  const auto & notch = std::get<graphics::DrawPath>(drawing->commands()[2]);
  const auto & pointer = std::get<graphics::DrawPath>(drawing->commands()[3]);
  CHECK(ring.strokeWidth == 8.0f && pointer.strokeWidth == 8.0f && notch.strokeWidth == 16.0f);
  CHECK(std::get<graphics::Ink>(ring.paint).alpha == 0.3f && std::get<graphics::Ink>(notch.paint).alpha == 0.3f &&
        std::get<graphics::Ink>(pointer.paint).alpha == 0.3f);
  const auto & text = std::get<graphics::FillText>(drawing->commands()[4]);
  CHECK(text.text == "A" && text.font.weight == "bold" && text.align == graphics::TextAlign::CENTER &&
        text.baseline == graphics::TextBaseline::MIDDLE && std::get<graphics::Ink>(text.paint).alpha == 0.3f);
}

TEST(dial_publication_shares_the_sdr_recording_across_clipped_placements) {
  StyleProvider styles;
  SurfacePlane root(6, 20, styles);
  root.setCellPixelSize(20, 10);
  root.setHdrPictures(true);
  const DialLook look{Color(10, 20, 30), Color(250, 250, 250)};
  auto drawings = [&](float scale) {
    root.setDisplayScale(scale);
    drawDial(root, 0, 0, 3, 6, DialReading{"A", 0.5f, "0"}, look, 1, 6);
    drawDial(root, 0, 8, 3, 6, DialReading{"A", 0.5f, "-12"}, look, 0, 2);
    root.refresh();
    std::vector<std::shared_ptr<const Graphics>> result;
    for (const auto & node : root.sceneOwner().describe()) {
      if (!node.effects.picture) continue;
      CHECK(node.effects.picture->shared == ImageKey({"dial", 0}) && !node.effects.hit);
      const auto * drawing = std::get_if<scene::GraphicsContent>(&node.content);
      CHECK(drawing && drawing->recording);
      if (drawing && drawing->recording) result.push_back(drawing->recording);
      CHECK(node.effects.picture->clip_top == (node.position.col == 0 ? 1 : 0));
      CHECK(node.effects.picture->clip_bottom == (node.position.col == 0 ? 6 : 2));
    }
    return result;
  };
  const auto first = drawings(1.0f);
  CHECK(first.size() == 2 && first[0] == first[1]);
  const auto second = drawings(2.0f);
  CHECK(second.size() == 2 && second[0] == second[1] && first.size() == 2 && second[0] != first[0]);
}
