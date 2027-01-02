#include <cellui/Application.h>

#include "DialogSelection.h"
#include "FrameRenderer.h"
#include "RenderWorker.h"
#include "StepPacer.h"

#include <cellui/LatencyStats.h>
#include <cellui/StageStats.h>
#include <cellui/InfoModal.h>
#include <cellui/FormModal.h>
#include <cellui/PopupMenu.h>
#include <cellui/DialogNode.h>
#include <cellui/ModalDialog.h>

#include <cellui/BackendChoice.h>
#include <cellui/Daemon.h>
#include <cellui/KeyStrokeNames.h>
#include <cellui/PlainText.h>
#include <cellui/term/Sgr.h>
#include <cellui/Version.h>
#include <cellui/NoScreenBackend.h>
#ifdef CELLUI_HAS_VULKAN
#include <cellui/vulkan/Open.h>
#endif
#ifndef _WIN32
#include <cellui/LineBackend.h>
#endif
#ifdef CELLUI_HAS_GTK
#include <cellui/gtk/Window.h>
#endif
#ifdef CELLUI_HAS_WIN32
#include <cellui/win32/Window.h>
#endif
#ifndef _WIN32
#include <cellui/term/TerminalSession.h>
#endif

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <string_view>

namespace cellui {

// The display's charts behind one stable object: widgets keep a reference to
// it, and it follows the display when its pictures, cell size or scale change.
class Application::DisplayCharts : public Charts {
 public:
  void reset(std::shared_ptr<const Charts> charts) { inner_ = std::move(charts); }

  int sparklineSteps(const Plane & plane, int rows) const override { return inner_->sparklineSteps(plane, rows); }
  int traceSteps(const Plane & plane, int rows) const override { return inner_->traceSteps(plane, rows); }

  std::shared_ptr<HeatmapChart> heatmap(Plane & parent, int grid_cols, int grid_rows) const override {
    return inner_->heatmap(parent, grid_cols, grid_rows);
  }
  void drawSparkline(Plane & plane, int row, int col, int rows, const std::vector<SparklineReading> & readings, const SparklineLook & look,
                     int clip_top, int clip_bottom, uint64_t id) const override {
    inner_->drawSparkline(plane, row, col, rows, readings, look, clip_top, clip_bottom, id);
  }
  void drawTrace(Plane & plane, int row, int col, int rows, int cols, std::span<const float> values, const TraceLook & look, int clip_top,
                 int clip_bottom, uint64_t id) const override {
    inner_->drawTrace(plane, row, col, rows, cols, values, look, clip_top, clip_bottom, id);
  }
  void drawWaveformRow(Plane & plane, int row, int col, int width, const std::vector<float> & slices, const WaveformLook & look) const override {
    inner_->drawWaveformRow(plane, row, col, width, slices, look);
  }
  void drawGraph(Plane & plane, int row, int col, int rows, int cols, const GraphDrawing & graph, const GraphLook & look, uint64_t id) const override {
    inner_->drawGraph(plane, row, col, rows, cols, graph, look, id);
  }

 private:
  std::shared_ptr<const Charts> inner_;
};

namespace {

// The backend of `kind`; `light` is whether its display is light. `editable` is whether the terminal can be
// addressed, so that the line prompt is edited in place.
std::unique_ptr<Backend> openOne(BackendKind kind, const ApplicationOptions & options, [[maybe_unused]] bool editable, bool & light, std::string * error) {
  switch (kind) {
    case BackendKind::WINDOW: {
#if defined(CELLUI_HAS_GTK)
      gtk::WindowOptions window_options;
      window_options.title = options.title;
      auto window = gtk::Window::open(window_options, error);
#elif defined(CELLUI_HAS_WIN32)
      win32::WindowOptions window_options;
      window_options.title = options.title;
      window_options.may_use_worker = true;
      auto window = win32::Window::open(window_options, error);
#else
      if (error) *error = "this build has no window backend";
      return nullptr;
#endif
#if defined(CELLUI_HAS_GTK) || defined(CELLUI_HAS_WIN32)
      if (window) {
        if (auto bg = window->display().default_bg) light = bg->luminance() > 0.2f;
      }
      return window;
#endif
    }
    case BackendKind::VULKAN: {
#ifdef CELLUI_HAS_VULKAN
      auto backend = vulkan::openBackend(options.title, error, true);
      if (backend) {
        if (auto bg = backend->display().default_bg) light = bg->luminance() > 0.2f;
      }
      return backend;
#else
      if (error) *error = "this build has no Vulkan backend";
      return nullptr;
#endif
    }
    case BackendKind::TERMINAL: {
#ifndef _WIN32
      term::SessionOptions session_options;
      if (options.dither) session_options.dither = *options.dither;
      session_options.may_use_worker = true;
      auto session = term::TerminalSession::open(session_options, error);
      if (session) light = session->capabilities().appearance == term::Appearance::LIGHT;
      return session;
#else
      (void)options;
      if (error) *error = "there is no terminal backend on Windows";
      return nullptr;
#endif
    }
    case BackendKind::LINE: {
      light = false;
#ifndef _WIN32
      if (editable) {
        auto backend = std::make_unique<LineBackend>();
        if (!backend->ok()) {
          if (error) *error = "the line platform needs a terminal on stdin";
          return nullptr;
        }
        return backend;
      }
#endif
      return std::make_unique<NoScreenBackend>(true);
    }
    case BackendKind::HEADLESS:
      light = false;
      return std::make_unique<NoScreenBackend>(false);
    case BackendKind::AUTO: break;
  }
  if (error) *error = "no backend";
  return nullptr;
}

}  // namespace

struct Application::Startup {
  std::unique_ptr<Backend> backend;
  std::vector<std::string> arguments;
  ApplicationOptions options;
  PlatformSelection platform;
  bool light = false;
  std::string error;

