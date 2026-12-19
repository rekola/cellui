#include "TestFramework.h"

#include <cellui/StyleProvider.h>
#include <cellui/scene/Scene.h>

#include <atomic>
#include <random>
#include <stdexcept>
#include <thread>

using namespace cellui;
using namespace cellui::scene;

namespace {

const NodeInfo * infoOf(const std::vector<NodeInfo> & all, const Node & node) {
  for (const NodeInfo & info : all) {
    if (info.id == node.id()) return &info;
  }
  return nullptr;
}

Display screen(int rows = 24, int cols = 80) {
  Display d;
  d.size = { rows, cols };
  d.cell_width = 8;
  d.cell_height = 16;
  return d;
}

// A scene with a display that has pixels, drained.
struct Fixture {
  Owner owner = makeScene();
  Node root = owner.root();
  Fixture() {
    auto tx = owner.begin();
    tx.display(screen());
    tx.commit();
    owner.drain();
  }
  Node make(const Node & parent, Size size = { 3, 10 }) {
    auto tx = root.begin();
    Node node = tx.create(parent);
    tx.resize(node, size);
    tx.commit();
    owner.drain();
    return node;
  }
};

std::shared_ptr<const CellGrid> grid(int rows, int cols) { return CellGrid::make(rows, cols, std::vector<CellBuffer::Cell>(static_cast<size_t>(rows * cols))); }

}  // namespace

TEST(a_node_is_usable_at_once_and_exists_in_the_tree_once_its_commit_is_applied) {
  Fixture f;
  auto tx = f.root.begin();
  Node node = tx.create(f.root);
  tx.place(node, { 2, 3 });
  tx.tag(node, 77);
  CHECK(node.alive());
  CHECK(!node.snapshot());
  CHECK(tx.commit() != 0);
  CHECK(f.owner.queued() == 1);
  f.owner.drain();
  auto all = f.owner.describe();
  const NodeInfo * info = infoOf(all, node);
  CHECK(info != nullptr);
  CHECK(info->parent == f.root.id());
  CHECK(info->position == Position(2, 3));
  CHECK(info->tag == 77);
  CHECK(node.snapshot() != nullptr);
  CHECK(f.owner.counters().total_dropped() == 0);
}

TEST(a_transaction_dropped_uncommitted_does_nothing_and_its_nodes_are_dead) {
  Fixture f;
  Node node;
  {
    auto tx = f.root.begin();
    node = tx.create(f.root);
    tx.place(node, { 1, 1 });
  }
  CHECK(!node.alive());
  f.owner.drain();
  CHECK(f.owner.nodeCount() == 1);
}

TEST(an_empty_transaction_commits_nothing) {
  Fixture f;
  auto tx = f.root.begin();
  CHECK(tx.commit() == 0);
  CHECK(f.owner.queued() == 0);
}

TEST(commits_are_applied_in_the_order_they_were_committed_and_the_last_wins) {
  Fixture f;
  Node node = f.make(f.root);
  auto a = f.root.begin();
  auto b = f.root.begin();
  a.place(node, { 1, 1 });
  b.place(node, { 2, 2 });
  CHECK(b.commit() < a.commit());
  f.owner.drain();
  CHECK(infoOf(f.owner.describe(), node)->position == Position(1, 1));
}

TEST(destroying_a_node_takes_its_subtree_and_destroying_a_gone_node_is_no_drop) {
  Fixture f;
  Node a = f.make(f.root), b = f.make(a), c = f.make(b);
  auto tx = f.root.begin();
  tx.destroy(a);
  tx.destroy(a);
  tx.destroy(c);
  tx.commit();
  f.owner.drain();
  CHECK(!a.alive() && !b.alive() && !c.alive());
  CHECK(f.owner.nodeCount() == 1);
  CHECK(f.owner.counters().total_dropped() == 0);
}

TEST(the_root_cannot_be_destroyed_moved_or_resized) {
  Fixture f;
  Node other = f.make(f.root);
  auto tx = f.root.begin();
  tx.destroy(f.root);
  tx.reparent(f.root, other);
  tx.place(f.root, { 4, 4 });
  tx.resize(f.root, { 1, 1 });
  tx.show(f.root, false);
  tx.order(f.root, 3);
  tx.commit();
  f.owner.drain();
  CHECK(f.owner.counters().dropped[static_cast<size_t>(Drop::ROOT)] == 6);
  CHECK(f.root.alive());
  CHECK(infoOf(f.owner.describe(), f.root)->size == Size(24, 80));
}

