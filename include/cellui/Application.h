#pragma once

#include <cellui/Backend.h>
#include <cellui/BackendChoice.h>
#include <cellui/StyledText.h>
#include <cellui/SurfacePlane.h>
#include <cellui/Charts.h>
#include <cellui/ThreadPosts.h>
#include <cellui/UiPoster.h>
#include <cellui/CommandPalette.h>
#include <cellui/CommandRegistry.h>
#include <cellui/FrameRequest.h>
#include <cellui/InputDispatcher.h>
#include <cellui/LineShell.h>
#include <cellui/PlainConsole.h>
#include <cellui/KeyReader.h>
#include <cellui/Keymap.h>
#include <cellui/Shortcut.h>
#include <cellui/Signal.h>
#include <cellui/StyleProvider.h>
#include <cellui/TooltipService.h>
#include <cellui/Widget.h>
#include <cellui/term/ImageEncoder.h>

#include <chrono>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace cellui {

// What a program chooses about its display, for one that reads its own command
// line (Application::open(argc, argv) fills the first two from `--ui` and
// `--theme`).
struct ApplicationOptions {
  BackendKind ui = BackendKind::AUTO;
  // The title of a window display (a terminal has none), and the name `version` shows at a line prompt.
  std::string title = "cellui";
  // The program's version, for `version` at a line prompt; empty says only the name.
  std::string version;
  // `--daemon`: run headless, detached from the terminal (fork before any thread exists, so
  // open() is to be called first thing). `log_file` is where its stderr goes (appended; empty:
  // /dev/null), `pid_file` where its process id is written.
  bool daemon = false;
  std::string log_file;
  std::string pid_file;
  // A Theme::byName() name; empty follows the display. Ignored with `styles`.
  std::string theme;
  // The style provider every plane draws with, for a program with colours of
  // its own (a class derived from StyleProvider, whose colours are then the
  // program's to set). Empty: a plain one in `theme`.
  std::unique_ptr<StyleProvider> styles;
  // The object planes carry for the program (UiContext::appContext()); it can
  // also be given later (uiContext()->setAppContext()).
  std::shared_ptr<void> app_context;
  // The keymap profile to use instead of the display's own.
  std::optional<KeymapProfile> keymap;
  // How what has to meet a terminal's palette (Sixel pictures) is dithered.
  std::optional<term::Dither::Method> dither;
};

// Whether Application::step() waits for something to happen.
enum class StepMode { POLL, WAIT };

