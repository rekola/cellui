#include "TestFramework.h"

#include <cellui/ImageSlot.h>
#include <cellui/SurfacePlane.h>

#include <algorithm>
#include <functional>
#include <string>
#include <vector>

// What a plane tree commits to its scene at refresh, in one commit: each call writes its own operation on its own node,
// a change of nothing writes none, and what was drawn is frozen. No compositor: these are publication-only trees.

using namespace cellui;
using Kind = scene::Op::Kind;

namespace {

struct Recorded {
  StyleProvider styles;
  SurfacePlane root{10, 30, styles};
  std::vector<scene::Op> ops;

  Recorded() {
    root.setCellPixelSize(16, 8);
    root.setSmoothScroll(true);
    root.refresh();
    root.setSceneLog([this](const scene::Commit & commit) { ops.insert(ops.end(), commit.ops.begin(), commit.ops.end()); });
  }
  ~Recorded() { root.setSceneLog({}); }

  std::unique_ptr<Plane> child(int rows = 4, int cols = 10) {
    auto plane = root.createChild();
    plane->resize(rows, cols);
    root.refresh();
    ops.clear();
    return plane;
  }
  static uint64_t id(const std::unique_ptr<Plane> & plane) { return static_cast<SurfacePlane &>(*plane).sceneNode().id(); }

  scene::NodeInfo node(uint64_t node_id) const {
    for (const scene::NodeInfo & info : root.sceneOwner().describe()) {
      if (info.id == node_id) return info;
    }
    return {};
  }
  std::vector<scene::NodeInfo> pictures(uint64_t parent) const {
    std::vector<scene::NodeInfo> found;
    for (const scene::NodeInfo & info : root.sceneOwner().describe()) {
      if (info.parent == parent && info.effects.picture) found.push_back(info);
    }
    return found;
  }
  std::string text(uint64_t node_id, int row, int cols) const {
    const scene::NodeInfo info = node(node_id);
    const auto * grid = std::get_if<std::shared_ptr<const scene::CellGrid>>(&info.content);
    std::string out;
    for (int c = 0; grid && *grid && row < (*grid)->rows() && c < std::min(cols, (*grid)->cols()); c++) out += (*grid)->at(row, c).text;
    return out;
  }
  // The kinds of the operations since the last call, which must all be on `node_id`.
  std::vector<Kind> take(uint64_t node_id) {
    std::vector<Kind> kinds;
    for (const scene::Op & op : ops) {
      CHECK(op.node == node_id);
      kinds.push_back(op.kind);
    }
    ops.clear();
    return kinds;
  }
};

const std::vector<Kind> kNone;

}  // namespace

TEST(commit_a_plane_is_created_with_its_place_size_and_order_and_destroyed_with_it) {
  Recorded s;
  auto plane = s.root.createChild();
  const uint64_t id = Recorded::id(plane);
  plane->resize(3, 5);
  plane->move(1, 2);
  CHECK(s.node(id).id == 0);  // not before the refresh
  s.root.refresh();
  const scene::NodeInfo info = s.node(id);
  CHECK(info.id == id && info.parent == s.root.sceneNode().id());
  CHECK(info.size == scene::Size({3, 5}) && info.position == scene::Position({1, 2}));
  s.ops.clear();
  plane.reset();
  s.root.refresh();
  CHECK(s.take(id) == std::vector<Kind>{Kind::DESTROY});
  CHECK(s.node(id).id == 0);
}

