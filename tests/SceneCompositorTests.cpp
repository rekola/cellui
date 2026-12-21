#include "TestFramework.h"

#include <SceneCompositor.h>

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
  owner.drain();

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
  owner.drain();
  SceneCompositor compositor;
  const auto frame = compositor.compose(owner.describe(), display);
  CHECK(frame.slots == std::vector<uint64_t>{77});
  CHECK(frame.hits.size() == 1);
  if (frame.hits.size() == 1) {
    CHECK(frame.hits[0].tag == 77);
    CHECK(frame.hits[0].row == 1);
  }
}
