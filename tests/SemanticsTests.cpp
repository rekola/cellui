#include "TestFramework.h"

#include <cellui/Button.h>
#include <cellui/Checkbox.h>
#include <cellui/Label.h>
#include <cellui/ModalDialog.h>
#include <cellui/Spinner.h>
#include <cellui/StatusLine.h>
#include <cellui/SurfacePlane.h>
#include <cellui/TagBar.h>
#include <cellui/TextInput.h>
#include <cellui/InputDispatcher.h>

using namespace cellui;

namespace {
struct Fixture {
  StyleProvider styles;
  SurfacePlane surface{8, 40, styles};
  Widget root{surface};
  InputDispatcher input{root};
  Fixture() { root.resize(8, 40); }
};

struct TrackedInput : TextInput {
  using TextInput::TextInput;
  std::vector<SemanticChange> changes;
  void semanticsChanged(SemanticChange change) override { changes.push_back(change); }
};

struct Root : Widget {
  using Widget::Widget;
};

// No backend or compositor: just the existing synchronous modal loop contract.
struct OneTurn : EventLoop {
  std::function<void()> script;
  void addSource(const std::vector<int> &, Handler) override {}
  bool iterate(bool) override {
    if (script) { auto fn = std::move(script); fn(); }
    quit();
    return true;
  }
};
struct Dialog : ModalDialog {
  using ModalDialog::ModalDialog;
  int keys = 0, clicks = 0;
  bool dimsScreen() const override { return false; }
  void layout(Plane &, int, int) override {}
  void close() override {}
  void keyDown(const KeyDown &) override { ++keys; }
  void mouseDown(const MouseDown &) override { ++clicks; }
};
}  // namespace

TEST(semantic_controls_read_and_act_without_a_compositor) {
  Fixture f;
  size_t commits = 0;
  bool content = false;
  f.surface.setSceneLog([&](const scene::Commit & commit) {
    ++commits;
    for (const auto & op : commit.ops) if (op.kind == scene::Op::Kind::CONTENT) content = true;
  });

  CommandRegistry commands;
  int invoked = 0, clicked = 0;
  const Command save{"save"};
  commands.define(save, "Save", "Save the current document", [&] { ++invoked; });
  f.surface.uiContext()->setCommandTextProvider([&](const Command & command) {
    return CommandText{commands.label(command), commands.description(command)};
  });
  f.surface.uiContext()->setCommandInvoker([&](const Command & command) { return commands.execute(command); });
  Button button(ChildOf(f.root), ButtonFace("★"), save);
  button.resize(1, 4);
  auto click = button.clicked.connect([&] { ++clicked; });
  CHECK(button.semantics().role == Role::Button);
  CHECK(button.semantics().name == "Save");
  CHECK(button.semantics().description == commands.description(save));
  CHECK(button.tooltip() == commands.description(save));
  CHECK(button.semantics().command == save);
  CHECK(button.perform({Action::Focus}) == ActionResult::Applied);
  CHECK(button.semantics().state.focused);
  CHECK(button.perform({Action::Press}) == ActionResult::Applied);
  CHECK(f.input.keyDown(KeyDown{Key::Space, {}, ""}) == Handled::yes);
  CHECK(invoked == 2);
  CHECK(clicked == 2);
  button.setVisible(false);
  CHECK(!button.semantics().state.visible);
  CHECK(button.perform({Action::Press}) == ActionResult::Unavailable);
  CHECK(invoked == 2);
  button.setVisible(true);
  f.root.setEnabled(false);
  CHECK(!button.semantics().state.enabled);
  CHECK(button.perform({Action::Press}) == ActionResult::Unavailable);
  CHECK(f.input.keyDown(KeyDown{Key::Space, {}, ""}) == Handled::no);
  CHECK(invoked == 2);
  f.root.setEnabled(true);

  bool checked = false;
  Checkbox box(ChildOf(f.root), "Enabled", [&] { return checked; }, [&](bool value) { checked = value; });
  box.resize(1, 10);
  CHECK(box.semantics().name == "Enabled");
  CHECK(box.perform({Action::Toggle}) == ActionResult::Applied);
  CHECK(box.semantics().state.checked == true);
  CHECK(box.perform({Action::Focus}) == ActionResult::Applied);
  CHECK(f.input.keyDown(KeyDown{Key::Space, {}, ""}) == Handled::yes);
  CHECK(box.semantics().state.checked == false);
  checked = true; // semantic reads use the model, not the last rendered cells
  CHECK(std::get<bool>(box.semantics().value));

  Label label(ChildOf(f.root));
  label.setText("Long label not limited to its one visible cell");
  label.resize(1, 1);
  CHECK(label.semantics().role == Role::Text);
  CHECK(std::get<std::string>(label.semantics().value) == label.text());
  CHECK(label.semantics().state.read_only);

  TrackedInput field(ChildOf(f.root));
  field.resize(1, 3);
  field.setAccessibleName("Title");
  int changes = 0, submitted = 0;
  auto changed = field.changed.connect([&] { ++changes; });
  auto submit = field.submitted.connect([&] { ++submitted; });
  CHECK(field.perform({Action::SetValue, std::string("long\ntext")}) == ActionResult::Applied);
  CHECK(std::get<std::string>(field.semantics().value) == "long text");
  CHECK(field.perform({Action::SetValue, int64_t{1}}) == ActionResult::InvalidArgument);
  CHECK(field.perform({Action::Focus}) == ActionResult::Applied);
  CHECK(f.input.paste(Paste{"!"}) == Handled::yes);
  CHECK(std::get<std::string>(field.semantics().value) == "long text!");
  CHECK(changes == 2);
  CHECK(field.perform({Action::Press}) == ActionResult::Applied);
  CHECK(f.input.keyDown(KeyDown{Key::Enter, {}, ""}) == Handled::yes);
  CHECK(submitted == 2);
  CHECK(std::find(field.changes.begin(), field.changes.end(), SemanticChange::Value) != field.changes.end());
  CHECK(std::find(field.changes.begin(), field.changes.end(), SemanticChange::Focus) != field.changes.end());

  f.surface.refresh(); // flush, not compose
  CHECK(commits > 0);
  CHECK(content);
  CHECK(f.surface.sceneComposes() == 0);
  f.surface.setSceneLog({});
}