// A program's whole connection to the display: it opens the backend (a
// terminal or a window, whichever the machine and the command line ask for),
// owns the screen-sized root plane, the input dispatcher and the loop, keeps
// the root plane the size of the display, and draws a frame whenever
// something asked for one. The program names no platform and no backend; it
// builds its widgets on root(), lays them out from rows() and cols() (and
// again on `resized`), and calls run().
//
//   cellui::Application app(argc, argv);
//   Table table(app.screen(), app.charts());
//   auto resized = app.resized.connect([&](int rows, int cols) { table.resize(rows, cols); });
//   auto save = app.command("save", "Save the file", {.terminal = "C-x C-s", .desktop = "Ctrl+S"}, [&] { ... });
//   return app.run();  // a failed start is said on stderr here, and returned as 1
//
// It also does what every program on cellui does with the display it got: the
// plane's attributes from DisplayInfo (colours, scale, pictures, keymap
// profile), a theme to suit the display's colours (`--theme` names one),
// escape-as-Meta key reading, Tab to move the focus, paste into an open text
// field, the window's focus in the style provider, and drag and drop.
//
// And it runs the program's commands: named actions (commands()) that the keys
// bound to them (keymap()) and the command palette run. A key goes to the
// focused widget first; one it does not take is looked up in the keymap, and
// one nothing takes moves the focus if it is Tab or Shift+Tab. A prefix (C-x)
// takes the key after it whatever has the focus. "command-palette",
// "redraw-screen" and "quit" (C-x C-c, Ctrl+Q) are built in; a program's command
// of the same name replaces one (quit also by one the command source runs). A program's bindings take the
// built-in quit's keys over; one that leaves under another name (asking about unsaved work, say) still has to
// replace "quit", which the palette otherwise offers. While the palette is open it has every key and pointer event, Escape
// included at once.
//
// The command line: `--ui auto|terminal|window|vulkan|line|headless` (or `--ui=...`) picks the
// platform, `auto` (the default) being a window where the build has one and a
// display is there, the terminal otherwise, and the line prompt where the terminal cannot be
// addressed (BackendChoice.h). CELLUI_PLATFORM names one the same way where the command line and
// the program do not. `--daemon` (`--log-file F`, `--pid-file F`) is headless, detached.
// `--theme dark|light` overrides the theme. Everything else is left in arguments() for
// the program.
//
// The line and headless platforms have no screen: the root plane is 0 by 0 and nothing is drawn.
// The program is its commands. Headless reads nothing and runs until SIGTERM or SIGINT; line
// reads lines from stdin in the terminal's own cooked mode and runs each as a command
// (LineShell.h), printing plain ASCII (print()).
//
// What a program waits for besides the display (audio or MIDI descriptors, sockets, timers) are sources of eventLoop(),
// where the display's own input is one too. run() drives that loop; a program that wants to do it itself writes
// `while (!app.quitting()) app.step(StepMode::WAIT);` instead. The program's own colours, object and key handling go in
// through ApplicationOptions and setInputHook().
class Application {
 public:
  // Opens the display `argv` asks for, with `base` as the options `argv` adds to. It always constructs: where
  // the display cannot be started, error() says why, there is no screen, and run() returns 1 without running.
  Application(int argc, char ** argv, ApplicationOptions base = {});
  // Why the start failed; empty when it did not.
  const std::string & error() const { return error_; }
  // Opens the display `argv` asks for. nullptr, with *error set, when a named
  // backend cannot start, when none of the automatic candidates can, or when
  // `--ui` is not understood.
  static std::unique_ptr<Application> open(int argc, char ** argv, std::string * error = nullptr);
  // The same, with `base` (a title, say) as the options `argv` then adds to.
  static std::unique_ptr<Application> open(int argc, char ** argv, ApplicationOptions base, std::string * error = nullptr);
  // The same for a program that has read its own command line.
  static std::unique_ptr<Application> open(ApplicationOptions options, std::string * error = nullptr);
  // The same over a backend the caller opened (a test's).
  static std::unique_ptr<Application> adopt(std::unique_ptr<Backend> backend, ApplicationOptions options = {});
  ~Application();
  Application(const Application &) = delete;
  Application & operator=(const Application &) = delete;

  // What was left of the command line once the toolkit's options were taken,
  // without the program name.
  const std::vector<std::string> & arguments() const { return arguments_; }

  // The screen-sized root plane to build widgets on, and the root of their
  // tree (attach() a widget to it to give it keys, the mouse and focus).
  SurfacePlane & root() { return root_plane_; }
  const std::shared_ptr<UiContext> & uiContext() const { return ui_context_; }
  // The UI thread's time (UiClock.h): animations, tooltip delays, the escape deadline, the prompt's quiet time. A test
  // sets a ManualClock and moves it with step()/settle(); the frame after it then eases by the time the clock moved,
  // not by the backend's frame times. The backend's pacing and the audio and wall clocks are not UI time.
  UiClock::Clock::time_point now() const { return ui_context_->now(); }
  void setClock(std::shared_ptr<UiClock> clock);
  Widget & widgets() { return *root_widget_; }
  // Makes `root` the root of the widget tree instead of the application's own, for a program whose top-level
  // widget is the one that takes modal dialogs and posted events. Call it before anything uses input().
  void setRootWidget(Widget & root);
  // Additional logical roots share display input/services, but remember their own focus.
  bool registerWidgetRoot(Widget & root);

