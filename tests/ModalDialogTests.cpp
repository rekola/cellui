#include "TestFramework.h"

#include <cellui/SurfacePlane.h>
#include <cellui/ChoiceModal.h>
#include <cellui/InfoModal.h>
#include <cellui/InputDispatcher.h>
#include <cellui/PopupMenu.h>
#include <cellui/PlatformEventLoop.h>

using namespace cellui;

namespace {

Input key(int id) { return Input(id, 0, 0, false, false, false, false, Input::Kind::PRESS); }

// A widget tree under a screen, and a loop that turns without waiting; `script`
// feeds the dialog one input a turn.
struct Fixture {
  StyleProvider styles;
  CellBuffer buffer{12, 40};
  SurfacePlane screen{buffer, styles};
  Widget root;
  InputDispatcher dispatcher{root};
  PlatformEventLoop loop;
  int turn = 0;
  int widget_keys = 0;
  Connection widget_connection;
  std::vector<Input> script;
  Connection frame;

  Fixture() {
    styles.reduced_motion = true;  // what a dialog shows, not how it gets there
    loop.setBefore([] { return 0; });
    // A key the widgets would get if a dialog did not take it.
    widget_connection = root.on<KeyDown>([this](const KeyDown &, EventContext &) {
      widget_keys++;
      return Handled::no;
    });
    frame = loop.onFrame([this] {
      if (turn < static_cast<int>(script.size())) dispatcher.offer(script[static_cast<size_t>(turn++)]);
      else loop.quit();
    });
  }
};

}  // namespace

TEST(choicemodal_exec_returns_the_chosen_index) {
  Fixture f;
  f.script = { key(Key::Down), key(Key::Enter) };
  ChoiceModal dialog(f.root, f.screen, f.loop, "Pick", { "alpha", "beta", "gamma" }, 0);
  CHECK(dialog.showModal() == 1);
  CHECK(f.root.activeModal() == nullptr);
}

TEST(choicemodal_escape_returns_closed) {
  Fixture f;
  f.script = { key(Key::Escape) };
  ChoiceModal dialog(f.root, f.screen, f.loop, "Pick", { "alpha", "beta" }, 0);
  CHECK(dialog.showModal() == ModalDialog::kClosed);
}

TEST(modaldialog_has_every_key_while_up_and_its_scrim_goes_with_it) {
  Fixture f;
  bool scrim_while_up = false;
  f.script = { key('x'), key('y') };
  auto spy = f.loop.onFrame([&] {
    f.screen.refresh();
    for (auto & plane : f.screen.describe().children)
      if (plane.name == "scrim") scrim_while_up = true;
  });
  ChoiceModal dialog(f.root, f.screen, f.loop, "Pick", { "alpha" }, 0);
  CHECK(dialog.showModal() == ModalDialog::kClosed); // the loop was quit under it
  CHECK(f.widget_keys == 0);
  CHECK(scrim_while_up || !f.styles.theme.modal_backdrop.active());
  f.screen.refresh();
  for (auto & plane : f.screen.describe().children) CHECK(plane.name != "scrim");
}

TEST(infomodal_closes_on_escape_and_ignores_releases) {
  Fixture f;
  f.script = { Input(Key::Enter, 0, 0, false, false, false, false, Input::Kind::RELEASE), key(Key::Escape) };
  InfoModal dialog(f.root, f.screen, f.loop, "About", "text");
  CHECK(dialog.wantsNativeSelection());
  CHECK(dialog.showModal() == 0);
  CHECK(f.turn == 2);
}

namespace {
// A dialog that says how big the screen was each time it was laid out.
class SizeDialog : public ModalDialog {
 public:
  using ModalDialog::ModalDialog;
  std::vector<std::pair<int, int>> sizes;

 protected:
  void layout(Plane &, int rows, int cols) override { sizes.push_back({rows, cols}); }
  void close() override {}
};
}  // namespace

TEST(modaldialog_is_laid_out_again_when_the_screen_changes_size) {
  Fixture f;
  SizeDialog dialog(f.root, f.screen, f.loop);
  bool resized = false;
  // On the turn after it opens the screen grows, as Application does it: the plane first, then the event.
  auto grow = f.loop.onFrame([&] {
    if (resized || f.turn == 0) return;
    resized = true;
    f.buffer = CellBuffer(20, 60);
    f.screen.resize(20, 60);
    f.root.postToRoot(Resize{20, 60});
  });
  f.script = { key('x'), key('y') };
  dialog.showModal();
  CHECK(resized);
  CHECK(dialog.sizes.size() >= 2);
  CHECK((dialog.sizes.front() == std::pair<int, int>{12, 40}));
  CHECK((dialog.sizes.back() == std::pair<int, int>{20, 60}));
}