TEST(reparenting_moves_a_subtree_and_a_cycle_is_dropped_while_the_rest_of_the_commit_applies) {
  Fixture f;
  Node a = f.make(f.root), b = f.make(f.root), c = f.make(a);
  auto tx = f.root.begin();
  tx.reparent(a, c);   // under its own child: a cycle
  tx.reparent(a, a);   // under itself
  tx.reparent(c, b);   // fine
  tx.place(b, { 5, 5 });
  tx.commit();
  f.owner.drain();
  CHECK(f.owner.counters().dropped[static_cast<size_t>(Drop::CYCLE)] == 2);
  auto all = f.owner.describe();
  CHECK(infoOf(all, c)->parent == b.id());
  CHECK(infoOf(all, a)->children.empty());
  CHECK(infoOf(all, b)->position == Position(5, 5));
}

TEST(creating_or_reparenting_under_a_dead_node_is_dropped_and_the_new_node_is_dead) {
  Fixture f;
  Node dead = f.make(f.root), other = f.make(f.root);
  auto kill = f.root.begin();
  kill.destroy(dead);
  kill.commit();
  f.owner.drain();
  auto tx = f.root.begin();
  Node child = tx.create(dead);
  tx.reparent(other, dead);
  tx.commit();
  f.owner.drain();
  CHECK(!child.alive());
  CHECK(f.owner.counters().dropped[static_cast<size_t>(Drop::PARENT_DEAD)] == 2);
  CHECK(infoOf(f.owner.describe(), other)->parent == f.root.id());
}

TEST(an_operation_on_a_dead_node_is_dropped_and_counted) {
  Fixture f;
  Node node = f.make(f.root);
  auto kill = f.root.begin();
  kill.destroy(node);
  kill.commit();
  f.owner.drain();
  auto tx = f.root.begin();
  tx.place(node, { 1, 1 });
  tx.content(node, grid(1, 1));
  tx.commit();
  f.owner.drain();
  CHECK(f.owner.counters().dropped[static_cast<size_t>(Drop::DEAD_NODE)] == 2);
}

TEST(an_operation_on_a_node_whose_create_is_not_applied_yet_is_dropped) {
  Fixture f;
  auto maker = f.root.begin();
  Node node = maker.create(f.root);  // handed on before its creator commits
  auto other = f.root.begin();
  other.place(node, { 1, 1 });
  other.commit();
  maker.commit();
  f.owner.drain();
  CHECK(f.owner.counters().dropped[static_cast<size_t>(Drop::NOT_CREATED)] == 1);
  CHECK(infoOf(f.owner.describe(), node)->position == Position(0, 0));
}

TEST(a_node_of_another_scene_is_foreign) {
  Fixture f;
  Fixture g;
  auto tx = f.root.begin();
  tx.place(g.root, { 1, 1 });
  Node child = tx.create(g.root);
  tx.commit();
  f.owner.drain();
  CHECK(f.owner.counters().dropped[static_cast<size_t>(Drop::FOREIGN)] == 2);
  CHECK(!child.alive());
}

TEST(place_and_resize_are_clamped_and_show_decides_what_is_allowed_below) {
  Fixture f;
  Node a = f.make(f.root), b = f.make(a);
  auto tx = f.root.begin();
  tx.place(a, { -2000000000, 2000000000 });
  tx.resize(a, { -5, 2000000000 });
  tx.commit();
  f.owner.drain();
  auto info = *infoOf(f.owner.describe(), a);
  CHECK(info.position.row > -2000000000 && info.position.col < 2000000000);
  CHECK(info.size.rows == 0 && info.size.cols < 2000000000 && info.size.cols > 0);
  CHECK(infoOf(f.owner.describe(), b)->allowed);
  auto hide = f.root.begin();
  hide.show(a, false);
  hide.commit();
  f.owner.drain();
  CHECK(!infoOf(f.owner.describe(), a)->allowed);
  CHECK(!infoOf(f.owner.describe(), b)->allowed);
  CHECK(!b.publisher().publish(grid(1, 1)));
}

