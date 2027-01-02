#include "TestFramework.h"

#include <cellui/Application.h>
#include <cellui/Button.h>
#include <cellui/Table.h>
#include <cellui/Checkbox.h>
#include <cellui/Label.h>
#include <cellui/InfoModal.h>
#include <cellui/MenuBar.h>
#include <cellui/NoScreenBackend.h>
#include <cellui/PopupMenu.h>
#include <cellui/TestBackend.h>

#include <thread>

using namespace cellui;

namespace {

template <class... Args>
concept RegistersCommand = requires(Application & app, Args... args) { app.command(args...); };

using CommandHandler = std::function<void()>;
static_assert(RegistersCommand<Command, const char *, Shortcut, CommandHandler>);
static_assert(RegistersCommand<const char *, const char *, Shortcut, CommandHandler>);
static_assert(!RegistersCommand<Command, const char *, const char *, CommandHandler>);
static_assert(!RegistersCommand<Command, Shortcut, const char *, CommandHandler>);
static_assert(!RegistersCommand<Shortcut, const char *, Command, CommandHandler>);
static_assert(!RegistersCommand<const char *, const char *, const char *, CommandHandler>);

struct Fixture {
  test::TestBackend * backend;
  std::unique_ptr<Application> app;
  Fixture(int rows = 10, int cols = 40) {
    auto owned = std::make_unique<test::TestBackend>(rows, cols);
    backend = owned.get();
    app = Application::adopt(std::move(owned));
  }
  // Runs the loop until the test backend has no more to say.
  void turn() { app->backend().eventLoop().iterate(false); }
};

}  // namespace

TEST(application_root_starts_at_the_display_size) {
  Fixture f(10, 40);
  CHECK(f.app->rows() == 10 && f.app->cols() == 40);
  CHECK(f.app->root().getDim() == std::pair(10, 40));
  CHECK(f.app->arguments().empty());
}

TEST(application_rendering_budget_follows_independent_backend_policies) {
  Fixture f;
  int notifications = 0;
  auto told = f.app->link_changed.connect([&](const LinkStatus &) { notifications++; });
  LinkStatus measured;
  measured.cadence = graphicalCadence(240, RefreshSource::MODE);
  f.backend->setLinkStatus(measured);
  f.app->settle();
  CHECK(f.app->renderingBudget().cadence.autonomous_hz == 240);
  f.app->setCadencePin(4);
  f.app->settle();
  CHECK(f.app->renderingBudget().cadence.autonomous_hz == 60);
  CHECK(f.app->renderingBudget().quality.level == QualityLevel::FULL);
  f.app->setQualityPin(QualityLevel::LOW);
  f.app->settle();
  CHECK(f.app->renderingBudget().cadence.autonomous_hz == 60);
  CHECK(f.app->renderingBudget().quality.backdrop_mode == BackdropMode::STATIC);
  f.app->setQualityPin(std::nullopt);
  f.app->settle();
  CHECK(f.app->renderingBudget().quality.level == QualityLevel::FULL);
  CHECK(f.app->linkStatus() == f.backend->linkStatus());
  CHECK(notifications == 4);
}

TEST(application_keeps_what_the_display_last_said_until_the_event_of_a_change) {
  Fixture f(10, 40);
  int fullscreen_size = 0;
  auto sized = f.app->resized.connect([&](int rows, int) { fullscreen_size = rows; });
  // What was asked for shows once the loop has turned, and a size only with its event.
  CHECK(f.app->setFullscreen(true));
  CHECK(!f.app->fullscreen() && f.backend->fullscreen());
  f.app->step();
  CHECK(f.app->fullscreen());
  HdrInfo hdr;
  hdr.available = true;
  f.backend->setHdr(hdr);
  f.backend->resize(12, 40);
  f.backend->resize(20, 60);
  CHECK(!f.app->display().hdr && f.app->rows() == 10);
  f.app->step();
  CHECK(f.app->display().hdr == hdr);
  CHECK(f.app->rows() == 20 && f.app->cols() == 60 && fullscreen_size == 20);
}

TEST(application_asks_a_display_that_cannot_for_no_full_screen) {
  auto backend = std::make_unique<NoScreenBackend>(false, 0, false);
  auto app = Application::adopt(std::move(backend));
  CHECK(!app->setFullscreen(true) && !app->fullscreen());
}

TEST(application_a_measurement_of_the_link_draws_no_frame_and_tells_nobody) {
  Fixture f;
  f.app->settle();
  int notifications = 0;
  auto told = f.app->link_changed.connect([&](const LinkStatus &) { notifications++; });
  const auto frames = f.backend->frameCount();
  LinkStatus status = f.backend->linkStatus();
  status.costs = RenderingCostStats{3.0, std::nullopt};
  f.backend->setLinkStatus(status);
  f.app->settle();
  CHECK(f.app->linkStatus().costs == status.costs);
  CHECK(notifications == 0 && f.backend->frameCount() == frames);
}

TEST(application_ends_with_a_failure_status_when_the_display_cannot_go_on) {
  Fixture f;
  f.backend->push(BackendEvent::makeFailure("lost for now", false));
  f.app->step();
  CHECK(!f.app->quitting());
  f.backend->push(BackendEvent::makeFailure("lost", true));
  CHECK(f.app->run() == 1);
}

TEST(application_graphical_budget_preserves_picture_and_backdrop_fidelity) {
  for (bool pictures : {false, true}) {
    DisplayInfo display;
    display.pictures = pictures;
    display.cell_px_height = pictures ? 16 : 0;
    display.cell_px_width = pictures ? 8 : 0;
    auto owned = std::make_unique<test::TestBackend>(10, 40, display);
    LinkStatus status;
    status.cadence = graphicalCadence(60, RefreshSource::MODE);
    owned->setLinkStatus(status);
    auto app = Application::adopt(std::move(owned));
    for (auto level : {QualityLevel::ECONOMY, QualityLevel::REDUCED, QualityLevel::LOW, QualityLevel::MINIMAL}) {
      app->setQualityPin(level);
      app->settle();
      const auto budget = app->renderingBudget().quality;
      CHECK(budget.picture_quality == PictureQuality::FULL);
      CHECK(budget.backdrop_mode == BackdropMode::STATIC);
    }
  }
}

TEST(application_runs_draws_a_widget_and_keeps_it_filling_after_a_resize) {
  Fixture f(6, 30);
  Widget bar(f.app->root());
  bar.attach(f.app->widgets());
  bar.resize(f.app->rows(), f.app->cols());
  bar.setFgColor(Color(255, 255, 255));
  bar.putstr(0, 0, "hello");
  int signalled_rows = 0;
  auto c = f.app->resized.connect([&](int rows, int cols) {
    signalled_rows = rows;
    bar.resize(rows, cols);
  });
  f.backend->resize(9, 50);
  f.backend->pushKey('q');
  f.app->setInputHook([&](const Input & in) {
    if (in.getId() == 'q') f.app->quit();
    return in.getId() == 'q';
  });
  CHECK(f.app->run() == 0);
  CHECK(f.app->rows() == 9 && f.app->cols() == 50);
  CHECK(signalled_rows == 9);
  CHECK(bar.getDim() == std::pair(9, 50));
  CHECK(f.backend->text().find("hello") != std::string::npos);
}

TEST(application_tab_moves_the_focus_between_focusable_widgets) {
  Fixture f;
  Widget a(f.app->root()), b(f.app->root());
  a.setFocusable(true);
  b.setFocusable(true);
  a.attach(f.app->widgets());
  b.attach(f.app->widgets());
  f.app->input().setFocus(&a);
  f.backend->pushKey(Key::Tab);
  f.backend->pushKey('q');
  f.app->setInputHook([&](const Input & in) {
    if (in.getId() == 'q') f.app->quit();
    return in.getId() == 'q';
  });
  f.app->run();
  CHECK(f.app->input().focused() == &b);
}

