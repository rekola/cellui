#include "TestFramework.h"

#include <SceneCompositor.h>

#include <algorithm>
#include <functional>

using namespace cellui;
using namespace cellui::scene;

TEST(compositor_draws_clipped_nodes_in_order_and_reports_opaque_tags) {
  Owner owner = makeScene();
  Display display;
  display.size = { 4, 6 };
  auto root = owner.root();
  auto tx = owner.begin();
  tx.display(display);
  tx.content(root, CellGrid::make(CellBuffer(4, 6)));
  auto lower = tx.create(root);
  tx.place(lower, { 1, 2 });
  tx.resize(lower, { 2, 4 });
  Effects hit;
  hit.hit = true;
  tx.effects(lower, hit);
  tx.tag(lower, 41);
  CellBuffer cells(2, 4);
  cells.write(0, 0, "A", {});
  cells.write(0, 1, "B", {});
  tx.content(lower, CellGrid::make(cells));
  // An unowned cell grid can cover a cell without adding a hit area.
  auto upper = tx.create(root);
  tx.place(upper, { 1, 3 });
  tx.resize(upper, { 1, 4 });
  CellBuffer decoration(1, 4);
  decoration.write(0, 0, "C", {});
  decoration.write(0, 2, "D", {});
  decoration.write(0, 3, "E", {});
  tx.content(upper, CellGrid::make(decoration));
  tx.commit();

  SceneCompositor compositor;
  const auto frame = compositor.compose(owner.describe(), display);
  CHECK(frame.cells.rows() == 4 && frame.cells.cols() == 6);
  CHECK(frame.cells.at(1, 2).text == "A");
  CHECK(frame.cells.at(1, 3).text == "C");
  CHECK(frame.cells.at(1, 5).text == "D");
  CHECK(frame.hits.size() == 1);
  if (frame.hits.size() == 1) {
    CHECK(frame.hits[0].tag == 41);
    CHECK(frame.hits[0].row == 1 && frame.hits[0].col == 2);
    CHECK(frame.hits[0].rows == 2 && frame.hits[0].cols == 4);
  }
}

TEST(compositor_reports_writer_slot_keys_separately_from_owner_tags) {
  Owner owner = makeScene();
  Display display;
  display.size = { 2, 4 };
  auto root = owner.root();
  auto tx = owner.begin();
  tx.display(display);
  tx.content(root, CellGrid::make(CellBuffer(2, 4)));
  auto writer = tx.create(root);
  tx.resize(writer, { 1, 2 });
  Effects effects;
  effects.writer = true;
  effects.writer_key = 77;
  tx.effects(writer, effects);
  tx.content(writer, CellGrid::make(CellBuffer(1, 2)));
  auto control = tx.create(root);
  tx.place(control, { 1, 0 });
  tx.resize(control, { 1, 2 });
  tx.tag(control, 77);  // the owner and producer key spaces may overlap
  Effects hit;
  hit.hit = true;
  tx.effects(control, hit);
  tx.content(control, CellGrid::make(CellBuffer(1, 2)));
  tx.commit();
  SceneCompositor compositor;
  const auto frame = compositor.compose(owner.describe(), display);
  CHECK(frame.slots == std::vector<uint64_t>{77});
  CHECK(frame.hits.size() == 1);
  if (frame.hits.size() == 1) {
    CHECK(frame.hits[0].tag == 77);
    CHECK(frame.hits[0].row == 1);
  }
}

TEST(compositor_transforms_and_clips_a_node_caret) {
  Owner owner = makeScene();
  Display display;
  display.size = {4, 8};
  auto root = owner.root();
  auto tx = owner.begin();
  tx.display(display);
  tx.content(root, CellGrid::make(CellBuffer(4, 8)));
  auto parent = tx.create(root);
  tx.place(parent, {1, 2});
  tx.resize(parent, {2, 4});
  tx.content(parent, CellGrid::make(CellBuffer(2, 4)));
  auto field = tx.create(parent);
  tx.place(field, {1, 2});
  tx.resize(field, {1, 4});
  tx.content(field, CellGrid::make(CellBuffer(1, 4)));
  tx.caret(field, Caret{0, 1, CaretShape::BLOCK});
  tx.commit();

  SceneCompositor compositor;
  auto compose = [&] { return compositor.compose(owner.describe(), display); };
  CHECK((compose().caret == Caret{2, 5, CaretShape::BLOCK}));
  auto clipped = owner.begin();
  clipped.caret(field, Caret{0, 2});
  clipped.commit();
  CHECK(!compose().caret);
  auto hidden = owner.begin();
  hidden.caret(field, Caret{0, 0});
  hidden.show(parent, false);
  hidden.commit();
  CHECK(!compose().caret);
  auto shown = owner.begin();
  shown.show(parent, true);
  shown.commit();
  CHECK((compose().caret == Caret{2, 4}));
  auto cleared = owner.begin();
  cleared.caret(field, std::nullopt);
  cleared.commit();
  CHECK(!compose().caret);
}