TEST(commit_each_setter_writes_its_own_operation_once_and_nothing_for_the_same_value) {
  Recorded s;
  auto owned = s.child();
  auto & plane = static_cast<SurfacePlane &>(*owned);
  const uint64_t id = Recorded::id(owned);
  auto once = [&](const std::function<void()> & set, Kind kind) {
    set();
    CHECK(s.take(id) == kNone);
    s.root.refresh();
    CHECK(s.take(id) == std::vector<Kind>{kind});
    set();
    s.root.refresh();
    CHECK(s.take(id) == kNone);
  };
  once([&] { plane.move(2, 3); }, Kind::PLACE);
  once([&] { plane.setVisible(false); }, Kind::SHOW);
  // The row the scroll added is drawn with it.
  plane.setScrollOffset(0.5, 0);
  s.root.refresh();
  CHECK(s.take(id) == (std::vector<Kind>{Kind::SCROLL, Kind::CONTENT}));
  plane.setScrollOffset(0.5, 0);
  s.root.refresh();
  CHECK(s.take(id) == kNone);
  // A movement is one operation, however long it lasts.
  plane.setScrollOffset(0, 0);
  s.root.setSmoothScroll(true);
  s.root.setGlides(true);
  s.root.refresh();
  s.ops.clear();
  const ScrollGlide glide{{Glide{0, 3, {}}, 0, 0, 3}, {Glide{0, 2, {}}, 0, 0, 2}, 1};
  const int held = plane.getDim().first + 4, held_cols = plane.getDim().second + 3;
  plane.setScrollGlide(glide, held, held_cols);
  s.root.refresh();
  CHECK(s.take(id) == (std::vector<Kind>{Kind::SCROLL, Kind::CONTENT}));
  plane.setScrollGlide(glide, held, held_cols);
  s.root.refresh();
  CHECK(s.take(id) == kNone);
  plane.setScrollOffset(0, 0);
  s.root.refresh();
  s.ops.clear();
  once([&] { plane.setCaret(scene::Caret{1, 1}); }, Kind::CARET);
  once([&] { plane.setElevation(2); }, Kind::EFFECTS);
  once([&] { plane.setCornerRadius(4); }, Kind::EFFECTS);
  once([&] { plane.setBorder(Color(255, 0, 0), 1.0); }, Kind::EFFECTS);
  once([&] { plane.setInsetShadow(true); }, Kind::EFFECTS);
  once([&] { plane.setHatch(Hatch{}); }, Kind::EFFECTS);
  once([&] { plane.setCastsShadow(false); }, Kind::EFFECTS);
  once([&] { plane.setScrim(true); }, Kind::EFFECTS);
  once([&] { plane.setElevationArea(false); }, Kind::EFFECTS);
  once([&] { plane.setMouseCursor(MouseCursor::POINTER); }, Kind::EFFECTS);
  once([&] { plane.setDebugLabel("panel"); }, Kind::EFFECTS);
  once([&] { plane.setCoversBorders(false); }, Kind::EFFECTS);
  once([&] { plane.setSeeThrough(true); }, Kind::EFFECTS);
  once([&] { plane.setBand(Band{}); }, Kind::EFFECTS);
  once([&] { plane.clearBand(); }, Kind::EFFECTS);
  once([&] { plane.setBlend(BlendMode::MULTIPLY, 0.5f); }, Kind::EFFECTS);
  plane.setOwnerTag(7);
  s.root.refresh();
  CHECK(s.take(id) == (std::vector<Kind>{Kind::TAG, Kind::EFFECTS}));
  plane.setOwnerTag(7);
  s.root.refresh();
  CHECK(s.take(id) == kNone);
  const scene::NodeInfo info = s.node(id);
  CHECK(info.tag == 7 && info.effects.hit && !info.shown && info.effects.elevation == 2 && info.effects.label == "panel");
}

TEST(commit_raising_a_plane_orders_it_over_its_siblings) {
  Recorded s;
  auto first = s.child();
  auto second = s.child();
  first->moveToTop();
  s.root.refresh();
  CHECK(s.take(Recorded::id(first)) == std::vector<Kind>{Kind::ORDER});
  CHECK(s.node(Recorded::id(first)).order > s.node(Recorded::id(second)).order);
}