TEST(semantic_spinner_tags_and_status_read_live_values) {
  Fixture f;
  int number = 2;
  Spinner spinner(f.surface, Spinner::Form::COMPACT, "Quantity", 0, 10, [&] { return number; },
                  [&](int value) { number = value; }, Color(), Color());
  spinner.attach(f.root);
  CHECK(spinner.semantics().name == "Quantity");
  CHECK(std::get<RangeValue>(spinner.semantics().value).value == 2);
  spinner.step(1);
  CHECK(std::get<RangeValue>(spinner.semantics().value).value == 3);
  CHECK(spinner.perform({Action::SetValue, int64_t{8}}) == ActionResult::Applied);
  CHECK(number == 8);
  CHECK(spinner.perform({Action::SetValue, int64_t{11}}) == ActionResult::InvalidArgument);
  CHECK(number == 8);

  TagBar tags(f.surface);
  tags.attach(f.root);
  tags.setAccessibleName("View");
  tags.setTags({"All", "Recent"});
  CHECK(tags.perform({Action::Select, int64_t{1}}) == ActionResult::Applied);
  CHECK(std::get<std::string>(tags.semantics().value) == "Recent");

  StatusLine status(f.surface);
  status.attach(f.root);
  status.setMessage("Ready");
  CHECK(std::get<std::string>(status.semantics().value) == "Ready");
  std::string answer;
  status.showPrompt("Path", [&](const std::string & value) { answer = value; });
  CHECK(status.semantics().role == Role::TextInput);
  CHECK(status.semantics().name == "Path");
  CHECK(status.perform({Action::SetValue, std::string("a\nb")}) == ActionResult::Applied);
  CHECK(std::get<std::string>(status.semantics().value) == "a b");
  CHECK(status.perform({Action::Press}) == ActionResult::Applied);
  CHECK(answer == "a b");
  CHECK(status.semantics().role == Role::Status);
}

TEST(semantic_name_requirement_catches_unnamed_user_controls_not_layout) {
  Fixture f;
  Button icon(ChildOf(f.root), ButtonFace("★"));
  icon.setName("internal-id");
  CHECK(!hasRequiredSemanticName(icon.semantics()));
  icon.setAccessibleName("  ");
  CHECK(!hasRequiredSemanticName(icon.semantics()));
  icon.setAccessibleName("Favourite");
  CHECK(hasRequiredSemanticName(icon.semantics()));
  TextInput field(ChildOf(f.root));
  CHECK(!hasRequiredSemanticName(field.semantics()));
  field.setAccessibleName("Search");
  auto checkTree = [&](auto & self, const Widget & node) -> void {
    CHECK(hasRequiredSemanticName(node.semantics()));
    for (const Widget * child : node.children()) self(self, *child);
  };
  checkTree(checkTree, f.root);
}

