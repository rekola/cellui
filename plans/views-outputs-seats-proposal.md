# Views, outputs and seats

**Design proposal, for discussion. Nothing here is built.**

How a cellui application is presented on several displays, to several people, over a
connection, and eventually in VR; and which of these to build first.

Read against cellui `1912b88`, synth `9950cf2` and stocks `e2a6a54`. Based on reading the
sources and the platforms' documentation; nothing was built or run for it except where it
says so. It extends [concurrent-scene-proposal.md](concurrent-scene-proposal.md) and
[separation-semantics-testing-proposal.md](separation-semantics-testing-proposal.md) (called
"the semantics proposal" below) and replaces one decision of the latter (section 5).

## Summary

| Question | Answer |
|---|---|
| Is the three-part model (tree, scenes, seats) right? | Yes, with these changes: a **display** and an **output** are two things; a **view instance** is a fourth place for state; a command may have **no seat**; and a widget must be **drawn when asked** instead of painting in its event handlers. |
| A scene is per what? | Per output. A view shown on two outputs is drawn in two scenes. |
| Where is a widget's per-scene state? | In a `Surface`, one for each (widget, scene), owned by the scene's presentation. |
| Where is a widget's per-seat state? | In the `Seat`, in typed slots keyed by the widget. |
| What does *expand* rest on? | A smaller primitive, *move a view to an output*. Expand is a policy over it. |
| Two local pointers as two seats? | The model allows it. Only X11 (and a multi-seat Wayland compositor) offers it. Not built. |
| Build first | **Remote terminal sessions**: an application that runs with no output and to which one terminal attaches, detaches and attaches again. Then two terminals at once. Multiple displays second, VR last. |

## Terms

| Term | Meaning |
|---|---|
| **View** | A named part of the application that can be shown alone: a widget subtree with its layout. synth's Arrangement and Live. |
| **Display** | A place where the platform can show something and that exists without the application: a monitor. It has geometry. The application cannot make one. |
| **Output** | Something the application presents frames to: a window, a terminal, a VR panel, a remote client's window. It has a size in cells, capabilities and a pacer. It may lie on a display. |
| **Output provider** | What makes and removes outputs and reports displays: a window system, one terminal, a remote connection, a VR runtime. |
| **Presentation** | An output's scene with its compositor, its layout and its surfaces. |
| **Surface** | One widget's part in one presentation: place, size, scroll, nodes. |
| **Seat** | One person's input: a keyboard and a pointer, with their focus, hover and so on. |

## 1. The model

### Where this differs from the starting position

The starting position, as given: the widget tree is semantic and exists with no scene and no user; a
scene is one presentation of it; a seat holds one person's focus, hover and drag; the application
declares views; outputs have geometry, and their providers are fixed (monitors) or elastic (VR);
one operation expands the views over all displays; a remote client is a provider with a seat.

1. **A display is not an output.** The starting position says an output is a place with
   geometry, and that providers are fixed or elastic. A window system is both: it opens any
   number of windows (elastic) on a given set of monitors (fixed). Views compete for monitors
   only while fullscreen. With the two separated, "fixed" and "elastic" stop being kinds of
   provider: a provider lists displays (perhaps none) and says whether it can open outputs.