namespace {

// Two focusable widgets under a container, all on the application's root plane; `a` has the focus and counts its Enters.
struct FocusFixture : Fixture {
  Widget box{app->root()}, a{app->root()}, b{app->root()};
  int enters = 0, outs = 0;
  Connection on_enter, on_out;
  FocusFixture() {
    box.attach(app->widgets());
    a.attach(box);
    b.attach(box);
    a.setFocusable(true);
    b.setFocusable(true);
    on_enter = a.on<KeyDown>([this](const KeyDown & e, EventContext &) {
      if (e.key != Key::Enter) return Handled::no;
      enters++;
      return Handled::yes;
    });
    on_out = a.on<FocusOut>([this](const FocusOut &, EventContext &) {
      outs++;
      return Handled::no;
    });
    app->input().setFocus(&a);
  }
  void enter() { app->input().offer(Input(Key::Enter, 0, 0, false, false, false, false, Input::Kind::PRESS)); }
};

}  // namespace

TEST(application_a_hidden_widget_gets_no_keys_and_loses_the_focus) {
  FocusFixture f;
  f.enter();
  CHECK(f.enters == 1);
  f.a.setVisible(false);
  f.enter();
  CHECK(f.enters == 1);
  CHECK(f.outs == 1);
  CHECK(f.app->input().focused() == nullptr);
  // Tab skips it, and starts from the first eligible widget.
  CHECK(f.app->input().focusNext());
  CHECK(f.app->input().focused() == &f.b);
  f.a.setVisible(true);
  CHECK(f.app->input().focusNext());
  CHECK(f.app->input().focused() == &f.a);
}

TEST(application_a_widget_in_a_hidden_container_is_not_eligible) {
  FocusFixture f;
  f.box.setVisible(false);
  f.enter();
  CHECK(f.enters == 0);
  CHECK(f.app->input().focused() == nullptr);
  CHECK(!f.app->input().focusNext());
}

TEST(application_a_widget_made_unfocusable_stops_receiving_keys) {
  FocusFixture f;
  f.a.setFocusable(false);
  f.enter();
  CHECK(f.enters == 0 && f.outs == 1);
  CHECK(f.app->input().focused() == nullptr);
}

TEST(application_a_widget_with_no_plane_can_hold_the_focus_for_the_keyboard) {
  Fixture f;
  Widget keys;  // no plane: only keys reach it
  int seen = 0;
  auto c = keys.on<KeyDown>([&](const KeyDown &, EventContext &) {
    seen++;
    return Handled::yes;
  });
  keys.setFocusable(true);
  keys.attach(f.app->widgets());
  f.app->input().setFocus(&keys);
  f.app->input().offer(Input('x', 0, 0, false, false, false, false, Input::Kind::PRESS));
  CHECK(seen == 1);
  CHECK(f.app->input().focused() == &keys);
}

namespace {

// Runs the loop until `more` is false, or a bound of turns passes (then the status is 7).
int runWhile(Fixture & f, const std::function<bool()> & more) {
  int turns = 0;
  f.app->setBeforeTurn([] { return 20; });
  f.app->setAfterTurn([&](bool) {
    if (!more()) f.app->quit();
    else if (++turns > 200) f.app->quit(7);
  });
  return f.app->run();
}

}  // namespace

TEST(application_a_post_from_a_worker_changes_a_button_and_shows_a_frame) {
  Fixture f(3, 20);
  Button b(f.app->root(), "A");
  b.attach(f.app->widgets());
  b.resize(1, 3);
  UiPoster poster = f.app->uiPoster();
  std::thread worker([&] { CHECK(poster.post([&] { b.setFace("Z"); })); });
  worker.join();
  // Until the change has been made and a frame has followed it.
  std::optional<size_t> frames_at_change;
  CHECK(runWhile(f, [&] {
    if (!frames_at_change && b.face().glyph == "Z") frames_at_change = f.backend->frameCount();
    return !frames_at_change || f.backend->frameCount() == *frames_at_change;
  }) == 0);
  CHECK(f.backend->text().find("Z") != std::string::npos);
}

TEST(application_a_poster_outliving_the_application_does_nothing) {
  UiPoster poster;
  {
    Fixture f;
    poster = f.app->uiPoster();
    CHECK(poster);
  }
  bool ran = false;
  CHECK(!poster.post([&] { ran = true; }));
  CHECK(!ran);
  CHECK(!UiPoster().post([] {}));
}

TEST(application_a_theme_change_redraws_the_widgets_that_draw_from_it_and_shows_a_frame) {
  Fixture f(3, 30);
  bool on = false;
  Checkbox box(f.app->root(), "x", [&] { return on; }, [&](bool v) { on = v; });
  box.attach(f.app->widgets());
  box.resize(1, box.preferredWidth());
  box.render();
  // The flag changed behind the checkbox's back; a theme change draws every such widget again.
  on = true;
  CHECK(f.app->setTheme("light") || f.app->setTheme("dark"));
  CHECK(runWhile(f, [&] { return f.backend->frameCount() == 0; }) == 0);
  CHECK(f.backend->text().find("☑") != std::string::npos);
}

TEST(application_a_modal_asks_for_a_frame_when_it_opens_and_when_it_closes) {
  Fixture f;
  int invalidated = 0;
  auto c = f.app->widgets().on<Invalidated>([&](const Invalidated &, EventContext &) {
    invalidated++;
    return Handled::no;
  });
  EventLoop & loop = f.app->backend().eventLoop();
  InfoModal box(f.app->widgets(), f.app->root(), loop, "T", "text");
  auto frame = loop.onFrame([&] {
    if (invalidated >= 1) box.done(0);
  });
  loop.setBefore([] { return 0; });
  box.showModal();
  CHECK(invalidated >= 2);
}

TEST(application_a_child_made_on_the_screen_is_drawn_focused_and_clicked_with_no_attach) {
  Fixture f(3, 20);
  Button b(f.app->screen(), "A");
  Checkbox box(f.app->screen(), "x", [] { return false; }, [](bool) {});
  b.resize(1, 3);
  box.resize(1, box.preferredWidth());
  box.move(1, 0);
  box.render();
  int clicks = 0;
  auto c = b.clicked.connect([&] { clicks++; });
  // Tab reaches the first, Enter clicks it, and a frame shows both.
  CHECK(f.app->input().focusNext());
  CHECK(f.app->input().focused() == &b);
  f.app->input().offer(Input(Key::Enter, 0, 0, false, false, false, false, Input::Kind::PRESS));
  CHECK(clicks == 1);
  CHECK(runWhile(f, [&] { return f.backend->frameCount() == 0; }) == 0);
  CHECK(f.backend->text().find("A") != std::string::npos);
  CHECK(f.backend->text().find("x") != std::string::npos);
}

TEST(application_a_table_made_on_the_screen_takes_the_focus_with_no_attach) {
  Fixture f(6, 30);
  Table table(f.app->screen(), f.app->charts());
  table.setColumns({{"Name", 10, Align::LEFT, true, false}});
  table.resize(4, 30);
  CHECK(f.app->input().focusNext());
  CHECK(f.app->input().focused() == &table);
}

TEST(application_the_screen_widget_follows_the_display_size) {
  Fixture f(5, 20);
  Widget & screen = f.app->screen();
  CHECK(screen.getDim() == std::pair(5, 20));
  f.backend->resize(8, 30);
  f.backend->pushKey('q');
  f.app->setInputHook([&](const Input & in) {
    if (in.getId() == 'q') f.app->quit();
    return in.getId() == 'q';
  });
  f.app->run();
  CHECK(screen.getDim() == std::pair(8, 30));
}

TEST(application_settle_runs_a_click_through_the_normal_path_and_shows_the_whole_frame) {
  Fixture f(3, 20);
  Button b(f.app->screen(), "A");
  b.resize(1, 3);
  b.move(1, 4);
  Label note(f.app->screen());
  note.resize(1, 10);
  int clicks = 0;
  auto c = b.clicked.connect([&] {
    clicks++;
    note.setText("clicked");
  });
  CHECK(f.app->settle() > 0);  // the first frame: the hit areas exist
  CHECK(f.backend->text().find("A") != std::string::npos);
  f.backend->pushMouse(1, 4, Key::Button1);
  f.backend->pushMouse(1, 4, Key::Button1, 0, Input::Kind::RELEASE);
  f.app->settle();
  CHECK(clicks == 1);
  CHECK(f.backend->text().find("clicked") != std::string::npos);
  // Nothing more to do: the next settle() ends at once.
  CHECK(f.app->settle() == 1);
  CHECK(!f.app->step());
}