  // A start that failed: no screen and no input, so the program's widgets and commands are objects that do
  // nothing until run() says why.
  static Startup failed(ApplicationOptions && options, std::string error) {
    if (error.empty()) error = "no display could be opened";
    return {nullptr, {}, std::move(options), {BackendKind::HEADLESS, "the start failed"}, false, std::move(error)};
  }
};

Application::Application(Startup && startup)
    : Application(startup.backend ? std::move(startup.backend) : std::make_unique<NoScreenBackend>(false, 0, false), std::move(startup.arguments),
                  std::move(startup.options), std::move(startup.platform), startup.light) {
  error_ = std::move(startup.error);
}

Application::Application(int argc, char ** argv, ApplicationOptions base) : Application(start(argc, argv, std::move(base))) {}

std::unique_ptr<Application> Application::opened(Startup && startup, std::string * error) {
  if (!startup.error.empty()) {
    if (error) *error = startup.error;
    return nullptr;
  }
  return std::unique_ptr<Application>(new Application(std::move(startup)));
}

std::unique_ptr<Application> Application::open(int argc, char ** argv, std::string * error) {
  return open(argc, argv, ApplicationOptions{}, error);
}

std::unique_ptr<Application> Application::open(int argc, char ** argv, ApplicationOptions base, std::string * error) {
  return opened(start(argc, argv, std::move(base)), error);
}

std::unique_ptr<Application> Application::open(ApplicationOptions options, std::string * error) {
  return opened(start(std::move(options)), error);
}

Application::Startup Application::start(int argc, char ** argv, ApplicationOptions options) {
  std::vector<std::string> rest;
  for (int i = 1; i < argc; i++) {
    std::string_view arg = argv[i];
    std::string_view name;
    bool is_ui = false;
    if (arg == "--ui") {
      is_ui = true;
      if (i + 1 >= argc) {
        return Startup::failed(std::move(options), "--ui needs a platform: auto, terminal, window, line or headless");
      }
      name = argv[++i];
    } else if (arg.substr(0, 5) == "--ui=") {
      is_ui = true;
      name = arg.substr(5);
    }
    if (arg == "--daemon") {
      options.daemon = true;
      continue;
    }
    if (!is_ui && (arg == "--log-file" || arg == "--pid-file" || arg.substr(0, 11) == "--log-file=" || arg.substr(0, 11) == "--pid-file=")) {
      bool log = arg.substr(0, 10) == "--log-file";
      std::string value;
      if (arg.size() > 10 && arg[10] == '=') {
        value = std::string(arg.substr(11));
      } else if (i + 1 < argc) {
        value = argv[++i];
      } else {
        return Startup::failed(std::move(options), std::string(arg) + " needs a file name");
      }
      (log ? options.log_file : options.pid_file) = value;
      continue;
    }
    if (!is_ui && (arg == "--theme" || arg.substr(0, 8) == "--theme=")) {
      if (arg == "--theme") {
        if (i + 1 >= argc) {
          return Startup::failed(std::move(options), "--theme needs a name: dark or light");
        }
        options.theme = argv[++i];
      } else {
        options.theme = std::string(arg.substr(8));
      }
      Theme probe;
      if (!Theme::byName(options.theme, probe)) {
        return Startup::failed(std::move(options), "unknown --theme '" + options.theme + "': use dark or light");
      }
      continue;
    }
    if (!is_ui) {
      rest.emplace_back(arg);
      continue;
    }
    if (!parseBackendKind(name, options.ui)) {
      return Startup::failed(std::move(options), "unknown --ui '" + std::string(name) + "': use auto, terminal, window, vulkan, line or headless");
    }
  }
  Startup startup = start(std::move(options));
  startup.arguments = std::move(rest);
  return startup;
}

Application::Startup Application::start(ApplicationOptions options) {
  // An explicit request always wins: the program's, then CELLUI_PLATFORM; --daemon is a request for headless.
  BackendKind requested = options.ui;
  std::string source = "requested by --ui";
  if (requested == BackendKind::AUTO) {
    bool understood = true;
    requested = platformFromEnvironment(&understood);
    if (!understood) {
      return Startup::failed(std::move(options), "unknown CELLUI_PLATFORM '" + std::string(std::getenv("CELLUI_PLATFORM")) + "': use auto, terminal, window, vulkan, line or headless");
    }
    source = "requested by CELLUI_PLATFORM";
  }
  if (options.daemon) {
    if (requested != BackendKind::AUTO && requested != BackendKind::HEADLESS) {
      return Startup::failed(std::move(options), "--daemon runs headless; it cannot be combined with --ui " + std::string(backendName(requested)));
    }
    requested = BackendKind::HEADLESS;
    source = "requested by --daemon";
  }
  if ((!options.log_file.empty() || !options.pid_file.empty()) && !options.daemon) {
    return Startup::failed(std::move(options), "--log-file and --pid-file need --daemon");
  }
  BackendEnvironment environment = probeBackendEnvironment();
  std::vector<BackendKind> candidates = backendCandidates(requested, environment);
  // Detached before any thread or descriptor of the program exists; the launching process waits for run() to say it is up.
  std::string detach;
  if (options.daemon && !daemonize(options.log_file, options.pid_file, &detach)) return Startup::failed(std::move(options), detach);
  std::string failure;
  for (BackendKind kind : candidates) {
    std::string why;
    bool light = false;
    if (auto backend = openOne(kind, options, dumbRule(environment).empty(), light, &why)) {
      std::string rule = source;
      if ((requested == BackendKind::TERMINAL || requested == BackendKind::LINE) && kind == BackendKind::LINE && !dumbRule(environment).empty()) rule = source + ": " + selectPlatform(requested, environment).rule;
      if (requested == BackendKind::AUTO) {
        rule = kind == BackendKind::TERMINAL ? "a terminal that can be addressed"
               : kind == BackendKind::LINE   ? dumbRule(environment)
                                             : "built and a display is there";
        if (!failure.empty()) rule += ", after " + failure;
      }
      return {std::move(backend), {}, std::move(options), {kind, rule}, light, {}};
    }
    failure += (failure.empty() ? "" : "; ") + std::string(backendName(kind)) + ": " + why;
  }
  return Startup::failed(std::move(options), failure);
}

std::unique_ptr<Application> Application::adopt(std::unique_ptr<Backend> backend, ApplicationOptions options) {
  return std::unique_ptr<Application>(new Application(std::move(backend), {}, std::move(options), {BackendKind::TERMINAL, "adopted"}, false));
}

struct Application::Apart {
  StepPacer pacer;
  LinkMonitor costs{{}, graphicalCadence()};
  LinkStatus link;  // the backend's and the one of `costs`, together
  Connection turn;
  bool forced = false;  // a frame is due though nothing was committed
  // A frame that has been on its way for a second (LinkStatus::stalled), and the timer that looks for one.
  std::optional<RenderWorker::TimePoint> stalled;
  uint64_t stall_changes = 0;
  Connection stall_timer;
  bool watching = false;
};

namespace {
constexpr std::chrono::seconds kStalledAfter{1};
constexpr auto kPrefixEchoDelay = std::chrono::seconds(1);

// Backends that a stuck thread is still using, for as long as the process lives.
void keepForever(std::unique_ptr<Backend> backend) {
  static auto & kept = *new std::vector<std::unique_ptr<Backend>>;
  kept.push_back(std::move(backend));
}
}  // namespace

struct Application::Deadlines final : EventSource {
  Application & app;
  explicit Deadlines(Application & a) : app(a) { }
  std::optional<TimePoint> next() const {
    std::optional<TimePoint> due;
    auto sooner = [&](std::optional<TimePoint> at) {
      if (at && (!due || *at < *due)) due = at;
    };
    if (!app.escape_echoed_) sooner(app.key_reader_.indicatorDue());
    sooner(app.key_reader_.escapeDue());
    if (!app.quitting_) sooner(app.prompt_due_);
    sooner(app.tooltips_->due());
    if (app.apart_) sooner(app.apart_->pacer.due());
    return due;
  }
  std::optional<TimePoint> prepare(std::vector<Wait> &) override {
    const auto due = next();
    return due ? std::optional<TimePoint>(app.eventLoop().systemTime(*due)) : std::nullopt;
  }
  bool check(std::span<const Wait>) override {
    const auto due = next();
    return due && app.now() >= *due;
  }
  // Each looks at its own time again: input that came in this turn may have settled it. The tooltip is looked at in every
  // turn (what it is for may have changed), and is here only to end the wait.
  void dispatch() override {
    app.expireEscape();
    app.echoEscape();
    if (app.prompt_due_ && !app.quitting_ && app.now() >= *app.prompt_due_) {
      app.prompt_due_.reset();
      app.console_->showPrompt();
    }
  }
  // A key it lets go may open a dialog, where Escape is waited for as well.
  bool reentrant() const override { return true; }
};

Application::Application(std::unique_ptr<Backend> backend, std::vector<std::string> arguments, ApplicationOptions options, PlatformSelection platform, bool light)
    : backend_(std::move(backend)),
      known_(backend_->takeState()),
      arguments_(std::move(arguments)),
      own_theme_(!options.styles),
      styles_(options.styles ? std::move(options.styles) : std::make_unique<StyleProvider>()),
      kind_(platform.kind),
      rule_(std::move(platform.rule)),
      light_(light),
      ui_context_(std::make_shared<UiContext>(std::move(options.app_context))),
      root_plane_(known_.display.rows, known_.display.cols, *styles_, ui_context_),
      feedback_(std::make_shared<FrameFeedback>()),
      renderer_(known_.frames_on_worker ? nullptr : std::make_unique<FrameRenderer>(root_plane_.sceneOwner(), *backend_, feedback_)),
      worker_(known_.frames_on_worker ? std::make_unique<RenderWorker>(*backend_, root_plane_.sceneOwner(), feedback_,
                                                                       [&loop = backend_->eventLoop()] { loop.wake(); })
                                      : nullptr),
      apart_(known_.frames_apart || known_.frames_on_worker ? std::make_unique<Apart>() : nullptr),
      charts_(std::make_unique<DisplayCharts>()),
      dispatcher_(std::make_unique<InputDispatcher>(own_root_widget_)),
      keymap_override_(options.keymap),
      app_name_(options.title),
      app_version_(options.version),
      frame_requests_(backend_->eventLoop(), [this] {
        requestAutonomousFrame();
        // A writer's publish is a commit of its own, which no step of ours has to follow.
        // The worker hears of it by itself.
        if (apart_ && !worker_) backend_->requestAutonomousFrame();
      }, worker_ ? worker_->requester() : FrameRequester()) {
  if (apart_) {
    apart_->turn = backend_->eventLoop().onFrame([this] { ownStep(); });
    updateApartLink();
  }
  own_root_widget_.setUiContext(uiContext());
  if (const char * path = std::getenv("CELLUI_LATENCY_STATS"); path && *path) LatencyStats::enable();
  backend_->setEventHandler([this](const BackendEvent & event) {
    std::optional<InputLatency> latency;
    if (event.type == BackendEvent::Type::INPUT) latency.emplace(event.input.getTimestamp());
    handle(event);
    // These say nothing that a frame shows, unless a handler asks for one.
    if (event.type != BackendEvent::Type::LINK && event.type != BackendEvent::Type::FULLSCREEN && event.type != BackendEvent::Type::FAILURE &&
        event.type != BackendEvent::Type::VISIBLE) requestFrame();
  });
  deadlines_ = backend_->eventLoop().add(std::make_shared<Deadlines>(*this));
  inbox_ = std::make_unique<ThreadInbox>(backend_->eventLoop(), own_root_widget_);
  poster_state_->sink = [this](std::function<void()> fn) { return inbox_->post(UiTask{std::move(fn)}); };
  task_handler_ = own_root_widget_.on<UiTask>([this](const UiTask & task, EventContext &) {
    task.fn();
    requestFrame();
    return Handled::yes;
  });
  styles_->quality_reduced_motion_ = renderingBudget().quality.reduced_motion;
  if (own_theme_) applyTheme(options.theme);
  configurePlane();
  makeTooltipService();
  dispatcher_->setDragDropEnabled(display().drag_drop);
  // A bare Escape waits for the key after it, in case it was an Alt prefix,
  // unless what has the focus wants it at once, or the palette or a modal dialog is up.
  key_reader_.takeEscape = [this](const Input & escape) {
    Widget * focused = dispatcher_->focused();
    if (!palette_.isOpen() && !dispatcher_->activeModal() && (!focused || !focused->wantsBareEscape())) return false;
    escape_given_to_widget_ = !palette_.isOpen() && !dispatcher_->activeModal();
    tooltips_->dismiss();
    dispatcher_->offer(escape);
    return true;
  };
  key_reader_.escapeFolded = [this](const Input &) {
    Widget * focused = dispatcher_->focused();
    if (escape_given_to_widget_ && focused && focused->wantsBareEscape()) focused->bareEscapeBecameMeta();
    escape_given_to_widget_ = false;
  };
  key_reader_.escapeStood = [this] {
    clearEscapeEcho();
    Widget * focused = dispatcher_->focused();
    if (escape_given_to_widget_ && focused && focused->wantsBareEscape()) focused->bareEscapeStood();
    escape_given_to_widget_ = false;
  };
  commands_.defineBuiltin("command-palette", "Search the commands and run one", [this] { openCommandPalette(); });
  keymap_.bind(KeymapProfile::TERMINAL, "M-x", Command{"command-palette"});
  keymap_.bind(KeymapProfile::DESKTOP, "Ctrl+Shift+P", Command{"command-palette"});
  // Emacs's C-l: a terminal's screen can be damaged from outside (a message written over it, a
  // resize that left debris), so the next frame is drawn whole, pictures included.
  commands_.defineBuiltin("redraw-screen", "Draw the whole screen again", [this] {
    redrawScreen();
    requestFrame();
  });
  keymap_.bind(KeymapProfile::TERMINAL, "C-l", Command{"redraw-screen"});
  // The default way to leave. A program's "quit" replaces it (to ask about unsaved work, say), and its own
  // bindings take these keys over.
  commands_.defineBuiltin("quit", "Leave the program", [this] { quit(); });
  keymap_.bindDefault(KeymapProfile::TERMINAL, "C-x C-c", Command{"quit"});
  keymap_.bindDefault(KeymapProfile::DESKTOP, "Ctrl+Q", Command{"quit"});
  // Controls on a plane without a Widget (such as a menu bar) use the same commands as the palette.
  uiContext()->setCommandInvoker([this](const Command & command) {
    executeOrReport(command);
    return true;
  });
  uiContext()->setCommandBindingProvider([this](const Command & command) { return bindingFor(command); });
  uiContext()->setMenuChooser([this](const std::vector<std::string> & choices, int selected, int row, int col) {
    PopupMenu menu(widgets(), root(), backend_->eventLoop(), choices);
    menu.setSelected(selected);
    menu.setAnchor(row, col);
    return menu.showModal();
  });
  uiContext()->setFormAsker([this](const std::string & title, const std::vector<UiContext::FormEntry> & entries) -> std::optional<std::vector<std::string>> {
    std::vector<FormField> fields;
    for (auto & entry : entries) {
      FormField field;
      field.label = entry.label;
      field.initial = entry.text;
      field.required = true;
      field.check = entry.check;
      fields.push_back(std::move(field));
    }
    FormModal form(widgets(), root(), backend_->eventLoop(), title, std::move(fields));
    if (form.showModal() != 0) return std::nullopt;
    return form.texts();
  });
  uiContext()->setCommandTextProvider([this](const Command & command) {
    // A built-in's words give way to the source's, where it has a command of the name.
    const bool replaced = builtinQuit(command.name) && sourceLists(command.name);
    CommandText text;
    if (!replaced) text = {commands_.label(command), commands_.description(command)};
    if (text.label.empty() && command_source_.label) text.label = command_source_.label(command.name);
    if (text.description.empty() && command_source_.description) text.description = command_source_.description(command.name);
    return text;
  });
  installRootHandlers();
  if (kind_ == BackendKind::LINE) {
    auto & screenless = static_cast<NoScreenBackend &>(*backend_);
    prompting_ = screenless.inputIsTerminal();
    OutputWidth width = outputWidth();
    [[maybe_unused]] bool edited = false;
#ifndef _WIN32
    // A terminal that can be addressed knows its own width.
    if (auto * line = dynamic_cast<LineBackend *>(backend_.get())) {
      edited = true;
      const int columns = line->columns();
      if (columns > 0) width = {columns, "the terminal"};
    }
#endif
    output_width_ = width.columns;
    LineShell::Context context;
    context.app_name = app_name_;
    context.app_version = app_version_;
    context.platform = backendName(kind_);
    ascii_output_ = true;
    context.ascii = ascii_output_;
    if (const char * term = std::getenv("TERM")) context.term = term;
    context.width = width.columns;
    context.width_source = width.source;
    context.rule = rule_;
    shell_ = std::make_unique<LineShell>(shellHost(), std::move(context));
    console_ = std::make_unique<PlainConsole>(stdout, "> ");
#ifndef _WIN32
    if (edited) {
      // The prompt is edited where it stands: the console draws around it, and Tab completes the program's commands.
      auto & line = static_cast<LineBackend &>(*backend_);
      prompting_ = true;
      // A terminal that speaks no UTF-8: plain ASCII where it names no set, else the lines go out in its own set.
      ascii_output_ = line.encoding() == LineBackend::Encoding::ASCII;
      shell_->setAscii(ascii_output_);
      if (line.encoding() == LineBackend::Encoding::OTHER) console_->setEncoder([&line](const std::string & text) { return line.encode(text); });
      line.prompt().setPrompt("> ");
      line.prompt().setHost({[this] { return shell_->names(); }});
      console_->setLive(&line);
      // Colour as the terminal can show it, which is told by the environment (the line has no screen to ask).
      const term::ColorDepth depth = term::colorDepthFromEnvironment();
      console_->setStyler([this, depth](const StyledLine & styled) { return term::renderSgr(styled, *styles_, depth); });
    }
#endif
  }
}

// What the line prompt sees of the program's commands: commands(), then the command source's.
LineShell::Host Application::shellHost() {
  LineShell::Host host;
  host.names = [this] {
    std::vector<std::string> names = commandNamesShown();
    // The palette has no screen to open on, and the prompt has a quit of its own where the program has none.
    names.erase(std::remove_if(names.begin(), names.end(),
                               [this](const std::string & name) { return name == "command-palette" || (builtinQuit(name) && !sourceLists(name)); }),
                names.end());
    return names;
  };
  host.description = [this](const std::string & name) {
    return uiContext()->commandText(Command{name}).description;
  };
  host.detail = [this](const std::string & name) { return commands_.detail(name); };
  // commands()'s own, rather than the built-in quit where the source has one.
  auto own = [this](const std::string & name) { return commands_.has(name) && !(builtinQuit(name) && sourceLists(name)); };
  host.accepts_args = [this, own](const std::string & name) {
    if (own(name)) return commands_.acceptsArgs(name);
    return command_source_.accepts_args && command_source_.accepts_args(name);
  };
  host.execute = [this, own](const std::string & name, const std::string & args, const LineShell::Say & say) {
    const LineShell::Say * outer = say_;
    say_ = &say;
    bool ran;
    if (own(name)) ran = commands_.execute(name, args);
    else if (command_source_.execute_with_args) ran = command_source_.execute_with_args(name, args);
    else ran = command_source_.execute && command_source_.execute(name);
    say_ = outer;
    return ran;
  };
  return host;
}

void Application::print(const std::string & text) {
  if (say_) {
    (*say_)(text);
    return;
  }
  switch (kind_) {
    case BackendKind::LINE:
      // A terminal that can be addressed and speaks UTF-8 shows it: only what could act as a control sequence goes.
      if (ascii_output_) for (const std::string & line : wrapPlain(toAscii(text), output_width_)) console_->writeLine(line);
      else for (const std::string & line : wrapDisplay(toPrintable(text), output_width_)) console_->writeLine(line);
      // More may follow: the prompt waits until it has been quiet for a moment.
      if (prompt_due_) prompt_due_ = now() + kPromptQuiet;
      break;
    case BackendKind::HEADLESS: {
      auto now = std::chrono::system_clock::now();
      auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(now.time_since_epoch()).count() % 1000;
      std::time_t t = std::chrono::system_clock::to_time_t(now);
      std::tm parts{};
#ifdef _WIN32
      localtime_s(&parts, &t);
#else
      localtime_r(&t, &parts);
#endif
      char stamp[16];
      std::strftime(stamp, sizeof stamp, "%H:%M:%S", &parts);
      // A log keeps what was said, accents and all; only what could act as a control sequence goes.
      std::string printable = toPrintable(text);
      for (size_t start = 0; start <= printable.size();) {
        size_t end = printable.find('\n', start);
        if (end == std::string::npos) end = printable.size();
        std::fprintf(stderr, "[%s.%03d] %.*s\n", stamp, static_cast<int>(ms), static_cast<int>(end - start), printable.c_str() + start);
        start = end + 1;
      }
      std::fflush(stderr);
      break;
    }
    default: message.emit(text); break;
  }
}

void Application::showMessage(const std::string & title, const std::string & text) {
  if (!hasScreen()) {
    print(text);
    return;
  }
  InfoModal(widgets(), root(), backend_->eventLoop(), title, text).showModal();
}

void Application::printLines(const std::vector<StyledLine> & lines) {
  // What could act as a control sequence goes; the rest is kept (ASCII at the plain prompt, and at the edited one where its set is).
  auto printable = [this](const StyledLine & line) {
    StyledLine out;
    for (const StyledSpan & s : line.spans) out.spans.push_back({ascii_output_ ? toAscii(s.text) : toPrintable(s.text), s.role, s.color});
    return out;
  };
  switch (kind_) {
    case BackendKind::LINE:
      // Inside a command: it has said something, so the shell says no "ok".
      if (say_ && shell_) shell_->noteSaid();
      for (const StyledLine & line : lines) console_->writeStyled(printable(line));
      if (prompt_due_) prompt_due_ = now() + kPromptQuiet;
      break;
    default: {
      std::string text;
      for (const StyledLine & line : lines) text += (text.empty() ? "" : "\n") + line.plain();
      print(text);
      break;
    }
  }
}

void Application::runLine(const std::string & line) {
  console_->lineTaken();
  prompt_due_.reset();
  bool keep_going = shell_->runStyled(line, [this](const StyledLine & out) { console_->writeStyled(out); });
  if (!keep_going) {
    quit(0);
    return;
  }
  if (!prompting_) return;
  // An empty line ran nothing, so there is nothing to wait for: the prompt comes back at once.
  if (line.find_first_not_of(" \t\r\n") == std::string::npos) {
    console_->showPrompt();
    return;
  }
  // Not at once: the command may have set something going whose output should come before the prompt.
  prompt_due_ = now() + kPromptQuiet;
}

// On the root of the widget tree: the palette ahead of everything while it is
// open, then the key after a prefix (capture, ahead of the focused widget),
// and the keymap for a key the focused widget left (bubble), unless the
// program offers keys to it itself (KeymapOrder::PROGRAM).
void Application::installRootHandlers() {
  installRootHandlers(*root_widget_);
}

void Application::installRootHandlers(Widget & root) {
  std::vector<Connection> root_handlers;
  auto yes = [](bool taken) { return taken ? Handled::yes : Handled::no; };
  root_handlers.push_back(root.on<Command>([this, yes](const Command & command, EventContext &) {
    return yes(uiContext()->invokeCommand(command));
  }));

  // A widget drew: a frame is due. Never taken, so a program's own handler hears it too.
  root_handlers.push_back(root.on<Invalidated>([this](const Invalidated &, EventContext &) {
    if (rendering_frame_) requestAutonomousFrame();
    else requestFrame();
    return Handled::no;
  }));
  root_handlers.push_back(root.on<KeyDown>([this, yes](const KeyDown & e, EventContext &) {
    if (palette_.isOpen()) {
      paletteResult(palette_.key(e));
      return Handled::yes;
    }
    return yes(prefixedKey(e));
  },
                                            Phase::capture));
  root_handlers.push_back(root.on<Paste>([this, yes](const Paste & e, EventContext &) {
    if (!palette_.isOpen()) return Handled::no;
    paletteResult(palette_.paste(e.text));
    return Handled::yes;
  },
                                            Phase::capture));
  root_handlers.push_back(root.on<CopyToClipboard>([this](const CopyToClipboard & e, EventContext &) {
    setClipboardText(e.text);
    return Handled::yes;
  }));
  root_handlers.push_back(root.on<KeyUp>([this, yes](const KeyUp &, EventContext &) { return yes(palette_.isOpen()); }, Phase::capture));
  root_handlers.push_back(root.on<MouseDown>([this](const MouseDown & e, EventContext &) {
    if (!palette_.isOpen()) return Handled::no;
    if (e.button == 1) paletteResult(palette_.press(e.row, e.col));
    return Handled::yes;
  },
                                              Phase::capture));
  root_handlers.push_back(root.on<MouseMove>([this](const MouseMove & e, EventContext &) {
    if (!palette_.isOpen()) return Handled::no;
    if (e.buttons & 1u) paletteResult(palette_.drag(e.row, e.col));
    return Handled::yes;
  },
                                              Phase::capture));
  root_handlers.push_back(root.on<MouseUp>([this](const MouseUp & e, EventContext &) {
    if (!palette_.isOpen()) return Handled::no;
    if (e.button == 1) paletteResult(palette_.click(e.row, e.col));
    return Handled::yes;
  },
                                            Phase::capture));
  root_handlers.push_back(root.on<Wheel>([this](const Wheel & e, EventContext &) {
    if (!palette_.isOpen()) return Handled::no;
    if (e.dy != 0) paletteResult(palette_.wheel(e.dy > 0));
    return Handled::yes;
  },
                                          Phase::capture));
  root_handlers.push_back(root.on<KeyDown>([this, yes](const KeyDown & e, EventContext &) {
    return yes(keymap_order_ == KeymapOrder::AFTER_FOCUS && keyBinding(e));
  }));
  dispatcher_->setRootHandlers(root, std::move(root_handlers));
}

namespace {

// The stroke a key is bound as. On the terminal keymap Meta is Alt (M-x), however the terminal sent it.
uint64_t strokeOf(const KeyDown & e, KeymapProfile profile) {
  Modifiers mods = e.mods;
  if (profile == KeymapProfile::TERMINAL && mods.meta) {
    mods.alt = true;
    mods.meta = false;
  }
  return KeyStroke::pack(e.key, mods);
}

}  // namespace

bool Application::prefixedKey(const KeyDown & e) {
  // The Shift of a sequence's second key comes ahead of it.
  if (!pending_prefix_ || isModifierKey(e.key)) return false;
  uint64_t prefix = *pending_prefix_;
  dropPrefix();
  uint64_t stroke = strokeOf(e, profile());
  // A started sequence takes the key after it, bound or not, so a half-typed prefix never does something else.
  if (const Command * command = keymap_.lookupPrefixed(prefix, stroke, profile())) {
    Command binding = *command;
    runBinding(std::move(binding));
  } else {
    message.emit(KeyStroke::describe({prefix, stroke}, profile()) + " is undefined");
  }
  return true;
}

bool Application::keyBinding(const KeyDown & e) {
  uint64_t stroke = strokeOf(e, profile());
  if (keymap_.isPrefix(stroke, profile())) {
    dropPrefix();
    pending_prefix_ = stroke;
    // Emacs's echo-keystrokes: a sequence typed without a pause says nothing, so a quit leaves no half of itself on screen.
    prefix_echo_ = eventLoop().addTimer(now() + kPrefixEchoDelay, [this] {
      prefix_echo_.disconnect();
      if (!pending_prefix_) return;
      prefix_echoed_ = true;
      message.emit(KeyStroke::describe({*pending_prefix_}, profile()) + "-");
      requestFrame();
    });
    return true;
  }
  if (const Command * command = keymap_.lookup(stroke, profile())) return runBinding(*command);
  return false;
}

bool Application::execute(const Command & command) {
  return !command.empty() && dispatch(command, command_source_.execute);
}

bool Application::dispatch(const Command & command, const std::function<bool(const std::string &)> & source) {
  const bool builtin = builtinQuit(command.name);
  if (!builtin && commands_.execute(command)) return true;
  if (source && source(command.name)) return true;
  return builtin && commands_.execute(command);
}

bool Application::sourceLists(const std::string & name) const {
  if (!command_source_.names) return false;
  const std::vector<std::string> names = command_source_.names();
  return std::find(names.begin(), names.end(), name) != names.end();
}

void Application::executeOrReport(const Command & command) {
  if (!command.empty() && !execute(command)) message.emit("No command " + command.name);
}

bool Application::runBinding(Command command) {
  return !command.empty() && dispatch(command, command_source_.run_binding ? command_source_.run_binding : command_source_.execute);
}

std::string Application::bindingFor(const std::string & command) const {
  std::string binding = command_source_.binding ? command_source_.binding(command) : std::string();
  if (binding.empty()) binding = keymap_.bindingFor(command, uiContext()->keymapProfile());
  return binding;
}

// commands()'s names, then the command source's that are not among them.
std::vector<std::string> Application::commandNamesShown() const {
  std::vector<std::string> names = commands_.names();
  if (command_source_.names) {
    for (std::string & name : command_source_.names()) {
      if (!commands_.has(name)) names.push_back(std::move(name));
    }
  }
  return names;
}

void Application::dropPrefix() {
  pending_prefix_.reset();
  prefix_echo_.disconnect();
  if (std::exchange(prefix_echoed_, false)) message.emit("");
}

void Application::openCommandPalette() {
  dropPrefix();
  std::vector<std::string> names = commandNamesShown();
  std::vector<PaletteEntry> entries;
  for (const std::string & name : names) {
    std::string description = uiContext()->commandText(Command{name}).description;
    entries.push_back({name, std::move(description), bindingFor(name)});
  }
  palette_.open(std::move(entries));
  if (!palette_node_)
    palette_node_ = std::make_unique<DialogNode>(widgets(), palette_dialog_, [this] { return palette_.isOpen() && !widgets().activeModal(); });
  layoutPalette();
}

void Application::layoutPalette() {
  if (palette_.isOpen()) palette_.show(root_plane_, rows(), cols());
}

void Application::paletteResult(CommandPalette::Result result) {
  if (result == CommandPalette::Result::NONE) {
    layoutPalette();  // the new query or selection
    return;
  }
  Command command;
  if (result == CommandPalette::Result::CHOSEN && palette_.chosen()) command = Command{palette_.chosen()->name};
  // Closed before the command runs, which may open something of its own.
  palette_.close();
  executeOrReport(command);
}

void Application::redrawScreen() {
  forceFrame();
  tellBackend(RedrawScreen{});
}
void Application::setClipboardText(const std::string & text) { backend_->send(SetClipboardText{text}); }
void Application::setNativeSelection(bool on) {
  if (!display().toolkit_selection) {
    backend_->send(SetNativeSelection{on});
    return;
  }
  if (bool(selection_) == on) return;
  selection_ = on ? std::make_unique<DialogSelection>() : nullptr;
  selection_changed_ = true;
  requestFrame();
}
// A drag begun on a dialog's control, a scrollbar say, is the dialog's to its release and selects nothing.
bool Application::forControl(const Input & in) {
  const int id = in.getId();
  if (id != Key::Button1 && id != Key::Motion) return false;
  const bool release = in.getKind() == Input::Kind::RELEASE;
  if (id == Key::Button1 && !release) {
    const ModalDialog * dialog = dispatcher_->activeModal();
    on_control_ = dialog && dialog->pointerControl().contains(in.getY(), in.getX());
    return on_control_;
  }
  const bool its = on_control_;
  if (id == Key::Button1) on_control_ = false;
  return its;
}

void Application::setPointerDetail(bool hover, bool shapes) { backend_->send(SetPointerDetail{hover, shapes}); }
void Application::setQualityPin(std::optional<QualityLevel> pin) {
  if (apart_) apart_->costs.pinQuality(pin);
  tellBackend(SetQualityPin{pin});
}
void Application::setCadencePin(std::optional<CadenceDivisor> pin) {
  if (apart_) apart_->costs.pinCadence(pin);
  tellBackend(SetCadencePin{pin});
}

bool Application::setFullscreen(bool on) {
  if (!display().fullscreen) return false;
  backend_->send(SetFullscreen{on});
  return true;
}

// What is asked for in a frame is the next one of something that moves.
bool Application::pausedWhileUnseen() {
  if (unseen_) paused_ = true;
  return unseen_;
}

void Application::requestFrame() {
  if (rendering_frame_ && pausedWhileUnseen()) return;
  if (LatencyStats::enabled() && !frame_asked_) frame_asked_ = LatencyStats::Clock::now();
  if (apart_) apart_->pacer.request();
  else backend_->requestFrame();
}

void Application::requestAutonomousFrame() {
  if (pausedWhileUnseen()) return;
  if (apart_) apart_->pacer.requestAutonomous();
  else backend_->requestAutonomousFrame();
}

const LinkStatus & Application::linkStatus() const { return apart_ ? apart_->link : known_.link; }

RenderingBudget Application::renderingBudget() const {
  RenderingBudget budget = renderingBudgetFor(linkStatus());
  // On a display each cost is met with what it is made of: what the application does, or what is drawn of it. A link is
  // relieved by both.
  if (!apart_ || known_.link.cadence.kind == PresentationKind::TRANSPORT) return budget;
  const QualityBudget frames = renderingBudgetFor(known_.link).quality;
  budget.quality = renderingBudgetFor(apart_->costs.status()).quality;
  budget.quality.backdrop_mode = frames.backdrop_mode;
  budget.quality.picture_quality = frames.picture_quality;
  budget.quality.pointer_shapes = frames.pointer_shapes;
  return budget;
}

// The two costs as one status: the longer cadence and the lower level.
void Application::updateApartLink() {
  LinkMonitor & costs = apart_->costs;
  const CadenceBudget & cadence = known_.link.cadence;
  if (cadence.refresh_hz && (cadence.refresh_hz != costs.status().cadence.refresh_hz || cadence.refresh_source != costs.status().cadence.refresh_source))
    costs.setGraphicalRefresh(*cadence.refresh_hz, cadence.refresh_source);
  const LinkStatus & own = costs.status();
  LinkStatus link = known_.link;
  link.quality_level = std::max(link.quality_level, own.quality_level);
  link.quality_available |= own.quality_available;
  link.revision += own.revision + apart_->stall_changes;
  link.stalled |= apart_->stalled.has_value();
  const auto theirs = cadence.autonomousInterval(), ours = own.cadence.autonomousInterval();
  if (theirs && ours && cadence.refresh_hz && *ours > *theirs) link.cadence = own.cadence;
  apart_->link = std::move(link);
  apart_->pacer.setInterval(apart_->link.cadence.autonomousInterval());
}

Application::~Application() {
  const bool stuck = worker_ && !worker_->stop();
  if (const char * path = std::getenv("CELLUI_LATENCY_STATS"); path && *path) {
    if (FILE * out = std::fopen(path, "a")) {
      std::fputs(LatencyStats::report().c_str(), out);
      std::fclose(out);
    }
  }
  uiContext()->setCommandInvoker({});
  uiContext()->setCommandBindingProvider({});
  uiContext()->setCommandTextProvider({});
  // A worker still holding a poster finds it closed; the inbox goes after it can no longer be reached.
  {
    std::lock_guard<std::mutex> lock(poster_state_->mutex);
    poster_state_->sink = nullptr;
  }
  if (!stuck) return;
  std::fprintf(stderr, "%s: the display has not taken a frame for %d s; leaving its thread behind\n",
               app_name_.empty() ? "cellui" : app_name_.c_str(), static_cast<int>(RenderWorker::kStopWithin.count()));
  backend_->setEventHandler({});
  backend_->leaveBehind();
  if (stuck_renderer_) stuck_renderer_();
  keepForever(std::move(backend_));
}

const Charts & Application::charts() const { return *charts_; }

// The display's own colours decide: a terminal of 16 or 8 colours gets a theme
// made of them, any other the modern look, light on a light background.
void Application::applyTheme(const std::string & name) {
  const DisplayInfo & display = known_.display.info;
  Theme theme;
  if (!name.empty() && Theme::byName(name, theme)) {
    theme_name_ = name;
  } else if (display.palette_colours == 16) {
    theme = Theme::ansi16(display.default_fg, display.default_bg);
    theme_name_ = "ansi16";
  } else if (display.palette_colours == 8) {
    theme = Theme::ansi16(display.default_fg, display.default_bg, true);
    theme_name_ = "ansi8";
  } else {
    bool light = display.default_bg && display.default_bg->luminance() > 0.2f;
    theme = light ? Theme::light() : Theme::dark();
    theme_name_ = light ? "light" : "dark";
  }
  styles_->applyTheme(theme);
  stylesChanged();
}

Widget & Application::screen() {
  if (!screen_) {
    screen_ = std::make_unique<Widget>(root_plane_);
    screen_->attach(*root_widget_);
    screen_->resize(rows(), cols());
  }
  return *screen_;
}

void Application::syncQualityMotion() {
  const bool reduced = renderingBudget().quality.reduced_motion;
  if (styles_->quality_reduced_motion_ == reduced) return;
  const bool was = styles_->reducedMotion();
  styles_->quality_reduced_motion_ = reduced;
  if (was == styles_->reducedMotion()) return;
  motion_change_pending_ = true;
  stylesChanged();
}

void Application::stylesChanged() {
  root_plane_.restyleSlots();
  // Widgets that drew themselves from the style draw again, and a frame shows it.
  dispatcher_->broadcast(StylesChanged{});
  if (palette_.isOpen()) layoutPalette();
  requestFrame();
}

bool Application::setTheme(const std::string & name) {
  Theme probe;
  if (!own_theme_ || !Theme::byName(name, probe)) return false;
  applyTheme(name);
  root_plane_.invalidateSharedImages();
  return true;
}

void Application::configurePlane() {
  const DisplayInfo & display = known_.display.info;
  if (display.default_fg && display.default_bg) root_plane_.setDefaultColors(*display.default_fg, *display.default_bg);
  root_plane_.setDisplayScale(display.display_scale);
  root_plane_.setHdrPictures(display.hdr_pictures);
  root_plane_.setPngUploads(display.png_uploads);
  root_plane_.setProportionalText(display.proportional_text);
  root_plane_.setFrostedPopups(display.frosted_popups);
  root_plane_.setDisplayReportsCapsLock(display.caps_lock_key);
  root_plane_.setTextMeasure([measure = known_.display.text](const std::string & text, const TextStyle & style, const TextEmphasis & emphasis, double scale) {
    return measure->width(text, style, emphasis, scale);
  });
  root_plane_.setMaxFontScale(display.max_font_scale);
  root_plane_.setWholeFontScales(display.whole_font_scales);
  root_plane_.setSmoothScroll(display.smooth_scroll);
  root_plane_.setCellBlocks(display.cell_blocks);
  root_plane_.setGlides(worker_ != nullptr);
  root_plane_.setCellBorders(display.cell_borders);
  uiContext()->setKeymapProfile(keymap_override_.value_or(display.keymap_profile));
  root_plane_.setThemedBases(true);
  key_reader_.setEscapeAsMeta(display.escape_as_meta);
  if (display.pictures && display.cell_px_height > 0 && display.cell_px_width > 0) {
    root_plane_.setCellPixelSize(display.cell_px_height, display.cell_px_width);
  } else {
    root_plane_.setCellPixelSize(0, 0);
  }
  charts_->reset(known_.display.charts);
}

void Application::setRootWidget(Widget & root) {
  invalidateRenderingCostHistory();
  root.setUiContext(uiContext());
  root_widget_ = &root;
  if (screen_) screen_->attach(root);
  tooltips_.reset();  // before the dispatcher it reads
  dispatcher_.reset();
  dispatcher_ = std::make_unique<InputDispatcher>(root);
  makeTooltipService();
  dispatcher_->setDragDropEnabled(display().drag_drop);
  aimAt();
  installRootHandlers();
}

bool Application::registerWidgetRoot(Widget & root) {
  if (!dispatcher_->registerRoot(root)) return false;
  root.setUiContext(uiContext());
  installRootHandlers(root);
  return true;
}

void Application::setKeymapProfile(KeymapProfile profile) {
  keymap_override_ = profile;
  uiContext()->setKeymapProfile(profile);
}

void Application::resizeTo(int rows, int cols) {
  if (rows == this->rows() && cols == this->cols()) return;
  invalidateRenderingCostHistory();
  root_plane_.resize(rows, cols);
  if (screen_) screen_->resize(rows, cols);
  layoutPalette();
  // Before the program's own layout: what is open over it (a modal dialog) follows the screen too.
  dispatcher_->broadcast(Resize{rows, cols});
  resized.emit(rows, cols);
}

void Application::handle(const BackendEvent & event) {
  switch (event.type) {
    case BackendEvent::Type::CLOSE:
      if (quit_on_close_) quit();
      closed.emit();
      break;
    case BackendEvent::Type::RESIZE:
      forceFrame();
      resizeTo(event.rows, event.cols);
      break;
    case BackendEvent::Type::DISPLAY:
      if (!event.display) break;
      known_.display = *event.display;
      forceFrame();
      invalidateRenderingCostHistory();
      configurePlane();
      resizeTo(known_.display.rows, known_.display.cols);
      layoutPalette();
      display_changed.emit();
      break;
    case BackendEvent::Type::INPUT: {
      if (selection_) selection_->shown(feedback_->text());
      if (selection_ && !forControl(event.input) && selection_->input(event.input, *backend_, root_plane_)) {
        selection_changed_ = true;
        break;
      }
      // Through the reader, which folds a bare Escape and the key after it into one Meta key.
      key_reader_.push(event.input);
      Input in(0, -1, -1, false, false, false, false);
      // The worker may have gone on since, if this thread was busy: what counts is what was there when the person acted.
      if (worker_) {
        auto shown = feedback_->at(event.input.getTimestamp());
        dispatcher_->setHitAreas(std::move(shown.areas));
        root_plane_.setShownScrolls(std::move(shown.scrolls));
      } else {
        aimAt(event.generation);
      }
      while (key_reader_.next(&in)) offerInput(in);
      root_plane_.setShownScrolls(std::nullopt);
      aimAt();
      break;
    }
    case BackendEvent::Type::PASTE:
      if (!uiContext()->insertIntoReader(event.text)) {
        std::string line = event.text;
        std::replace(line.begin(), line.end(), '\n', ' ');
        // Nothing wants text: Ctrl+V is the program's own key (its paste command).
        if (dispatcher_->paste(Paste{ std::move(line) }) == Handled::no && event.from_shortcut) {
          Input press = keyInput('v', kModCtrl, Input::Kind::PRESS);
          offerInput(press);
          offerInput(keyInput('v', kModCtrl, Input::Kind::RELEASE));
        }
      }
      break;
    case BackendEvent::Type::COMPOSITION: compose(Composition{event.text, event.start, event.length}); break;
    case BackendEvent::Type::LINE:
      if (shell_ && !quitting_) runLine(event.text);
      break;
    case BackendEvent::Type::POINTER_LEAVE:
      tooltips_->pointerLeft();
      dispatcher_->pointerLeft();
      pointer_left.emit();
      requestFrame();
      break;
    case BackendEvent::Type::LINK: {
      if (!event.link) break;
      const bool worth_showing = event.link->revision != known_.link.revision;
      // The backend may draw the same scene another way at another level.
      if (event.link->quality_level != known_.link.quality_level) forceFrame();
      known_.link = *event.link;
      if (apart_) updateApartLink();
      syncQualityMotion();
      if (worth_showing) link_changed.emit(linkStatus());
      break;
    }
    case BackendEvent::Type::FULLSCREEN: known_.fullscreen = event.fullscreen; break;
    // Said on stderr, as there is no screen to say it on.
    case BackendEvent::Type::FAILURE:
      std::fprintf(stderr, "%s: %s%s\n", app_name_.empty() ? "cellui" : app_name_.c_str(), event.text.c_str(), event.fatal ? " (giving up)" : "");
      if (event.fatal) quit(1);
      break;
    case BackendEvent::Type::VISIBLE:
      unseen_ = !event.visible;
      if (!unseen_ && std::exchange(paused_, false)) requestAutonomousFrame();
      break;
    case BackendEvent::Type::FOCUS:
      styles_->window_focused = event.focused;
      if (!event.focused) dropComposition();
      focus_changed.emit(event.focused);
      break;
    default: break;
  }
  checkComposition();
}

Application::Composing Application::textTarget() const {
  Composing target;
  target.palette = palette_.isOpen();
  if (!target.palette) target.dialog = dispatcher_->activeModal();
  if (!target.palette && !target.dialog) {
    target.reader = ui_context_->readerActive();
    if (!target.reader) {
      if (Widget * focused = dispatcher_->focused()) {
        target.widget = focused;
        target.life = focused->life();
      }
    }
  }
  return target;
}

void Application::compose(const Composition & composed) {
  checkComposition();
  if (palette_.isOpen()) {
    palette_.compose(composed.text, composed.start, composed.length);
    layoutPalette();
    requestFrame();
  } else if (dispatcher_->activeModal() || !ui_context_->composeInReader(composed.text, composed.start, composed.length)) {
    dispatcher_->composition(composed);
  }
  if (composed.text.empty()) composing_.reset();
  else composing_ = textTarget();
}

// Whatever lost the input since the last look, the field with composed text drops it.
void Application::checkComposition() {
  if (!composing_) return;
  const Composing now = textTarget();
  const bool same = now.palette == composing_->palette && now.dialog == composing_->dialog && now.reader == composing_->reader &&
                    now.widget == composing_->widget;
  const bool held = now.palette ? palette_.composing()
                    : now.dialog ? now.dialog->composing()
                    : now.reader ? ui_context_->readerComposing()
                                 : now.widget && now.widget->composing();
  if (!same || !held) dropComposition();
}

void Application::dropComposition() {
  if (!composing_) return;
  const Composing old = *std::exchange(composing_, std::nullopt);
  const Composition end;
  if (old.palette) {
    palette_.compose("", 0, 0);
    if (palette_.isOpen()) layoutPalette();
  } else if (old.dialog) {
    // A closed dialog is gone, fields and all.
    if (dispatcher_->modalOpen(old.dialog)) old.dialog->compose(end);
  } else if (old.reader) {
    ui_context_->composeInReader("", 0, 0);
  } else if (old.widget && !old.life.expired()) {
    old.widget->postDirect(end);
  }
  backend_->send(ClearComposition{});
  requestFrame();
}

void Application::makeTooltipService() {
  tooltips_ = std::make_unique<TooltipService>(root_plane_, *dispatcher_, [this] { requestFrame(); });
}

// What the tooltips make of an input: the pointer at rest shows one, a key, a click or the wheel hides it.
void Application::offerInput(const Input & in) {
  const auto now = this->now();
  tooltips_->setEnabled(!palette_.isOpen());
  const int id = in.getId();
  if (id == Key::Motion) {
    tooltips_->pointerMoved(in.getY(), in.getX(), dispatcher_->pressedButtons() != 0, now);
  } else if (id != Key::Resize && in.getKind() != Input::Kind::RELEASE) {
    tooltips_->dismiss();  // a key, a button or the wheel
  }
  dispatchInput(in);
  if (id == Key::CapsLock && in.getKind() != Input::Kind::RELEASE && !palette_.isOpen() && !dispatcher_->activeModal()) {
    // A widget that takes Caps Lock as a key (it or one around the focus) leaves the display's lock off, unless the palette or
    // a dialog has the key: what is typed there is text, and the lock is the person's.
    for (Widget * w = dispatcher_->focused(); w; w = w->parent()) {
      if (w->capsLockKey()) {
        backend_->send(ReleaseCapsLock{});
        break;
      }
    }
  }
  tooltips_->focusMayHaveChanged(now, id >= Key::Button1 && id <= Key::Button11);
}

void Application::dispatchInput(const Input & in) {
  if (escape_echoed_ && !key_reader_.escapePending()) {
    // The key the Escape waited for: the echo goes before what that key has to say.
    escape_echoed_ = false;
    message.emit("");
  }
  if (input_hook_ && input_hook_(in)) return;
  if (dispatcher_->offer(in) == Handled::yes) return;
  // Tab that nothing took walks the focus, as in any toolkit.
  if (in.getId() == Key::Tab && in.getKind() != Input::Kind::RELEASE && !in.hasCtrl() && !in.hasAlt()) {
    if (in.hasShift()) dispatcher_->focusPrev();
    else dispatcher_->focusNext();
  }
}

namespace {

// Invalidation while preparing/rendering a frame is a continuation, not a
// new explicit request. Preserve the state across nested frame dispatch.
struct RenderingFrame {
  bool & flag;
  bool previous;
  explicit RenderingFrame(bool & f) : flag(f), previous(f) { flag = true; }
  ~RenderingFrame() { flag = previous; }
};

}  // namespace

void Application::invalidateRenderingCostHistory() {
  FeatureStageCapture::discardActive();
  if (apart_) apart_->costs.invalidateRenderingCostHistory();
  tellBackend(ForgetRenderingCosts{});
}

void Application::aimAt(std::optional<uint64_t> generation) {
  dispatcher_->setHitAreas(feedback_->areasOf(generation.value_or(feedback_->report().generation)));
}

void Application::present() {
  const auto now = std::chrono::duration_cast<std::chrono::microseconds>(this->now().time_since_epoch()).count();
  const auto begun = std::chrono::steady_clock::now();
  FeatureStageCapture stages;
  frameStep(now, false);
  if (apart_) {
    forceFrame();
    apart_->forced = false;
    requestRender(true);
    return;
  }
  const FrameRenderer::Step step{begun, stages};
  renderer_->force();
  renderer_->render(now, &step);
  aimAt();
}

bool Application::frameStep(int64_t frame_time_us, bool asked) {
  const auto begun = LatencyStats::Clock::now();
  if (const auto since = std::exchange(frame_asked_, std::nullopt); since && asked) LatencyStats::add(Latency::FRAME_WAIT, begun - *since);
  RenderingFrame rendering(rendering_frame_);
  if (asked) {
    // A program that skips frames with nothing new still shows a tooltip that opened or closed, and a slot that was
    // opened or changed gets its commit, without which its writer would wait.
    const bool tooltip_changed = tooltips_->takeChanged();
    if (frame_hook_ && !frame_hook_() && !tooltip_changed && !selection_changed_ && !motion_change_pending_ && !root_plane_.slotsChanged()) return false;
  }
  steps_++;
  motion_change_pending_ = false;
  const auto now = this->now();
  if (clock_driven_ && !apart_) frame_time_us = std::chrono::duration_cast<std::chrono::microseconds>(now.time_since_epoch()).count();
  // Retain the idle-jump guard but allow the elapsed time of a deliberately
  // slow cadence, so an animation does not slow down merely because of a pin.
  const auto interval = linkStatus().cadence.autonomousInterval();
  const double max_step = interval ? std::max(0.1, std::chrono::duration<double>(*interval).count()) : 0.1;
  const double seconds = last_frame_us_ ? std::clamp(static_cast<double>(frame_time_us - *last_frame_us_) / 1e6, 0.0, max_step) : 0.0;
  last_frame_us_ = frame_time_us;
  tooltips_->setEnabled(!palette_.isOpen());
  tooltips_->tick(now);
  tooltips_->takeChanged();  // this step commits it
  checkComposition();
  dispatcher_->broadcast(FrameStarted{seconds});
  frame_started.emit(seconds);
  // The open palette's list eases where the display scrolls smoothly: it moves with each step and asks for the next.
  if (palette_.isOpen() && palette_.animating()) {
    StageTimer timer(Stage::SCROLL_EASING);
    palette_.tick(seconds);
    layoutPalette();
    if (palette_.animating()) requestAutonomousFrame();
  }
  if (before_refresh_) before_refresh_();
  selection_changed_ = false;
  if (root_plane_.flushScene([this](bool changed) { return frameNotes(changed); }) && LatencyStats::enabled()) {
    if (worker_) worker_->committed(LatencyStats::Clock::now());
    else renderer_->committed(LatencyStats::Clock::now());
  }
  LatencyStats::addSince(Latency::FRAME_STEP, begun);
  return true;
}

void Application::tellBackend(const BackendRequest & request) {
  if (worker_ && aboutFrames(request)) worker_->send(request);
  else backend_->send(request);
}

void Application::forceFrame() {
  if (apart_) apart_->forced = true;
  if (worker_) worker_->force();
  else renderer_->force();
}

void Application::requestRender(bool urgent) {
  if (worker_) {
    worker_->request(urgent);
    watchFrame();
  } else if (urgent) {
    backend_->requestFrame();
  } else {
    backend_->requestAutonomousFrame();
  }
}

void Application::watchFrame() {
  if (std::exchange(apart_->watching, true)) return;
  apart_->stall_timer = eventLoop().addTimer(now() + kStalledAfter, [this] { checkFrame(); });
}

void Application::checkFrame() {
  apart_->watching = false;
  const auto since = worker_->frameSince();
  if (!since || apart_->stalled) return;
  const auto left = *since + kStalledAfter - std::chrono::steady_clock::now();
  if (left > left.zero()) {
    apart_->watching = true;
    apart_->stall_timer = eventLoop().addTimer(now() + left, [this] { checkFrame(); });
    return;
  }
  if (!worker_->tellWhenDone()) return;
  apart_->stalled = since;
  apart_->stall_changes++;
  updateApartLink();
  link_changed.emit(linkStatus());
}

void Application::takeWorkerNews() {
  if (!worker_) return;
  if (auto link = worker_->link()) handle(BackendEvent::makeLink(std::move(*link)));
  if (!apart_->stalled || worker_->frameSince() == apart_->stalled) return;
  apart_->stalled.reset();
  apart_->stall_changes++;
  updateApartLink();
  link_changed.emit(linkStatus());
}

// A step of the application's own, when its pace allows one.
void Application::ownStep() {
  takeWorkerNews();
  StepPacer & pacer = apart_->pacer;
  pacer.reported(feedback_->report());
  aimAt();
  const auto due = pacer.due();
  if (!due || now() < *due) return;
  const bool urgent = pacer.urgent();
  const auto begun = now();
  const auto time = pacer.begin(begun);
  FeatureStageCapture stages;
  const uint64_t before = root_plane_.sceneOwner().sequence();
  const bool taken = frameStep(std::chrono::duration_cast<std::chrono::microseconds>(time.time_since_epoch()).count(), true);
  const auto ended = now();
  pacer.ended(ended);
  if (root_plane_.sceneOwner().sequence() != before || std::exchange(apart_->forced, false)) requestRender(urgent);
  if (!taken || !stages.valid()) return;
  const uint64_t revision = apart_->costs.status().revision;
  apart_->costs.observeRenderingCost(ended, {std::chrono::duration<double, std::milli>(ended - begun).count(), std::nullopt, stages.costs()});
  updateApartLink();
  if (apart_->costs.status().revision == revision) return;
  syncQualityMotion();
  link_changed.emit(linkStatus());
}

// What has the input now says where text goes: the palette, a dialog, an open prompt (whose plane has a caret of its own)
// or the focused widget.
std::shared_ptr<const FrameNotes> Application::frameNotes(bool changed) {
  auto notes = std::make_shared<FrameNotes>();
  const ModalDialog * dialog = dispatcher_->activeModal();
  const CellArea control = dialog ? dialog->pointerControl() : CellArea{};
  if (control != std::exchange(told_control_, control)) tellBackend(SetSelectionExclusion{control});
  notes->covered = palette_.isOpen() || dialog;
  if (palette_.isOpen()) notes->text_at = palette_.textCursor();
  else if (dialog) notes->text_at = dialog->textCursor();
  else if (!ui_context_->readerActive()) {
    if (const Widget * focused = dispatcher_->focused()) notes->text_at = focused->textCursor();
  }
  if (selection_) {
    selection_->shown(feedback_->text());
    notes->selection = selection_->state(styles_->highlight_bg_color);
  }
  if (known_.wants_frame_info && focus_name_) notes->focus = focus_name_();
  // The planes are the same as long as nothing was written.
  if (notes_sent_ && notes_sent_->sameInput(*notes) && (!changed || !known_.wants_frame_info)) return nullptr;
  if (known_.wants_frame_info) notes->planes = root_plane_.describe();
  return notes_sent_ = std::move(notes);
}

void Application::wireLoop() {
  if (!worker_) backend_->setFrameHandler([this](int64_t frame_time_us) {
    if (apart_) {
      renderer_->render(frame_time_us);
      return;
    }
    // Drawing is a part of the frame here: what the display is late with, the animations are late with too, and still move
    // by as much as the time that passed.
    const auto begun = std::chrono::steady_clock::now();
    FeatureStageCapture stages;
    if (!frameStep(frame_time_us, true)) return;
    const FrameRenderer::Step step{begun, stages};
    renderer_->render(frame_time_us, &step);
    aimAt();
  });
  EventLoop & loop = backend_->eventLoop();
  loop.setBefore([this] { return before_turn_ ? before_turn_() : -1; });
  loop.setAfter([this](bool woken) {
    tooltips_->tick(now());
    if (after_turn_) after_turn_(woken);
  });
}

bool Application::step(StepMode mode) {
  if (mode == StepMode::WAIT && !begun_) {
    if (!begin()) return false;
  } else {
    wireLoop();
  }
  return backend_->eventLoop().iterate(mode == StepMode::WAIT && !quitting_);
}

int Application::settle(int max_turns) {
  wireLoop();
  EventLoop & loop = backend_->eventLoop();
  int turns = 0;
  while (turns < max_turns) {
    const size_t steps = steps_;
    const bool ready = loop.iterate(false);
    turns++;
    if (!ready && steps == steps_) break;
  }
  return turns;
}

bool Application::begin() {
  if (!error_.empty()) {
    if (!quitting_) std::fprintf(stderr, "%s: %s\n", app_name_.empty() ? "cellui" : app_name_.c_str(), error_.c_str());
    exit_status_ = 1;
    quitting_ = true;
    return false;
  }
  wireLoop();
  requestFrame();
  exit_status_ = 0;
  quitting_ = false;
  begun_ = true;
  // A daemon is up once it is about to wait for its first event.
  daemonStarted();
  if (shell_ && prompting_) {
    print(app_version_.empty() ? app_name_ + ": help lists the commands" : app_name_ + " " + app_version_ + ": help lists the commands");
    console_->showPrompt();
  }
  return true;
}

int Application::run() {
  if (!begin()) return exit_status_;
  EventLoop & loop = backend_->eventLoop();
  loop.run();
  loop.setBefore(nullptr);
  loop.setAfter(nullptr);
  begun_ = false;
  return exit_status_;
}

void Application::clearEscapeEcho() {
  if (!escape_echoed_) return;
  escape_echoed_ = false;
  message.emit("");
}

// A bare Escape no key followed in time is a lone Escape (KeyReader::setEscapeDeadline()).
void Application::setClock(std::shared_ptr<UiClock> clock) {
  ui_context_->setClock(std::move(clock));
  backend_->eventLoop().setClock(ui_context_->clock());
  clock_driven_ = dynamic_cast<ManualClock *>(ui_context_->clock().get()) != nullptr;
  key_reader_.now = [this] { return now(); };
}

void Application::expireEscape() {
  auto due = key_reader_.escapeDue();
  if (!due || now() < *due) return;
  // The "ESC-" echo goes first: what the expiry lets a widget say must not be wiped by it.
  clearEscapeEcho();
  Input in(0, -1, -1, false, false, false, false);
  while (key_reader_.next(&in)) offerInput(in);
  requestFrame();
}

// Emacs's "ESC-" in the echo area while a bare Escape waits for the key it may be the Meta of.
void Application::echoEscape() {
  auto due = key_reader_.indicatorDue();
  if (due && !escape_echoed_ && now() >= *due) {
    escape_echoed_ = true;
    message.emit("ESC-");
    requestFrame();
  }
}

void Application::quit(int status) {
  exit_status_ = status;
  quitting_ = true;
  backend_->eventLoop().quitAll();
}

}  // namespace cellui

namespace cellui {

ActionResult Application::PaletteDialog::performPart(const std::string & id, const ActionRequest & request) {
  ActionResult result = app.palette_.performPart(id, request);
  if (result != ActionResult::Applied) return result;
  app.paletteResult(app.palette_.takeChosen() ? CommandPalette::Result::CHOSEN : CommandPalette::Result::NONE);
  return result;
}

}  // namespace cellui