TEST(compositor_preserves_offscreen_elevation_outline_without_extending_hits) {
  Owner owner = makeScene();
  Display display;
  display.size = { 4, 6 };
  auto root = owner.root();
  auto tx = owner.begin();
  tx.display(display);
  tx.content(root, CellGrid::make(CellBuffer(4, 6)));
  auto card = tx.create(root);
  tx.place(card, { 1, -2 });
  tx.resize(card, { 2, 5 });
  CellBuffer cells(2, 5);
  cells.write(0, 2, "A", {});
  tx.content(card, CellGrid::make(cells));
  Effects effects;
  effects.elevation = 2.0f;
  effects.hit = true;
  effects.corner_radius_px = 4;
  tx.effects(card, effects);
  tx.tag(card, 72);
  tx.commit();

  SceneCompositor compositor;
  const auto frame = compositor.compose(owner.describe(), display);
  CHECK(frame.cells.at(1, 0).text == "A");
  CHECK(frame.elevations.size() == 1);
  if (frame.elevations.size() == 1) {
    const auto & outline = frame.elevations.front();
    CHECK(outline.row == 1 && outline.col == -2);
    CHECK(outline.rows == 2 && outline.cols == 5);
    CHECK(outline.shadow);
  }
  CHECK(frame.hits.size() == 1);
  if (frame.hits.size() == 1) {
    CHECK(frame.hits[0].row == 1 && frame.hits[0].col == 0);
    CHECK(frame.hits[0].rows == 2 && frame.hits[0].cols == 3);
  }
}

TEST(compositor_hatches_only_unwritten_cells_and_borders_the_rim_where_cells_are_whole) {
  Owner owner = makeScene();
  Display display;
  display.size = { 3, 8 };
  display.cell_width = 8;
  display.cell_height = 16;
  auto root = owner.root();
  auto tx = owner.begin();
  tx.display(display);
  tx.content(root, CellGrid::make(CellBuffer(3, 8)));
  auto panel = tx.create(root);
  tx.resize(panel, { 3, 8 });
  Effects effects;
  effects.hatch = Hatch{ Color(255, 255, 255), Color(0, 0, 0) };
  effects.border = Border{ Color(255, 255, 255), 1.0, 1.0f };
  effects.corner_radius_px = 4;
  tx.effects(panel, effects);
  CellBuffer cells(3, 8);
  CellBuffer::Style style;
  style.fg = Color(255, 0, 0);
  cells.write(1, 1, "a b", style);
  tx.content(panel, CellGrid::make(cells));
  // A plane laid over one rim cell.
  auto over = tx.create(root);
  tx.place(over, { 0, 3 });
  tx.resize(over, { 1, 1 });
  CellBuffer mark(1, 1);
  mark.write(0, 0, "x", {});
  tx.content(over, CellGrid::make(mark));
  tx.commit();

  SceneCompositor compositor;
  const auto frame = compositor.compose(owner.describe(), display);
  // The text and its space stay as written; what is around them is pictures.
  for (int c = 1; c < 4; c++) CHECK(frame.cells.at(1, c).image == 0);
  CHECK(frame.cells.at(1, 0).image > 0 && frame.cells.at(1, 4).image > 0 && frame.cells.at(2, 2).image > 0);
  CHECK(frame.cells.at(0, 3).text == "x" && frame.cells.at(0, 3).image == 0);
  // No line reaches past the rounded corner of the first picture, and it has lines on a background.
  CHECK(!frame.placements.empty());
  if (!frame.placements.empty()) {
    const Image & image = *frame.placements[0].image;
    CHECK(image.pixels[0] == Image::pack(0, 0, 0));
    CHECK(std::adjacent_find(image.pixels.begin() + 8 * 16, image.pixels.begin() + 9 * 16, std::not_equal_to<>()) != image.pixels.begin() + 9 * 16);
  }
  int rim = 0;
  bool covered = false;
  for (const CellBorder & b : frame.borders) {
    rim++;
    covered |= b.row == 0 && b.col == 3;
  }
  CHECK(rim == 8 + 8 + 1 + 1 - 1);
  CHECK(!covered);
  // The pictures of a frame like the last keep their versions.
  const auto again = compositor.compose(owner.describe(), display);
  CHECK(again.placements.size() == frame.placements.size());
  if (!frame.placements.empty() && !again.placements.empty()) CHECK(again.placements[0].image == frame.placements[0].image);
  // A display that draws by pixels draws the border itself.
  display.smooth_scroll = true;
  CHECK(compositor.compose(owner.describe(), display).borders.empty());
}