TEST(application_step_presents_what_a_post_from_a_worker_changed) {
  Fixture f(3, 20);
  Label note(f.app->screen());
  note.resize(1, 10);
  f.app->settle();
  CHECK(f.app->uiPoster().post([&] { note.setText("posted"); }));
  f.app->settle();
  CHECK(f.backend->text().find("posted") != std::string::npos);
}

TEST(application_chooses_a_theme_for_a_light_display_and_a_named_one) {
  Fixture f;
  CHECK(f.app->setTheme("light"));
  CHECK(!f.app->setTheme("nonesuch"));
}

namespace {
struct OwnStyles : StyleProvider {
  int marker = 42;
};
}  // namespace

TEST(application_takes_the_programs_styles_and_object_and_serves_its_own_loop) {
  auto owned = std::make_unique<test::TestBackend>(8, 30);
  test::TestBackend * backend = owned.get();
  ApplicationOptions options;
  options.styles = std::make_unique<OwnStyles>();
  options.app_context = std::make_shared<int>(7);
  auto app = Application::adopt(std::move(owned), std::move(options));
  CHECK(static_cast<OwnStyles &>(app->styles()).marker == 42);
  CHECK(&app->root().getStyles() == &app->styles());
  CHECK(*std::static_pointer_cast<int>(app->uiContext()->appContext()) == 7);
  CHECK(!app->setTheme("light"));  // the program's own colours are its own to set

  // What a loop of its own does: hand over each event, draw from its frame handler.
  bool focus = true, closed = false, refreshed = false;
  auto a = app->focus_changed.connect([&](bool f) { focus = f; });
  auto b = app->closed.connect([&] { closed = true; });
  app->setBeforeRefresh([&] { refreshed = true; });
  app->setQuitOnClose(false);
  app->handle(BackendEvent::makeFocus(false));
  CHECK(!focus && !app->styles().window_focused);
  app->present();
  CHECK(refreshed);
  CHECK(backend->frameCount() == 1u);
  int rows = 0;
  auto c = app->resized.connect([&](int r, int) { rows = r; });
  backend->resize(12, 40);
  app->handle(BackendEvent::makeResize(12, 40));
  CHECK(rows == 12 && app->root().getDim() == std::pair(12, 40));
  BackendEvent end;
  end.type = BackendEvent::Type::CLOSE;
  app->handle(end);
  CHECK(closed);
}

TEST(application_can_use_the_programs_top_widget_as_its_root) {
  Fixture f;
  Widget top;
  Widget child(f.app->root());
  child.setFocusable(true);
  f.app->setRootWidget(top);
  child.attach(top);
  CHECK(&f.app->widgets() == &top);
  f.app->input().setFocus(&child);
  CHECK(f.app->input().focused() == &child);
}

TEST(application_says_how_long_since_the_last_frame_before_drawing_one) {
  Fixture f;
  std::vector<double> seconds;
  auto c = f.app->frame_started.connect([&](double s) { seconds.push_back(s); });
  f.app->present();
  f.app->present();
  CHECK(seconds.size() == 2u);
  CHECK(seconds[0] == 0.0);  // none before the first
  CHECK(seconds[1] >= 0.0 && seconds[1] <= 0.1);
}

namespace {
// Presses a key the way the display reports one, and draws.
void press(Application & app, int key, unsigned mods = 0) {
  app.handle(BackendEvent::makeInput(keyInput(key, mods, Input::Kind::PRESS)));
  app.present();
}
void press(Application & app, int row, int col, int button) {
  app.handle(BackendEvent::makeInput(Input(button, row, col, false, false, false, false, Input::Kind::PRESS)));
  app.present();
}
}  // namespace

TEST(application_named_button_uses_the_same_command_as_the_keymap_and_palette) {
  Fixture f;
  int count = 0, clicks = 0, observed = 0;
  CHECK(f.app->command(Command{"increment"}, "Increase count", Shortcut{"C-x i"}, [&] { count++; }));
  Button button(f.app->screen(), "Increment", Command{"increment"});
  button.resize(1, 12);
  button.move(2, 2);
  auto listener = button.clicked.connect([&] { clicks++; observed = count; });
  f.app->present();
  f.app->handle(BackendEvent::makeInput(Input(Key::Button1, 2, 2, false, false, false, false, Input::Kind::PRESS)));
  f.app->handle(BackendEvent::makeInput(Input(Key::Button1, 2, 2, false, false, false, false, Input::Kind::RELEASE)));
  CHECK(count == 1 && clicks == 1 && observed == 1);
  f.app->input().setFocus(&button);
  press(*f.app, Key::Enter);
  press(*f.app, Key::Space);
  CHECK(count == 3 && clicks == 3 && observed == 3);
  press(*f.app, 'x', kModCtrl);
  press(*f.app, 'i');
  CHECK(count == 4 && clicks == 3);
  press(*f.app, 'x', kModAlt);
  for (char c : std::string("increment")) press(*f.app, c);
  press(*f.app, Key::Enter);
  CHECK(count == 5 && clicks == 3);

  button.bind(Command{"reset"});
  f.app->commands().define("reset", [&] { count = 0; });
  press(*f.app, Key::Enter);
  CHECK(count == 0 && clicks == 4 && observed == 0);
  button.unbind();
  press(*f.app, Key::Enter);
  CHECK(count == 0 && clicks == 5);
}

TEST(application_named_button_works_without_a_plane_and_with_a_replaced_root) {
  Fixture f;
  Widget root;
  f.app->setRootWidget(root);
  struct KeyboardButton : Button {
    using Button::Button;
    using Widget::hasPlane;
  };
  KeyboardButton button(root, "Play", Command{"play"});
  int count = 0, requests = 0;
  CHECK(button.command().name == "play");
  auto request = button.on<Command>([&](const Command & command, EventContext &) {
    CHECK(command.name == "play");
    requests++;
    return Handled::no;
  });
  Application::CommandSource source;
  source.execute = [&](const std::string & name) {
    if (name != "play") return false;
    count++;
    return true;
  };
  source.run_binding = [&](const std::string &) { CHECK(false); return false; };
  f.app->setCommandSource(std::move(source));
  CHECK(!button.hasPlane());
  KeyDown e;
  e.key = Key::Enter;
  button.post(e);
  CHECK(count == 1 && requests == 1);
  e.repeat = true;
  button.post(e);
  CHECK(count == 1 && requests == 1);
  // A command bound to a plane-based control can also be requested without attaching it to the widget tree.
  Button detached(f.app->root(), "Play", Command{"play"});
  e.repeat = false;
  detached.post(e);
  CHECK(count == 2);
}

TEST(application_named_button_reports_unknown_commands_and_survives_destruction_during_activation) {
  Fixture f;
  std::unique_ptr<Button> button = std::make_unique<Button>(f.app->screen(), "Go", Command{"missing"});
  std::vector<std::string> messages;
  auto message = f.app->message.connect([&](const std::string & text) { messages.push_back(text); });
  int clicks = 0;
  auto clicked = button->clicked.connect([&] { clicks++; });
  KeyDown e;
  e.key = Key::Enter;
  button->post(e);
  CHECK(messages == std::vector<std::string>{"No command missing"});
  CHECK(clicks == 1);
  f.app->commands().define("remove", [&] { button.reset(); });
  button->bind(Command{"remove"});
  button->post(e);
  CHECK(!button && clicks == 1 && !clicked.connected());
}

TEST(application_named_menu_bar_items_invoke_commands_and_unnamed_items_report_choices) {
  Fixture f;
  auto plane = f.app->root().createChild();
  MenuBar bar(*plane);
  bar.setSections({{"File", 'f', {
    {.label = "Run", .command = Command{"run"}},
    {.label = "Disabled", .enabled = false, .command = Command{"run"}},
    {.label = "Choice"},
    {.label = "Missing", .command = Command{"missing"}},
  }}});
  bar.layout(f.app->cols());
  int runs = 0;
  f.app->commands().define("run", [&] { CHECK(!bar.isOpen()); runs++; });
  bar.open(0);
  KeyDown down;
  down.key = Key::Down;
  KeyDown enter;
  enter.key = Key::Enter;
  CHECK(bar.keyDown(down));
  CHECK(bar.keyDown(enter));
  CHECK(runs == 1 && !bar.takeActivated());
  bar.open(0);
  CHECK(bar.mouseUp(1, bar.sectionColumn(0) + 1));
  CHECK(runs == 2 && !bar.takeActivated());
  bar.open(0);
  CHECK(!bar.mouseUp(2, bar.sectionColumn(0) + 1));
  CHECK(runs == 2 && bar.isOpen());
  CHECK(bar.mouseUp(3, bar.sectionColumn(0) + 1));
  const auto choice = bar.takeActivated();
  CHECK(choice && *choice == std::pair(0, 2));
  std::string said;
  auto message = f.app->message.connect([&](const std::string & text) { said = text; });
  bar.open(0);
  CHECK(bar.mouseUp(4, bar.sectionColumn(0) + 1));
  CHECK(said == "No command missing" && !bar.takeActivated() && runs == 2);
}