TEST(modaldialog_relayouts_when_motion_preference_changes) {
  Fixture f;
  SizeDialog dialog(f.root, f.screen, f.loop);
  bool changed = false;
  auto change = f.loop.onFrame([&] {
    if (changed) return;
    changed = true;
    const auto layouts = dialog.sizes.size();
    f.styles.reduced_motion = true;
    f.root.broadcast(StylesChanged{});
    CHECK(dialog.sizes.size() == layouts + 1);
  });
  f.script = {key('x'), key('y')};
  dialog.showModal();
  CHECK(changed);
}

namespace {
Input mouse(int row, int col, Input::Kind kind) { return Input(Key::Button1, row, col, false, false, false, false, kind); }
// Where the menu's first line is on the screen, in cells ({-1, -1} for none).
std::pair<int, int> find(const std::string & text, const std::string & needle) {
  int row = 0, col = 0;
  for (size_t i = 0; i < text.size(); i++) {
    if (text.compare(i, needle.size(), needle) == 0) return {row, col};
    if (text[i] == '\n') row++, col = 0;
    else if ((static_cast<unsigned char>(text[i]) & 0xC0) != 0x80) col++;
  }
  return {-1, -1};
}
}  // namespace

TEST(popupmenu_skips_separators_and_disabled_items_wraps_and_returns_the_chosen_index) {
  Fixture f;
  f.script = { key(Key::Down), key(Key::Enter) };
  PopupMenu menu(f.root, f.screen, f.loop, std::vector<PopupMenu::Item>{{"one"}, {"", true}, {"two", false, false}, {"three"}});
  CHECK(menu.selected() == 0);
  CHECK(menu.showModal() == 3);  // the separator and the disabled item are passed over
  Fixture g;
  g.script = { key(Key::Up), key(Key::Enter) };
  PopupMenu wrapping(g.root, g.screen, g.loop, std::vector<std::string>{"a", "b", "c"});
  CHECK(wrapping.showModal() == 2);  // Up from the first goes round to the last
  Fixture h;
  h.script = { key(Key::Escape) };
  PopupMenu closed(h.root, h.screen, h.loop, std::vector<std::string>{"a"});
  CHECK(closed.showModal() == ModalDialog::kClosed);
}

TEST(popupmenu_opens_under_its_anchor_with_no_scrim_and_the_page_behind_is_not_dimmed) {
  Fixture f;
  bool scrim = false;
  std::string shown;
  f.script = { key('x'), key(Key::Escape) };
  auto spy = f.loop.onFrame([&] {
    f.screen.refresh();
    for (auto & plane : f.screen.describe().children)
      if (plane.name == "scrim") scrim = true;
    if (shown.empty()) shown = f.buffer.toPlainText();
  });
  PopupMenu menu(f.root, f.screen, f.loop, std::vector<std::string>{"Show info", "Buy"});
  menu.setAnchor(2, 30);
  CHECK(menu.showModal() == ModalDialog::kClosed);
  CHECK(!scrim);
  const auto [row, col] = find(shown, "Show info");
  CHECK(row == 3);  // the row under the anchor
  CHECK(col >= 2 && col + 9 <= 31);  // its right edge on the anchor's column, not past it
  CHECK(find(shown, "Buy").first == 4);
}

TEST(popupmenu_a_click_on_an_item_chooses_it_the_pointer_highlights_and_a_click_away_closes_without_passing_it_on) {
  Fixture f;
  // The menu at the top left: its items are on rows 0 and 1.
  f.script = { mouse(1, 1, Input::Kind::PRESS), mouse(1, 1, Input::Kind::RELEASE) };
  PopupMenu menu(f.root, f.screen, f.loop, std::vector<std::string>{"alpha", "beta"});
  CHECK(menu.showModal() == 1);
  Fixture g;
  g.script = { mouse(8, 20, Input::Kind::PRESS) };
  PopupMenu away(g.root, g.screen, g.loop, std::vector<std::string>{"alpha", "beta"});
  CHECK(away.showModal() == ModalDialog::kClosed && g.widget_keys == 0);
}