TEST(semantic_two_trees_and_unowned_scene_node_share_one_input_scope) {
  StyleProvider styles;
  SurfacePlane surface(8, 40, styles);
  Root a(surface), b(surface);
  a.resize(3, 10);
  b.move(0, 12).resize(3, 10);
  Button a1(ChildOf(a), ButtonFace("A", "A")), a2(ChildOf(a), ButtonFace("B", "B"));
  Button b1(ChildOf(b), ButtonFace("C", "C"));
  a1.move(0, 0).resize(1, 3);
  a2.move(1, 0).resize(1, 3);
  b1.move(0, 0).resize(1, 3);
  InputDispatcher input(a);
  CHECK(input.registerRoot(b));
  int a_commands = 0, b_commands = 0;
  a.handle<Command>([&](const Command &, EventContext &) { ++a_commands; return Handled::yes; });
  b.handle<Command>([&](const Command &, EventContext &) { ++b_commands; return Handled::yes; });
  a.handle<KeyDown>([&](const KeyDown & e, EventContext &) {
    return e.key == 'z' && a.invokeCommand(Command{"local"}) ? Handled::yes : Handled::no;
  });
  b.handle<KeyDown>([&](const KeyDown & e, EventContext &) {
    return e.key == 'z' && b.invokeCommand(Command{"local"}) ? Handled::yes : Handled::no;
  });
  CHECK(!input.registerRoot(a));

  auto tx = surface.sceneNode().begin();
  auto visual = tx.create(surface.sceneNode());
  tx.place(visual, {0, 12});
  tx.resize(visual, {1, 3});
  tx.content(visual, scene::CellGrid::make(CellBuffer(1, 3)));
  tx.commit(false);
  surface.refresh();
  CHECK(visual.alive());
  // Supply hit geometry from the applied scene, not from invented owner
  // identities or a mock scene. The visual-only node is above the second root.
  auto nodes = surface.sceneOwner().describe();
  auto node = [&](uint64_t id) -> scene::NodeInfo {
    for (const auto & info : nodes) if (info.id == id) return info;
    return {};
  };
  CHECK(node(visual.id()).tag == 0);
  // Only these two registered widgets have these scene placements. Get their
  // owner tags from the real scene commits, not by reading a widget pointer.
  uint64_t tag_a = 0, tag_b = 0;
  for (const auto & info : nodes) {
    if (info.size == scene::Size{1, 3} && info.position == scene::Position{0, 0}) {
      auto parent = node(info.parent);
      if (parent.position == scene::Position{0, 0}) tag_a = info.tag;
      if (parent.position == scene::Position{0, 12}) tag_b = info.tag;
    }
  }
  CHECK(tag_a != 0 && tag_b != 0 && tag_a != tag_b);
  input.setHitAreas({{0, 0, 1, 3, tag_a}, {0, 12, 1, 3, tag_b}, {0, 12, 1, 3, node(visual.id()).tag}});
  CHECK(input.hitTest(0, 12) == &b1);
  input.setFocus(&a1);
  CHECK(input.focusNext());
  CHECK(input.focused() == &a2);
  CHECK(input.keyDown(KeyDown{'z', {}, "z"}) == Handled::yes);
  CHECK(a_commands == 1 && b_commands == 0);
  input.mouseDown(MouseDown{12, 0, 0, 12, 1, {}});
  input.mouseUp(MouseUp{12, 0, 0, 12, 1, {}});
  CHECK(input.focused() == &b1);
  CHECK(input.keyDown(KeyDown{'z', {}, "z"}) == Handled::yes);
  CHECK(a_commands == 1 && b_commands == 1);
  CHECK(!a2.semantics().state.focused);
  CHECK(!input.focusNext()); // Tab doesn't cross roots
  CHECK(input.activateRoot(a));
  CHECK(input.focused() == &a2);

  OneTurn loop;
  Dialog dialog(b, surface, loop);
  loop.script = [&] {
    CHECK(input.activeModal() == &dialog);
    CHECK(a1.perform({Action::Press}) == ActionResult::Unavailable);
    CHECK(!input.activateRoot(a));
    CHECK(input.keyDown(KeyDown{Key::Space, {}, ""}) == Handled::yes);
    input.mouseDown(MouseDown{0, 0, 0, 0, 1, {}});
    input.mouseUp(MouseUp{0, 0, 0, 0, 1, {}});
    input.mouseDown(MouseDown{12, 0, 0, 12, 1, {}});
    input.mouseUp(MouseUp{12, 0, 0, 12, 1, {}});
    CHECK(dialog.keys == 1 && dialog.clicks == 2);
    dialog.done(0);
  };
  CHECK(dialog.showModal() == 0);
  CHECK(input.focused() == &a2);
  CHECK(input.activateRoot(b));
  CHECK(input.focused() == &b1);
  input.unregisterRoot(b);
  CHECK(input.hitTest(0, 12) == nullptr);
  CHECK(visual.alive());
}