TEST(application_named_popup_menu_runs_after_the_dialog_closes_and_cancellation_does_not_run_it) {
  Fixture f;
  int runs = 0;
  auto & loop = f.app->backend().eventLoop();
  f.app->commands().define("run", [&] {
    CHECK(f.app->widgets().activeModal() == nullptr);
    CHECK(f.app->root().describe().children.empty());
    runs++;
  });
  const std::vector<PopupMenu::Item> items{{.label = "Run", .command = Command{"run"}}};
  loop.setBefore([] { return 0; });
  int turn = 0;
  int key = Key::Enter;
  auto frame = loop.onFrame([&] {
    if (turn++ == 0) press(*f.app, key);
    else loop.quit();
  });
  PopupMenu menu(f.app->widgets(), f.app->root(), loop, items);
  CHECK(menu.showModal() == 0);
  CHECK(runs == 1);
  turn = 0;
  key = Key::Escape;
  CHECK(menu.showModal() == ModalDialog::kClosed);
  CHECK(runs == 1);
}

TEST(application_runs_commands_by_their_keys_and_prefixes_take_the_next_key) {
  Fixture f;
  int saves = 0, quits = 0;
  std::vector<std::string> said;
  auto m = f.app->message.connect([&](std::string s) { said.push_back(std::move(s)); });
  f.app->commands().define("save", "Save", [&] { saves++; });
  f.app->commands().define("quit", "Quit", [&] { quits++; });
  f.app->keymap().bind("C-s", Command{"save"});
  f.app->keymap().bind("C-x C-c", Command{"quit"});
  auto clock = std::make_shared<ManualClock>();
  f.app->setClock(clock);
  press(*f.app, 's', kModCtrl);
  CHECK(saves == 1);
  press(*f.app, 'x', kModCtrl);
  press(*f.app, 'c', kModCtrl);
  CHECK(quits == 1 && said.empty());  // typed without a pause: the prefix is not echoed
  press(*f.app, 'x', kModCtrl);
  clock->advance(std::chrono::milliseconds(999));
  f.app->settle();
  CHECK(said.empty());
  clock->advance(std::chrono::milliseconds(1));
  f.app->settle();
  CHECK(!said.empty() && said.back() == "C-x-");
  press(*f.app, 'c', kModCtrl);
  CHECK(quits == 2 && said.back().empty());
  press(*f.app, 'x', kModCtrl);
  press(*f.app, 's', kModCtrl);  // C-x C-s is not bound: the prefix takes it, nothing runs
  CHECK(saves == 1 && said.back() == "C-x C-s is undefined");
  CHECK(f.app->bindingFor("quit") == "C-x C-c");
  // A modifier going down on its own is not the second key.
  press(*f.app, 'x', kModCtrl);
  press(*f.app, Key::LeftShift, kModShift);
  press(*f.app, 'c', kModCtrl);
  CHECK(quits == 3);
}

TEST(application_gives_a_key_to_the_focused_widget_before_the_keymap) {
  Fixture f;
  Widget w(f.app->root());
  w.setFocusable(true);
  w.attach(f.app->widgets());
  f.app->input().setFocus(&w);
  int widget_keys = 0, commands = 0;
  auto c = w.on<KeyDown>([&](const KeyDown & e, EventContext &) { return e.key == 'r' ? (widget_keys++, Handled::yes) : Handled::no; });
  f.app->commands().define("reload", [&] { commands++; });
  f.app->keymap().bind("r", Command{"reload"});
  press(*f.app, 'r');
  CHECK(widget_keys == 1 && commands == 0);
  c.disconnect();
  press(*f.app, 'r');
  CHECK(commands == 1);
}

TEST(application_ctrl_l_draws_the_whole_screen_again) {
  Fixture f(20, 60);
  size_t before = f.backend->redrawCount();
  press(*f.app, 'l', kModCtrl);
  CHECK(f.backend->redrawCount() == before + 1);
}

TEST(application_palette_lists_the_commands_takes_every_key_and_escape_closes_it_at_once) {
  Fixture f(20, 60);
  Widget a(f.app->root()), b(f.app->root());
  a.setFocusable(true);
  b.setFocusable(true);
  a.attach(f.app->widgets());
  b.attach(f.app->widgets());
  f.app->input().setFocus(&a);
  int quits = 0;
  f.app->commands().define("quit", "Leave", [&] { quits++; });
  f.app->keymap().bind("q", Command{"quit"});
  press(*f.app, 'x', kModAlt);
  CHECK(f.app->commandPaletteOpen());
  CHECK(f.backend->text().find("command-palette") != std::string::npos);
  press(*f.app, 'q');  // typed into the query, not a quit
  CHECK(quits == 0 && f.app->commandPalette().query() == "q");
  press(*f.app, Key::Tab);  // completes in the palette instead of moving the focus
  CHECK(f.app->input().focused() == &a);
  CHECK(f.app->commandPalette().query() == "quit");
  // A bare Escape is held on a terminal in case it starts a Meta key; the palette takes it at once.
  press(*f.app, Key::Escape);
  CHECK(!f.app->commandPaletteOpen() && quits == 0);
  press(*f.app, 'x', kModAlt);
  press(*f.app, 'q');
  press(*f.app, Key::Enter);
  CHECK(!f.app->commandPaletteOpen() && quits == 1);
  press(*f.app, Key::Tab);  // with the palette closed, Tab moves the focus
  CHECK(f.app->input().focused() == &b);
}

TEST(application_reduced_motion_settles_an_open_palette_and_keeps_its_choice) {
  DisplayInfo display;
  display.smooth_scroll = true;
  auto app = Application::adopt(std::make_unique<test::TestBackend>(20, 60, display));
  for (int i = 0; i < 30; i++) {
    app->commands().define("action-" + std::to_string(i), [] {});
  }
  press(*app, 'x', kModAlt);
  for (int i = 0; i < 15; i++) press(*app, Key::Down);
  CHECK(app->commandPalette().animating());
  const auto name = app->commandPalette().chosen()->name;
  app->styles().reduced_motion = true;
  app->stylesChanged();
  CHECK(!app->commandPalette().animating());
  CHECK(app->commandPalette().chosen()->name == name);
  CHECK(app->root().smoothScroll());
}

TEST(application_quality_motion_preserves_cadence_and_user_preference) {
  DisplayInfo display;
  display.smooth_scroll = true;
  auto owned = std::make_unique<test::TestBackend>(20, 60, display);
  auto * backend = owned.get();
  LinkStatus status;
  status.cadence = graphicalCadence(240, RefreshSource::MODE);
  backend->setLinkStatus(status);
  auto app = Application::adopt(std::move(owned));
  auto & styles = app->styles();
  for (int i = 0; i < 30; i++) app->commands().define(Command{"action-" + std::to_string(i)}, [] {});
  press(*app, 'x', kModAlt);
  for (int i = 0; i < 15; i++) press(*app, Key::Down);
  CHECK(app->commandPalette().animating());
  const auto name = app->commandPalette().chosen()->name;

  // A low presentation cadence by itself must leave motion enabled.
  backend->setCadencePin(16);
  app->settle();
  CHECK(!styles.reducedMotion());
  CHECK(app->commandPalette().animating());
  // A quality change must present even when the application has no new content.
  app->setFrameHook([] { return false; });
  const auto frames = backend->frameCount();
  backend->setQualityPin(QualityLevel::REDUCED);
  app->settle();
  CHECK(!styles.reducedMotion());
  backend->setQualityPin(QualityLevel::LOW);
  app->settle();
  if (auto due = backend->nextDeadline()) std::this_thread::sleep_until(*due);
  app->settle();
  CHECK(backend->frameCount() > frames);
  CHECK(styles.reducedMotion() && !styles.reduced_motion);
  CHECK(styles.snapshot()->reducedMotion());
  CHECK(!app->commandPalette().animating());
  CHECK(app->commandPalette().chosen()->name == name);
  CHECK(app->root().smoothScroll());

  styles.reduced_motion = true;
  app->stylesChanged();
  backend->setQualityPin(QualityLevel::FULL);
  app->settle();
  CHECK(styles.reducedMotion());
  styles.reduced_motion = false;
  app->stylesChanged();
  CHECK(!styles.reducedMotion());
  backend->setQualityPin(QualityLevel::LOW);
  app->settle();
  CHECK(styles.reducedMotion());
  backend->setQualityPin(QualityLevel::FULL);
  app->settle();
  CHECK(!styles.reducedMotion());
}