namespace {

// What the first frame of a popup menu shows: the backdrop layers it set aside and whether the
// unselected row's cell is see-through.
struct PopupFrame {
  size_t layers = 0;
  bool unselected_see_through = false, selected_see_through = false;
};

PopupFrame popupFrame(bool frosted) {
  Fixture f;
  f.screen.setFrostedPopups(frosted);
  f.script = { key('x'), key(Key::Escape) };
  PopupFrame seen;
  bool done = false;
  auto spy = f.loop.onFrame([&] {
    f.screen.refresh();
    if (done) return;
    done = true;
    seen.layers = f.screen.takeBackdropLayers().size();
    seen.selected_see_through = f.buffer.at(0, 3).see_through;
    seen.unselected_see_through = f.buffer.at(1, 3).see_through;
  });
  PopupMenu menu(f.root, f.screen, f.loop, std::vector<std::string>{"alpha", "beta"});
  menu.showModal();
  return seen;
}

}  // namespace

TEST(popupmenu_is_glass_where_the_display_blurs_pixels_and_opaque_elsewhere) {
  const PopupFrame glass = popupFrame(true);
  CHECK(glass.layers == 1);  // the planes below it, set aside to be blurred under it
  CHECK(glass.unselected_see_through);  // its text is drawn over the blur
  CHECK(!glass.selected_see_through);  // the highlighted row stays opaque
  const PopupFrame terminal = popupFrame(false);
  CHECK(terminal.layers == 0);
  CHECK(!terminal.unselected_see_through);
}

TEST(popup_menu_shows_the_commands_effective_shortcut) {
  Fixture f;
  f.screen.uiContext()->setCommandBindingProvider([](const Command & command) {
    return command == Command{"open"} ? "Ctrl+O" : "";
  });
  class LayoutPopup : public PopupMenu {
   public:
    using PopupMenu::PopupMenu;
    using PopupMenu::layout;
  };
  LayoutPopup menu(f.root, f.screen, f.loop, std::vector<PopupMenu::Item>{
    {.label = "Open", .command = Command{"open"}},
    {.label = "Choice"},
  });
  menu.layout(f.screen, 12, 40);
  f.screen.refresh();
  CHECK(f.buffer.toPlainText().find("Ctrl+O") != std::string::npos);
}

TEST(a_card_beside_a_popups_glass_has_its_shadow_under_the_glass_covered_too) {
  StyleProvider styles;
  CellBuffer buffer{20, 60};
  SurfacePlane screen{buffer, styles};
  screen.setFrostedPopups(true);
  auto grid = screen.createChild();
  grid->resize(20, 60);
  grid->setLift(styles.theme.elevation.card);
  grid->putstr(2, 2, "clip      ");  // one row above the menu: its shadow falls on the menu's first rows
  grid->setLift(0);
  auto menu = screen.createChild();
  menu->setElevation(styles.theme.elevation.overlay);
  menu->resize(6, 12);
  screen.placeChild(*menu, 3, 4);
  menu->setFrosted(styles.picker_bg_color);
  for (int i = 0; i < 6; i++) menu->putstr(i, 0, std::string(12, ' '));
  screen.refresh();
  const auto layers = screen.takeBackdropLayers();
  const auto areas = screen.takeElevations();
  CHECK(!layers.empty());
  const ElevatedArea * card = nullptr;
  for (const ElevatedArea & a : areas)
    if (a.row == 2 && a.col == 2) card = &a;
  CHECK(card != nullptr);
  if (!card) return;
  CHECK(!areaCovered(layers, *card));  // it does not touch the glass...
  CHECK(!areaEdgeCovered(layers, *card));
  CHECK(areaReachCovered(layers, *card, 2, 2));  // ...but its shadow does
  CHECK(!areaReachCovered(layers, *card, 0, 0));
}

// A dialog that grows out of a cell and shrinks back into it, on a screen that shows motion.
namespace {

struct GrowFixture {
  StyleProvider styles;
  CellBuffer buffer{12, 40};
  SurfacePlane screen{buffer, styles};
  Widget root;
  PlatformEventLoop loop;
  Connection spy;

  GrowFixture() { loop.setBefore([] { return 0; }); }