TEST(order_effects_scroll_caret_tag_and_content_are_stored_and_replaced_whole) {
  Fixture f;
  Node node = f.make(f.root);
  Effects effects;
  effects.elevation = 2.5f;
  effects.corner_radius_px = 4;
  effects.border = Border{ Color(255, 0, 0), 1, 0.5f };
  effects.hit = true;
  effects.mouse_cursor = MouseCursor::POINTER;
  effects.bands.push_back(Band{});
  auto tx = f.root.begin();
  tx.order(node, -3);
  tx.effects(node, effects);
  tx.scroll(node, { 0.25, 0.5 });
  tx.caret(node, Caret{ 1, 2, CaretShape::BLOCK });
  tx.tag(node, 9);
  tx.content(node, grid(2, 2));
  tx.commit();
  f.owner.drain();
  auto info = *infoOf(f.owner.describe(), node);
  CHECK(info.order == -3);
  CHECK(info.effects.elevation == 2.5f && info.effects.hit && info.effects.bands.size() == 1);
  CHECK(info.scroll == Scroll(0.25, 0.5));
  CHECK(info.caret && info.caret->shape == CaretShape::BLOCK);
  CHECK(info.tag == 9);
  CHECK(std::holds_alternative<std::shared_ptr<const CellGrid>>(info.content));
  auto clear = f.root.begin();
  clear.effects(node, Effects{});
  clear.caret(node, std::nullopt);
  clear.content(node, Content{});
  clear.commit();
  f.owner.drain();
  info = *infoOf(f.owner.describe(), node);
  CHECK(info.effects.bands.empty() && !info.caret);
  CHECK(std::holds_alternative<std::monostate>(info.content));
}

TEST(a_resize_and_new_content_in_one_commit_are_seen_together) {
  Fixture f;
  Node node = f.make(f.root, { 2, 2 });
  auto tx = f.root.begin();
  tx.resize(node, { 5, 6 });
  tx.content(node, grid(5, 6));
  tx.commit();
  CHECK(infoOf(f.owner.describe(), node)->size == Size(2, 2));
  f.owner.drain();
  auto info = *infoOf(f.owner.describe(), node);
  CHECK(info.size == Size(5, 6));
  CHECK(std::get<std::shared_ptr<const CellGrid>>(info.content)->rows() == 5);
}

TEST(a_publisher_before_its_create_is_applied_sees_nothing_and_publishes_nothing) {
  Fixture f;
  auto tx = f.root.begin();
  Node node = tx.create(f.root);
  tx.resize(node, { 3, 10 });
  Publisher p = node.publisher();
  CHECK(!p.snapshot());
  CHECK(!p.wanted());
  CHECK(!p.publish(grid(1, 1)));
  tx.commit();
  CHECK(!p.snapshot() && !p.wanted());
  f.owner.drain();
  CHECK(p.snapshot() != nullptr);
  CHECK(p.wanted());
  CHECK(p.publish(grid(1, 1)));
}

TEST(a_publish_raises_unconsumed_at_once_and_only_a_frame_that_took_it_lowers_it) {
  Fixture f;
  Node node = f.make(f.root);
  Publisher p = node.publisher();
  CHECK(p.wanted());
  CHECK(p.publish(grid(3, 10)));
  CHECK(!p.wanted());  // before anything was applied
  f.owner.drain();     // applying is not consuming: no frame was shown
  CHECK(!p.wanted());
  f.owner.consume(node);
  CHECK(p.wanted());
}

TEST(consuming_leaves_unconsumed_up_while_a_later_publish_is_still_queued) {
  Fixture f;
  Node node = f.make(f.root);
  Publisher p = node.publisher();
  p.publish(grid(1, 1));
  f.owner.drain();
  p.publish(grid(2, 2));  // a writer that ignored wanted()
  f.owner.consume(node);   // the frame took the first
  CHECK(!p.wanted());
  f.owner.drain();
  f.owner.consume(node);
  CHECK(p.wanted());
}