TEST(application_inherits_initial_quality_motion) {
  auto backend = std::make_unique<test::TestBackend>();
  backend->setQualityPin(QualityLevel::MINIMAL);
  auto app = Application::adopt(std::move(backend));
  CHECK(app->styles().reducedMotion() && !app->styles().reduced_motion);
}

TEST(application_run_returns_the_status_given_to_quit) {
  Fixture f;
  f.app->commands().define("fail", [&] { f.app->quit(3); });
  f.app->keymap().bind("q", Command{"fail"});
  f.backend->pushKey('q');
  CHECK(f.app->run() == 3);
}

TEST(application_reads_theme_in_both_spellings_and_wants_its_name) {
  std::string error;
  char prog[] = "prog", theme[] = "--theme";
  char * argv[] = {prog, theme};
  CHECK(!Application::open(2, argv, &error) && error.find("--theme needs a name") != std::string::npos);
  char bad[] = "--theme=nonesuch";
  char * argv2[] = {prog, bad};
  CHECK(!Application::open(2, argv2, &error) && error.find("unknown --theme 'nonesuch'") != std::string::npos);
}

TEST(application_palette_lists_runs_and_names_the_programs_own_commands) {
  Fixture f(20, 60);
  std::vector<std::string> ran;
  Application::CommandSource source;
  source.names = [] { return std::vector<std::string>{"play", "quit"}; };
  source.description = [](const std::string & name) { return name == "play" ? "Start playing" : ""; };
  source.binding = [](const std::string & name) { return name == "play" ? "SPC" : ""; };
  source.execute = [&](const std::string & name) {
    ran.push_back(name);
    return name == "play";
  };
  f.app->setCommandSource(std::move(source));
  f.app->commands().define("quit", "Leave", [&] { ran.push_back("own quit"); });
  f.app->keymap().bind("C-q", Command{"quit"});
  press(*f.app, 'x', kModAlt);
  std::string text = f.backend->text();
  CHECK(text.find("play") != std::string::npos && text.find("SPC") != std::string::npos);
  CHECK(text.find("command-palette") != std::string::npos);
  for (char c : std::string("play")) press(*f.app, c);
  CHECK(text.find("Start playing") == std::string::npos);  // the description shows for the chosen one
  CHECK(f.backend->text().find("Start playing") != std::string::npos);
  press(*f.app, Key::Enter);
  CHECK(ran == std::vector<std::string>{"play"});
  // commands() and keymap() have it first: one name, its own command and binding.
  CHECK(f.app->bindingFor("quit") == "C-q");
  CHECK(f.app->execute("quit") && ran.back() == "own quit");
  CHECK(!f.app->execute("nonesuch"));
  CHECK(ran.back() == "nonesuch");
}

TEST(application_loop_runs_the_programs_turn_hooks_and_draws_only_what_its_frame_hook_shows) {
  Fixture f;
  int befores = 0, afters = 0, hooked_frames = 0;
  bool show = false;
  f.app->setBeforeTurn([&] {
    befores++;
    return 5;  // a short wait, so turns keep coming without input
  });
  f.app->setAfterTurn([&](bool) {
    if (++afters == 3) {
      show = true;
      f.app->requestFrame();
    }
    if (afters == 6) f.app->quit(7);
  });
  f.app->setFrameHook([&] {
    hooked_frames++;
    return show;
  });
  CHECK(f.app->run() == 7);
  CHECK(befores >= 6 && afters == 6);
  CHECK(hooked_frames >= 2);  // the first frame, held back, and the one asked for after
  CHECK(f.backend->frameCount() >= 1u && f.backend->frameCount() < static_cast<size_t>(hooked_frames));
}

TEST(application_loop_asks_no_frame_for_a_wake_with_nothing_from_the_display) {
  Fixture f;
  int frames = 0, turns = 0;
  f.app->setFrameHook([&] {
    frames++;
    return true;
  });
  f.app->setBeforeTurn([] { return 5; });
  f.app->setAfterTurn([&](bool) {
    turns++;
    if (turns == 2) f.app->eventLoop().wake();       // another thread's post
    if (turns == 4) f.backend->pushKey('a');  // an input
    if (turns == 7) f.app->quit();
  });
  f.app->run();
  CHECK(frames == 2);  // the first one and the input's, not the wake's
}

TEST(application_keymap_where_the_program_offers_it_runs_ahead_of_the_focused_widget) {
  Fixture f;
  Widget w(f.app->root());
  w.setFocusable(true);
  w.attach(f.app->widgets());
  f.app->input().setFocus(&w);
  std::vector<std::string> ran;
  int widget_keys = 0;
  auto own = w.on<KeyDown>([&](const KeyDown &, EventContext &) {
    widget_keys++;
    return Handled::yes;
  });
  f.app->setKeymapOrder(Application::KeymapOrder::PROGRAM);
  Application::CommandSource source;
  source.execute = [&](const std::string & name) { return ran.push_back("palette " + name), true; };
  source.run_binding = [&](const std::string & name) { return ran.push_back("key " + name), true; };
  source.binding = [](const std::string & name) { return name == "save" ? std::string("F2") : std::string(); };
  f.app->setCommandSource(std::move(source));
  f.app->keymap().bind("C-s", Command{"save"});
  f.app->keymap().bind("C-x C-c", Command{"quit"});
  // The program's layer on the root, ahead of the focused widget.
  bool layer_open = true;
  auto layer = f.app->widgets().on<KeyDown>([&](const KeyDown & e, EventContext &) {
    return layer_open && f.app->offerKey(e) ? Handled::yes : Handled::no;
  }, Phase::capture);
  press(*f.app, 's', kModCtrl);
  CHECK(ran == std::vector<std::string>{"key save"} && widget_keys == 0);
  // A prefix takes the key after it whatever has the focus, and says so.
  std::vector<std::string> said;
  auto m = f.app->message.connect([&](std::string s) { said.push_back(std::move(s)); });
  press(*f.app, 'x', kModCtrl);
  layer_open = false;
  press(*f.app, 'c', kModCtrl);
  CHECK(ran.back() == "key quit" && widget_keys == 0);
  // Not offered: the application's own bubble handler leaves the keymap alone, even for a key nothing took.
  own.disconnect();
  press(*f.app, 's', kModCtrl);
  CHECK(ran.size() == 2u);
  // The palette runs a name through execute(); the source's binding comes before the keymap's.
  CHECK(f.app->execute("save") && ran.back() == "palette save");
  CHECK(f.app->bindingFor("save") == "F2" && f.app->bindingFor("quit") == "C-x C-c");
}

TEST(application_a_bare_escape_reaches_an_open_modal_at_once) {
  Fixture f;
  int result = -2;
  f.app->commands().define("info", "Show a box", [&] {
    InfoModal box(f.app->widgets(), f.app->root(), f.app->backend().eventLoop(), "Title", "text");
    result = box.showModal();
  });
  f.app->keymap().bind("i", Command{"info"});
  f.app->backend().eventLoop().setBefore([] { return 0; });
  int turn = 0;
  auto frame = f.app->backend().eventLoop().onFrame([&] {
    if (turn++ == 0) press(*f.app, Key::Escape);  // not held for a key that may follow it
    else f.app->backend().eventLoop().quit();
  });
  press(*f.app, 'i');
  CHECK(result == 0);  // closed by the Escape (done), not by the loop ending
}