TEST(commit_what_is_drawn_is_frozen_at_refresh_and_the_same_cells_are_not_sent_again) {
  Recorded s;
  auto plane = s.child();
  const uint64_t id = Recorded::id(plane);
  // Each way of writing cells reaches the node at the next refresh, and not before.
  auto frozen = [&](const std::function<void()> & draw) {
    draw();
    CHECK(s.take(id) == kNone);
    s.root.refresh();
    CHECK(s.take(id) == std::vector<Kind>{Kind::CONTENT});
  };
  frozen([&] { plane->putstr(0, 0, "hello"); });
  CHECK(s.text(id, 0, 5) == "hello");
  frozen([&] { plane->putText(1, 0, 6, "text"); });
  CHECK(s.text(id, 1, 4) == "text");
  frozen([&] { plane->putEmphasisedText(2, 0, 6, "bold", {}, TextEmphasis{{{0, 2}}}); });
  CHECK(s.text(id, 2, 4) == "bold");
  // A box that differs in its scale or size alone is a new one.
  s.root.setMaxFontScale(8);
  s.root.setProportionalText(true);
  frozen([&] { plane->putText(0, 8, TextBox{2, 4, 2.0}, "big"); });
  frozen([&] { plane->putText(0, 8, TextBox{2, 4, 1.5}, "big"); });
  frozen([&] { plane->putText(0, 8, TextBox{3, 4, 1.5}, "big"); });
  s.root.setProportionalText(false);
  frozen([&] { plane->clearCells(0, 0, 1, 10); });
  CHECK(s.text(id, 0, 5) != "hello");
  frozen([&] { plane->drawBorder(); });
  CHECK(s.text(id, 0, 1) == "╭");
  frozen([&] { plane->erase(); });
  // A new size goes with the cells cut to it.
  plane->resize(2, 6);
  s.root.refresh();
  CHECK(s.take(id) == (std::vector<Kind>{Kind::RESIZE, Kind::CONTENT}));

  // Drawn again as it was.
  plane->putstr(0, 0, "same");
  s.root.refresh();
  s.ops.clear();
  plane->erase();
  plane->putstr(0, 0, "same");
  s.root.refresh();
  CHECK(s.take(id) == kNone);
  s.root.refresh();
  CHECK(s.take(id) == kNone);
}

TEST(commit_a_picture_is_a_node_under_its_plane_made_moved_and_destroyed_as_it_is_drawn) {
  Recorded s;
  auto plane = s.child(8, 20);
  const uint64_t id = Recorded::id(plane);
  const std::vector<uint32_t> pixels(32 * 32, 0xff00ff00u);
  plane->drawImageAt(1, 2, pixels, 32, 32, 5);
  CHECK(s.pictures(id).empty());
  s.root.refresh();
  auto shown = s.pictures(id);
  CHECK(shown.size() == 1);
  if (shown.size() != 1) return;
  const uint64_t picture = shown[0].id;
  CHECK(shown[0].position == scene::Position({1, 2}) && shown[0].size == scene::Size({2, 4}));
  // The same picture again: nothing.
  s.ops.clear();
  plane->erase();
  plane->drawImageAt(1, 2, pixels, 32, 32, 5);
  s.root.refresh();
  CHECK(s.ops.empty());
  // Moved: placed, not sent again.
  plane->erase();
  plane->drawImageAt(3, 4, pixels, 32, 32, 5);
  s.root.refresh();
  CHECK(s.take(picture) == std::vector<Kind>{Kind::PLACE});
  plane->erase();
  s.root.refresh();
  CHECK(s.pictures(id).empty());
}

TEST(commit_every_way_of_drawing_a_picture_makes_a_node) {
  const std::vector<uint32_t> pixels(16 * 16, 0xffffffffu);
  const std::vector<float> light(16 * 16 * 4, 2.0f);
  const auto render = [&] { return pixels; };
  const std::vector<std::function<void(Plane &)>> ways = {
    [&](Plane & p) { p.drawImage(pixels, 16, 16); },
    [&](Plane & p) { p.drawImageAt(0, 0, pixels, 16, 16); },
    [&](Plane & p) { p.drawHdrImage(light, 16, 16); },
    [&](Plane & p) { p.drawHdrImageAt(0, 0, light, 16, 16); },
    [&](Plane & p) { p.drawSharedImageAt(0, 0, ImageKey{"a", 1}, 16, 16, render); },
    [&](Plane & p) { p.drawSharedImageFitted(0, 0, 2, 2, ImageKey{"b", 1}, 16, 16, render); },
  };
  for (const auto & draw : ways) {
    Recorded s;
    auto plane = s.child();
    draw(*plane);
    s.root.refresh();
    CHECK(s.pictures(Recorded::id(plane)).size() == 1);
  }
}

TEST(commit_a_plane_detached_by_its_parents_destruction_writes_nothing) {
  Recorded s;
  auto parent = s.child();
  auto child = parent->createChild();
  auto grandchild = child->createChild();
  s.root.refresh();
  child->putstr(0, 0, "x");
  grandchild->putstr(0, 0, "y");
  parent.reset();
  s.root.refresh();
  s.ops.clear();
  child->move(1, 1);
  child->setElevation(1);
  child->putstr(0, 0, "z");
  grandchild.reset();
  child.reset();
  s.root.refresh();  // (a detached plane left on the written list would be read here)
  CHECK(s.ops.empty());
}