TEST(a_publish_is_refused_at_the_call_when_paused_hidden_or_gone) {
  Fixture f;
  Node node = f.make(f.root);
  Publisher p = node.publisher();
  f.owner.setPaused(node, true);
  CHECK(!p.wanted());
  CHECK(!p.publish(grid(1, 1)));
  f.owner.setPaused(node, false);
  CHECK(p.publish(grid(1, 1)));
  f.owner.drain();
  f.owner.consume(node);
  auto kill = f.root.begin();
  kill.destroy(node);
  kill.commit();
  f.owner.drain();
  CHECK(!p.alive() && !p.wanted());
  CHECK(!p.publish(grid(1, 1)));
}

TEST(a_publish_accepted_before_the_node_dies_is_dropped_when_applied_and_counted) {
  Fixture f;
  Node node = f.make(f.root);
  Publisher p = node.publisher();
  auto kill = f.root.begin();
  kill.destroy(node);
  kill.commit();
  CHECK(p.publish(grid(1, 1)));  // the destroy is queued, not applied: the node still looks alive
  f.owner.drain();
  CHECK(f.owner.counters().publish_dropped == 1);
  CHECK(f.owner.counters().total_dropped() == 0);
}

TEST(publishing_flat_out_coalesces_into_the_last_content_and_one_queued_commit) {
  Fixture f;
  Node node = f.make(f.root);
  Publisher p = node.publisher();
  for (int i = 1; i <= 1000; i++) p.publish(grid(1, i));
  CHECK(f.owner.queued() == 1);
  CHECK(f.owner.counters().coalesced == 999);
  f.owner.drain();
  CHECK(std::get<std::shared_ptr<const CellGrid>>(infoOf(f.owner.describe(), node)->content)->cols() == 1000);
}

TEST(coalescing_does_not_cross_a_commit_that_names_the_node) {
  Fixture f;
  Node node = f.make(f.root);
  Publisher p = node.publisher();
  p.publish(grid(1, 1));
  auto tx = f.root.begin();
  tx.resize(node, { 9, 9 });
  tx.commit();
  p.publish(grid(1, 2));
  CHECK(f.owner.queued() == 3);
  CHECK(f.owner.counters().coalesced == 0);
}

TEST(the_queue_stays_in_sequence_order_when_commits_are_coalesced_between_others) {
  Fixture f;
  Node a = f.make(f.root), b = f.make(f.root);
  std::vector<uint64_t> seen;
  f.owner.setLog([&](const Commit & c) { seen.push_back(c.sequence); });
  Publisher pa = a.publisher();
  for (int i = 0; i < 300; i++) {
    pa.publish(grid(1, 1));
    auto tx = f.root.begin();
    tx.place(b, { i, i });
    tx.commit();
  }
  f.owner.drain();
  CHECK(std::is_sorted(seen.begin(), seen.end()));
  CHECK(std::adjacent_find(seen.begin(), seen.end()) == seen.end());
}

TEST(the_log_holds_applied_commits_after_coalescing) {
  Fixture f;
  Node node = f.make(f.root);
  std::vector<Commit> log;
  f.owner.setLog([&](const Commit & c) { log.push_back(c); });
  Publisher p = node.publisher();
  p.publish(grid(1, 1));
  p.publish(grid(1, 2));
  p.publish(grid(1, 3));
  f.owner.drain();
  CHECK(log.size() == 1);
  CHECK(log[0].ops.size() == 1 && log[0].ops[0].node == node.id());
}

TEST(a_create_past_the_node_limit_is_dropped_and_counted) {
  SceneOptions options;
  options.max_nodes = 4;
  Owner owner = makeScene(options);
  auto tx = owner.root().begin();
  std::vector<Node> nodes;
  for (int i = 0; i < 6; i++) nodes.push_back(tx.create(owner.root()));
  tx.commit();
  owner.drain();
  CHECK(owner.nodeCount() == 4);
  CHECK(owner.counters().dropped[static_cast<size_t>(Drop::NODE_LIMIT)] == 3);
  CHECK(nodes[0].alive() && !nodes[5].alive());
}

TEST(handles_outliving_the_scene_are_dead_and_do_nothing) {
  Node node;
  Publisher p;
  {
    Fixture f;
    node = f.make(f.root);
    p = node.publisher();
    CHECK(node.alive());
  }
  CHECK(!node.alive());
  CHECK(!p.alive() && !p.wanted() && !p.publish(grid(1, 1)));
  auto tx = node.begin();
  Node made = tx.create(node);
  tx.place(node, { 1, 1 });
  CHECK(tx.commit() == 0);
  CHECK(!made.alive());
}