  // How many cells of the screen show something other than blank, after composing it.
  int shown() {
    screen.refresh();
    int count = 0;
    for (int r = 0; r < buffer.rows(); r++) {
      for (int c = 0; c < buffer.cols(); c++) {
        if (!CellBuffer::isBlank(buffer.at(r, c))) count++;
      }
    }
    return count;
  }
};

}  // namespace

TEST(grow_frame_runs_from_the_origin_to_the_box_and_the_box_keeps_its_anchor_in_the_window) {
  const CellRect origin{2, 30, 1, 1}, box{4, 10, 6, 20};
  GrowFrame start = growFrame(origin, box, 0.0);
  CHECK(start.window == origin);
  // The middle of the moved box is the middle of the window.
  CHECK(std::abs((box.row + start.shift_row + box.rows / 2) - start.window.row) <= 4);
  CHECK(start.shift_col > 0);  // the box starts toward the origin, which is to its right
  GrowFrame end = growFrame(origin, box, 1.0);
  CHECK(end.window == box && end.shift_row == 0 && end.shift_col == 0);
  int last = 0;
  for (double t = 0.0; t <= 1.0; t += 0.1) {
    GrowFrame f = growFrame(origin, box, t);
    CHECK(f.window.rows * f.window.cols >= last);  // it only grows
    last = f.window.rows * f.window.cols;
  }
  // A held edge stays where it is: a menu hanging from the cell above it keeps its top at that cell.
  GrowFrame hung = growFrame(CellRect{3, 5, 1, 1}, CellRect{4, 2, 6, 8}, 0.5, 0.0, 1.0);
  CHECK(hung.shift_row == hung.window.row - 4);
}

TEST(plane_clip_rect_shows_only_that_part_of_the_plane_and_the_planes_on_it) {
  GrowFixture f;
  auto box = f.screen.createChild();
  box->resize(4, 10);
  box->setBgColor(Color(10, 20, 30));
  for (int r = 0; r < 4; r++) box->putstr(r, 0, std::string(10, 'x'));
  f.screen.placeChild(*box, 2, 5);
  auto inner = box->createChild();
  inner->resize(2, 4);
  inner->setBgColor(Color(30, 20, 10));
  for (int r = 0; r < 2; r++) inner->putstr(r, 0, "yyyy");
  box->placeChild(*inner, 1, 1);
  CHECK(f.shown() == 40);
  box->setClipRect(CellRect{1, 2, 2, 3});
  CHECK(f.shown() == 6);
  CHECK(f.buffer.at(2, 5).text == " ");   // cut away
  CHECK(f.buffer.at(3, 7).text == "x" || f.buffer.at(3, 7).text == "y");
  box->clearClipRect();
  CHECK(f.shown() == 40);
  box->setClipRect(CellRect{50, 50, 3, 3});  // outside the plane: nothing of it
  CHECK(f.shown() == 0);
}

TEST(modaldialog_grows_out_of_its_origin_and_shrinks_back_into_it) {
  GrowFixture f;
  ChoiceModal full(f.root, f.screen, f.loop, "Pick", {"alpha", "beta", "gamma"}, 0);
  full.setGrowDuration(std::chrono::milliseconds(0));
  int whole = 0;
  f.spy = f.loop.onFrame([&] {
    whole = f.shown();
    full.done(0);
  });
  CHECK(full.showModal() == 0);
  f.spy.disconnect();
  CHECK(whole > 30);

  GrowFixture g;
  ChoiceModal dialog(g.root, g.screen, g.loop, "Pick", {"alpha", "beta", "gamma"}, 0);
  dialog.setOrigin(CellRect{0, 0, 1, 1});
  dialog.setGrowDuration(std::chrono::milliseconds(60));
  std::vector<int> seen;
  bool asked_to_close = false;
  g.spy = g.loop.onFrame([&] {
    seen.push_back(g.shown());
    if (!asked_to_close && seen.back() >= whole) {
      asked_to_close = true;
      dialog.done(1);
    }
  });
  CHECK(dialog.showModal() == 1);
  g.spy.disconnect();
  CHECK(seen.size() >= 3);
  CHECK(seen.front() * 4 < whole);  // it starts as a sliver at the origin
  CHECK(asked_to_close);            // and reaches its whole size before it is asked to close
  // Shrinking again after the close was asked for, down to nothing of it: the scrim has gone with it.
  CHECK(g.root.activeModal() == nullptr);
  CHECK(g.shown() < whole / 4);
}