  InputDispatcher & input() { return *dispatcher_; }
  // The one service that shows the tooltips widgets declare (Widget::setTooltip()): it is fed every input the application
  // sees, ticks in run()'s loop and in present(), and draws its popup above everything. Its delays are set here
  // (setHoverDelay(), setFocusDelay()). setRootWidget() makes a new one.
  TooltipService & tooltips() { return *tooltips_; }
  KeyReader & keyReader() { return key_reader_; }
  // Takes the "ESC-" echo off the echo line, before what an Escape's end has to say is said.
  void clearEscapeEcho();
  // The style provider planes draw with: the one in the options, else the toolkit's.
  StyleProvider & styles() { return *styles_; }
  // The program changed what writers read from styles() (a theme of its own, reduced_motion): every image slot's
  // writer is given a new snapshot of it. applyTheme() says it itself. A change of window_focused is not one: a
  // writer never draws for the focus.
  void stylesChanged();
  // The display's charts. The reference stays valid when the display changes.
  const Charts & charts() const;
  Backend & backend() { return *backend_; }
  // The display as it last said it is. These four change with an event and not in between: what was asked for a moment ago
  // (setFullscreen(), setQualityPin()) shows here once the loop has turned.
  const DisplayInfo & display() const { return known_.display.info; }
  const LinkStatus & linkStatus() const;
  RenderingBudget renderingBudget() const;
  bool fullscreen() const { return known_.fullscreen; }
  // What is asked of the display, each a message that waits for nothing (the Backend functions of the same names say
  // more). setFullscreen() says whether the display can at all; the new size comes as `resized`.
  bool setFullscreen(bool on);
  void setClipboardText(const std::string & text);
  void setNativeSelection(bool on);
  void setPointerDetail(bool hover, bool shapes);
  void setQualityPin(std::optional<QualityLevel> pin);
  void setCadencePin(std::optional<CadenceDivisor> pin);
  // The next frame is drawn in full.
  void redrawScreen();
  // Which backend is running, and whether its display is light (a window by
  // its background colour, a terminal by what it reports it is).
  BackendKind kind() const { return kind_; }
  // The platform and why it was chosen.
  PlatformSelection platform() const { return {kind_, rule_}; }
  // Whether there is a screen to draw on (not the line and headless platforms).
  // Whether a line prompt is shown (the line platform with a terminal on stdin); anywhere else a program's own
  // status lines are better kept off stdout.
  bool hasPrompt() const { return prompting_; }
  // Lines of styled text, for a program with no screen (or any: a display with a screen writes them as one message).
  // Colour only where the display has it (the edited line prompt); the plain prompt and a log get the plain text. Each
  // line is as wide as outputColumns() at most (flowColumns() fits a list to it), and the text is made printable here.
  void printLines(const std::vector<StyledLine> & lines);
  // The width the output is wrapped to on a platform with no screen, in columns.
  int outputColumns() const { return output_width_; }
  // Whether the output is ASCII only (the plain line prompt, or a locale that names no character set): what a program cuts a list with.
  bool asciiOutput() const { return ascii_output_; }
  bool hasScreen() const { return kind_ != BackendKind::LINE && kind_ != BackendKind::HEADLESS; }
  bool light() const { return light_; }
  int rows() const { return root_plane_.getDim().first; }
  int cols() const { return root_plane_.getDim().second; }