2. **Three places for state are not enough.** The places given are the tree (shared), the
   scene and the seat. Which tag stocks filters by, how a table is sorted, which headings of a
   tree are open and which portfolio is shown fit none of them: they are not input, they do not
   depend on the size of the output, and two people working independently do not want to share
   them. They belong to an *instance of a view*. Views are therefore declared by a factory.
   The first version makes one instance of each, shared by everyone; a later one can make an
   instance per person without a change of the model. See [Shared or separate](#shared-or-separate-view-instances).

3. **A cursor is not always the seat's.** In synth's arrangement the cursor row *is* the
   transport's edit position (`ArrangementPatternSource`, `cursorFollowsTransport()`), and the
   current track is the song's (`Song::getCurrentTrackId()`), which connected Launchpads also
   move. That is domain state, and a second person moving "their" cursor moves everyone's. This
   is right for a transport and is synth's to decide; cellui must not force a cursor into the seat.

4. **A command may have no seat.** The line prompt, a daemon's timer, a script on a pipe and a
   MIDI controller run commands and have neither focus nor pointer. "Commands run in a seat's
   context" becomes: a command runs in a `CommandContext` whose seat may be null.

5. **Drawing has to be turned round.** "Drawing a widget takes the widget, its surface, and the
   seats" describes no widget today: each calls its own `render()` from its event handlers, on
   the one plane it holds. This inversion is the largest single cost of the model.

6. **"One surface per scene" holds for the widget, not for its nodes.** `PatternEditor` alone
   keeps planes for its rows, its heading, each column and several for the cursor. A surface is a
   subtree of nodes.

The rest is confirmed: the tree without scene or user, geometry instead of order, `app.screen()`
as the default view, the client as a provider with a seat, and an application that keeps running
with no client.

### Declarations

Names are proposals; bodies and trivial members are left out.

```cpp
namespace cellui {

using ViewId = std::string;      // chosen by the application, stable: "arrangement"
using OutputId = uint64_t;       // never reused in a process
using DisplayId = std::string;   // from the provider, stable across a replug where the platform has such a name

// A part of the application that can be shown alone.
struct ViewDeclaration {
  ViewId id;
  std::string title;                             // the tab's text, the window's title
  std::function<void(Widget & root)> build;      // makes the widgets; called with no output needed
  std::function<void(Surface & root)> layout;    // places them in one presentation
};

class View {
 public:
  const ViewId & id() const;
  Widget & root();                               // a widget root with its own remembered focus
  std::vector<Output *> outputs() const;         // where it is shown now; may be empty
};

// Geometry is what the provider knows. None is a legal answer.
struct DesktopRect { int x, y, width, height; };             // the provider's desktop space
struct PanelPose { float position[3]; float orientation[4]; float width_m, height_m; };
using Geometry = std::variant<std::monostate, DesktopRect, PanelPose>;

struct DisplayDescription {
  DisplayId id;
  std::string name;                              // for the person: "DELL U2720Q"
  Geometry geometry;
};

// What an output presents to: today's Backend without its event loop and without its input.
class Output {
 public:
  OutputId id() const;
  OutputProvider & provider() const;
  const DisplayInfo & info() const;              // capabilities, cell size, palette
  Geometry geometry() const;
  std::optional<DisplayId> display() const;      // where it is, as last reported; not where it was asked to be
  bool fullscreen() const;
  Presentation & presentation();
  // and, per output as they are per Backend today: size, present(), requestFrame(), linkStatus(),
  // renderingBudget(), quality and cadence pins, textWidth(), createCharts()
};

struct OutputRequest {
  std::string title;
  std::optional<DisplayId> display;              // a wish; Output::display() says what came of it
  bool fullscreen = false;
};

class OutputProvider {
 public:
  virtual std::vector<DisplayDescription> displays() const = 0;   // empty: none, or it does not say
  virtual bool canOpen() const = 0;                               // false for a lone terminal
  virtual void open(const OutputRequest &) = 0;                   // answered by output_added or output_refused
  virtual void close(Output &) = 0;
  virtual void setFullscreen(Output &, bool on, std::optional<DisplayId> where) = 0;
  // The default is the gap between the rectangles, then the distance of their centres; in space, the angle.
  virtual double distance(const Geometry &, const Geometry &) const;

  Signal<> displays_changed;                     // plugged in, removed, moved, scaled
  Signal<Output &> output_added, output_changed, output_removed;
  Signal<const OutputRequest &, std::string> output_refused;
  Signal<Seat &> seat_added, seat_removed;
};
```

A presentation and a widget's part in it:

```cpp
// One output's scene. UI thread, like the widgets.
class Presentation {
 public:
  Output & output();
  std::span<Seat * const> seats() const;         // those attached: their highlights are drawn here
  std::span<View * const> views() const;         // folded into tabs when there is more than one
  View * front() const;                          // the tab shown
  void setFront(View &);
  std::shared_ptr<const StyleProvider> styles() const;   // the theme for this display's palette
};

// One widget's part in one presentation. Owned by the presentation, made when the view is placed in it.
class Surface {
 public:
  Widget & widget();
  Presentation & presentation();
  Surface * child(Widget &);                     // the child's part in the same presentation
  void place(int row, int col, int rows, int cols);
  void setShown(bool);
  Plane & plane();                               // what the drawing code draws on, as today
  template <class T> T & state();                // the widget's own per-scene state; made on first use
  void invalidate();                             // this presentation only
};

class Widget {
 public:
  // Draws the widget as it is, for one presentation. Reads the model, `surface` and `seats`; changes no other state.
  virtual void draw(Surface & surface, std::span<Seat * const> seats);
  virtual void layout(Surface & surface);        // places the children in `surface`; called when its size changed
  void invalidate();                             // every surface it has
  // name(), description(), semantics(), perform(), commands, keymap: as today, with no surface needed
};
```

A seat, and what a command sees:

```cpp
class Seat {
 public:
  std::string_view name() const;
  KeymapProfile keymapProfile() const;           // of the keyboard in use: a terminal's or a desktop's
  // Keyboard
  Widget * focus() const;
  void setFocus(Widget *);                       // remembered per view root
  View * activeView() const;
  // Pointer; empty while it is over none of our outputs
  struct PointerPlace { Output * output; double row, col; };
  std::optional<PointerPlace> pointer() const;
  Widget * hovered() const;
  Widget * pressed() const;
  // What one widget keeps for this seat: its cursor, its draft. Made on first use, gone with either of them.
  template <class T> T & state(const Widget &);
  template <class T> const T * findState(const Widget &) const;
};

struct CommandContext {
  Seat * seat = nullptr;                         // null for the line prompt, a script, a timer
  View * view = nullptr;                         // the seat's active view
  std::string args;
  std::function<void(std::string)> reply;        // the seat's status line, or the prompt's console
};

class CommandRegistry {
 public:
  void define(std::string name, std::string description, std::function<void()>);                   // stays
  void define(std::string name, std::string description, std::function<void(CommandContext &)>);   // new
};
```

And the application:

```cpp
class Application {
 public:
  Widget & screen();                             // as today: the root of the default view
  void declareViews(std::vector<ViewDeclaration>);
  View * view(const ViewId &);
  void addProvider(std::unique_ptr<OutputProvider>);
  EventLoop & eventLoop();                       // the process's one loop, no longer a backend's
  std::span<Output * const> outputs() const;     // for a program that wants to know; none has to
  std::span<Seat * const> seats() const;
};
```

Built-in commands: `next-view`, `show-view NAME`, `move-view NAME DISPLAY`, `expand-views`,
`fold-views`, `list-views`, `list-outputs`. The last two answer on the line prompt too.

### The smallest application

One button and one command, unchanged from today:

```cpp
auto app = Application::open({.title = "Counter"});
int count = 0;
app->commands().define("increment", "Adds one", [&] { count++; });
Button button(app->screen(), "Count", Command("increment"));
button.place(1, 2);
return app->run();
```

It has one view, the default, whose root is `screen()`. On one terminal it is shown there. If a
second terminal attaches, the button has a second surface and the second person a focus of their
own, and the program did nothing. With no output `increment` still works, because the button is a
widget and not a picture of one.

`Widget::place(row, col)`, which the examples use, names a position without a surface. It stays, as the
layout of a program that has none: the position is kept in the tree and applied in every presentation.

### synth's two views

```cpp
app->declareViews({
  {.id = "arrangement", .title = "Arrangement", .build = buildArrangement, .layout = layoutArrangement},
  {.id = "live",        .title = "Live",        .build = buildLive,        .layout = layoutLive},
});
```

This does not fit synth as it stands. `InteractiveUI` owns one `PatternEditor`, one status line,
one info line and one spectrum and heatmap panel, and switching the view calls
`pattern_editor_->setLiveMode(...)`, which swaps its `PatternSource`. Two views shown at once need
two pattern editors, one for each source, and the scopes in both or in one. The two sources already
exist as separate classes, so the split is along an existing seam; the shared state between them
(`buffer_states_`, the clipboard, the held notes) has to be divided by hand.

stocks is further away. Its tabs (Markets, Portfolio, News, Top) are not subtrees: the four
contexts use **one** `Table`, and `Browser` saves and restores a `View` record (tag, portfolio,
sort, scroll, selection) as it switches. As views, each context gets a table of its own, and that
save-and-restore code goes. This is worth doing for its own sake.

### One scene per output

| Option | For | Against |
|---|---|---|
| **One scene per output** (recommended) | Size, scale, palette, pictures and frame rate all differ by output; pacing and quality are already per backend; a slow output holds back only its own scene | A view on two outputs is laid out and drawn twice |
| One scene per view | A view moves without being drawn again | Two outputs of different sizes cannot show one view; tabs, the status line and dialogs belong to an output and would need a scene of their own |
| One scene, several cameras | Least memory | Works only with equal cells and capabilities |

Two identical outputs that mirror each other could share a scene. That is an optimisation for later.

In VR each panel is an output with its own scene, and the runtime composes the panels in space. Two
people in one space are two seats attached to the same presentations.

### Expand and fold

The primitive is **`move-view`**: show this view on that display, opening an output there if needed,
or fold it into the tabs of an output that exists. It is useful alone (drag a tab out into a
window) and everything else is policy:

- **Expand**: record the current placement; make the current output fullscreen on its display; for
  each following view in tab order, open a fullscreen output on the nearest free display.
- **Fold**: close the outputs that expand opened, return the views to tabs, restore the first
  output's fullscreen state. On Wayland the compositor decides where the window lands.
- **While expanded**: a new display gets the next view that is not showing. A removed display's
  view folds into the output that has the active view. Views already placed stay. A display with no
  view left is not touched.

**Nearest** needs an anchor. It is the display of the *previous* view in tab order, so neighbours
stay neighbours; the views before the active one follow after the last. Ties go right, down, left,
up (in a ring, clockwise), so the result does not depend on the order the platform lists monitors
in. Greedy choice is not always the shortest total path (in a row of four starting at the second,
one following view must jump). It is still the right rule: a view that is placed never moves, which
a global optimum cannot promise.

**A manual arrangement** is kept under the *set* of display ids and wins over the rule. Where no
stable id exists (section 6) the key is the set of names and sizes, and two identical monitors
cannot be told apart.

Alternatives considered:

| Alternative | Verdict |
|---|---|
| One window over all displays | Rejected. Win32 and X11 can; Wayland cannot. One scale and one frame rate for unequal displays. |
| Only `move-view`, no expand | Honest and small, and the first thing to build. Expand is then a small policy over it. |
| Ask the person which display gets which view | Good as the *manual* path. Bad as the only one: it is slow at a gig, which is when synth needs it. |

### Shared or separate view instances

With one instance of each view, two people see one sort order, one filter and one open portfolio.
If one person switches stocks from "Finland" to "ETFs", the other's table changes. The active tab is
the presentation's, so that at least is separate.

| | One shared instance | An instance per person |
|---|---|---|
| Suits | Two people working on one thing; a performer and an audience screen; VR | Two people who happen to use one process |
| Per-seat widget state | Needed | Still needed if two people share a scene |
| Cost | One tree | A tree per person, all updated on each change of the model |
| Needs from the application | Nothing | The `build` factory must be callable twice, and no view state outside the view |

There is also a third way: **one whole `Application` per client over a shared model**, with no
shared tree at all. It needs no per-seat state in any widget and would be the cheapest route to
independent sessions in stocks. It cannot express two people in one scene, or one person with a
desktop and a panel, so it does not replace this model. If independent sessions are all that is
wanted, it should be chosen instead (question 1).

Recommendation: shared instances first, declared by factory from the start.

## 2. Where today's state goes

| Today | Goes to | Notes |
|---|---|---|
| `Widget::plane_`, `move()`, `resize()`, `getDim()`, `shown()` | `Surface` | The widget keeps only *wants to be shown*, which semantics uses |
| `focused_` in Button, Checkbox, Spinner, TextInput, TagBar, Table, Tree, Cards | `Seat::focus()`, asked while drawing | One fact, copied in each; `DropDown` too |
| `hover_`, `pressed_` and the like | `Seat` | Shown on every presentation the seat is attached to |
| `InputDispatcher::focus_`, `grab_`, `pressed_`, `hover_`, `drag_`, `after_drag_` | `Seat` | The dispatcher becomes functions over (seat, presentation, tree) |
| `InputDispatcher::roots_` with remembered focus | `Seat`, per root | |
| `InputDispatcher::areas_` | `Presentation` | Hit areas are of a frame, and each output has its frames |
| `InputDispatcher::modals_` | `Seat` | See below |
| `Widget::dispatcher_` | Goes | A root pointing at the one dispatcher assumes there is one |
| `Widget::pending_prefix_`, `Application::pending_prefix_`, `KeyReader`, the escape echo | `Seat` | A half-typed `C-x` is one person's |
| `WheelAcceleration`, double-click times | `Seat` | |
| `Application::root_plane_`, `buffer_`, `charts_` | `Presentation` | |
| `Application::screen_`, `root_widget_` | The default `View` | |
| `Application::backend_` | `Output`, `OutputProvider`, and one `EventLoop` for the process | A backend owns a loop today; two of them are two loops |
| `Application::kind_`, `hasScreen()` | `Output::info()`; `hasScreen()` asks whether an output exists *now* | It becomes a thing that changes. stocks and synth read it as a constant |
| `styles_` | A theme choice per presentation | `StyleProvider::window_focused` goes to the seat and `quality_reduced_motion_` to the output: both sit in the shared style today |
| `FramePacer`, `NativeFrameGate`, `LinkMonitor`, `QualityClassifier`, `RenderingBudget` | Stay in the output | Already one for each backend. The part of the model that is done |
| `FrameStarted` broadcast | Per presentation | Two outputs at 60 and 144 Hz would otherwise tick each animation at 204 Hz. Easing has to read the clock, not count frames |
| `TooltipService` target, delay, dismissal | `Seat`; its popup is a node in the presentation under the pointer | |
| `CommandPalette` | `Seat`, whole: query, list, selection | Two people can each have one open |
| `UiContext` keymap profile, active reader | `Seat` | Clock, command text and app context stay |
| `Reader`, the caret | The open editor in `Seat`; the caret is a node property in each presentation, one for each seat | A terminal has one hardware cursor: the attached seat with the keyboard gets it, others are drawn |
| `Application::message`, `StatusLine::message_` | `CommandContext::reply`; the status line shows the messages of the seats attached there | A message for everyone (a source failed) is broadcast |
| `setClipboardText()` | The seat's own device | A remote person's copy must land on *their* clipboard |
| `BackendEvent::CLOSE` quits | Closes the output. The application ends by policy: at the last output (today's behaviour, the default), or never (a daemon) | |

### Focus and the platform's focus

The platform decides which *window* gets the keys; the seat decides which *widget*. With two
windows and one seat they can disagree, and on Wayland a program cannot simply take the focus for
another of its windows. The rule: **keys follow the seat, not the window they arrived on.** When the
person activates a window, the seat's focus moves to the front view there and to the widget that
view remembers. When the program moves the focus to a widget in another window, it asks the platform
to activate that window and does not depend on the answer.

### Modal dialogs and nested loops

`showModal()` runs a nested `EventLoop::run()` and returns when the dialog closes. With two seats
this cannot be kept: if A opens a dialog and then B does, B's loop runs inside A's. When A closes
theirs, A's `showModal()` cannot return until B's has, so A's program waits for a stranger.

| Option | Verdict |
|---|---|
| Dialogs answer through a callback: `open(dialog, on_done)` | **Recommended.** C++20 coroutines could be put over it later |
| A thread for each seat | The widget tree is UI-thread only. No |
| One dialog at a time in the process | One person's open form would lock out everyone |

`showModal()` stays as a wrapper for programs with one seat and refuses, with a message, when a
second seat exists. The callers to change are in synth `showInfoDialog()`, `showChoiceDialog()`,
`showSongSettings()`, `showContextMenu()` and in stocks the forms and modals built in `Browser`.
Several of synth's build a dialog in an inner block and act once it is gone; that shape becomes the
callback.

This is urgent out of proportion to its size, because the pattern is spreading. `DropDown`, merged
while this was written, opens its list through `UiContext::chooseFromMenu()`, which returns the chosen
index from a nested loop, and `Application::showMessage()` returns when the box is closed. Each such
call that takes a value back is one more to turn round. A callback form costs the same to write now.

A dialog is modal **for the seat that opened it**. It is shown on that seat's output, and its scrim
covers that output. Another seat on the same presentation sees it, cannot operate it, and can use
what it does not cover. Whether that is right in a shared VR space is question 5.

## 3. Interaction state in every widget

### The mechanism

| Option | For | Against |
|---|---|---|
| `std::map<Seat *, State>` in each widget | Local | Each widget has to notice seats going; twenty copies of one mechanism |
| Everything in `Seat` as known fields | Simple | cellui cannot know `PatternEditor`'s fields |
| **Typed slots: `surface.state<T>()`, `seat.state<T>(widget)`** (recommended) | The widget declares the type, the owner the lifetime; found through the type key that `EventTypes.h` already uses, with no RTTI | An indirection for each access |

The rules:

- A surface's state lives as long as the surface. A seat's state for a widget ends with either.
  Widgets are named by a registration number that is never reused, as owner tags are now.
- **A new seat** starts from the widget's *current* value: the row the last person to move was on.
- **With no seat** (a command from the prompt) the same value is read. A widget keeps it as one
  ordinary member, and it is what `Table::selected()` returns to code that knows of no seats. An
  application with one seat sees no difference.
- **Scroll follows the cursor** in the presentation where the seat works. A presentation with no
  seat (an audience's screen) follows the current value. Others stay where they are.

M = model or shared by the view instance, V = per scene (surface), S = per seat.

### cellui

| Widget | M | V | S |
|---|---|---|---|
| `Button` | face, command | fitted size | focus, pressed |
| `Checkbox` | the flag | drawn cache | focus |
| `Spinner` | the value | slide animation, rim plane, drawn cache | focus, pressed arrow, `editing_`, `edit_buffer_`, `wrong_` |
| `TextInput` (and `NumberInput`, `DateInput`), `TextField`, `LineEditor` | the committed text, `invalid_` | horizontal scroll, `rest_` | cursor, anchor, drag, last press. **The draft: see below** |
| `InlineEditor`, `Reader` | — | reader plane, indicator | open, draft, cursor |
| `Label` | text | size | — |
| `TagBar` | the chosen tag | chip planes | focus |
| `DropDown` | options, the chosen one | — | focus; the open list is a `PopupMenu` |
| `Table` | model, columns, sort column and order, row order | `ScrollAxis`, wheel pace, column widths | selected row and key, cursor column and button, pressed cell or heading, hover, thumb drag |
| `Tree`, `TreeView` | rows, opened and closed headings | viewport, drawn rows | cursor, pressed, wheel |
| `Cards`, `CardView` | sections | viewport, columns, section tops | cursor, pressed, thumb drag |
| `StatusLine` | broadcast message | — | own message, prompt, draft, completion |
| `MenuBar`, `MenuBarWidget` | items | panel rectangle | open menu, selection |
| `PopupMenu`, `ChoiceDialog`, `ChoiceList`, `ChoiceModal` | items | rectangle, scroll | all else; the object belongs to the seat that opened it |
| `CommandPalette` | — | rectangle, scroll | open, query, list, selection |
| `FormModal` | field declarations | rectangles | values being typed, focus, attempted, errors |
| `InfoDialog`, `InfoModal` | text | wrapped lines, scroll | — |
| `ChartModal` | data | plot rectangle | cursor, pointer |
| `ScrollBody`, `Viewport`, `ScrollAxis` | — | offset, easing, detached | thumb drag |
| `Dial` | value | place | editing, edit text, drag start, hover |
| `LineChart`, `HeatmapChart` | data | picture cache | — |
| `Fades` | — | all | — |
| `Tooltip` | — | rectangle, plane | whether shown |
| Drag ghost | — | plane | the drag |
| `UIMenu`, `DialogNode` | all | — | — |

**The draft in a text field** can go either way. Two people typing into one search field is either
one text with two carets or two texts. Recommended: the *text* is shared by the view instance and
the *caret and selection* are the seat's, for a `TextInput` that is part of a view; in anything
opened by a seat (a prompt, a form, an inline edit) the draft is the seat's. An edit by one seat
moves the other's caret when it lies behind the edit. No merging beyond that.

### synth

| Widget | M | V | S |
|---|---|---|---|
| `PatternEditor` | the song; the transport's position (arrangement cursor); current track; in Live View each track's position (`ScenePatternSource`) | rows, heading, column and cursor planes; `row_offset_`, `anim_top_`, `column_scroll_`; view and track detachment; playhead caches, fades | column within the row, selection (`selection_*`, `whole_song_*`), `pending_` nibbles, chord entry, escape and arm state, `hammer_*`, mouse anchor, drag scroll, inline editor and `renaming_track_id_` |
| ... its held notes (`active_keyboard_notes_`, `audition_`, `arpeggio_`) | the sound | — | which of a person's keys hold it. **A seat that disappears must release its notes** |
| ... its clipboard | — | — | seat's; shared would also be defensible |
| `EditingState` per buffer | song version, auto-record | scroll | cursor, selection, midi input. Today one struct holds all three kinds |
| `ArrangementGrid` | the arrangement | viewport, bars plane, fades | cursor bar and track, all drag fields, ghost |
| `ClipGrid` | clips | `scroll_x_`, both axes, header and body planes, meters | cursor track, send and row; clip clipboard; drags; inline editor; pressed |
| `ClipGrid::dials_` | the values | places | edit and drag state |
| `OutlineView` | tree rows, chosen target track | rows shown | click pending, pressed, held preview key, popup open, chooser |
| `MessagesView` | the log | wrapped rows, `first_`, `follow_` | selection (`mark_`, `point_`), dragging |
| `ScopePanel` | paused | fitted size | — |
| `InfoLine`, `TransportButton` | all | drawn cache | — |
| `UI` | outline shown; theme choice | the front view (`view_`) | prompt |
| `InteractiveUI` | `profile_` | layout, meter, spectrum and heatmap slots | `active_element_`, `escape_taker_`, `pointer_position_` |

`Controller` also holds seat state: `clip_grid_focused_`, `focused_clip_id_` and
`focused_clip_track_id_` say what a person looks at, and the clip preview follows them. They stay
domain state ("the focused clip"), set by the last person to move, unless synth wants more.

The step input path matters more than the count suggests: a half-typed chord or velocity that two
people share is corrupt data in the song, not a cosmetic fault.

### stocks

| Where | M (view instance unless said) | V | S |
|---|---|---|---|
| `Browser` | context, tag, period, portfolio, sort; undo history (the application's) | `fit_` (columns by width), scroll in `views_[]` | selection in `views_[]`, `hover_row_`, `hover_column_`, the price popup |
| ... `action_key_`, `action_portfolio_` | — | — | goes: it is an ambient target for the command being run, which is what `CommandContext` carries |
| ... `history_edges_`, `top_wanted_` | the **union** of what all presentations show | the rows shown there | — |
| `TopPage` | the lists | as `Cards` | `pressing_`, focus |
| `AttributeModal`, `TransactionsModal`, `SourceStatusModal` | the data | `body_` scroll, wrapped lines, `value_cols_`, widths | — |

The union is a real trap. What is visible decides which histories are loaded and which streams are
subscribed. If each presentation set it in turn, two outputs would cancel each other's
subscriptions for ever.

## 4. Layout per scene

**How it runs.** Before a presentation's frame: if its size, its cell metrics or a visible widget's
wish to be shown changed, `layout(surface)` runs from the root down; then `draw()` for each
invalid surface that is visible; then one commit. `Layout.h`'s `layoutRows()` and
`layoutColumns()` take a `Surface` and place child surfaces, with the same arithmetic. Measuring
takes the surface too (`preferredWidth(surface)`), since the width of proportional text is the
output's.

This removes a class of work that is done by hand today: synth's `layout()` and stocks' handler of
`resized` run at the program's own call, and `Browser` picks columns by one width.

**The cost**, where nothing has been measured:

- Layout is a walk over the widgets with integer arithmetic, a few dozen in either application. It
  runs on a resize or a change of structure, not each frame. Negligible for any number of outputs.
- Drawing is done for each (invalid widget, visible surface). This is the cost that grows: the same
  view on two outputs is drawn twice. Two *different* views cost what they cost.
- A cell is 120 bytes (`sizeof(CellBuffer::Cell)` on Linux x86-64, compiled for this proposal), so
  a 60 x 200 grid is 1.4 MB, and an output keeps several. Tens of megabytes for each output, not
  hundreds.
- Composition runs on the UI thread, and that is the limit. N outputs at 60 Hz take N compositions
  within 16 ms. The scene was designed so that a compositor thread can be added; several outputs
  are the first good reason to do it. Measure first, with `StageStats` split by output.
- Pictures: a worker that draws into a slot (`ImageSlotWriter`) has one publisher for each scene. A
  spectrum on two outputs is rasterised twice unless both slots have the same size in pixels, when
  one immutable picture can be published to both. The worker asks a `PublisherGroup` for the
  distinct sizes wanted and draws once for each.

**A tabbed-away view** keeps its surfaces, hidden: not laid out, not drawn, marked invalid once
however much changes, its slots paused as covered slots are now. It is laid out when it comes to
the front. Its scroll and each seat's cursor are as they were left.

**A moved view** is not moved. New surfaces are made in the new presentation and the old ones are
destroyed. Per-scene state that should survive is handed over by meaning and not by number: a table
gives the *key of its top row*, not an offset in cells of another size. Seats' state is untouched,
since it was never in the surface: the focus, a draft and a selection survive the move. A drag in
progress is cancelled, because its ghost and its hit areas belonged to the old presentation.

**A removed output** is the same with a different cause. Everything that must outlive it is in the
tree or the seat, which is the test of whether the state was put in the right place.

## 5. Semantics, the driver, the reader and the line prompt

**State of that work.** Most of it is merged. Opaque owner
tags, `UiContext`, the reader and names out of the plane, `Semantics.h`, several widget roots,
`UiClock` and `testing::Driver` are on `main`. What remains is write-through surfaces in place of
the mirror, moving the fixtures, and the end of the public
`TestBackend`. So this proposal changes merged code and not only plans.

### Conflicts

| The semantics proposal | Here |
|---|---|
| "The host owns the **one active keyboard scope per display/session**" (section 5; question 3) | One per seat. The multi-root code stays: roots become views' roots, and the active root and remembered focus move into the seat |
| "By default it restricts that display's input" (modals) | Restricts the seat that opened it |
| `SemanticState` has `focused` and `pressed`; `SemanticChange` has focus | Not properties of the control. `semantics()` gives what is true for everyone; `seat.semantics(widget)` adds that seat's focus, press and cursor |
| `selected` on rows and items | Split: a chosen tag is the view's and stays; a table's cursor row is the seat's |
| `visible` is derived from the plane | "Wants to be shown" is in the tree. "Is on screen" is asked of a presentation. With no output a control is still operable by name, so availability may not depend on the second |
| `TableViewState` has first visible row and current cell | The first is the surface's, the second the seat's |
| Deferred `SemanticSnapshot`: one `keyboard_focus`, `modal_scope`, bounds and epoch | One for each (seat, presentation). Not built, so only the design changes. A screen reader is one person's, on one output, and wants exactly this pair |
| `ActionRequest` without an origin | Gets a `Seat *`, which may be null |
| "A `Widget` receives a `UiContext` and an optional `Surface`" | Any number of surfaces, and not at construction |
| "One visible input caret per active scope" | One per seat in each presentation |
| Its step 4: planes assign a node at creation | The largest overlap. If the write-through surface is built with **one** surface for each widget, this work would redo it. See section 9 |
| Its question 7: keep synchronous modals, script the next turn in tests | Holds for one seat only |

Where they agree, and it matters: neither the scene nor the widget points at the other; the tag is
opaque; line queries read the model and never what is visible.

### What each becomes

- **Test driver.** `Driver` gets seats and outputs with one of each by default, so existing tests
  stand. `auto second = driver.addSeat();` `second.type("abc");` `driver.addOutput({.rows = 50})`.
  `find()` stays seatless: a name is a name for everyone. `read()` takes an optional seat.
- **Screen reader.** Attached to a seat on one output. The platform's adapter exposes one window's
  tree, so it takes the view shown there with that seat's focus.
- **Line prompt.** Not a seat. It has no focus, no pointer and nothing to attach to. It is a source
  of commands with a place for replies. `CommandContext` with a null seat states this in the type,
  and stocks' command-first rule already gives the behaviour: a command that only presents says
  that there is no screen here, and the others take explicit arguments. A remote client may have a
  prompt of its own, with its own replies.
- **No screen.** The tree without a scene is not quite true today. A platform without a screen has
  a root plane of 0 x 0, `screen()` works on it, and synth's `HeadlessUI` still stands on a fake
  `HeadlessPlane`. More important, synth does not *have* its widget tree there: `main.cpp` makes a
  `HeadlessUI` **or** an `InteractiveUI`. stocks makes its `Browser` in every mode.

## 6. What each platform allows

Read in December 2026. **Source** says how each statement was checked: *doc* is the text of the
document itself, *search* is a search engine's extract from the named official page, whose text
could not be opened from where this was written, and *open* is not established. The GTK 4 text is
from the 4.14 manual, `wayland.xml` from 1.22, xdg-shell from wayland-protocols 1.45, all as
packaged by Ubuntu.

### Placing and fullscreening on a chosen display

| Platform | Finding | Source |
|---|---|---|
| GTK 4 | `gtk_window_fullscreen_on_monitor()` "asks"; "you shouldn't assume the window is definitely fullscreen afterward, or that the windowing system allows fullscreen windows on any given monitor". The result is seen in the `fullscreened` property | doc [1] |
| GTK 4 | `gtk_window_move()` and `gtk_window_set_position()` were removed as X11-specific. A *windowed* window cannot be placed on any backend through GTK | doc [2] |
| Wayland | `xdg_toplevel.set_fullscreen(output)`: "the client's preference as to which display"; whether it happens "is subject to compositor policies". There is no request that places a toplevel | doc [3] |
| X11 | The window manager decides; through GTK it is the same call as above | doc [1] |
| Win32 | `SetWindowPos()` to the rectangle from `GetMonitorInfo()`: any window, any monitor. The one platform where all of *expand* and *fold* can be exact | search [4] |
| macOS | `toggleFullScreen(_:)` takes no screen, only a sender. `setFrame(_:display:)` moves a window first. A borderless window over a screen's frame avoids Spaces | doc [5][6]; the borderless way *open* |
| SDL 3 | `SDL_SetWindowPosition()` does nothing for an ordinary window on Wayland. A fullscreen request can be denied | search [7] |

So on Wayland **expand is a request that may come out differently**. This is why `Output::display()`
reports and does not echo: after asking, the provider looks at where the window went (GTK's
`enter-monitor`, which `src/gtk/Window.cpp` already connects), and the assignment is corrected to
match. If two windows end up on one display, the second folds back.

### Geometry and hot-plug

| Platform | Geometry | Change | Stable identity | Source |
|---|---|---|---|---|
| GTK 4 | `gdk_monitor_get_geometry()`: position and size "within the display coordinate space", in application pixels | `items-changed` on the list from `gdk_display_get_monitors()` | connector, manufacturer, model, description; no serial number | doc [8] |
| Wayland | `xdg_output.logical_position` in the global compositor space. `wl_output`'s own position is partial and some compositors "might fake this information" | a global appears or goes | name and description | doc [3] |
| X11 | RandR, one coordinate space | `RRScreenChangeNotify`, `RROutputChangeNotify` | output name; EDID as a property (*open*) | doc [9] |
| Win32 | `EnumDisplayMonitors()`; the primary monitor holds the origin and others may be negative | `WM_DISPLAYCHANGE` to top-level windows; every `HMONITOR` must be checked again | `EnumDisplayDevices()` with `EDD_GET_DEVICE_INTERFACE_NAME`: a name for each monitor | search [4][10], doc for the flag [11] |
| macOS | `NSScreen.screens`: "The array should not be cached" | `didChangeScreenParametersNotification` | `NSScreenNumber`, `localizedName`; whether the number survives a replug is *open* | doc [5] |

A GTK issue reports trouble with the monitor list's change signal [12], and people note
that it says little. The provider should compare the whole list on any signal, and wait for it to
settle: plugging one monitor often gives several events.

### Several pointers or seats

| Platform | Finding | Source |
|---|---|---|
| Wayland | `wl_seat` is "a group of keyboards, pointer and touch devices" that "maintains a keyboard focus and a pointer focus". There may be several | doc [3] |
| GTK 4 | `GdkSeat` "represents a collection of input devices that belong to a user"; `gdk_display_list_seats()`, `seat-added`, and `gdk_event_get_seat()` names the seat of an event. GTK's *widgets* keep one focus for a window; cellui draws its own, so this does not stop us | doc [8] |
| X11 | XInput2 master pointers and keyboards come in pairs, each pointer with a cursor on screen and each keyboard with a focus | search [13] |
| Win32 | One keyboard focus and one system cursor. Raw Input tells two mice apart, but the application would have to draw the second cursor and route everything itself | search [14] |
| macOS | `NSEvent` names a device only for tablets. `GCMouse` lists several mice, apart from the window system's events | doc [5][15] |

**Two local pointers as two seats: allowed by the model, and not worth building.** GTK hands us the
seat with each event, so on Linux it is nearly free once seats exist, but the person has to set up
the second master device first. On Windows and macOS it means a second input stack. Two people at
one machine are better served by a second client. The provider's `seat_added` is all the model
needs to carry.

### Terminals

A terminal is one output that cannot open another; `canOpen()` is false. What a second view can be:

| Way | What it needs | Verdict |
|---|---|---|
| **A second terminal that attaches as a client** | The remote model, on the local machine | Recommended. Works in every terminal, over SSH, and in a tmux pane |
| kitty's `launch --type=os-window` running that client | Remote control enabled (`allow_remote_control`). Can ask for fullscreen; its position option "never works on Wayland"; no option for a monitor was found | A convenience on top: it starts the client |
| tmux | A pane running the client. tmux itself shares one screen among its clients, though sessions in a group keep "the current and previous window" independent | Nothing to do |
| Two views split inside one terminal | Layout only | The application's business |

(kitty: search and page extracts [16]; tmux: doc [17].)

**Now, two terminals in one process are refused**: `TerminalSession` keeps the saved modes, the
restore sequence and the wake-up in one global, and a second `open()` says "a terminal session is
already open". Its discovery also blocks, waiting for the terminal's answers, which would stop
everyone else each time someone attaches.

### VR, at the level of feasibility

- **Provider.** OpenXR's `XrCompositionLayerQuad` is a rectangle with a `pose`, a `size` in metres
  and an image from a swapchain: a panel. A conformant runtime supports at least 16 layers
  (`XR_MIN_COMPOSITION_LAYERS_SUPPORTED`), enough for a panel per view. *(header and search [18])*
- **What cellui draws.** A frame in pixels for each panel. The Vulkan renderer is the natural
  source, once it can render to an image it did not get from a window.
- **Seat.** The controllers' or hands' aim pose becomes a ray, and its intersection with a panel a
  pointer position in cells. Two hands are two rays and one person: one seat whose pointer is the
  hand last used, or the seat gets several pointers. The keyboard is a physical one or panel keys.
- **Focus.** Input arrives only in the `FOCUSED` session state; in `VISIBLE` the application is seen
  and gets none. This maps to the seat losing its keyboard. *(search [18])*
- **Living inside another VR application** needs `XR_EXTX_overlay`, which is experimental. Without
  it the application is the whole scene. *(search [18])*
- **Two people in one space** are two headsets, hence two runtimes and, most likely, two processes.
  The second person is a *remote client* with a seat and head-tracked output. VR for two therefore
  stands on the remote model.
- **Not solved by cells**: legible text at an angle, comfort, frame pacing at the runtime's rate.

## 7. What the remote model requires now

A client is an output provider with its own seat, behind a connection. Nothing here designs the
protocol; it lists what must hold so that one can be made.

**Per output, never per process:** size and cell metrics; `DisplayInfo`; theme; pacer, link class,
quality and cadence; charts and picture encoders; reduced motion; the clipboard and pointer shape
(by way of the seat).

**Channels.** One connection carries framed messages on numbered channels: control (versions,
capabilities, outputs and seats appearing and going), output (to the client), input (from it),
commands and replies as text, and room for others. An unknown channel is refused by name and not
fatal, which keeps audio possible without designing it. Two properties have to be there from the
start because they cannot be added: **each channel has its own flow control**, so pictures cannot
hold up a key press or, later, sound; and **times are given in a clock whose offset is known**.

**What travels for a graphical client.** There are two candidates:

| | The composed `Frame` | Scene transactions |
|---|---|---|
| Content | Cells, text runs, borders, elevations, backdrops, placed pictures | Nodes and operations |
| Client | Draws, as a backend does today | Needs the compositor too |
| Coupling | To the frame format | To the scene's semantics and compositor version |
| Smooth scrolling | A changed frame for each step, small if sent as differences | Can run in the client |
| Is it data today? | Nearly: plain vectors and shared pictures | No. `Op` carries `shared_ptr<NodeState>`, and `Display` a polymorphic `StyleProvider` |

Recommended: the frame, sent as a difference from the last one the client confirmed, with a client
that falls behind skipping to the newest. Pictures travel once, under a content key. For a
**terminal** client neither is needed: the application encodes escape sequences as it does now and
the channel carries bytes.

**A slow client must not slow a local window.** Because the scene, the pacer and the invalid flags
are per output, one that is not ready is simply not drawn: changes collapse into its flags and there
is no queue to grow. This holds only if nothing on the UI thread waits for a client, which today
three things do: terminal discovery, the blocking writes at its start and end, and `textWidth()`.

**Hard to add later, so decide now:**

1. `Backend::textWidth()` is a synchronous question to the display, asked during layout by tables,
   cards, tooltips and readers. For a remote window it would be a round trip for each string. The
   client must deliver metrics in the handshake (or its fonts be known to both sides), and
   measuring must go through the surface so that the answer can come from a cache.
2. Input events that carry their seat and output, and pointer positions relative to the *presented*
   frame. With latency, the frame clicked on is not the newest one.
3. The life of the application separated from any output's.
4. Dialogs that do not nest loops.
5. No pointers and no platform handles in a frame.
6. Everything that reads the environment (`TERM`, the locale, `COLORTERM`) taking it as an argument.
   `SessionOptions::env` already does; `Application`, `Terminfo` and `Charset` read the process's.
   A client's `TERM` is not the daemon's.
7. Who may connect. A connection controls the application. Locally: a socket in a directory only the
   user can enter, and `SO_PEERCRED` to check the peer's user id (unix(7) [19]). Across machines:
   SSH, and no network listener of our own.

**Terminal: pass the descriptor or relay bytes?** A local client could hand its terminal to the
application with `SCM_RIGHTS` [19], and `SessionOptions::fd` would take it nearly as it is. Relaying
bytes is recommended all the same: the client keeps the terminal and restores it if the application
dies; the same channel works when the ends are on two machines; and tests need no pseudo-terminal.
The price is that `TerminalSession` must work on a byte stream, with size and modes as messages.

## 8. What to build first

| | Multiple displays | Remote terminal | VR |
|---|---|---|---|
| **Needs** | Several outputs on one loop; per-output presentation; a windowed provider with displays; moving a view; two pattern editors in synth | Several outputs on one loop; per-output presentation; an application without an output; seats that come and go; `TerminalSession` without its global | All of multiple displays, rendering to a texture, OpenXR, ray input, text input |
| **Proves: views and geometry** | Yes | No | Yes, in space |
| **Proves: outputs come and go** | Partly. One always stays | Fully, down to none | Partly |
| **Proves: seats** | No. One person | Yes, with two clients | One, unless remote |
| **Proves: one widget in two scenes** | No. A view is in one place at a time | Yes, with two clients | No |
| **Risk** | Platform behaviour: compositors may ignore the wish, and macOS has no window backend at all | Nested loops; blocking calls; the widget state inventory (only for the second client) | High everywhere |
| **Tests without hardware** | Policy: yes, with a fake provider. Real placing and hot-plug: only by hand | Everything, in CI, through a socket pair; the real program with a pseudo-terminal | A simulated runtime at best |
| **Useful at once for** | synth on stage | An installation or a daemon you can look into; stocks at home from a laptop | Nothing yet |

**Recommendation: remote terminal sessions.**

1. It exercises the parts that are hard to put in later. Outputs and seats that disappear, and an
   application that outlives them, force state into its right place. If that holds, a second monitor
   is one more output.
2. Every step is tested in CI as it will be used. Multiple displays would rest on manual tests
   against compositors.
3. The first step needs **no change to any widget**, since one client at a time has one scene and
   one seat. Multiple displays can also start without per-seat state, but is worth nothing to synth
   until its views are separated.
4. The remote model is needed for the second person in VR and for a second view in a terminal.

The case against, which is fair: it is less visible, and tmux already gives detach and re-attach.
What it does not give is the client's own pictures, colours and keyboard (they are tmux's), a
daemon that needs no terminal, and any path to graphics or to a second person with a focus of
their own. And geometry, displays and expand are not touched by it at all, so that half of the model
stays unproved until the second project. If synth on two screens is wanted *this season*, take
multiple displays first; steps 1 to 3 of section 9 are the same either way.

### The smallest useful version

> `stocks --ui headless --listen` runs with no display. `stocks --attach` in a terminal shows it
> there, with that terminal's size, colours and pictures. Closing the terminal, or `detach`, leaves
> it running. Attaching from another terminal continues where it was. **One client at a time**: a
> second takes over and the first is told so.

In stocks and not in synth, because `Browser` exists in every mode, whereas a headless synth has no
`InteractiveUI` to show. (It asks `app_.hasScreen()`
in a few places, which has to become a question about now.) synth follows when it can make its
`InteractiveUI` on a running `Controller`, which is also where a detached client must release its
held notes.

Not in it: two clients, graphical clients, other machines except through SSH, Windows. The second
version is **two clients at once**, and that is where per-seat and per-scene state is paid for.

## 9. Migration

Each step leaves all three projects building and passing. stocks follows cellui's `main`, so a
breaking change in cellui needs the stocks change ready to merge with it; synth is pinned and
follows when its pin moves. New calls are therefore added beside the old, and the old removed when
both have moved.

| # | Step | cellui files | synth | stocks |
|---|---|---|---|---|
| 1 | **One loop for the process.** `Application` owns the `EventLoop`; a backend is given it | `EventLoop.h`, `PlatformEventLoop.h`, `Backend.h`, `Application.*`, `term/TerminalSession.*`, `gtk/Window.*`, `gtk/GlibEventLoop.*`, `win32/`, `vulkan/`, `LineBackend.h`, `NoScreenBackend.h`, `TestBackend.h` | `InteractiveUI.cpp`, `WaitSources.h` (`backend().eventLoop()`) | `main.cpp`, `Browser.cpp` |
| 2 | **`Presentation`**, still one. Root plane, hit areas, charts, theme and frame tick move into it | new `Presentation.*`; `Application.*`, `SurfacePlane.*`, `StyleProvider.h` | — | — |
| 3 | **`Seat`**, still one. Dispatcher state, key reader, prefix, tooltips, palette, reader. `EventContext` gets `seat` and `output` | new `Seat.*`; `InputDispatcher.h`, `EventTypes.h`, `KeyReader.h`, `TooltipService.*`, `CommandPalette.*`, `UiContext.h`, `Widget.*` | `InteractiveUI.*`: `active_element_` becomes the seat's focus | — |
| 4 | **`CommandContext`** beside the old `define()` | `CommandRegistry.h`, `Application.*`, `LineShell.*` | commands that use the cursor, when touched | `ActionScope` in `Browser.*` |
| 5 | **Dialogs by callback**; `showModal()` a wrapper | `ModalDialog.*` and the dialogs over it; `DropDown.*`, `UiContext::chooseFromMenu()`, `Application::showMessage()` | the four callers in `InteractiveUI.cpp` | `Browser.cpp` and three modals |
| 6 | **No output, then one.** `CLOSE` removes an output; an application can start with none; `TerminalSession` over a byte stream, without its global, discovery not blocking | `Application.*`, `term/TerminalSession.*`, `term/Discovery.*`, `Terminfo.*`, `Charset.*` | — | what reads `hasScreen()` |
| 7 | **The connection**: channels, handshake, `--listen`, `--attach`. **First useful version** | new `remote/` | — | `main.cpp`, README |
| 8 | **Drawing turned round**, a widget at a time: `draw(surface, seats)`. One not yet moved keeps `render()` and may have one surface only | `Widget.*`, `Layout.h`, then each widget by the table in section 3, and the parts that hold a `Plane &` from construction: `TreeView`, `CardView`, `ScrollBody`, `Dial`, `MenuBar`, `InlineEditor`, `Reader`, `Tooltip` | `InfoLine`, `TransportButton`, `ScopePanel`, `MessagesView`, `OutlineView`, `ArrangementGrid`, `ClipGrid`, and last `PatternEditor` | `TopPage`, the modals |
| 9 | **Two clients.** Seat slots used; what stocks wants loaded is a union | `Table`, `Tree`, `Cards`, `TextInput`, ... | — | `Browser.*`, a table for each context |
| 10 | **Views and displays**: `declareViews()`, `move-view`, then expand and fold; the GTK provider, then Win32 | `Application.*`, `gtk/`, `win32/`, `vulkan/SdlHost.*` | `InteractiveUI` split in two views with two pattern editors | contexts as views |
| 11 | **Graphical client**, **VR** | frame transport; `vulkan/` to a texture | — | — |

Steps 1 to 5 change nothing that can be seen and are good without the rest. Step 10 can go before 6
to 9, since a view on one output at a time needs none of them.

A widget that has not been moved in step 8 is a visible limit and not a silent fault: a presentation
that would give it a second surface shows its name on an empty area and logs it.

### Order with the semantics and testing work

- **Agree on `Surface` before its write-through step starts.** That step gives each plane its node
  at creation. If it is written for one plane in each widget, step 8 here undoes it. Written as
  "a surface belongs to a presentation, and a widget can have any number", it *is* half of step 8.
  It should come after step 2 here, and the two must not be in work at once: both rewrite
  `SurfacePlane`, `SceneMirror` and `Widget`.
- **`MenuBarWidget`** (#280, now merged) takes its keys through capture handlers on the root. Step 3
  makes these per seat with the others: which menu is open is one person's.
- **Moving fixtures off `TestBackend`** is easier after step 1 and is not blocked by anything here.
  The fake provider in section 10 is its replacement inside cellui's own tests.
- **Splitting `focused` out of `SemanticState`** goes with step 3. Until a platform adapter exists,
  only the driver and tests read it.
- The deferred snapshots should not be started before step 3.

## 10. Tests

All in CI, with no display, on `ManualClock` and the real scene. Two fakes, in cellui's tests and,
through the driver, for applications:

- `FakeProvider`: displays with any geometry, `plug()`, `unplug()`, `move()`; opens outputs at once,
  late, elsewhere than asked, or not at all; each output records its frames and can be told to stop
  taking them.
- `FakeSeat`: keys and pointer events at a place on an output.

| Area | Test |
|---|---|
| **No scene** | Build a view with no output: names, values and actions work; `increment` by the prompt works; add an output and the first frame shows the changed value; remove it, and change more |
| **Assignment** | Tables of geometry to placement: row, square, unequal sizes, ring of poses, one display, more displays than views, ties. The same set listed in another order gives the same result |
| **Hot-plug while expanded** | Plug: the next hidden view appears and no other moves. Unplug: its view folds to the active output and its seat's focus and draft are kept. Unplug the active one. Unplug and replug the same: the arrangement returns. Unplug in the middle of a drag. Three events in one turn give one change |
| **Wishes refused** | The provider puts the window on another display, or refuses: no view is lost, none is shown twice |
| **Fold** | Expand then fold gives the placement, tabs and focus from before |
| **Two seats, one scene** | Focus on different buttons; each key goes to its own; both highlights drawn; two presses at once, released in either order; two table cursors; a half-typed `C-x` in one does not touch the other's `x` |
| **Two seats, dialogs** | A opens, B opens, A closes first and A's callback has run while B's is still open |
| **Seat goes** | With a button down, a drag, an open prompt, a palette: no state left, no dangling widget, and an event for what was held (synth releases its notes) |
| **Two scenes, one tree** | 24 x 80 and 50 x 200: one table, two scrolls, one sort order; a change of the model reaches both; the scroll of one does not move the other; different themes |
| **Moved view** | The top row's key is on top at the new size; draft and selection intact; no node left in the old scene |
| **Tabbed away** | No draw calls while hidden, one when shown; its slots paused |
| **Slow output** | One output stops taking frames: the other's count is as without it, the UI thread never waits, and on resuming it gets the newest frame and not the old ones |
| **Widget state goes with its owner** | Destroy the widget, the seat and the output in each order, under the address sanitizer |
| **The connection** | A socket pair: handshake, attach, detach, attach with another size; an unknown channel; a client killed in mid-message; a wrong user id. One test with the real program on a pseudo-terminal |

Real windows get a small test of what Xvfb can show: two windows in one process, each with its own
frames, closing one. Whether Xvfb can be made to show GTK several monitors has to be tried. Placing
and hot-plug on real compositors stay a written manual check: GNOME, KDE, one wlroots compositor,
Windows.

## 11. Questions

1. **Are remote people working together or apart?** Together is the design here, with shared sort,
   filter and open portfolio. If they should be independent, an `Application` per client over a
   shared model is much cheaper and per-seat widget state is needed only for VR.
2. **Remote terminal first, or synth on two displays first?** The recommendation is the first. The
   answer turns on whether there is a date for the second.
3. **May the first version be stocks only?** synth has to be able to make its `InteractiveUI` on a
   running `Controller` first.
4. **synth's cursor with two people**: is the arrangement's edit position the transport's for
   everyone (as now), or does each person get an edit position apart from the transport? The same for
   the current track and the Launchpads.
5. **A dialog in a shared space**: may the other person answer it, or only the one who opened it?
6. **Which status line?** With two views on two displays: on each, or only where the keyboard is?
7. **At the last window's close**: does synth end while its audio plays, or go on without an output
   until told to stop?
8. **Is a macOS window planned?** There is none now, so macOS gets the terminal and remote parts
   only.
9. **Audio over the connection**: is it meant for listening (some latency is fine) or for playing
   (it is not)? No design now, but it decides whether the channel can share a connection.

## Sources

1. GTK 4, [`gtk_window_fullscreen_on_monitor()`](https://docs.gtk.org/gtk4/method.Window.fullscreen_on_monitor.html)
2. GTK 4, [migrating from GTK 3](https://docs.gtk.org/gtk4/migrating-3to4.html)
3. `wayland.xml`, `xdg-shell.xml` and `xdg-output-unstable-v1.xml`, from [Wayland](https://gitlab.freedesktop.org/wayland/wayland) and [wayland-protocols](https://gitlab.freedesktop.org/wayland/wayland-protocols)
4. Win32, [positioning objects on a multiple display setup](https://learn.microsoft.com/en-us/windows/win32/gdi/positioning-objects-on-a-multiple-display-setup) and [the virtual screen](https://learn.microsoft.com/en-us/windows/win32/gdi/the-virtual-screen)
5. AppKit, [`NSScreen`](https://developer.apple.com/documentation/appkit/nsscreen), [`screens`](https://developer.apple.com/documentation/appkit/nsscreen/screens), [the change notification](https://developer.apple.com/documentation/appkit/nsapplication/didchangescreenparametersnotification), [`NSEvent`](https://developer.apple.com/documentation/appkit/nsevent), [`setFrame(_:display:)`](https://developer.apple.com/documentation/appkit/nswindow/setframe(_:display:))
6. AppKit, [`toggleFullScreen(_:)`](https://developer.apple.com/documentation/appkit/nswindow/togglefullscreen(_:))
7. SDL 3, [README-wayland](https://wiki.libsdl.org/SDL3/README-wayland) and [`SDL_SetWindowFullscreen()`](https://wiki.libsdl.org/SDL3/SDL_SetWindowFullscreen)
8. GDK 4, [`GdkMonitor`](https://docs.gtk.org/gdk4/class.Monitor.html), [`gdk_display_get_monitors()`](https://docs.gtk.org/gdk4/method.Display.get_monitors.html), [`GdkSeat`](https://docs.gtk.org/gdk4/class.Seat.html), [`gdk_event_get_seat()`](https://docs.gtk.org/gdk4/method.Event.get_seat.html)
9. The RandR protocol, `randrproto.txt`, from [xorgproto](https://gitlab.freedesktop.org/xorg/proto/xorgproto)
10. Win32, [`WM_DISPLAYCHANGE`](https://learn.microsoft.com/en-us/windows/win32/gdi/wm-displaychange)
11. Win32, [`EnumDisplayDevices()`](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-enumdisplaydevicesa), read in Microsoft's Win32 documentation package on NuGet (0.1.42-alpha)
12. [GTK issue 6486](https://gitlab.gnome.org/GNOME/gtk/-/issues/6486)
13. [The XInput 2 protocol](https://www.x.org/releases/current/doc/inputproto/XI2proto.txt)
14. Win32, [Raw Input](https://learn.microsoft.com/en-us/windows/win32/inputdev/about-raw-input) and [keyboard input](https://learn.microsoft.com/en-us/windows/win32/inputdev/about-keyboard-input)
15. Game Controller, [`GCMouse`](https://developer.apple.com/documentation/gamecontroller/gcmouse)
16. kitty, [`launch`](https://sw.kovidgoyal.net/kitty/launch/) and [remote control](https://sw.kovidgoyal.net/kitty/remote-control/)
17. [tmux(1)](https://man7.org/linux/man-pages/man1/tmux.1.html)
18. [OpenXR 1.1](https://registry.khronos.org/OpenXR/specs/1.1/html/xrspec.html), and `openxr.h`
19. [unix(7)](https://man7.org/linux/man-pages/man7/unix.7.html)
