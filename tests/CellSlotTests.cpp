#include "TestFramework.h"

#include <cellui/CellSlot.h>
#include <cellui/SurfacePlane.h>

#include <atomic>
#include <chrono>
#include <thread>

using namespace cellui;

namespace {

// A display with no pictures: no cell size in pixels.
struct Screen {
  StyleProvider styles;
  CellBuffer cells{8, 30};
  SurfacePlane root{cells, styles};
};

std::shared_ptr<const scene::CellGrid> bar(int rows, int cols, const char * glyph) {
  std::vector<CellBuffer::Cell> grid(static_cast<size_t>(rows) * static_cast<size_t>(cols));
  for (auto & cell : grid) cell.text = glyph;
  return scene::CellGrid::make(rows, cols, std::move(grid));
}

}  // namespace

TEST(cellslot_is_worth_drawing_where_there_are_no_pictures_once_allowed) {
  Screen s;
  CellSlot slot(s.root, 1, 2, 2, 5);
  CellSlotWriter w = slot.writer();
  CHECK(w.open());
  CHECK(!w.wanted());
  slot.setAllowed(true);
  s.root.refresh();
  CHECK(w.wanted());
  auto snapshot = w.snapshot();
  CHECK(snapshot->size.rows == 2 && snapshot->size.cols == 5);
  CHECK(!slot.writer().open());  // one writer
}

TEST(cellslot_shows_a_grid_another_thread_publishes_and_lets_it_draw_again_once_taken) {
  Screen s;
  s.root.putstr(1, 2, "abcdefg");
  CellSlot slot(s.root, 1, 2, 1, 5);
  slot.setAllowed(true);
  s.root.refresh();
  CellSlotWriter w = slot.writer();
  std::atomic<bool> published{false};
  std::thread writer([&] { published = w.publish(bar(1, 5, "#")); });
  writer.join();
  CHECK(published.load());
  CHECK(slot.fresh());
  CHECK(!w.wanted());  // not taken yet
  s.root.refresh();
  CHECK(s.cells.at(1, 2).text == "#" && s.cells.at(1, 6).text == "#");
  CHECK(s.cells.at(1, 7).text == "f");
  CHECK(!slot.fresh());
  CHECK(w.wanted());
  // A new grid is another frame.
  CHECK(w.publish(bar(1, 5, "=")));
  s.root.refresh();
  CHECK(s.cells.at(1, 2).text == "=");
}

TEST(cellslot_disallowed_clears_and_refuses_and_the_plane_closes_it) {
  Screen s;
  auto child = s.root.createChild();
  child->resize(3, 10);
  CellSlot slot(*child, 0, 0, 1, 4);
  slot.setAllowed(true);
  s.root.refresh();
  CellSlotWriter w = slot.writer();
  CHECK(w.publish(bar(1, 4, "#")));
  s.root.refresh();
  CHECK(s.cells.at(0, 0).text == "#");
  slot.setAllowed(false);
  s.root.refresh();
  CHECK(!w.publish(bar(1, 4, "#")));
  s.root.refresh();
  CHECK(s.cells.at(0, 0).text != "#");
  slot.setAllowed(true);
  s.root.refresh();
  CHECK(w.publish(bar(1, 4, "#")));
  child.reset();
  s.root.refresh();
  CHECK(!w.open());
  CHECK(!w.publish(bar(1, 4, "#")));
}

TEST(cellslot_has_a_writer_key_but_no_widget_owner_tag) {
  Screen s;
  CellSlot slot(s.root, 0, 0, 1, 4);
  slot.setAllowed(true);
  s.root.refresh();
  auto writer = slot.writer();
  CHECK(writer.publish(bar(1, 4, "#")));
  s.root.refresh();
  bool found = false;
  for (const auto & node : s.root.sceneOwner().describe()) {
    if (!node.effects.writer) continue;
    CHECK(node.tag == 0);
    CHECK(node.effects.writer_key != 0);
    found = true;
  }
  CHECK(found);
  CHECK(s.root.takeHitAreas().empty());
  CHECK(!slot.fresh());
  CHECK(writer.wanted());
}
