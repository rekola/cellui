#include "TestFramework.h"

#include "SceneModel.h"
#include "scene/SceneCompositor.h"

#include <cellui/Application.h>
#include <cellui/Button.h>
#include <cellui/Checkbox.h>
#include <cellui/CellSlot.h>
#include <cellui/InfoModal.h>
#include <cellui/Label.h>
#include <cellui/Table.h>
#include <cellui/TestBackend.h>

// A real UI's scene commits, replayed into the sequential model, give the scene the UI has and the frame it shows:
// what the plane tree sends is a log that a plain tree reproduces, whatever widgets made it.

using namespace cellui;

namespace {

struct Recorded {
  test::TestBackend * backend;
  std::unique_ptr<Application> app;
  Model model{100000};
  size_t commits = 0, checks = 0;
  std::vector<std::string> problems;

  Recorded(int rows, int cols) {
    auto owned = std::make_unique<test::TestBackend>(rows, cols);
    backend = owned.get();
    app = Application::adopt(std::move(owned));
    const scene::Owner & owner = app->root().sceneOwner();
    model.seed(owner.describe(), owner.display().size);
    app->root().setSceneLog([this](const scene::Commit & commit) {
      commits++;
      model.replay(commit);
    });
  }

  ~Recorded() { app->root().setSceneLog({}); }  // the app outlives the model in its destructor

  // The model against the scene and the frames each composes.
  void check(const char * when) {
    app->root().flushScene();  // what was written since the last frame reaches the scene
    const scene::Owner & owner = app->root().sceneOwner();
    checks++;
    const std::vector<scene::NodeInfo> real = owner.describe();
    const std::vector<scene::NodeInfo> want = model.infos();
    auto note = [&](const std::string & what) { problems.push_back(std::string(when) + ": " + what); };
    if (real.size() != want.size()) {
      note(std::to_string(real.size()) + " nodes, the model has " + std::to_string(want.size()));
      return;
    }
    std::map<uint64_t, const scene::NodeInfo *> by_id;
    for (const scene::NodeInfo & info : real) by_id[info.id] = &info;
    for (const scene::NodeInfo & w : want) {
      auto it = by_id.find(w.id);
      if (it == by_id.end()) {
        note("node " + std::to_string(w.id) + " missing");
        continue;
      }
      const scene::NodeInfo & g = *it->second;
      if (g.parent != w.parent || g.children != w.children) note("node " + std::to_string(w.id) + " is in another place in the tree");
      if (!(g.position == w.position) || !(g.size == w.size) || g.shown != w.shown || g.order != w.order || g.tag != w.tag)
        note("node " + std::to_string(w.id) + " differs in its place, size, order or tag");
      if (!sameEffectsUsed(g.effects, w.effects) || !(g.scroll == w.scroll)) note("node " + std::to_string(w.id) + " differs in its effects or scroll");
      if (!sameContent(g.content, w.content)) note("node " + std::to_string(w.id) + " differs in its content");
    }
    scene::SceneCompositor a, b;
    const scene::SceneFrame fa = a.compose(real, owner.display()), fb = b.compose(want, owner.display());
    bool same = fa.cells.rows() == fb.cells.rows() && fa.cells.cols() == fb.cells.cols() && fa.hits.size() == fb.hits.size();
    for (int r = 0; same && r < fa.cells.rows(); r++) {
      for (int c = 0; same && c < fa.cells.cols(); c++) same = fa.cells.at(r, c) == fb.cells.at(r, c);
    }
    if (!same) note("the replayed frame differs from the UI's");
  }

  void settle(const char * when) {
    app->settle();
    check(when);
  }
};

void report(const Recorded & r) {
  for (const std::string & line : r.problems) std::fprintf(stderr, "  scene replay: %s\n", line.c_str());
}

}  // namespace

TEST(scene_replay_widgets_clicks_and_a_table_give_the_scene_the_ui_has) {
  Recorded r(12, 40);
  Button button(r.app->screen(), "Go");
  button.resize(1, 6);
  button.move(1, 2);
  Label note(r.app->screen());
  note.resize(1, 20);
  note.move(3, 2);
  Checkbox box(r.app->screen(), "on", [] { return false; }, [](bool) {});
  box.resize(1, box.preferredWidth());
  box.move(5, 2);
  box.render();
  auto connection = button.clicked.connect([&] { note.setText("clicked"); });
  r.settle("first frame");
  r.backend->pushMouse(1, 3, Key::Button1);
  r.backend->pushMouse(1, 3, Key::Button1, 0, Input::Kind::RELEASE);
  r.settle("a click");
  CHECK(r.backend->text().find("clicked") != std::string::npos);
  note.setText("again");
  r.settle("a label changed");
  button.setVisible(false);
  r.settle("a widget hidden");
  button.setVisible(true);
  r.settle("a widget shown");
  r.backend->resize(9, 30);
  r.settle("a resize");
  report(r);
  CHECK(r.problems.empty());
  CHECK(r.commits > 0);
  CHECK(r.checks >= 5);
}

TEST(scene_replay_a_modal_opening_and_closing_gives_the_scene_the_ui_has) {
  Recorded r(14, 50);
  Label under(r.app->screen());
  under.resize(1, 20);
  under.setText("under the dialog");
  r.settle("before");
  const size_t before = r.commits;
  EventLoop & loop = r.app->backend().eventLoop();
  InfoModal modal(r.app->widgets(), r.app->root(), loop, "Title", "Some **text** in a box");
  int frames = 0;
  auto frame = loop.onFrame([&] {
    if (++frames == 1) r.check("the modal is up");
    if (frames >= 2) modal.done(0);
  });
  loop.setBefore([] { return 0; });
  modal.showModal();
  r.settle("after the modal");
  report(r);
  CHECK(r.problems.empty());
  CHECK(r.commits > before);
}

TEST(a_frame_hook_that_refuses_holds_back_what_was_drawn_but_not_a_slots_opening) {
  auto owned = std::make_unique<test::TestBackend>(10, 30);
  auto app = Application::adopt(std::move(owned));
  Label label(app->screen(), "one");
  label.resize(1, 10);
  app->settle();
  size_t commits = 0;
  app->root().setSceneLog([&](const scene::Commit &) { commits++; });
  int asked = 0;
  app->setFrameHook([&] { asked++; return false; });

  label.setText("two");
  app->requestFrame();
  app->settle();
  CHECK(asked > 0 && commits == 0);

  CellSlot slot(app->root(), 2, 0, 1, 4, app->frameRequester());
  slot.setAllowed(true);
  CellSlotWriter writer = slot.writer();
  CHECK(!writer.wanted());
  app->settle();
  CHECK(writer.wanted());
  CHECK(commits == 1);
  // And then nothing more is asked for.
  const int before = asked;
  app->settle();
  CHECK(asked == before && commits == 1);
  slot.close();
  app->root().setSceneLog({});
}