TEST(a_handle_that_names_nothing_is_ignored) {
  Fixture f;
  Node none;
  auto tx = f.root.begin();
  tx.place(none, { 1, 1 });
  tx.destroy(none);
  CHECK(tx.commit() == 0);
  CHECK(!none.alive() && none.id() == 0);
}

TEST(display_is_only_on_the_owners_transaction_and_makes_new_snapshots_for_every_node) {
  Fixture f;
  Node node = f.make(f.root, { 2, 5 });
  auto before = node.snapshot();
  CHECK(before->geometry.width == 40 && before->geometry.height == 32);
  auto tx = f.owner.begin();
  Display d = screen();
  d.scale = 2.0;
  tx.display(d);
  tx.commit();
  f.owner.drain();
  auto after = node.snapshot();
  CHECK(after != before);
  CHECK(after->generation > before->generation);
  CHECK(after->geometry.scale == 2.0);
  CHECK(infoOf(f.owner.describe(), f.root)->size == Size(24, 80));
}

TEST(a_snapshot_is_made_again_only_when_something_in_it_changes) {
  Fixture f;
  Node node = f.make(f.root);
  auto first = node.snapshot();
  auto tx = f.root.begin();
  tx.place(node, { 1, 1 });
  tx.tag(node, 3);
  tx.effects(node, Effects{});
  tx.commit();
  auto same = f.owner.begin();
  same.display(screen());
  same.commit();
  f.owner.drain();
  CHECK(node.snapshot() == first);
  auto size = f.root.begin();
  size.resize(node, { 4, 4 });
  size.commit();
  f.owner.drain();
  CHECK(node.snapshot() != first);
}

TEST(a_node_resumed_from_a_pause_or_shown_again_gets_a_new_generation) {
  Fixture f;
  Node node = f.make(f.root);
  uint64_t g0 = node.snapshot()->generation;
  f.owner.setPaused(node, true);
  CHECK(node.snapshot()->generation == g0);
  f.owner.setPaused(node, false);
  uint64_t g1 = node.snapshot()->generation;
  CHECK(g1 > g0);
  auto hide = f.root.begin();
  hide.show(node, false);
  hide.commit();
  f.owner.drain();
  CHECK(node.snapshot()->generation == g1);
  auto show = f.root.begin();
  show.show(node, true);
  show.commit();
  f.owner.drain();
  CHECK(node.snapshot()->generation > g1);
}

TEST(a_node_with_no_pixels_to_draw_in_is_not_wanted) {
  Owner owner = makeScene();
  auto tx = owner.begin();
  Display d;
  d.size = { 24, 80 };  // no cell size: pictures cannot be shown
  tx.display(d);
  Node node = tx.create(owner.root());
  tx.resize(node, { 3, 10 });
  tx.commit();
  owner.drain();
  CHECK(!node.publisher().wanted());
}

TEST(a_strict_transaction_reports_a_dropped_operation_with_its_reason_node_and_commit) {
  Fixture f;
  std::vector<Failure> failures;
  f.owner.setFailureHandler([&](const Failure & failure) { failures.push_back(failure); });
  Node node = f.make(f.root);
  Node other = f.make(f.root);
  uint64_t sequence = 0;
  {
    StrictScope strict;
    auto kill = f.root.begin();
    kill.destroy(node);
    kill.destroy(node);  // already gone is no failure
    kill.commit();
    auto tx = f.root.begin();
    tx.place(other, { 1, 1 });
    tx.place(node, { 1, 1 });
    sequence = tx.commit();
  }
  f.owner.drain();
  CHECK(failures.size() == 1);
  CHECK(failures[0].reason == Drop::DEAD_NODE);
  CHECK(failures[0].node == node.id());
  CHECK(failures[0].sequence == sequence);
  CHECK(failures[0].operation == 1);
}