TEST(modaldialog_does_not_grow_under_reduced_motion_or_without_an_origin) {
  GrowFixture f;
  f.styles.reduced_motion = true;
  ChoiceModal reduced(f.root, f.screen, f.loop, "Pick", {"alpha", "beta"}, 0);
  reduced.setOrigin(CellRect{0, 0, 1, 1});
  int first = 0;
  f.spy = f.loop.onFrame([&] {
    first = f.shown();
    reduced.done(0);
  });
  CHECK(reduced.showModal() == 0);
  f.spy.disconnect();
  CHECK(first > 20);
  GrowFixture g;
  ChoiceModal plain(g.root, g.screen, g.loop, "Pick", {"alpha", "beta"}, 0);
  int shown = 0;
  g.spy = g.loop.onFrame([&] {
    shown = g.shown();
    plain.done(0);
  });
  CHECK(plain.showModal() == 0);
  g.spy.disconnect();
  CHECK(shown == first);
  CHECK(!plain.growing());
}

TEST(modaldialog_without_an_origin_grows_out_of_the_cell_the_pointer_last_acted_on) {
  GrowFixture f;
  f.root.noteActivation(1, 1);
  ChoiceModal dialog(f.root, f.screen, f.loop, "Pick", {"alpha", "beta"}, 0);
  dialog.setGrowDuration(std::chrono::seconds(5));
  bool grew = false;
  f.spy = f.loop.onFrame([&] {
    grew = dialog.growing();
    dialog.done(0);
    f.loop.quit();
  });
  dialog.showModal();
  f.spy.disconnect();
  CHECK(grew);
}

TEST(modaldialog_growing_pointer_geometry_and_plane_ownership) {
  GrowFixture f;
  auto clock = std::make_shared<ManualClock>();
  f.screen.uiContext()->setClock(clock);
  f.root.setUiContext(f.screen.uiContext());
  InputDispatcher dispatcher(f.root);
  struct Probe : ModalDialog {
    using ModalDialog::ModalDialog;
    std::unique_ptr<Plane> box;
    std::vector<std::pair<int, int>> presses;
    std::pair<int, int> position_at_press;
    void layout(Plane & screen, int, int) override {
      if (!box) box = screen.createChild();
      box->resize(4, 10);
      box->move(4, 10);
      for (int row = 0; row < 4; ++row) box->putstr(row, 0, "abcdefghij");
    }
    void close() override { box.reset(); }
    void mouseDown(const MouseDown & e) override {
      presses.emplace_back(e.row, e.col);
      position_at_press = box->screenPosition();
    }
  } dialog(f.root, f.screen, f.loop);
  const CellRect origin{1, 2, 1, 1};
  dialog.setOrigin(origin);
  std::unique_ptr<Plane> unrelated;
  int turn = 0;
  f.spy = f.loop.onFrame([&] {
    if (turn++ == 0) {
      // Create a screen plane after the modal started. Its ownership and
      // position must never be inferred from creation time.
      unrelated = f.screen.createChild();
      unrelated->resize(1, 3);
      unrelated->move(11, 37);
      unrelated->putstr(0, 0, "xyz");
      dispatcher.offer(mouse(4, 10, Input::Kind::PRESS));  // hidden final box
      dispatcher.offer(mouse(4, 10, Input::Kind::RELEASE));
      CHECK(dialog.presses.empty());
      dispatcher.offer(mouse(origin.row, origin.col, Input::Kind::PRESS));
      dispatcher.offer(mouse(origin.row, origin.col, Input::Kind::RELEASE));
      const auto frame = growFrame(origin, CellRect{4, 10, 4, 10}, 0.0);
      CHECK(dialog.presses.size() == 1);
      if (!dialog.presses.empty()) CHECK((dialog.presses.front() == std::pair{origin.row - frame.shift_row, origin.col - frame.shift_col}));
      CHECK((dialog.position_at_press == std::pair{4, 10}));
      clock->advance(std::chrono::milliseconds(80));
    } else {
      CHECK((unrelated->getPosition() == std::pair{11, 37}));
      f.styles.reduced_motion = true;
      f.root.broadcast(StylesChanged{});
      CHECK(!dialog.growing());
      dialog.done(0);
    }
  });
  CHECK(dialog.showModal() == 0);
  CHECK((unrelated->getPosition() == std::pair{11, 37}));
}