namespace {

// Two modal boxes open one over the other inside run(); `stop` ends the program from the second.
struct StackedModals {
  Fixture f;
  int depth_seen = 0, first = -2, second = -2;
  bool cleaned_up = false;
  void open(const std::function<void(Application &)> & stop) {
    EventLoop & loop = f.app->backend().eventLoop();
    f.app->commands().define("info", [&, stop] {
      InfoModal a(f.app->widgets(), f.app->root(), loop, "A", "a");
      auto frame = loop.onFrame([&] {
        if (loop.depth() == 2 && second == -2) {
          second = -3;
          InfoModal b(f.app->widgets(), f.app->root(), loop, "B", "b");
          auto inner = loop.onFrame([&] {
            depth_seen = loop.depth();
            if (loop.depth() == 3) stop(*f.app);
          });
          second = b.showModal();
        }
      });
      first = a.showModal();
      cleaned_up = f.app->widgets().activeModal() == nullptr;
    });
    f.app->keymap().bind("i", Command{"info"});
    loop.setBefore([] { return 0; });
    f.backend->pushKey('i');
  }
};

}  // namespace

TEST(application_quit_unwinds_stacked_modals_and_returns_its_status) {
  StackedModals s;
  s.open([](Application & app) { app.quit(23); });
  CHECK(s.f.app->run() == 23);
  CHECK(s.depth_seen == 3);
  CHECK(s.first == ModalDialog::kClosed && s.second == ModalDialog::kClosed);
  CHECK(s.cleaned_up);
  CHECK(s.f.app->backend().eventLoop().depth() == 0);
}

TEST(application_display_close_unwinds_stacked_modals) {
  StackedModals s;
  s.open([&s](Application &) { s.f.backend->push(BackendEvent::makeClose()); });
  CHECK(s.f.app->run() == 0);
  CHECK(s.cleaned_up);
  CHECK(s.f.app->backend().eventLoop().depth() == 0);
}

namespace {

// A focusable widget with a tooltip on a drawn application; the tooltip delays are nothing, so a frame shows it.
struct TipFixture : Fixture {
  Widget w{app->root()};
  TipFixture() : Fixture(10, 40) {
    w.attach(app->widgets());
    w.resize(1, 12).move(3, 4);
    w.setFocusable(true);
    w.setTooltip("Octave");
    app->tooltips().setHoverDelay(std::chrono::milliseconds(0));
    app->tooltips().setFocusDelay(std::chrono::milliseconds(0));
    app->present();  // the hit areas
  }
  // What the display reported, taken as the loop does.
  void pump() {
    for (const BackendEvent & event : backend->poll()) app->handle(event);
  }
  bool shows() const { return backend->text().find("Octave") != std::string::npos; }
};

}  // namespace

TEST(application_shows_a_widgets_tooltip_where_the_pointer_rests_and_hides_it_on_a_key) {
  TipFixture f;
  f.backend->pushMotion(3, 6);
  f.pump();
  f.app->present();
  CHECK(f.shows());
  f.backend->pushKey('x');
  f.pump();
  f.app->present();
  CHECK(!f.shows());
}

TEST(application_hides_a_tooltip_on_a_click_and_on_the_wheel_and_when_the_pointer_leaves) {
  TipFixture f;
  for (int how = 0; how < 3; how++) {
    f.backend->pushMotion(8, 30);
    f.pump();
    f.backend->pushMotion(3, 6);
    f.pump();
    f.app->present();
    CHECK(f.shows());
    if (how == 0) {
      f.backend->pushMouse(3, 6, Key::Button1);
      f.pump();
      f.backend->pushMouse(3, 6, Key::Button1, 0, Input::Kind::RELEASE);
    }
    if (how == 1) f.backend->pushMouse(3, 6, Key::Button4);
    if (how == 2) f.backend->pushMotion(8, 30);
    f.pump();
    f.app->present();
    CHECK(!f.shows());
  }
}

TEST(application_pointer_leave_clears_hover_and_tooltip_and_allows_reentry) {
  TipFixture f;
  int enters = 0, leaves = 0, departures = 0, keys = 0;
  auto enter = f.w.on<Enter>([&](const Enter &, EventContext &) {
    enters++;
    return Handled::no;
  });
  auto leave = f.w.on<Leave>([&](const Leave &, EventContext &) {
    leaves++;
    return Handled::no;
  });
  auto departure = f.app->pointer_left.connect([&] { departures++; });
  f.app->setInputHook([&](const Input &) { keys++; return false; });

  f.backend->pushMotion(3, 6);
  f.pump();
  f.app->present();
  CHECK(f.shows() && enters == 1 && leaves == 0);

  f.backend->push(BackendEvent::makePointerLeave());
  f.pump();
  f.app->present();
  CHECK(!f.shows() && leaves == 1 && departures == 1);
  CHECK(keys == 1);  // departure is not a key or a motion at an invented position

  f.backend->pushMotion(3, 6);
  f.pump();
  f.app->present();
  CHECK(f.shows() && enters == 2 && leaves == 1);
}

TEST(application_pointer_leave_does_not_change_focus_or_cancel_a_held_button) {
  TipFixture f;
  int releases = 0;
  auto up = f.w.on<MouseUp>([&](const MouseUp &, EventContext &) {
    releases++;
    return Handled::yes;
  });
  f.backend->pushMouse(3, 6, Key::Button1);
  f.pump();
  CHECK(f.app->input().focused() == &f.w);
  CHECK(f.app->input().pressedButtons() == 1u);

  f.backend->push(BackendEvent::makePointerLeave());
  f.pump();
  CHECK(f.app->input().focused() == &f.w);
  CHECK(f.app->input().pressedButtons() == 1u && releases == 0);

  f.backend->pushMouse(8, 30, Key::Button1, 0, Input::Kind::RELEASE);
  f.pump();
  CHECK(f.app->input().pressedButtons() == 0u && releases == 1);
}

TEST(application_has_the_display_release_caps_lock_after_a_press_only_while_a_widget_that_takes_it_as_a_key_has_the_focus) {
  TipFixture f;
  Widget inner{ChildOf(f.w)};  // a widget inside the one that takes the key
  inner.setFocusable(true);
  auto press = [&] {
    f.backend->pushKey(Key::CapsLock);
    f.backend->pushKey(Key::CapsLock, 0, Input::Kind::RELEASE);
    f.pump();
  };
  f.app->input().setFocus(&f.w);
  press();
  CHECK(f.backend->capsLockReleases() == 0);  // a lock for a widget that says nothing
  f.w.setCapsLockKey(true);
  press();
  CHECK(f.backend->capsLockReleases() == 1);  // once for the press, not the release
  f.app->input().setFocus(&inner);
  press();
  CHECK(f.backend->capsLockReleases() == 2);  // the widget around the focus counts
  f.backend->pushKey('x');
  f.pump();
  CHECK(f.backend->capsLockReleases() == 2);  // only for Caps Lock
  f.w.setCapsLockKey(false);
  press();
  CHECK(f.backend->capsLockReleases() == 2);
}

TEST(application_leaves_caps_lock_alone_while_the_palette_has_the_keys) {
  TipFixture f;
  f.w.setCapsLockKey(true);
  f.app->input().setFocus(&f.w);
  auto press = [&] {
    f.backend->pushKey(Key::CapsLock);
    f.pump();
  };
  press();
  CHECK(f.backend->capsLockReleases() == 1);
  f.app->openCommandPalette();
  press();
  CHECK(f.backend->capsLockReleases() == 1);  // the palette is open: the lock is the person's
  f.backend->pushKey(Key::Escape);
  f.pump();
  CHECK(!f.app->commandPaletteOpen());
  press();
  CHECK(f.backend->capsLockReleases() == 2);
}

TEST(application_shows_the_focused_widgets_tooltip_without_any_pointer) {
  TipFixture f;
  f.app->input().setFocus(&f.w);
  f.app->present();
  CHECK(f.shows());
}