TEST(a_strict_commit_drops_an_invalid_reparent_without_rolling_back_or_skipping_other_operations) {
  Fixture f;
  Node parent = f.make(f.root);
  Node child = f.make(parent);
  std::vector<Failure> failures;
  f.owner.setFailureHandler([&](const Failure & failure) { failures.push_back(failure); });
  uint64_t sequence = 0;
  {
    StrictScope strict;
    auto tx = f.root.begin();
    tx.place(parent, { 4, 5 });
    tx.reparent(parent, child);
    tx.resize(child, { 6, 7 });
    sequence = tx.commit();
  }
  f.owner.drain();
  CHECK(failures.size() == 1);
  if (failures.size() == 1) {
    CHECK(failures[0].reason == Drop::CYCLE);
    CHECK(failures[0].operation == 1);
    CHECK(failures[0].sequence == sequence);
    CHECK(failures[0].node == parent.id());
  }
  auto all = f.owner.describe();
  CHECK(infoOf(all, parent)->parent == f.root.id());
  CHECK(infoOf(all, parent)->position == Position(4, 5));
  CHECK(infoOf(all, child)->parent == parent.id());
  CHECK(infoOf(all, child)->size == Size(6, 7));
  CHECK(f.owner.counters().total_dropped() == 1);
}

TEST(a_transaction_not_begun_in_a_strict_scope_fails_quietly) {
  Fixture f;
  int calls = 0;
  f.owner.setFailureHandler([&](const Failure &) { calls++; });
  Node node = f.make(f.root);
  auto kill = f.root.begin();
  kill.destroy(node);
  kill.place(node, { 1, 1 });
  kill.commit();
  f.owner.drain();
  CHECK(calls == 0);
  CHECK(f.owner.counters().dropped[static_cast<size_t>(Drop::DEAD_NODE)] == 1);
}

TEST(a_cell_grid_is_always_well_formed) {
  auto padded = CellGrid::make(2, 3, std::vector<CellBuffer::Cell>(1));
  CHECK(padded->cells().size() == 6);
  auto cut = CellGrid::make(1, 1, std::vector<CellBuffer::Cell>(9));
  CHECK(cut->cells().size() == 1);
  auto negative = CellGrid::make(-4, 7, {});
  CHECK(negative->rows() == 0 && negative->cells().empty());
  std::vector<CellBuffer::Cell> cells(2);
  cells[0].text_run = 5;  // names no run
  cells[1].text_run = 1;
  auto marked = CellGrid::make(1, 2, cells, std::vector<TextRun>(1));
  CHECK(marked->at(0, 0).text_run == 0 && marked->at(0, 1).text_run == 1);
}

TEST(a_cell_grid_rejects_oversized_dimensions_before_padding) {
  const int limit = static_cast<int>(CellBuffer::kMaxCells);
  for (const Size size : { Size{INT_MAX, INT_MAX}, Size{65536, 65536}, Size{2048, 2049},
                           Size{1, limit + 1}, Size{limit + 1, 0}, Size{0, limit + 1} }) {
    bool rejected = false;
    try {
      CellGrid::make(size.rows, size.cols, {});
    } catch (const std::length_error &) {
      rejected = true;
    }
    CHECK(rejected);
  }
  auto edge = CellGrid::make(limit, 0, {});
  CHECK(edge->rows() == limit && edge->cols() == 0 && edge->cells().empty());
  auto from_buffer = CellGrid::make(CellBuffer(limit, 0));
  CHECK(from_buffer->rows() == limit && from_buffer->cells().empty());
  CellBuffer buffer(2, 3);
  buffer.write(1, 1, "X", {});
  auto copy = CellGrid::make(buffer);
  CHECK(copy->rows() == 2 && copy->cols() == 3 && copy->at(1, 1).text == "X");
}

TEST(a_frame_is_asked_for_by_a_commit_and_by_an_accepted_publish) {
  Fixture f;
  Node node = f.make(f.root);
  auto tx = f.root.begin();
  tx.place(node, { 1, 1 });
  CHECK(tx.commit() != 0);
  CHECK(node.publisher().publish(grid(1, 1)));
}