  // The display changed size: the root plane already has the new one.
  Signal<int, int> resized;
  // The display's description changed (cell size, scale, pictures): charts()
  // is already the new display's, and widgets that drew pictures draw again.
  Signal<> display_changed;
  // The link's quality, cadence or pins changed, or its description in a way worth showing: linkStatus() has it. Asks for
  // no frame. Measurements alone change linkStatus() without it.
  Signal<const LinkStatus &> link_changed;
  // A frame is about to be drawn: the seconds since the one before (at most a tenth, 0 for the first), for what
  // animates (a table easing to its scroll position). A widget that is still moving asks for the next frame
  // (requestFrame()) from its handler.
  Signal<double> frame_started;
  // The window got or lost the keyboard focus (styles().window_focused is set).
  Signal<bool> focus_changed;
  // The backend reports that the pointer left the display. Keyboard focus is unchanged.
  Signal<> pointer_left;
  // The display went away: the end of input, or the window was closed.
  Signal<> closed;

  // What the application has to say on the echo line: a prefix waiting for its
  // key for a second ("C-x-", as Emacs echoes), a key sequence that is not bound, a bare Escape waiting on a
  // terminal for the key it may be the Meta of ("ESC-"). The program shows it where
  // it shows messages (StatusLine::setMessage()).
  Signal<std::string> message;

  // --- Commands
  // The program's named commands and the keys bound to them (see above).
  // Defines a named command and optionally binds a shortcut in one checked step, and returns it, for a widget to
  // invoke. Returns an empty command (false in a condition) without changing anything if it has no name, is already
  // defined by the program, or any of the shortcut's bindings cannot be made. A built-in's name replaces it.
  Command command(std::string name, std::string description, const Shortcut & shortcut, std::function<void()> fn, std::string label = {}) {
    return command(Command{std::move(name)}, std::move(description), shortcut, std::move(fn), std::move(label));
  }
  Command command(Command action, std::string description, const Shortcut & shortcut, std::function<void()> fn, std::string label = {}) {
    if (action.empty() || (commands_.has(action) && !commands_.isBuiltin(action.name)) || !keymap_.bind(shortcut, action)) return {};
    commands_.define(action, std::move(label), std::move(description), std::move(fn));
    return action;
  }
  CommandRegistry & commands() { return commands_; }
  Keymap & keymap() { return keymap_; }
  // Runs a command by name (commands(), then the command source's); false when there is none.
  bool execute(const Command & command);
  bool execute(const std::string & name) { return execute(Command{name}); }
  // Text for the person using the program, the one way a command says something on every platform:
  // at a line prompt it is printed (ASCII, wrapped to the terminal's width), in a headless program it
  // goes to stderr with a time, and with a screen it is the echo line's `message`. Outside a
  // command (a notification) it is a line of its own that never lands in the middle of another.
  void print(const std::string & text);
  // Tells the user something they close before going on: a box over the screen (InfoModal; `text` is its Markdown),
  // returning once it is closed. With no screen it is printed, without the title.
  void showMessage(const std::string & title, const std::string & text);
  // How `command` is bound on this display ("C-x C-c", "Ctrl+Q"; the command source's, then keymap()'s); "" if it is not.
  std::string bindingFor(const std::string & command) const;
  std::string bindingFor(const Command & command) const { return command.empty() ? std::string{} : bindingFor(command.name); }

  // Commands the program keeps itself, for one whose commands are not all in
  // commands(): spread over several registries, or run differently by what
  // has the focus. The palette lists them with commands()'s, and a name that
  // commands() does not have is run and described by the source. Its binding
  // comes first (a widget may bind a name its own way where it has the focus),
  // then keymap()'s. A part left empty adds nothing.
  struct CommandSource {
    std::function<std::vector<std::string>()> names;
    std::function<std::string(const std::string &)> description;
    std::function<std::string(const std::string &)> binding;
    std::function<bool(const std::string &)> execute;
    // Runs a name a key of keymap() is bound to, where that is not what
    // execute() would run (synth: a key runs the application's own command,
    // the palette the focused widget's first). Empty: execute.
    std::function<bool(const std::string &)> run_binding;
    // For a line prompt, where a command may take the rest of the line it was typed on: whether `name` does, and
    // running it with them (`args` is empty for none). Both empty: none of the source's commands takes any, and
    // execute() runs them.
    std::function<bool(const std::string &)> accepts_args;
    std::function<bool(const std::string & name, const std::string & args)> execute_with_args;
    std::function<std::string(const std::string &)> label = {};
  };
  void setCommandSource(CommandSource source) { command_source_ = std::move(source); }