TEST(application_run_shows_a_tooltip_after_its_delay_with_no_other_input) {
  TipFixture f;
  f.app->tooltips().setHoverDelay(std::chrono::milliseconds(30));
  f.backend->pushMotion(3, 6);
  const auto start = std::chrono::steady_clock::now();
  auto elapsed = [&] { return std::chrono::steady_clock::now() - start; };
  // A program that draws nothing of its own: the tooltip alone asks for the frame, and its delay wakes the loop (the
  // program's own longest wait is far longer, so a loop that ignored the delay would end at that).
  f.app->setFrameHook([] { return false; });
  std::chrono::steady_clock::duration shown_at{};
  // The frame is drawn at the start of a turn, so what shows is seen by the hook that follows it.
  f.app->setBeforeTurn([&]() -> int {
    if (f.shows()) shown_at = elapsed();
    if (f.shows() || elapsed() > std::chrono::milliseconds(1400)) {
      f.app->quit();
      return 0;
    }
    return 1500;
  });
  CHECK(f.app->run() == 0);
  CHECK(f.shows());
  CHECK(shown_at >= std::chrono::milliseconds(30) && shown_at < std::chrono::milliseconds(1000));
}

TEST(application_command_defines_and_binds_and_refuses_what_would_clash) {
  auto app = Application::adopt(std::make_unique<test::TestBackend>(8, 30));
  int ran = 0;
  app->setKeymapProfile(KeymapProfile::TERMINAL);
  CHECK(app->command(Command{"save"}, "Saves", Shortcut{.terminal = "C-x C-s", .desktop = "Ctrl+S"}, [&] { ran++; }));
  CHECK(app->commands().has(Command{"save"}));
  CHECK(app->commands().description(Command{"save"}) == "Saves");
  CHECK(app->bindingFor("save") == "C-x C-s");
  auto child = app->root().createChild();
  CHECK(child->uiContext()->bindingFor(Command{"save"}) == "C-x C-s");
  CHECK(!app->execute(Command{}));
  CHECK(app->execute(Command{"save"}) && ran == 1);
  press(*app, 's', kModCtrl);
  CHECK(ran == 1);
  press(*app, 'x', kModCtrl);
  press(*app, 's', kModCtrl);
  CHECK(ran == 2);
  app->setKeymapProfile(KeymapProfile::DESKTOP);
  CHECK(app->bindingFor("save") == "Ctrl+S");
  CHECK(child->uiContext()->bindingFor(Command{"save"}) == "Ctrl+S");
  press(*app, 's', kModCtrl);
  CHECK(ran == 3);
  app->setKeymapProfile(KeymapProfile::TERMINAL);
  CHECK(app->command(Command{"plain"}, "No keys", {}, [] {}));
  CHECK(app->bindingFor("plain").empty());
  CHECK(app->command(Command{"bare"}, "", {}, [] {}));
  CHECK(app->commands().has("bare"));
  CHECK(!app->command(Command{}, "", Shortcut{"z"}, [] {}));
  CHECK(!app->commands().has("") && app->keymap().canBind("z", Command{"other"}));
  CHECK(!app->command(Command{"save"}, "Again", Shortcut{"C-x C-w"}, [] {}));       // name taken
  CHECK(app->keymap().canBind("C-x C-w", Command{"save"}));               // the refused call bound nothing
  CHECK(!app->command(Command{"other"}, "Clash", Shortcut{"C-x C-s"}, [] {}));      // key bound to another command
  CHECK(!app->commands().has("other"));
  CHECK(!app->command(Command{"collide"}, "Clash in desktop profile", Shortcut{.terminal = "M-z", .desktop = "Ctrl+S"}, [] {}));
  CHECK(!app->commands().has("collide"));
  CHECK(app->keymap().canBind(KeymapProfile::TERMINAL, "M-z", Command{"different"}));
  CHECK(!app->command(Command{"bad"}, "Not a key", Shortcut{"C-x C-s C-d"}, [] {}));  // three strokes
  CHECK(!app->command(Command{"pre"}, "Prefix as key", Shortcut{"C-x"}, [] {}));      // C-x is a prefix
  CHECK(!app->commands().has("bad") && !app->commands().has("pre"));
}

TEST(application_plane_command_binding_uses_the_command_source) {
  Fixture f;
  Application::CommandSource source;
  source.binding = [](const std::string & name) { return name == "play" ? "F5" : ""; };
  source.execute = [](const std::string & name) { return name == "play"; };
  f.app->setCommandSource(std::move(source));
  auto child = f.app->root().createChild();
  CHECK(child->uiContext()->bindingFor(Command{"play"}) == "F5");
  CHECK(child->uiContext()->bindingFor(Command{}).empty());
  CHECK(child->uiContext()->bindingFor(Command{"unknown"}).empty());
  CHECK(f.app->execute(Command{"play"}));
  CHECK(!f.app->execute(Command{"unknown"}));
}

TEST(application_says_whether_the_display_delivers_caps_lock) {
  DisplayInfo display;
  display.caps_lock_key = true;
  auto with = Application::adopt(std::make_unique<test::TestBackend>(5, 20, display));
  CHECK(with->root().displayReportsCapsLock());
  auto without = Application::adopt(std::make_unique<test::TestBackend>(5, 20));
  CHECK(!without->root().displayReportsCapsLock());
}

TEST(application_quit_is_built_in_and_bound_in_both_profiles) {
  for (KeymapProfile profile : {KeymapProfile::TERMINAL, KeymapProfile::DESKTOP}) {
    Fixture f;
    f.app->setKeymapProfile(profile);
    CHECK(f.app->commands().has("quit"));
    CHECK(f.app->bindingFor("quit") == (profile == KeymapProfile::TERMINAL ? "C-x C-c" : "Ctrl+Q"));
    if (profile == KeymapProfile::TERMINAL) {
      f.backend->pushKey('x', kModCtrl, Input::Kind::PRESS);
      f.backend->pushKey('c', kModCtrl, Input::Kind::PRESS);
    } else {
      f.backend->pushKey('q', kModCtrl, Input::Kind::PRESS);
    }
    CHECK(runWhile(f, [] { return true; }) == 0);  // 7 had nothing quit
  }
}

TEST(application_a_programs_quit_replaces_the_built_in_one_on_its_keys_too) {
  // By command(), with no keys of its own and with some, and by commands().define().
  for (int way = 0; way < 3; way++) {
    Fixture f;
    int asked = 0;
    if (way == 0) CHECK(f.app->command("quit", "Ask first", {}, [&] { asked++; }));
    if (way == 1) CHECK(f.app->command("quit", "Ask first", {.terminal = "C-x C-c", .desktop = "Ctrl+Q"}, [&] { asked++; }));
    if (way == 2) f.app->commands().define("quit", "Ask first", [&] { asked++; });
    press(*f.app, 'x', kModCtrl);
    press(*f.app, 'c', kModCtrl);
    CHECK(asked == 1);
    CHECK(f.app->execute("quit") && asked == 2);
    // It is the program's own now: a second definition is refused.
    CHECK(!f.app->command("quit", "Again", {}, [] {}));
  }
}

TEST(application_a_program_can_take_the_quit_keys_for_a_command_of_another_name) {
  Fixture f(20, 60);
  int asked = 0;
  CHECK(f.app->keymap().bind(Shortcut{.terminal = "C-x C-c", .desktop = "Ctrl+Q"}, Command{"ask-and-leave"}));
  f.app->commands().define("ask-and-leave", "Ask first", [&] { asked++; });
  press(*f.app, 'x', kModCtrl);
  press(*f.app, 'c', kModCtrl);
  CHECK(asked == 1);
  CHECK(f.app->bindingFor("quit").empty());
}

TEST(application_a_key_of_the_programs_own_wins_over_the_built_in_quit) {
  Fixture f;
  int plain = 0;
  // C-x as a complete key: C-x C-c is then no sequence at all.
  CHECK(f.app->keymap().bind(Shortcut{.terminal = "C-x"}, Command{"plain"}));
  f.app->commands().define("plain", [&] { plain++; });
  press(*f.app, 'x', kModCtrl);
  CHECK(plain == 1);
  CHECK(f.app->bindingFor("quit").empty());
}

TEST(application_command_returns_what_a_button_binds) {
  Fixture f;
  Button button(f.app->screen(), "Roll");
  int rolls = 0;
  auto roll = f.app->command("roll", "Roll", {.terminal = "C-x r", .desktop = "Ctrl+R"}, [&] { rolls++; });
  CHECK(roll == Command{"roll"});
  button.bind(roll);
  KeyDown e;
  e.key = Key::Enter;
  button.post(e);
  CHECK(rolls == 1);
  CHECK(!f.app->command("roll", "Again", {}, [] {}));
}