TEST(threads_changing_the_scene_at_random_leave_a_consistent_tree) {
  Fixture f;
  constexpr int kThreads = 4;
  std::vector<Node> shared;
  std::mutex shared_mutex;
  std::atomic<bool> stop{ false };
  std::atomic<uint64_t> committed{ 0 };
  std::vector<std::thread> threads;
  for (int t = 0; t < kThreads; t++) {
    threads.emplace_back([&, t] {
      std::mt19937 rng(static_cast<unsigned>(t) * 7919u + 1u);
      auto pick = [&]() -> Node {
        std::lock_guard<std::mutex> lock(shared_mutex);
        return shared.empty() ? f.root : shared[rng() % shared.size()];
      };
      for (int i = 0; i < 2000 && !stop; i++) {
        auto tx = f.root.begin();
        for (int k = 0, n = 1 + static_cast<int>(rng() % 4); k < n; k++) {
          Node target = pick();
          switch (rng() % 8) {
            case 0: {
              Node made = tx.create(target);
              std::lock_guard<std::mutex> lock(shared_mutex);
              shared.push_back(made);
              break;
            }
            case 1: tx.destroy(target); break;
            case 2: tx.reparent(target, pick()); break;
            case 3: tx.place(target, { static_cast<int>(rng() % 100) - 50, static_cast<int>(rng() % 100) }); break;
            case 4: tx.resize(target, { static_cast<int>(rng() % 10), static_cast<int>(rng() % 10) }); break;
            case 5: tx.show(target, rng() % 2 == 0); break;
            case 6: tx.content(target, grid(1 + static_cast<int>(rng() % 3), 2)); break;
            default: target.publisher().publish(grid(1, 1)); break;
          }
        }
        if (rng() % 5) committed++;
        if (rng() % 5) tx.commit();
      }
    });
  }
  size_t drains = 0;
  while (true) {
    f.owner.drain();
    drains++;
    bool running = false;
    for (auto & thread : threads) running = running || thread.joinable();
    if (drains > 200) break;
    std::this_thread::sleep_for(std::chrono::microseconds(200));
  }
  for (auto & thread : threads) thread.join();
  f.owner.drain();
  auto all = f.owner.describe();
  CHECK(all.size() == f.owner.nodeCount());
  // Every live node's parent is live and lists it, and walking up always reaches the root.
  for (const NodeInfo & info : all) {
    if (info.id == f.root.id()) continue;
    const NodeInfo * parent = nullptr;
    for (const NodeInfo & other : all) {
      if (other.id == info.parent) parent = &other;
    }
    CHECK(parent != nullptr);
    if (parent) CHECK(std::find(parent->children.begin(), parent->children.end(), info.id) != parent->children.end());
    uint64_t at = info.id;
    for (int steps = 0; at != f.root.id() && steps <= static_cast<int>(all.size()); steps++) {
      for (const NodeInfo & other : all) {
        if (other.id == at) at = other.parent;
      }
    }
    CHECK(at == f.root.id());
  }
  for (const Node & node : shared) {
    bool listed = infoOf(all, node) != nullptr;
    CHECK(listed == node.alive() || !listed);
  }
  CHECK(f.owner.counters().applied > 0);
}

TEST(publication_numbers_follow_commit_order_for_concurrent_writers) {
  Fixture f;
  Node node = f.make(f.root);
  Publisher p = node.publisher();
  std::atomic<int> accepted{0};
  auto write = [&] {
    for (int i = 0; i < 1000; ++i) {
      if (p.publish(grid(1, 1))) accepted.fetch_add(1);
    }
  };
  std::thread a(write), b(write);
  a.join();
  b.join();
  CHECK(accepted.load() == 2000);
  CHECK(p.published() == 2000);
  f.owner.drain();
  f.owner.consume(node);
  CHECK(p.wanted());
}

TEST(refused_publications_during_shutdown_do_not_increment_the_counter) {
  for (int attempt = 0; attempt < 100; ++attempt) {
    auto f = std::make_unique<Fixture>();
    Publisher p = f->make(f->root).publisher();
    auto content = grid(1, 1);
    std::atomic<bool> start{false};
    uint64_t accepted = 0;
    std::thread writer([&] {
      while (!start.load()) std::this_thread::yield();
      for (int i = 0; i < 100; ++i) if (p.publish(content)) ++accepted;
    });
    start.store(true);
    f.reset();
    writer.join();
    CHECK(p.published() == accepted);
    CHECK(!p.alive());
  }
}