  // Where keymap() is looked up for a key. AFTER_FOCUS (the default): when the
  // focused widget left it. PROGRAM: only where the program offers it
  // (offerKey()), for one whose bindings come ahead of the focused widget but
  // after layers of its own (synth: an open editor, a prompt that takes every
  // key). Either way the key after a prefix is the prefix's, whatever has the
  // focus, and `message` says "C-x-" once it has waited and what is undefined.
  enum class KeymapOrder { AFTER_FOCUS, PROGRAM };
  void setKeymapOrder(KeymapOrder order) { keymap_order_ = order; }
  // keymap() for `e` now: runs what it is bound to or starts a prefix; false
  // when it is neither.
  bool offerKey(const KeyDown & e) { return keyBinding(e); }
  // Opens the command palette over the bottom of the screen with every command;
  // the chosen one runs once the palette has closed.
  void openCommandPalette();
  bool commandPaletteOpen() const { return palette_.isOpen(); }
  const CommandPalette & commandPalette() const { return palette_; }

  // Offered every key and mouse input before the dispatcher; returns whether
  // it took it. A last resort: a key binding (keymap()) or a capture handler on
  // widgets() does what a program needs without the display's raw input.
  using InputHook = std::function<bool(const Input &)>;
  void setInputHook(InputHook hook) { input_hook_ = std::move(hook); }

  // Set another theme (a Theme::byName() name; false if unknown).
  bool setTheme(const std::string & name);
  // The keymap profile to use instead of the display's, from now on.
  void setKeymapProfile(KeymapProfile profile);

  // Takes what the display says: an input, a resize, a paste, a change of
  // display, the window's focus, the end. The loop does it for the display's
  // events; a program or a test may hand it one of its own.
  void handle(const BackendEvent & event);
  // Draws what the tree shows and gives it to the display (a frame handler
  // does it). `before_refresh` runs first (raise popups); `focus_name` names
  // the focus in a test's view of the frame.
  void present();
  // Call when replacing the active view's content without replacing its root.
  void invalidateRenderingCostHistory();
  void setBeforeRefresh(std::function<void()> hook) { before_refresh_ = std::move(hook); }
  void setFocusName(std::function<std::string()> name) { focus_name_ = std::move(name); }
  // Whether the end of input or a closed window ends run() (the default), or
  // is only said by `closed`.
  void setQuitOnClose(bool quit) { quit_on_close_ = quit; }

  // --- A program's own work in run()'s loop (synth: sources of its own, a frame
  // rate of its own, statistics). Each runs alongside the application's own.
  // As a turn starts: the longest the turn may wait, in milliseconds (negative:
  // as long as it takes; the sooner of this and the application's own wins).
  void setBeforeTurn(std::function<int()> hook) { before_turn_ = std::move(hook); }
  // As a turn ends, with whether a source woke it.
  void setAfterTurn(std::function<void(bool woken)> hook) { after_turn_ = std::move(hook); }
  // When the display lets a frame start: draws what the program has to and
  // says whether there is anything new to show; false skips the frame, so a
  // program that redraws only what changed sends nothing when nothing did.
  // Either way a frame that would show what the last one did is not made.
  void setFrameHook(std::function<bool()> hook) { frame_hook_ = std::move(hook); }

  // Where frames are made by a thread of their own, one that is stuck in a driver cannot be ended. The destructor waits two
  // seconds for it, says so on stderr, calls this and returns. What the thread uses is then left as it is, and it may still
  // be in the driver when the process ends: a program for which that matters can save, log, or end the process at once
  // (std::_Exit()). cellui does neither by itself.
  void setStuckRendererHandler(std::function<void()> handler) { stuck_renderer_ = std::move(handler); }