TEST(commit_a_slot_takes_a_picture_from_the_first_refresh_after_it_was_made) {
  Recorded s;
  auto plane = s.child();
  ImageSlot slot(*plane, 0, 0, 2, 4);
  slot.setAllowed(true);
  ImageSlotWriter writer = slot.writer();
  CHECK(writer.open() && !writer.wanted());
  CHECK(slot.allowed() && slot.geometry().width == 4 * 8);  // what was asked for
  s.root.refresh();
  CHECK(writer.wanted());
  CHECK(writer.snapshot()->geometry.width == 4 * 8);
}

TEST(commit_a_node_made_under_a_planes_node_is_the_scenes_as_much_as_the_planes_are) {
  Recorded s;
  auto plane = s.child();
  scene::Transaction tx = static_cast<SurfacePlane &>(*plane).sceneNode().begin();
  const scene::Node own = tx.create(static_cast<SurfacePlane &>(*plane).sceneNode());
  tx.resize(own, {1, 1});
  tx.commit(false);
  plane->putstr(0, 0, "x");
  s.root.refresh();
  CHECK(s.node(own.id()).parent == Recorded::id(plane));
}

TEST(commit_everything_written_between_two_refreshes_is_one_commit) {
  Recorded s;
  auto moved = s.child();
  size_t commits = 0;
  s.root.setSceneLog([&](const scene::Commit &) { commits++; });
  moved->move(2, 3);
  moved->putstr(0, 0, "x");
  auto made = s.root.createChild();
  made->putstr(0, 0, "y");
  ImageSlot slot(*made, 0, 0, 2, 4);
  slot.setAllowed(true);
  auto passing = s.root.createChild();
  passing.reset();
  CHECK(commits == 0);
  s.root.refresh();
  CHECK(commits == 1);
  s.root.refresh();
  CHECK(commits == 1);
}

TEST(commit_a_closed_slot_is_closed_for_its_writer_before_the_refresh) {
  Recorded s;
  auto plane = s.child();
  auto inner = plane->createChild();
  ImageSlot closed(*plane, 0, 0, 2, 4), of_plane(*plane, 0, 4, 2, 4), of_child(*inner, 0, 0, 2, 4);
  ImageSlotWriter a = closed.writer(), b = of_plane.writer(), c = of_child.writer();
  s.root.refresh();
  CHECK(a.open() && b.open() && c.open());
  closed.close();
  CHECK(!a.open() && b.open());
  plane.reset();
  CHECK(!b.open() && !c.open() && !of_child.open());
}

TEST(commit_graphics_are_immutable_content_and_share_picture_placement) {
  Recorded s;
  auto plane = s.child();
  const auto parent = Recorded::id(plane);
  auto make = [&] {
    graphics::Context ctx(16, 32, 2.0);
    ctx.fillStyle = s.styles.window_bg_color;
    ctx.fillRect(0, 0, 8, 16);
    return std::move(ctx).finish();
  };
  auto list = make();
  plane->drawGraphicsAt(-1, 2, list, 7, 0, 1);
  CHECK(s.pictures(parent).empty());
  s.root.refresh();
  auto pictures = s.pictures(parent);
  CHECK(pictures.size() == 1);
  if (pictures.size() != 1) return;
  auto original = pictures.front();
  CHECK(original.content == scene::Content(list));
  CHECK(!original.effects.hit);  // drawing does not create an interactive part
  CHECK(original.position == scene::Position({-1, 2}));
  CHECK(original.size == scene::Size({2, 2}));
  CHECK(original.effects.picture->clip_top == 0 && original.effects.picture->clip_bottom == 1);

  s.ops.clear();
  plane->drawGraphicsAt(-1, 2, make(), 7, 0, 1);
  s.root.refresh();
  CHECK(s.ops.empty());  // equivalent geometry keeps its identity
  plane->erase();
  plane->drawGraphicsAt(0, 3, make(), 7, 0, 1);
  s.root.refresh();
  CHECK(s.node(original.id).content == scene::Content(list));
  CHECK(s.node(original.id).position == scene::Position({0, 3}));

  plane->drawImageAt(0, 3, std::vector<uint32_t>(16 * 32, 0xff00ff00u), 16, 32, 7);
  s.root.refresh();
  CHECK(std::holds_alternative<std::shared_ptr<const Image>>(s.node(original.id).content));
  plane->drawGraphicsAt(0, 3, list, 7);
  s.root.refresh();
  CHECK(s.node(original.id).content == scene::Content(list));
  plane->erase();
  s.root.refresh();
  CHECK(s.pictures(parent).empty());
}