TEST(application_a_button_is_the_size_of_its_face_until_resized) {
  Fixture f(5, 30);
  Button button(f.app->screen(), "Roll");
  CHECK(button.getDim() == std::pair(1, 6));
  button.place(2, 3);
  CHECK(button.getPosition() == std::pair(2, 3));
  button.setFace("Rolled 6");
  CHECK(button.getDim() == std::pair(1, 10));
  f.app->settle();
  CHECK(f.backend->text() == "\n\n    Rolled 6\n");
  button.setFace("ok");
  CHECK(button.getDim() == std::pair(1, 4));
  f.app->settle();
  CHECK(f.backend->text() == "\n\n    ok\n");
  button.resize(1, 6);
  button.setFace("a longer face");
  CHECK(button.getDim() == std::pair(1, 6));
  button.setFace("x");
  CHECK(button.getDim() == std::pair(1, 6));
}

TEST(application_with_no_screen_widgets_are_objects_that_never_appear) {
  ApplicationOptions options;
  options.ui = BackendKind::HEADLESS;
  auto app = Application::open(std::move(options));
  CHECK(app != nullptr);
  if (!app) return;
  CHECK(!app->hasScreen());
  CHECK(app->screen().getDim() == std::pair(0, 0));
  Button button(app->screen(), "Roll");
  button.place(2, 2);
  button.setFace("Rolled 4");
  button.bind(Command{"quit"});
  button.resize(1, 12);
  button.render();
  app->settle();
  CHECK(button.face().glyph == "Rolled 4");
  CHECK(app->rows() == 0 && app->cols() == 0);
}

TEST(application_that_could_not_start_returns_the_failure_from_run) {
  std::string program = "test", flag = "--ui", name = "nonsense";
  char * argv[] = {program.data(), flag.data(), name.data(), nullptr};
  Application app(3, argv);
  CHECK(app.error().find("nonsense") != std::string::npos);
  CHECK(!app.hasScreen());
  // What a program does before run() still works on it.
  Button button(app.screen(), "Roll");
  button.place(2, 2);
  CHECK(app.command("roll", "Roll", {.terminal = "C-x r"}, [] {}));
  // Nor does one that drives the loop itself wait for a display that is not there.
  CHECK(!app.quitting());
  app.step(StepMode::WAIT);
  CHECK(app.quitting() && app.exitStatus() == 1);
  CHECK(app.run() == 1);
  std::string error;
  CHECK(Application::open(3, argv, &error) == nullptr);
  CHECK(error == app.error());
}

TEST(application_a_quit_the_command_source_has_replaces_the_built_in_one) {
  Fixture f;
  int asked = 0;
  Application::CommandSource source;
  source.names = [] { return std::vector<std::string>{"quit"}; };
  source.description = [](const std::string &) { return std::string("Ask first"); };
  source.execute = [&](const std::string & name) { return name == "quit" && ++asked; };
  f.app->setCommandSource(std::move(source));
  press(*f.app, 'x', kModCtrl);
  press(*f.app, 'c', kModCtrl);
  CHECK(asked == 1);
  CHECK(f.app->execute("quit") && asked == 2);
  CHECK(f.app->uiContext()->commandText(Command{"quit"}).description == "Ask first");
}

TEST(application_popup_menu_wheel_scrolls_only_what_overflows_and_the_highlight_follows_the_pointer) {
  for (const int rows : {10, 3}) {
    Fixture f(rows, 40);
    auto & loop = f.app->backend().eventLoop();
    PopupMenu menu(f.app->widgets(), f.app->root(), loop, {"One", "Two", "Three", "Four", "Five"});
    loop.setBefore([] { return 0; });
    int turn = 0;
    auto frame = loop.onFrame([&] {
      // A notch off the menu, then one over its first row: an overflowing menu has by then scrolled two items.
      if (turn == 0) press(*f.app, rows - 1, 30, Key::Button5);
      else if (turn == 1) CHECK(menu.selected() == 0);
      else if (turn == 2) press(*f.app, 0, 2, Key::Button5);
      else if (turn == 3) {
        CHECK(menu.selected() == (rows == 3 ? 2 : 0));
        press(*f.app, Key::Escape);
      }
      if (++turn > 50) loop.quit();
    });
    CHECK(menu.showModal() == ModalDialog::kClosed);
    CHECK(turn >= 4);
  }
}

TEST(application_dialog_selection_stays_on_the_card_and_copies_in_reading_order) {
  DisplayInfo display;
  display.toolkit_selection = true;
  auto owned = std::make_unique<test::TestBackend>(10, 40, display);
  auto * backend = owned.get();
  auto app = Application::adopt(std::move(owned));
  auto card = app->root().createChild();
  card->setElevation(2);
  card->resize(4, 12);
  card->move(2, 5);
  card->putstr(0, 1, "alpha beta");
  card->putstr(1, 1, "gamma delta");
  app->root().putstr(0, 0, "outside");
  app->setNativeSelection(true);
  app->present();
  auto before = backend->frame().at(2, 9).bg;
  auto drag = [&](int y, int x, int row, int col) {
    backend->pushMouse(y, x, Key::Button1);
    backend->pushMotion(row, col);
    backend->pushMouse(row, col, Key::Button1, 0, Input::Kind::RELEASE);
    backend->pushKey('c', kModCtrl);
    app->eventLoop().iterate(false);
    app->present();
  };
  drag(0, 0, 0, 6);
  CHECK(backend->clipboardText().empty());
  drag(3, 7, 2, 9);
  CHECK(backend->clipboardText() == "ha beta\n ga");
  CHECK(backend->frame().at(2, 9).bg != before);
  drag(2, 6, 3, 35);
  CHECK(backend->clipboardText() == "alpha beta\n gamma delta");
  auto stale = [&] {
    backend->setClipboardText("untouched");
    app->present();
    backend->pushKey('c', kModCtrl);
    app->eventLoop().iterate(false);
    CHECK(backend->clipboardText() == "untouched");
  };
  card->putstr(0, 1, "other text");
  stale();
  drag(2, 6, 2, 10);
  card.reset();
  card = app->root().createChild();
  card->setElevation(2);
  card->resize(4, 12);
  card->move(2, 5);
  card->putstr(0, 1, "other text");
  stale();
  drag(2, 6, 2, 10);
  backend->pushMouse(2, 6, Key::Button5);
  stale();
  drag(2, 6, 2, 10);
  card.reset();
  stale();
  app->setNativeSelection(false);
  app->present();
  CHECK(backend->frame().at(2, 9).bg == before);
}

TEST(application_gives_a_drag_on_a_dialogs_scrollbar_to_the_dialog_while_it_selects_text) {
  // A dialog with one cell that takes the pointer.
  struct Controlled : InfoModal {
    using InfoModal::InfoModal;
    int presses = 0;
    CellArea pointerControl() const override { return {2, 3, 1, 1}; }
    void mouseDown(const MouseDown &) override { presses++; }
  };
  DisplayInfo display;
  display.toolkit_selection = true;
  auto owned = std::make_unique<test::TestBackend>(12, 40, display);
  test::TestBackend * tb = owned.get();
  auto app = Application::adopt(std::move(owned));
  app->setNativeSelection(true);
  Controlled box(app->widgets(), app->root(), app->eventLoop(), "T", "text");
  EventLoop & loop = app->eventLoop();
  loop.setBefore([] { return 0; });
  const auto press = [&](int row, int col) {
    tb->push(BackendEvent::makeInput(Input(Key::Button1, row, col, false, false, false, false, Input::Kind::PRESS)));
  };
  int turn = 0;
  auto frame = loop.onFrame([&] {
    if (turn == 2) {
      app->present();
      CHECK(tb->selectionExclusion() == box.pointerControl());
      press(5, 5);  // elsewhere a press is the selection's
    } else if (turn == 6) {
      CHECK(box.presses == 0);
      press(2, 3);
    } else if (turn == 10) {
      CHECK(box.presses == 1);
      box.done(0);
    } else if (turn > 20) {
      loop.quit();
    }
    turn++;
    app->requestFrame();
  });
  box.showModal();
  CHECK(turn > 10);
}