  // Asks for a frame; call after changing anything outside an input handler
  // (data that arrived). It is shown if something on the screen changed.
  void requestFrame();
  // An animation, meter, scope or other optional update. While the window cannot be seen it waits, as does what a frame
  // asks for to go on with, and one frame is made for them all once it can. Does not bypass
  // the backend's selected cadence; a pending explicit frame includes it.
  void requestAutonomousFrame();
  // An autonomous update from any thread (e.g. a thread drawing an image slot): coalesced, and the frame is asked
  // for on the UI thread, so the backend's pacing and the program's own frame rate decide when it is made. Copy
  // it to the thread; it does nothing once the application is gone.
  FrameRequester frameRequester() const { return frame_requests_.requester(); }
  const FrameRequests & frameRequests() const { return frame_requests_; }
  // Where a worker thread hands the UI a change: see UiPoster. Widgets that draw themselves ask for their frame by
  // themselves (Widget::invalidate()), so a handler of the UI thread, a post from a worker and a theme change all
  // end in one coalesced frame.
  // A widget as large as the display, kept so, to put children in: `Button b(app->screen(), "OK");` is drawn, hit,
  // focused and asked for frames with no attach() call (Widget(ChildOf)). Made on first use; it only
  // encloses, so its own plane draws nothing. There is one on every platform: with no screen (hasScreen()) it is
  // 0 by 0, and widgets made on it work as objects and never appear.
  Widget & screen();
  UiPoster uiPoster() const { return UiPoster(poster_state_); }

  // Runs until quit() or the display closes. Returns the status given to quit(), 0 when the display closed.
  // A frame is asked for when the display reported something (an input, a resize); a source of the program's own
  // or a post from another thread (ThreadInbox) asks for one itself (requestFrame()) when it changed what shows.
  int run();
  // The loop everything runs on. The program's own sources and timers go here, before run() or at any time after; each lasts
  // as long as the Connection it gives, which is best kept beside what the handler uses.
  EventLoop & eventLoop() { return backend_->eventLoop(); }
  // Steps the application without run(), for a test or a program that drives the loop itself, through the same sources,
  // hooks and frame handler run() uses. step() is one turn, which waits for nothing unless told to: it takes what the display has
  // reported, runs the posts of other threads and presents the frame a turn before asked for; it says whether
  // anything was ready. settle() takes turns until one finds nothing to do and presents no frame (at most
  // `max_turns`), and returns how many it took: push a click, settle(), and read the whole frame. A turn that waits begins the
  // application as run() does, if nothing has, and waits for nothing once quitting().
  bool step(StepMode mode = StepMode::POLL);
  int settle(int max_turns = 100);
  // Ends run() with `status`, unwinding any modal runs open above it: one call suffices.
  void quit(int status = 0);
  // Whether quit() was called (or the display closed, or none could be opened) since the application began, and with what status.
  bool quitting() const { return quitting_; }
  int exitStatus() const { return exit_status_; }

 private:
  Application(std::unique_ptr<Backend> backend, std::vector<std::string> arguments, ApplicationOptions options, PlatformSelection platform, bool light);
  void runLine(const std::string & line);
  // The loop's sources, hooks and frame handler: what run(), step() and settle() all go through.
  void wireLoop();
  bool begin();
  void startLinePrompt();
  LineShell::Host shellHost();
  void configurePlane();
  void syncQualityMotion();
  void applyTheme(const std::string & name);
  void offerInput(const Input & input);
  void dispatchInput(const Input & input);
  void makeTooltipService();
  void resizeTo(int rows, int cols);
  void installRootHandlers();
  void installRootHandlers(Widget & root);
  // The key the focused widget left: a binding of the keymap, or the start of a prefix.
  bool keyBinding(const KeyDown & e);
  // The key after a prefix, whatever has the focus.
  bool prefixedKey(const KeyDown & e);
  void layoutPalette();
  void echoEscape();
  void expireEscape();
  void paletteResult(CommandPalette::Result result);
  KeymapProfile profile() const { return uiContext()->keymapProfile(); }