TEST(graphics_recording_captures_paint_and_text_state_in_order) {
  graphics::Context ctx(24, 32, 2.0);
  const Color bg(20, 40, 60), fg(80, 120, 160);
  ctx.fillStyle = bg;
  ctx.fillRect(1, 2, 3, 4);
  auto gradient = ctx.createLinearGradient(0, 0, 0, 16);
  gradient.addColorStop(0.0f, fg);
  gradient.addColorStop(1.0f, graphics::Ink{bg, 0.5f});
  ctx.fillStyle = gradient;
  ctx.fillRect(0, 0, 12, 16);
  // Canvas gradients are values: neither changing the original gradient nor
  // changing state can modify an already recorded operation.
  gradient.addColorStop(0.5f, bg);
  ctx.fillStyle = fg;
  ctx.font.family = "serif";
  ctx.font.size = 8.5f;
  ctx.font.weight = "bold";
  ctx.textAlign = graphics::TextAlign::CENTER;
  ctx.textBaseline = graphics::TextBaseline::MIDDLE;
  std::string label = "label";
  ctx.fillText(label, 2, 9);
  ctx.fillStyle = bg;
  ctx.font.family = "sans-serif";
  ctx.font.size = 10.0f;
  ctx.font.weight = "normal";
  ctx.textAlign = graphics::TextAlign::LEFT;
  ctx.textBaseline = graphics::TextBaseline::ALPHABETIC;
  label.clear();
  ctx.fillText("second", 0, 0);

  const auto list = std::move(ctx).finish();
  CHECK(list && list->width() == 24 && list->height() == 32 && list->scale() == 2.0);
  CHECK(list && list->commands().size() == 4);
  if (!list || list->commands().size() != 4) return;
  const auto & first = std::get<graphics::FillRect>(list->commands()[0]);
  CHECK(first.x == 1 && first.y == 2 && first.width == 3 && first.height == 4);
  CHECK(std::get<graphics::Ink>(first.paint).color == bg);
  const auto & second = std::get<graphics::FillRect>(list->commands()[1]);
  const auto & paint = std::get<graphics::LinearGradient>(second.paint);
  CHECK(paint.y1 == 16 && paint.stops.size() == 2);
  CHECK(paint.stops[0].ink.color == fg && paint.stops[1].ink.alpha == 0.5f);
  const auto & text = std::get<graphics::FillText>(list->commands()[2]);
  CHECK(text.text == "label" && text.x == 2 && text.y == 9);
  CHECK(text.font.family == "serif" && text.font.size == 8.5f && text.font.weight == "bold");
  CHECK(text.baseline == graphics::TextBaseline::MIDDLE && text.align == graphics::TextAlign::CENTER);
  CHECK(std::get<graphics::Ink>(text.paint).color == fg);
  const auto & last = std::get<graphics::FillText>(list->commands()[3]);
  CHECK(last.font.family == "sans-serif" && last.font.size == 10.0f && last.baseline == graphics::TextBaseline::ALPHABETIC);
  CHECK(last.font.weight == "normal" && last.align == graphics::TextAlign::LEFT);
  CHECK(!graphics::Context(0, 32).finish());
  CHECK(!graphics::Context(24, 32, 0.0).finish());
}