namespace {

// A display that shifts by parts of a cell, and a plane at (row, col) shifted so, with "lower" on the root under it.
struct Shifted {
  Owner owner = makeScene();
  Display display;
  Node plane;
  Shifted(Position at, const CellBuffer & cells) {
    display.size = { 4, 8 };
    display.cell_width = 8;
    display.cell_height = 16;
    display.smooth_scroll = true;
    auto tx = owner.begin();
    tx.display(display);
    CellBuffer below(4, 8);
    below.write(1, 0, "lower", {});
    tx.content(owner.root(), CellGrid::make(below));
    plane = tx.create(owner.root());
    tx.place(plane, at);
    tx.resize(plane, { cells.rows(), cells.cols() });
    tx.content(plane, CellGrid::make(cells));
    tx.scroll(plane, { 0.5, 0.25 });
    tx.commit();
  }
  void picture(int row, int col, int width, int height) {
    auto image = std::make_shared<Image>();
    image->width = width;
    image->height = height;
    image->pixels.assign(static_cast<size_t>(width) * static_cast<size_t>(height), 0);  // transparent
    auto tx = owner.begin();
    auto node = tx.create(plane);
    Effects effects;
    effects.picture = PicturePlacement{};
    effects.picture->key = 5;
    tx.effects(node, effects);
    tx.place(node, { row, col });
    tx.content(node, std::shared_ptr<const Image>(image));
    tx.commit();
  }
  SceneFrame frame() {
    SceneCompositor compositor;
    return compositor.compose(owner.describe(), display);
  }
};

}  // namespace

// At rest the cells below a picture stay as they are; shifted, the display draws them by this mark.
TEST(compositor_a_transparent_picture_on_a_shifted_plane_shows_what_is_below_where_nothing_is_written) {
  CellBuffer cells(3, 6);
  CellBuffer::Style paint;
  paint.bg = Color(10, 20, 30);
  cells.write(0, 0, "ab", paint);
  Shifted scene({ 0, 0 }, cells);
  scene.picture(0, 0, 6 * 8, 3 * 16);
  const auto frame = scene.frame();
  CHECK(frame.layers.size() == 1 && frame.layers[0].scroll.has_value());
  if (frame.layers.size() != 1 || !frame.layers[0].scroll) return;
  const CellBuffer & shown = frame.layers[0].scroll->cells;
  CHECK(shown.at(1, 1).image == 1 && shown.at(1, 1).see_through);
  // Over a cell with a colour of its own the picture is on that colour.
  CHECK(shown.at(0, 0).image == 1 && !shown.at(0, 0).see_through && shown.at(0, 0).bg == paint.bg);
}

TEST(compositor_a_shifted_planes_pictures_are_placed_in_its_own_cells) {
  Shifted scene({ 1, 2 }, CellBuffer(2, 2));
  scene.picture(1, 0, 8, 16);
  const auto frame = scene.frame();
  CHECK(frame.layers.size() == 1 && frame.layers[0].scroll.has_value());
  if (frame.layers.size() != 1 || !frame.layers[0].scroll) return;
  CHECK(frame.layers[0].scroll->row == 1 && frame.layers[0].scroll->col == 2);
  CHECK(frame.placements.size() == 1 && frame.placements[0].row == 1 && frame.placements[0].col == 0);
}

TEST(compositor_a_shifted_plane_past_its_parents_upper_left_edge_is_shifted_too) {
  CellBuffer cells(4, 7);
  for (int r = 0; r < 4; r++) cells.write(r, 0, std::string("abcdefg").replace(static_cast<size_t>(r), 1, "#"), {});
  Shifted scene({ -1, -2 }, cells);
  scene.picture(1, 3, 16, 32);
  const auto frame = scene.frame();
  CHECK(frame.layers.size() == 1 && frame.layers[0].scroll.has_value());
  if (frame.layers.size() != 1 || !frame.layers[0].scroll) return;
  const ScrollContent & layer = *frame.layers[0].scroll;
  CHECK(layer.row == 0 && layer.col == 0 && layer.rows == 3 && layer.cols == 5);
  CHECK(layer.shift_rows == 0.5 && layer.shift_cols == 0.25);
  // The first cell in view is the plane's (1, 2).
  CHECK(layer.cells.at(0, 0).text == "c" && layer.cells.at(1, 0).text == "#" && layer.cells.at(2, 1).text == "#");
  CHECK(layer.cells.at(0, 1).image == 1 && layer.cells.at(0, 0).image == 0 && layer.cells.at(2, 1).image == 0);
  CHECK(frame.placements.size() == 1 && frame.placements[0].row == 0 && frame.placements[0].col == 1);
}

TEST(a_grid_says_where_its_cells_are_not_plainly_blank) {
  CellBuffer cells(4, 8);
  cells.write(1, 2, "ab", {});
  cells.write(1, 5, "c", {});
  CellBuffer::Cell raised;
  raised.lift = 1.0f;
  cells.put(2, 7, raised);  // blank, but raised: it is not to be passed over
  const auto grid = CellGrid::make(cells);
  const CellGrid::Written & written = grid->written();
  CHECK(written.rows.size() == 4);
  CHECK(written.rows[0].begin == written.rows[0].end);
  CHECK(written.rows[1].begin == 2 && written.rows[1].end == 6);
  CHECK(written.rows[2].begin == 7 && written.rows[2].end == 8);
  CHECK(written.lift && !written.backdrop);
  CellBuffer::Cell glass;
  glass.backdrop.blur = 4;
  cells.put(0, 0, glass);
  CHECK(CellGrid::make(cells)->written().backdrop);
  CHECK(!CellGrid::make(CellBuffer(2, 2))->written().lift);
  CHECK(CellGrid::make(CellBuffer(0, 0))->written().rows.empty());
}