  class DisplayCharts;
  // What opening the display came to: what the constructor takes.
  struct Startup;
  explicit Application(Startup && startup);
  static Startup start(int argc, char ** argv, ApplicationOptions options);
  static Startup start(ApplicationOptions options);
  static std::unique_ptr<Application> opened(Startup && startup, std::string * error);
  std::vector<std::string> commandNamesShown() const;
  // Whether `name` is the toolkit's own quit, which the program's command of that name, wherever it is kept, replaces.
  bool builtinQuit(const std::string & name) const { return name == "quit" && commands_.isBuiltin(name); }
  // Runs commands()'s command, else what `source` makes of the name; the built-in quit only where `source` does not take it.
  bool dispatch(const Command & command, const std::function<bool(const std::string &)> & source);
  bool sourceLists(const std::string & name) const;
  std::string error_;

  std::unique_ptr<Backend> backend_;
  // The last the backend said of itself (DISPLAY, LINK and FULLSCREEN events).
  BackendState known_;
  std::vector<std::string> arguments_;
  bool own_theme_;  // before styles_: the options' styles are moved out in making it
  std::unique_ptr<StyleProvider> styles_;
  BackendKind kind_;
  std::string rule_;
  bool light_;
  std::unique_ptr<class DialogSelection> selection_;  // while text is selected from dialogs
  bool selection_changed_ = false;
  bool on_control_ = false;  // a drag of the left button is a dialog control's
  CellArea told_control_;
  std::shared_ptr<UiContext> ui_context_;
  bool clock_driven_ = false;  // the frames ease by the UI clock (a ManualClock was set)
  SurfacePlane root_plane_;
  // What comes back from the frames, and what makes them of the scene.
  std::shared_ptr<class FrameFeedback> feedback_;
  // One of the two: what makes frames on this thread, or the thread that does.
  std::unique_ptr<class FrameRenderer> renderer_;
  std::unique_ptr<class RenderWorker> worker_;
  // The application's own pace and the measure of its own cost, where frames are made apart (Backend::framesApart()).
  struct Apart;
  std::unique_ptr<Apart> apart_;
  std::unique_ptr<DisplayCharts> charts_;
  Widget own_root_widget_;
  Widget * root_widget_ = &own_root_widget_;
  std::unique_ptr<InputDispatcher> dispatcher_;
  std::unique_ptr<TooltipService> tooltips_;
  InputHook input_hook_;
  KeyReader key_reader_;
  std::optional<KeymapProfile> keymap_override_;
  std::function<void()> before_refresh_;
  std::function<std::string()> focus_name_;
  bool quit_on_close_ = true;
  std::string theme_name_;
  std::optional<int64_t> last_frame_us_;
  bool rendering_frame_ = false;
  bool unseen_ = false, paused_ = false;  // the window cannot be seen; something that moves waits for it
  bool pausedWhileUnseen();
  bool motion_change_pending_ = false;
  // What has the input, and so where composed text is shown: what cursorRequest() asks for the cursor.
  struct Composing {
    bool palette = false, reader = false;
    ModalDialog * dialog = nullptr;
    Widget * widget = nullptr;
    std::weak_ptr<void> life;
  };
  Composing textTarget() const;
  void compose(const Composition & composed);
  void checkComposition();
  void dropComposition();
  std::optional<Composing> composing_;  // while an input method has unfinished text in a field
  std::shared_ptr<const FrameNotes> frameNotes(bool changed);
  bool forControl(const Input & in);
  std::shared_ptr<const FrameNotes> notes_sent_;
  // The frame step: the hook, the animations by the time since the last, the program's drawing, and the commit. `asked` is
  // false for one the hook has no say in. False when it was refused.
  bool frameStep(int64_t frame_time_us, bool asked);
  void ownStep();
  // Points the dispatcher at where the widgets were in a frame (the last shown, without a generation).
  void aimAt(std::optional<uint64_t> generation = std::nullopt);
  void updateApartLink();
  // To what makes the frames, wherever that is.
  void tellBackend(const BackendRequest & request);
  void forceFrame();
  void requestRender(bool urgent);
  // Notices a frame that the display does not take, and what the worker has to say.
  void watchFrame();
  void checkFrame();
  void takeWorkerNews();
  std::function<void()> stuck_renderer_;
  int exit_status_ = 0;
  std::function<int()> before_turn_;
  std::function<void(bool)> after_turn_;
  std::function<bool()> frame_hook_;
  bool escape_echoed_ = false;
  bool escape_given_to_widget_ = false;  // the last taken Escape went to the focused widget
  CommandRegistry commands_;
  Keymap keymap_;
  CommandPalette palette_;
  // The palette as a SemanticDialog: acts on it and then does what the application does for a key (draws, runs the choice).
  struct PaletteDialog final : SemanticDialog {
    explicit PaletteDialog(Application & a) : app(a) {}
    SemanticInfo semantics() const override { return app.palette_.semantics(); }
    std::vector<SemanticPart> semanticParts() const override { return app.palette_.semanticParts(); }
    ActionResult performPart(const std::string & id, const ActionRequest & request) override;
    Application & app;
  } palette_dialog_{*this};
  std::unique_ptr<Widget> palette_node_;  // the palette in the widget tree (DialogNode), made when it first opens; says nothing while closed
  // The prefix key (C-x) of a sequence, while it waits for the key after it.
  std::optional<uint64_t> pending_prefix_;
  // Says "C-x-" once the prefix has waited for its key; the echo is cleared only if it was said.
  Connection prefix_echo_;
  bool prefix_echoed_ = false;
  void dropPrefix();
  CommandSource command_source_;
  KeymapOrder keymap_order_ = KeymapOrder::AFTER_FOCUS;
  // Runs what a key is bound to: commands(), then the source's.
  bool runBinding(Command command);
  void executeOrReport(const Command & command);
  // The line prompt of the line platform.
  std::unique_ptr<LineShell> shell_;
  std::unique_ptr<PlainConsole> console_;
  std::string app_name_;
  std::string app_version_;
  bool prompting_ = false;
  // The edited prompt writes ASCII too where the locale is not UTF-8 (the plain one always does).
  bool ascii_output_ = true;
  // After a command the prompt waits for a quiet moment, so what the command sets going (a status line that
  // arrives a few milliseconds later) is printed before it and not after: when it may show.
  std::optional<std::chrono::steady_clock::time_point> prompt_due_;
  static constexpr std::chrono::milliseconds kPromptQuiet{100};
  // quit() was called in this run: the lines still waiting are not run.
  bool quitting_ = false;
  int output_width_ = 72;
  // Where print() goes while a command runs.
  const LineShell::Say * say_ = nullptr;
  // The worker tasks of uiPoster(), and what hears Invalidated.
  struct UiTask {
    std::function<void()> fn;
  };
  std::shared_ptr<UiPoster::State> poster_state_ = std::make_shared<UiPoster::State>();
  std::unique_ptr<ThreadInbox> inbox_;
  std::unique_ptr<Widget> screen_;
  // The application's own deadlines (a held Escape, a tooltip, the prompt), all on the UI clock.
  struct Deadlines;
  Connection deadlines_;
  bool begun_ = false;
  size_t steps_ = 0;
  std::optional<std::chrono::steady_clock::time_point> frame_asked_;  // kept for LatencyStats
  Connection task_handler_;
  // Last, so it goes first: its hooks are on the backend's loop.
  FrameRequests frame_requests_;
};

}  // namespace cellui