TEST(graphics_recording_snapshots_paths_and_strokes) {
  graphics::Context ctx(32, 32, 2.0);
  const Color fill(120, 80, 40), rim(60, 90, 120);
  ctx.fillStyle = fill;
  ctx.beginPath().arc(8, 8, 5, 0, 6.283185307179586).fill();
  ctx.strokeStyle = rim;
  ctx.lineWidth = 2.0f;
  ctx.stroke();
  ctx.fillStyle = graphics::Ink{rim, 0.5f};
  ctx.beginPath().arc(6, 6, 1, 0, 3.141592653589793, true).fill();
  ctx.beginPath().arc(0, 0, -1, 0, 1).fill();
  ctx.lineWidth = 4.0f;
  const auto list = std::move(ctx).finish();
  CHECK(list && list->commands().size() == 3);
  if (!list || list->commands().size() != 3) return;
  const auto & disc = std::get<graphics::DrawPath>(list->commands()[0]);
  const auto & stroke = std::get<graphics::DrawPath>(list->commands()[1]);
  const auto & glint = std::get<graphics::DrawPath>(list->commands()[2]);
  CHECK(disc.path.size() == 1 && std::get<graphics::Arc>(disc.path[0]).radius == 5 && !std::get<graphics::Arc>(disc.path[0]).anticlockwise);
  CHECK(!disc.strokeWidth && std::get<graphics::Ink>(disc.paint).color == fill);
  CHECK(stroke.path == disc.path && stroke.strokeWidth == 2.0f);
  CHECK(std::get<graphics::Ink>(stroke.paint).color == rim);
  CHECK(glint.path.size() == 1 && std::get<graphics::Arc>(glint.path[0]).x == 6 && std::get<graphics::Arc>(glint.path[0]).radius == 1 &&
        std::get<graphics::Arc>(glint.path[0]).anticlockwise);
  CHECK(!glint.strokeWidth && std::get<graphics::Ink>(glint.paint).alpha == 0.5f);
}

TEST(commit_shared_graphics_reuses_recording_and_keeps_distinct_placements) {
  Recorded s;
  auto plane = s.child();
  const auto parent = Recorded::id(plane);
  graphics::Context ctx(8, 16);
  ctx.fillRect(0, 0, 8, 16);
  const auto shared = std::move(ctx).finish();
  plane->drawGraphicsAt(0, 0, shared, 0, 0, 4, "gauge");
  plane->drawGraphicsAt(0, 2, shared, 0, 0, 4, "gauge");
  s.root.refresh();
  const auto pictures = s.pictures(parent);
  CHECK(pictures.size() == 2);
  if (pictures.size() != 2) return;
  for (const auto & pic : pictures) {
    CHECK(pic.content == scene::Content(shared) && !pic.effects.hit);
    CHECK(pic.effects.picture->shared == ImageKey({"gauge", 0}));
  }
  CHECK(pictures[0].effects.picture->key != pictures[1].effects.picture->key);
  s.ops.clear();
  plane->drawGraphicsAt(0, 0, shared, 0, 0, 4, "gauge");
  plane->drawGraphicsAt(0, 2, shared, 0, 0, 4, "gauge");
  s.root.refresh();
  CHECK(s.ops.empty());
  // An ordinary drawing replacing a shared one stops sharing without
  // disturbing the other placement of the recording.
  plane->drawGraphicsAt(0, 0, shared);
  s.root.refresh();
  for (const auto & pic : s.pictures(parent)) {
    CHECK(pic.effects.picture->shared.valid() == (pic.position.col == 2));
  }
}


TEST(graphics_records_lines_and_closed_polygons_in_order) {
  graphics::Context ctx(40, 40);
  ctx.beginPath().moveTo(2, 3).lineTo(17, 4).lineTo(9, 20).closePath().fill();
  ctx.beginPath().moveTo(0, 0).lineTo(40, 40).stroke();
  auto drawing = std::move(ctx).finish();
  CHECK(drawing && drawing->commands().size() == 2);
  if (!drawing || drawing->commands().size() != 2) return;
  const auto & polygon = std::get<graphics::DrawPath>(drawing->commands()[0]);
  const auto & line = std::get<graphics::DrawPath>(drawing->commands()[1]);
  CHECK(polygon.path.size() == 4 && !polygon.strokeWidth);
  CHECK(line.path.size() == 2 && line.strokeWidth == 1.0f);
  if (polygon.path.size() != 4 || line.path.size() != 2) return;
  CHECK(std::holds_alternative<graphics::MoveTo>(polygon.path[0]));
  const auto * segment = std::get_if<graphics::LineTo>(&polygon.path[1]);
  CHECK(segment && segment->x == 17 && segment->y == 4);
  CHECK(std::holds_alternative<graphics::ClosePath>(polygon.path[3]));
  CHECK(std::holds_alternative<graphics::LineTo>(line.path[1]));
}
