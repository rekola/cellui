# Views, outputs and seats

**Design proposal, for discussion. Nothing here is built.** Second version, after review.

How a cellui application fills one large display with several views, takes over several
displays, and in the end surrounds a person in VR; and which of these to build first.

Read against cellui `1912b88`, synth `9950cf2` and stocks `e2a6a54`. Based on reading the
sources and the platforms' documentation; nothing was built or run for it except where it
says so. It extends [concurrent-scene-proposal.md](concurrent-scene-proposal.md) and
[separation-semantics-testing-proposal.md](separation-semantics-testing-proposal.md) (called
"the semantics proposal" below) and replaces one decision of the latter (section 5).

## Summary

| Question | Answer |
|---|---|
| The use cases, in order | stocks on one large display (43 inches), several views at once; synth the same; both over several monitors; VR, which is the goal. Remote sessions have no use now, and are kept possible and not built |
| What is new in this version | An output is divided into **panes**, each showing one view. The same rule that spreads views over monitors spreads them over one large display |
| *Expand* | One key, three steps: window, full screen, all displays. Views are placed by the program, never by hand unless the person wants to |
| Where is state? | In three places and no more: the tree, the scene, the seat. Sort order, filter and period are the seat's |
| How can people work both together and apart? | Each scene shows the state of one **leading seat**. Two people on one scene work together; each on their own scene, apart |
| Dialogs | Seen by the seat that opened them, on its output only; they block nobody else |
| Build first | **Panes in one window, in stocks.** One output, one scene, one seat: no change to how widgets draw. Then several monitors, then VR against a simulated runtime |

## Terms

| Term | Meaning |
|---|---|
| **View** | A named part of the application that can be shown alone: a widget subtree. stocks' Markets, Portfolio, News, Top; synth's Arrangement and Live |
| **Output** | A place the application can present on: a monitor, a terminal, a panel in VR. It has geometry (a rectangle on the desktop, or a pose in space), a size in cells and capabilities. The application holds at most one window on each; that window is the output provider's affair and is not seen in this model |
| **Pane** | A rectangle of an output that shows one view: where a view nests. An output has one or more |
| **Output provider** | What finds outputs, takes them and gives them back: a window system, one terminal, a VR runtime, later a remote connection |
| **Presentation** | The scene of one output in use, with its compositor, its panes and its layout |
| **Surface** | One widget's part in one presentation: place, size, scroll offset, nodes |
| **Seat** | One person's state: what they have focused, selected, sorted and filtered. It may have a keyboard and a pointer, and may have neither |
| **Pointer** | What a mouse or a hand moves |
| **Cursor** | The current row or cell of a table, a grid or a list. Not the pointer |
| **Caret** | The insertion point in text |

## 1. The model

### Panes: one large display and several monitors are one problem

A 43-inch display and four small monitors ask for the same thing: show more views, in places
that make sense, with nobody arranging windows. So there is one mechanism. An output has a
**nest** of panes. Each pane shows one view. The program chooses how many panes an output gets
from its size, and which view each gets from the order of the views.

As an illustration, if a 43-inch display has 3840 x 2160 pixels and a cell is 10 x 20 pixels, it is
384 x 108 cells. stocks' market table has its roomiest form at 140 columns (`kWideCols`), so one table
over the whole width is mostly empty space between columns. Four panes of about 191 x 53 each
hold the roomiest table, and stocks has exactly four contexts.

**The size of a view.** A view declares the smallest size at which it is useful *beside another*. This
is not a limit: a view alone in an 80 x 24 terminal is drawn at 80 x 24 as now.

**How an output is divided.** For n panes, try the grids of n (one row, one column, two by two, one
large and two small) and keep those in which each view has its useful size. Take the largest n for
which one is left, up to the number of views; among its grids, the one with the most room to spare for
the tightest view. Panes are in reading order and the active view keeps the first one. In a pane that
is not the first, a view keeps its place when others come and go.

**Changing what a pane shows.** `show-view NEWS` with News on screen moves the focus to its pane.
Otherwise the focused pane shows News instead, and the view it had is hidden. So `Tab` in stocks,
which steps through the contexts, does the same with one pane as today, and with four it moves
between them. A view asked for in a pane while it is in another changes places with that one.

**A view is in one pane at a time** for one person. Two lists of markets side by side are two views,
declared as two, each with a sort and a filter of its own.

### Expand and fold

| Step | What is shown |
|---|---|
| **Window** | One pane. The other views are tabs |
| **Full screen** | The current output full screen, divided into as many panes as fit |
| **All displays** | Every output of the provider full screen; all views placed |

`expand` goes one step down this list and `fold` one step up; F11 is `expand` and, at the end, `fold` to
the window. Folding returns the placement that was there before. With one output, full
screen already is all displays: there is no third step, and the hot-plug rule below holds from there. With one view, there is nothing to do on the other displays, and they are left alone.

Whether a large *window* that is not full screen should also be divided is a matter of taste. The
proposal is no, so that resizing a window never rearranges it, with `split-pane` to do it by hand.

**Which view goes where**, over several outputs:

1. Order the outputs from the current one: next is always the nearest free one to the *last placed*.
   Ties go right, down, left, up (in a ring, clockwise), so the order in which the platform lists
   monitors never matters.
2. Work out how many views each can hold. Give each output one view, then a second to those with room,
   and so on until the views run out. Four views on two large monitors are two and two.
3. Deal the views out in tab order, so that each output has a run of neighbours and neighbouring runs
   are on neighbouring outputs. The active view stays where it is.

**Hot-plug.** Expansion is automatic. While all displays are in use the set is kept filled (a window, or full screen
chosen on one of several displays, stays as it is):

- a display is plugged in: it is taken, and gets the next hidden view; with none hidden, it is left alone;
- a display goes: its views return, to an output with room in a new pane, else to the tabs;
- a view that is in a pane never changes output because another came or went.

This last rule has a price once outputs have panes. With all four views on one large display, a second
display gets nothing, as no view is hidden. The alternative is that it takes the last view of the most
divided output. That fills it, and moves something the person was looking at. See question 1.

**By hand.** Any change made by hand (a view put in another pane, a divider moved) is kept under the set
of outputs it was made with, and wins over the rule when that set returns.

**Alternatives considered:**

| Alternative | Verdict |
|---|---|
| Panes and outputs as two mechanisms | Rejected. Two sets of rules and commands for "show me more" |
| One window over all monitors | Rejected. Win32 and X11 can, Wayland cannot. One scale and one frame rate for unequal monitors |
| Several ordinary windows, placed by the person | Not a goal. Placing four windows takes too long |
| A layout file or editor | Not needed for the rule to work, and could come later as a way to write down what is kept by hand |

### Three places for state

| Place | What is there | Examples |
|---|---|---|
| **The tree and the model** | What is true for everyone | names, values, the song, the portfolios, the store |
| **The scene** (a widget's surface) | What follows from this output's size and capabilities | place, size, column widths, scroll offset, pictures, animations |
| **The seat** | What one person has chosen or is doing | focus, cursor, selection, **sort order, filter, period, open headings**, drafts, hover, press, drag, open dialogs |

The first version of this document argued for a fourth place, for sort order and filter, because two
people working apart must not share them. They belong to a person, so they are the seat's, and three
places are enough.

One thing has to be settled for that to work. Most seat state can be drawn for several seats at once:
two cursors in a table are two tinted rows. **A sort order cannot.** A table on a screen has one order,
whoever looks at it. So seat state is of two kinds:

| Kind | Drawn for | Examples |
|---|---|---|
| **Marks** | every seat attached to the presentation | focus, cursor, selection, hover, press, caret |
| **Choices** | the presentation's **leading seat** | sort order, filter, period, which portfolio, open headings, the text in a filter field |

Each presentation has one leading seat. This gives both ways of working with no further rule:

- **Apart**: each person's outputs are led by their own seat. Each has their own sort, filter and period.
- **Together**: two seats are attached to one presentation. If either sorts the table, the *leading*
  seat's sort order changes, since that is the one on the screen. Each keeps their own cursor.
- **Spectators**: a display with no seat attached is led by the operator's seat. It follows their
  choices, and shows none of their marks, tooltips, dialogs or messages.

### Seats without devices, and commands without a seat

A seat is state first and devices second. A line-prompt session that remembers a period of interest or a
sort order for the instruments table has a seat with no keyboard focus, no pointer and no presentation. It
is made when the first command stores something. A MIDI controller has no seat, and nor do a timer and a
script: their commands act on the model and take what they need as arguments. A command therefore runs in a
`CommandContext` whose seat may be null.

### Two pointers

One mouse to a seat is the ordinary case, and two mice on one computer move one pointer unless the person
has set up otherwise. If there are two pointers (section 6: X11 can, Wayland with a compositor that offers
several seats, and VR with two people in one room), this is how they are drawn:

- **Hover needs no owner.** Each pointer is on the screen with a shape of its own, so it is plain who is
  hovering. A row is drawn hovered if *any* pointer is on it, and stops when the *last* leaves. In code the
  hover is a set and not a flag; the drawing does not change.
- **Focus and cursor need an owner**, as nothing else on the screen says whose they are. With one seat they
  have the theme's accent as now. From the second seat on, each has an accent of its own, given by the
  theme. Two cursors on one row are drawn as a band split in two; two focuses on one control as two borders,
  one inside the other.
- **Press** is the presser's: two people may hold two buttons at once. One button pressed by both is
  released, and activated, once for each.
- **A tooltip** is one for each seat, at its own pointer.
- **The pointer's shape** is set for each device (`gdk_surface_set_device_cursor()` in GTK).

### Dialogs

A dialog belongs to the seat that opened it. It appears on the output where that seat works, is drawn only
where that seat is attached, takes that seat's input, and stops nobody else. Its scrim covers that output
only. On the person's other monitors the views stay bright and go on updating; a click there is refused like
a click on the scrim.

On one physical monitor with two seats, both people see what is on the glass, but only the owner can operate
it. In VR the dialog is a panel of its own, which only the owner's headset is given.

### Declarations

Names are proposals; bodies and trivial members are left out. What each step needs is in section 9: the
first uses only `ViewDeclaration`, `View`, `Pane` and `PaneLayout`.

```cpp
namespace cellui {

struct CellSize { int rows, cols; };

struct ViewDeclaration {
  std::string id;                                // stable: "markets"
  std::string title;                             // the pane's heading, the tab
  CellSize useful;                               // the smallest size worth a pane beside others
  std::function<void(Widget & root)> build;
};

class View {
 public:
  const std::string & id() const;
  Widget & root();                               // a widget root with a remembered focus
  Pane * pane() const;                           // null: hidden, a tab
};

// A rectangle of an output that shows one view.
class Pane {
 public:
  View & view() const;
  CellRect rect() const;
};

// How many panes, where. Pure functions of sizes: no scene, no widgets.
namespace pane_layout {
std::vector<CellRect> divide(CellSize output, std::span<const CellSize> useful);        // as many as fit
struct OutputPlace { Geometry geometry; CellSize size; };
std::vector<std::vector<size_t>> assign(std::span<const OutputPlace> outputs, size_t current,
                                        std::span<const CellSize> views, size_t active); // views by output
}

enum class Extent { WINDOW, FULL_SCREEN, ALL_OUTPUTS };

struct DesktopRect { int x, y, width, height; };
struct PanelPose { float position[3], orientation[4]; float width_m, height_m; };
using Geometry = std::variant<std::monostate, DesktopRect, PanelPose>;    // monostate: the provider does not say

struct OutputDescription {
  std::string id;                                // stable over a replug where the platform has such a name
  std::string name;                              // for the person
  Geometry geometry;
};

class OutputProvider {
 public:
  virtual std::vector<OutputDescription> outputs() const = 0;             // all there are, in use or not
  virtual void take(const std::string & output_id, bool full_screen) = 0; // a wish; `taken` says where it came
  virtual void release(Output &) = 0;
  virtual std::optional<std::string> makeOutput(CellSize) { return {}; }  // VR: a new panel
  Signal<> outputs_changed;                      // plugged in, removed, moved, scaled
  Signal<Output &> taken, released;
};
```

`makeOutput()` is all there is to the difference between a fixed and an elastic provider. In VR each view gets
a panel of its size and no output is ever divided; on monitors the outputs are given and the views share them.

An output in use is today's `Backend` without its event loop. A presentation is what `Application` keeps for its
one display:

```cpp
class Output {
 public:
  const OutputDescription & description() const; // where it is now, not where it was asked to be
  const DisplayInfo & info() const;
  // as Backend today: rows(), cols(), present(), requestFrame(), linkStatus(), renderingBudget(), textWidth(), ...
};

class Presentation {
 public:
  Output & output();
  std::span<Pane> panes();
  Seat * leader() const;                         // whose choices it shows
  std::span<Seat * const> seats() const;         // whose marks it shows; none on a spectators' display
};

class Seat {
 public:
  Widget * focus() const;
  void setFocus(Widget *);                       // remembered for each view
  std::span<const PointerState> pointers() const;    // empty for a line-prompt session
  Presentation * home() const;                   // where its dialogs and status line are; null without one
  // What a widget keeps for this person. Made on first use, gone with either.
  template <class T> T & state(const Widget &);
};

struct CommandContext {
  Seat * seat = nullptr;                         // null for MIDI, a timer, a script
  std::string args;
  std::function<void(std::string)> reply;        // the status line at home, or the prompt's console
};
```

What a widget becomes when it can be in two scenes or serve two seats. Neither is needed before step 9:

```cpp
class Surface {                                  // one widget's part in one presentation
 public:
  Presentation & presentation();
  Plane & plane();
  void place(int row, int col, int rows, int cols);
  template <class T> T & state();                // the widget's own per-scene state
};

class Widget {
 public:
  virtual void draw(Surface &);                  // reads the model, the leader's choices and the seats' marks
  virtual void layout(Surface &);
  void invalidate();                             // every surface it has
};
```

### The application's view of it

The smallest application is unchanged, and never says "view":

```cpp
cellui::Application app(argc, argv);
int count = 0;
app.commands().define("increment", "Adds one", [&] { count++; });
cellui::Button button(app.screen(), "Count", Command("increment"));
button.place(1, 2);
return app.run();
```

`screen()` is the root of the default view. `expand` makes it full screen and stops there.

stocks:

```cpp
app.declareViews({
  {.id = "markets",   .title = "Markets",   .useful = {20, 110}, .build = buildMarkets},
  {.id = "portfolio", .title = "Portfolio", .useful = {12, 100}, .build = buildPortfolio},
  {.id = "news",      .title = "News",      .useful = {12, 90},  .build = buildNews},
  {.id = "top",       .title = "Top",       .useful = {20, 80},  .build = buildTop},
});
```

synth:

```cpp
app.declareViews({
  {.id = "arrangement", .title = "Arrangement", .useful = {40, 120}, .build = buildArrangement},
  {.id = "live",        .title = "Live",        .useful = {40, 120}, .build = buildLive},
});
```

The sizes are guesses to be tuned. Neither program creates a window, asks how many displays there are or
handles a display being plugged in. The status line, the prompt and the menu are not part of a view: they
belong to the output that is the seat's home.

### What the two programs have to change

**stocks.** The contexts are not subtrees now. One `Table`, one `TagBar` and one list of periods serve all four,
and `Browser` saves and restores a `View` record (tag, portfolio, sort, scroll, selection) as the context
changes. As views each has a table and tags of its own, and that code goes. What must be decided once and not
four times is what to load: `history_edges_` and `top_wanted_` follow what is on the screen, and with several
views on it they are the **union** of what the visible ones show. If each view set them in turn, two of them
would cancel each other's subscriptions for ever.

**synth.** `InteractiveUI` owns one `PatternEditor`, and switching views calls `setLiveMode()`, which swaps the
editor's `PatternSource`. Two views at once need two editors, one for each source. The sources are separate
classes already, so the cut is along a seam; the state the editors share now (`buffer_states_`, the clipboard,
held notes) has to be divided by hand. The spectrum and heatmap panels are in both views too, each fed through
one slot; a view that is showing gets slots of its own, or the scopes move out of the views.

## 2. Where today's state goes

| Today | Goes to | Notes |
|---|---|---|
| `Widget::plane_`, `move()`, `resize()`, `getDim()`, `shown()` | `Surface` | The widget keeps only *wants to be shown*, which semantics uses |
| `focused_` in Button, Checkbox, Spinner, TextInput, TagBar, Table, Tree, Cards | `Seat::focus()`, asked while drawing | One fact, copied in each; `DropDown` too |
| `hover_`, `pressed_` and the like | `Seat` | Shown where the seat is attached. Hover is asked as "is any pointer here" |
| `InputDispatcher::focus_`, `grab_`, `pressed_`, `hover_`, `drag_`, `after_drag_` | `Seat` | The dispatcher becomes functions over (seat, presentation, tree) |
| `InputDispatcher::roots_` with remembered focus | `Seat`, per root | |
| `InputDispatcher::areas_` | `Presentation` | Hit areas are of a frame, and each output has its frames |
| `InputDispatcher::modals_` | `Seat` | See below |
| `Widget::dispatcher_` | Goes | A root pointing at the one dispatcher assumes there is one |
| `Widget::pending_prefix_`, `Application::pending_prefix_`, `KeyReader`, the escape echo | `Seat` | A half-typed `C-x` is one person's |
| `WheelAcceleration`, double-click times | `Seat` | |
| `Application::root_plane_`, `buffer_`, `charts_` | `Presentation` | |
| `Application::screen_`, `root_widget_` | The default `View` | |
| `Application::backend_` | an `Output` from the `OutputProvider`, and one `EventLoop` for the process | A backend owns a loop today; two of them are two loops |
| `Application::kind_`, `hasScreen()` | `Output::info()`; whether there is a screen is a question about *now* | stocks and synth read it as a constant |
| `styles_` | A theme choice per presentation | `StyleProvider::window_focused` goes to the seat and `quality_reduced_motion_` to the output: both sit in the shared style today |
| `FramePacer`, `NativeFrameGate`, `LinkMonitor`, `QualityClassifier`, `RenderingBudget` | Stay in the output | Already one for each backend. The part of the model that is done |
| `FrameStarted` broadcast | Per presentation | Two outputs at 60 and 144 Hz would otherwise tick each animation at 204 Hz. Easing has to read the clock, not count frames |
| `TooltipService` target, delay, dismissal | `Seat`; its popup is a node in the presentation under the pointer | |
| `CommandPalette` | `Seat`, whole: query, list, selection | Two people can each have one open |
| `UiContext` keymap profile, active reader | `Seat` | Clock, command text and app context stay |
| `Reader`, the caret | The open editor in `Seat`; the caret is a node property in each presentation, one for each seat | A terminal has one hardware cursor: the attached seat with the keyboard gets it, others are drawn |
| `Application::message`, `StatusLine::message_` | `CommandContext::reply`; the status line is on the seat's home output | A message for everyone (a source failed) goes to every seat |
| `setClipboardText()` | The seat's own device | A remote person's copy must land on *their* clipboard |
| `BackendEvent::CLOSE` quits | Releases the output. Whether the program then ends is its `Lifetime` (section 7) | |
| `Application::rows()`, `cols()` | The pane's size inside a view | The first thing to change: panes need it |

### Focus and the platform's focus

The platform decides which *window* gets the keys; the seat decides which *widget*. With a window on each of
four monitors and one seat they can disagree, and on Wayland a program cannot simply take the focus for another
of its windows. The rule: **keys follow the seat, not the window they arrived on.** When the person clicks or
activates a window, the seat's focus moves to the view there. When the program moves the focus to another
monitor (`Tab`, `show-view`), it asks the platform to activate that window and does not depend on the answer.
The focus is drawn as active while *any* of the application's windows has the platform's focus.

### Modal dialogs and nested loops

`showModal()` runs a nested `EventLoop::run()` and returns when the dialog closes. With one seat this goes on
working, on one display and on four. With two it cannot: if A opens a dialog and then B does, B's loop runs
inside A's, and when A closes theirs, A's `showModal()` cannot return until B's has. "Dialogs block nobody
else" is therefore not true of the present mechanism.

| Option | Verdict |
|---|---|
| Dialogs answer through a callback: `open(dialog, on_done)` | **Recommended**, before the second seat. C++20 coroutines could be put over it |
| A thread for each seat | The widget tree is UI-thread only. No |
| One dialog at a time in the process | Is exactly the blocking that is not wanted |

It is not needed for panes or monitors, but the pattern is spreading. `DropDown` opens its list through
`UiContext::chooseFromMenu()`, which returns the chosen index from a nested loop, and
`Application::showMessage()` returns when the box is closed. New code that opens a dialog should take a
callback from now on.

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
- **With no seat**, a command that needs a choice or a cursor takes it as an argument or says that it is
  missing. `Table::selected()`, which knows of no seats, answers for the seat the current event or command
  came from, and in a program with one seat for that one.
- **A new seat** starts from the leading seat's choices, and its own cursor on the same row.
- **Scroll follows the cursor** of the seat that moved it, in the presentation where it works. A spectators'
  display follows the leading seat's.

M = model, the same for everyone. V = per scene (surface). S = per seat; **bold** there marks a *choice*, of
which the leading seat's is shown.

### cellui

| Widget | M | V | S |
|---|---|---|---|
| `Button` | face, command | fitted size | focus, pressed |
| `Checkbox` | the flag | drawn cache | focus |
| `Spinner` | the value | slide animation, rim plane, drawn cache | focus, pressed arrow, `editing_`, `edit_buffer_`, `wrong_` |
| `TextInput` (and `NumberInput`, `DateInput`), `TextField`, `LineEditor` | the committed text | horizontal scroll, `rest_` | **the draft**, `invalid_`, caret, anchor, drag, last press |
| `InlineEditor`, `Reader` | — | reader plane, indicator | open, draft, cursor |
| `Label` | text | size | — |
| `TagBar` | the tags | chip planes | **the chosen tag**, focus |
| `DropDown` | options, the chosen one | — | focus; the open list is a `PopupMenu` |
| `Table` | model, columns | `ScrollAxis`, wheel pace, column widths | **sort column and order, row order**, selected row and key, cursor column and button, pressed cell or heading, hover, thumb drag |
| `Tree`, `TreeView` | rows | viewport, drawn rows | **opened and closed headings**, cursor, pressed, wheel |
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

A field that is part of a view (a filter) shows the leading seat's draft with the caret of each seat attached. If two
people type into it, both edit that draft; an insertion before the other's caret moves it. A field in anything a seat
opened (a prompt, a form, an inline edit) is that seat's alone.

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
| `UI` | — | which views are in panes (`view_`); theme by display | **outline shown**, prompt |
| `InteractiveUI` | `profile_` | layout, meter, spectrum and heatmap slots | `active_element_`, `escape_taker_`, `pointer_position_` |

The arrangement's cursor row *is* the transport's position (`cursorFollowsTransport()`), and the current track is the
song's, which connected Launchpads also move. This cursor is therefore in the model, for now. `Controller` holds more of
the kind: `clip_grid_focused_`, `focused_clip_id_` and `focused_clip_track_id_` say what a person looks at, and the clip
preview follows them.

With a second seat the step input matters more than the count suggests: a half-typed chord or velocity that two people
share is wrong data in the song, not a cosmetic fault.

### stocks

| Where | M | V | S |
|---|---|---|---|
| `Browser` | undo history | which contexts are in panes; `fit_` (columns by width), scroll in `views_[]` | **tag, period, portfolio, sort**, selection in `views_[]`, `hover_row_`, `hover_column_`, the price popup |
| ... `action_key_`, `action_portfolio_` | — | — | goes: it is an ambient target for the command being run, which is what `CommandContext` carries |
| ... `history_edges_`, `top_wanted_` | the union of what all visible views show | the rows shown there | — |
| `TopPage` | the lists | as `Cards` | `pressing_`, focus |
| `AttributeModal`, `TransactionsModal`, `SourceStatusModal` | the data | `body_` scroll, wrapped lines, `value_cols_`, widths | — |

## 4. Layout

**In one output.** A change of size, of the extent or of the views gives a new division (`pane_layout::divide`);
each visible view's root is placed in its pane, resized, and lays itself out as it does now. Panes are separated
by a column, and by a row that is the lower one's heading. The heading names the view and shows which pane has
the focus.

What a program must stop doing is asking the *display* for its size. stocks' `Browser::layout()` picks columns by
the display's width; it has to be the pane's. The same goes for `getDim()` of the root and for `Application::rows()`
and `cols()` anywhere inside a view.

**The cost** has not been measured. What can be said:

- Dividing and assigning are arithmetic over a handful of views, on a resize or a plug.
- Four views showing are drawn as four views change. A table that is showing costs the same as it did when it was
  the only one, so four cost four times one, and more of the store's changes are now visible.
- Composition is by output and goes over what changed. A cell is 120 bytes (`sizeof(CellBuffer::Cell)` on Linux
  x86-64, compiled for this proposal), so a grid of 384 x 108 is 5 MB, and an output keeps several of them. This is
  the number to measure first on the large display: the frame time with four live views at full size.
- Several outputs are composed one after the other on the UI thread. The scene was made so that this can move to a
  thread of its own; several monitors are the first good reason to do so.
- A picture drawn by a worker has one writer in each scene. The same view on the operator's and the spectators'
  display is drawn once for each distinct size and published to both where the sizes agree.

**A hidden view** keeps its planes, not shown: it is not drawn, is marked as changed once however much changes, and
its slots are paused as covered ones are now. It is laid out when it is next shown, since its pane may be another size.

**A view that moves within an output** is resized and moved.

**A view that moves to another output** changes scene, and nodes cannot change scene (the scene refuses a foreign
handle). The view's widgets must not be rebuilt, as a draft or an inline edit would be lost. The planes are objects
on the UI side whose nodes the mirror makes, so the subtree of planes can be handed from one root plane to another:
nodes are destroyed in the old scene and made in the new, and everything is marked as changed. Slots have to be
opened again, as their writers hold a node of the old scene; the widget is told, by a virtual call that the scopes
in synth implement. The top row of a table is carried over by its *key*, since the offset in another size of pane
means something else. The seat's state is untouched. A drag in progress is cancelled.

With this, a widget needs only one plane at a time for panes, monitors and VR with one person. A widget in **two**
scenes at once, which `draw(Surface &)` is for, is needed only by a spectators' display that shows the same view, and
by a second person working apart.

**With two scenes for one view**, layout runs for each: `layout(surface)` from the root down in the presentation
whose size changed, then `draw(surface)` for what is visible and changed, then one commit. A position given with
`Widget::place(row, col)` is kept in the tree and applied in each.

## 5. Semantics, the driver, the reader and the line prompt

**State of that work.** Most of it is merged: opaque owner tags, `UiContext`, the reader and names out of the plane,
`Semantics.h`, several widget roots, `UiClock` and `testing::Driver`. What remains is write-through surfaces in place
of the mirror, moving the fixtures, and the end of the public `TestBackend`.

### Conflicts

| The semantics proposal | Here |
|---|---|
| "The host owns the **one active keyboard scope per display/session**" (section 5; question 3) | One per seat. With one person over four monitors there is one scope in all, and per display is wrong already then. The multi-root code stays: roots become views' roots |
| "By default it restricts that display's input" (modals) | Restricts the seat that opened it, on all its displays, and nobody else |
| `SemanticState` has `focused` and `pressed`; `SemanticChange` has focus | Not properties of the control. `semantics()` gives what is true for everyone; `seat.semantics(widget)` adds that seat's focus, press and cursor |
| `selected` on rows and items | The seat's. For a control whose selection is its value (a drop-down in a form), it stays the control's |
| `visible` is derived from the plane | "Wants to be shown" is in the tree. "Is on screen" is asked of a presentation. With no output a control is still operable by name, so availability may not depend on the second |
| `TableViewState` has first visible row and current cell | The first is the surface's; the second, and the sort order, the seat's |
| Deferred `SemanticSnapshot`: one `keyboard_focus`, `modal_scope`, bounds and epoch | One for each (seat, presentation). Not built, so only the design changes. A screen reader is one person's, on one output, and wants exactly this pair |
| `ActionRequest` without an origin | Gets a `Seat *`, which may be null |
| "A `Widget` receives a `UiContext` and an optional `Surface`" | One at a time to begin with, but it changes scene when its view changes output; several from step 9 |
| "One visible input caret per active scope" | One per seat in each presentation |
| Its step 4: planes assign a node at creation | The largest overlap. Section 9 says what has to be agreed |
| Its question 7: keep synchronous modals, script the next turn in tests | Holds for one seat only |

Where they agree, and it matters: neither the scene nor the widget points at the other; the tag is opaque; line
queries read the model and never what is visible.

### What each becomes

- **Test driver.** One output and one seat by default, so existing tests stand. For panes nothing is added:
  `Options{.rows = 108, .cols = 384}` is a large display. Later `driver.addOutput(...)` and `driver.addSeat()`.
  `find()` stays seatless, since a name is a name for everyone; a view's root is a named group, so a control can be
  looked for within it.
- **Screen reader.** Belongs to one seat, and follows its focus from pane to pane and monitor to monitor. The
  platforms' adapters expose one window's tree each, so the tree of an output is its panes, each a named group.
- **Line prompt.** `views` lists the views, and the commands that only present say that there is no screen here, as
  stocks' command-first rule has it. A period or a sort order set at the prompt is remembered in the session's seat.
- **No screen.** The tree without a scene is not quite true today. A platform without a screen has a root plane of
  0 x 0, and synth does not have its widget tree there at all: `main.cpp` makes a `HeadlessUI` **or** an
  `InteractiveUI`. stocks makes its `Browser` in every mode.

## 6. What each platform allows

Read in December 2026. **Source** says how each statement was checked: *doc* is the text of the document itself,
*search* is a search engine's extract from the named page, *open* is not established. The OpenXR specification's site
refuses automated readers, so those statements rest on `openxr.h` as packaged and on extracts.

### Taking a chosen display full screen

| Platform | Finding | Source |
|---|---|---|
| GTK 4 | `gtk_window_fullscreen_on_monitor()` "asks"; "you shouldn't assume the window is definitely fullscreen afterward, or that the windowing system allows fullscreen windows on any given monitor". The result is seen in the `fullscreened` property | doc [1] |
| GTK 4 | `gtk_window_move()` and `gtk_window_set_position()` were removed as X11-specific. A *windowed* window cannot be placed on any backend through GTK | doc [2] |
| Wayland | `xdg_toplevel.set_fullscreen(output)`: "the client's preference as to which display"; whether it happens "is subject to compositor policies". There is no request that places a toplevel | doc [3] |
| X11 | The window manager decides; through GTK it is the same call as above | doc [1] |
| Win32 | `SetWindowPos()` to the rectangle from `GetMonitorInfo()`: any window, any monitor. The one platform where *expand* and *fold* can be exact | doc [4] |
| macOS | `toggleFullScreen(_:)` takes no screen, only a sender. `setFrame(_:display:)` places a window | doc [5][6] |
| SDL 3 | Full screen is "borderless fullscreen desktop mode" by default, and `SDL_SetWindowPosition()` can move such a window "onto a different display"; on Wayland it does nothing for an ordinary window | doc [7] |

On Wayland *all displays* is a set of wishes that may come out differently. The provider therefore looks at where each
window went (GTK's `enter-monitor`, which `src/gtk/Window.cpp` already connects) and reports that; the views are
assigned by what was got. If two windows end up on one display, one is given back and its views go to the other.

### Geometry and hot-plug

| Platform | Geometry | Change | Stable identity | Source |
|---|---|---|---|---|
| GTK 4 | `gdk_monitor_get_geometry()`: position and size "within the display coordinate space", in application pixels | `items-changed` on the list from `gdk_display_get_monitors()` | connector, manufacturer, model, description; no serial number | doc [8] |
| Wayland | `xdg_output.logical_position` in the global compositor space. `wl_output`'s own position is partial and some compositors "might fake this information" | a global appears or goes | name and description | doc [3] |
| X11 | RandR, one coordinate space | `RRScreenChangeNotify`, `RROutputChangeNotify` | output name; EDID as a property (*open*) | doc [9] |
| Win32 | `EnumDisplayMonitors()`; the primary monitor holds the origin and others may be negative | `WM_DISPLAYCHANGE` to top-level windows, documented for a change of resolution; that it comes for every plug is *open* | `EnumDisplayDevices()` with `EDD_GET_DEVICE_INTERFACE_NAME`: a name for each monitor | doc [4][10][11] |
| macOS | `NSScreen.screens`: "The array should not be cached" | `didChangeScreenParametersNotification` | `NSScreenNumber`, `localizedName`; whether the number survives a replug is *open* | doc [5] |
| SDL 3 | `SDL_GetDisplayBounds()` | `SDL_EVENT_DISPLAY_ADDED`, `_REMOVED`, `_MOVED` | the display's name; an id for the session | doc [7]; identity *open* |

A GTK issue reports trouble with the monitor list's change signal [12]. The provider should compare the whole list on
any signal, and wait for it to settle: plugging one monitor often gives several events. Two identical monitors on
GTK can be told apart only by connector, so an arrangement made by hand may come back with them exchanged.

### Several pointers or seats

| Platform | Finding | Source |
|---|---|---|
| Wayland | `wl_seat` is "a group of keyboards, pointer and touch devices" that "maintains a keyboard focus and a pointer focus". There may be several | doc [3] |
| GTK 4 | `GdkSeat` "represents a collection of input devices that belong to a user"; `gdk_display_list_seats()`, `seat-added`, and `gdk_event_get_seat()` names the seat of an event. `gdk_surface_set_device_cursor()` sets a pointer's shape for one device | doc [8] |
| X11 | XInput2: "A master pointer is represented by a visible cursor on the screen. A master keyboard is represented by a keyboard focus", and each pointer is paired with a keyboard. A second pair has to be made by the person | doc [13] |
| Win32 | One keyboard focus, shared "among all windows on the display", and one system pointer. Raw Input can tell "two mouse devices" apart, but the application would draw the second pointer and route everything itself | doc [14]; that there is one pointer is *open* |
| macOS | `NSEvent` names a device only for tablets | doc [5] |

So with GTK on Linux the event says which seat it came from, and with one seat there is nothing to do. On Windows and macOS
two pointers would be a second input system, and are not proposed.

### macOS

A window for macOS is planned and there is none now; the terminal works there. What this proposal asks of it, since it
costs little at the start and much later:

- a window for each `NSScreen`, made and closed while running, and `didChangeScreenParametersNotification` from the
  first version;
- *all displays* by borderless windows over the screens' frames, and not by `toggleFullScreen(_:)`, which takes no
  screen and moves the window into a Space of its own. `NSScreen.screensHaveSeparateSpaces` says how the person has set
  this up. That the borderless way hides the menu bar and the Dock on each display is to be tried;
- one event loop for the process with the windows on it, as in section 9, step 5.

### Terminals

A terminal is one output, and can be divided: a terminal filling a large display gets panes exactly as a window does.
It cannot open another, so *expand* in a terminal goes from one pane to several and no further. Two terminals in one
process are refused now (`TerminalSession` keeps its saved modes in one global); this matters only for remote sessions.

### VR

What can be said without a device:

- **A panel is a quad layer.** `XrCompositionLayerQuad` is a rectangle with a `pose`, a `size` in metres and an image
  from a swapchain; the specification describes it as meant for user interface elements and two-dimensional content. A
  runtime must take at least 16 layers (`XR_MIN_COMPOSITION_LAYERS_SUPPORTED`), so a panel for each view and some for
  dialogs and tooltips fit. A cylinder layer is an extension. *(header and search [15])*
- **Layers are drawn in the order they are handed over and not by distance.** Panels that overlap from where the person
  stands must be sorted by the application each frame. A ring avoids the question. *(search [15])*
- **Drawing.** A frame in pixels for each panel, from the Vulkan renderer, which today draws only into a window's
  swapchain. This is the one large piece of cellui work that VR needs and monitors do not.
- **Legibility** decides the size of a panel in cells, by the headset's pixels per degree. That is an output's size and
  capability like any other: `useful` and `divide()` already react to it.
- **The pointer** is where a ray from the hand or controller meets a panel. Two hands are two pointers of one seat.
- **Focus.** The session has input only in the state `FOCUSED`; in `VISIBLE` it is seen and gets none. This is the
  platform's focus of section 2. *(search [15])*
- **Two people in one room** are two headsets, so two runtimes and, most likely, two processes. The second one is a
  remote client: the one real use for section 7.
- **Without a device** the open runtime Monado has a simulated headset, and a driver that makes a virtual headset and
  controllers moved by keyboard and mouse (`QWERTY_ENABLE=1`). Enough to build and test the provider, the ray and the
  placing of panels, and not to judge legibility or comfort. *(search [16])*

## 7. Remote sessions: not planned, not prevented

There is no use for them now. They come back with a second person in VR, or with a synth that plays on a server and is
looked into. A client would be an output provider with a seat, over one connection divided into channels, each with its
own flow control, so that a channel for sound can be added.

Nothing is built for this. What is kept, because it is cheap to keep and expensive to restore:

1. pacing, quality, link class and capabilities are per output, as they are per backend now;
2. a frame holds no pointers into the application and no platform handles;
3. the life of the application does not hang on an output (below);
4. one output that is slow is simply not drawn, with no queue to grow, and nothing on the UI thread waits for it;
5. `textWidth()` goes through the surface. It is a synchronous question to the display now, asked in layout; for a remote
   window it would be a round trip for each string, so the answer must be able to come from metrics held on this side.

**The life of the application** depends on how it was started. Started as a local program, it ends with its last output:
synth stops playing when its window closes. Started as a server, it goes on until told to stop. This is a setting made
at the start (`Lifetime::WITH_LAST_OUTPUT`, the default, or `Lifetime::UNTIL_STOPPED`), and headless mode is the second
today.

**Sound** to a client has two very different requirements, and the choice is not needed now. *Listening* to what a server
plays can be buffered by a few hundred milliseconds. *Playing* an instrument on a remote synth means that a key pressed
here is heard here within some ten milliseconds, there and back. The first needs only a channel; the second also needs a
transport without queues and is not possible over many networks.

## 8. What to build first

| | Panes on one display | Several monitors | VR | Remote terminal |
|---|---|---|---|---|
| **Use now** | stocks on a 43-inch display; synth on a large one | synth and stocks, four monitors | The goal; no device yet | None |
| **Needs in cellui** | Views, panes, division | Several outputs on one loop, a presentation for each, one seat over them, a GTK provider, moving views between scenes | The same, rendering to an image, OpenXR, rays | Outputs that come and go, `TerminalSession` without its global, a protocol |
| **Needs in the programs** | Contexts of stocks as views; two pattern editors in synth | Nothing more | Nothing more, if it holds that no program knows its outputs | An interactive UI made on a running program |
| **Proves** | Views; one focus over several; loading by union; the assignment, in the part about sizes | Outputs, geometry, hot-plug, several scenes | Poses, elastic outputs | Seats, no output |
| **Does not prove** | Outputs, scenes, seats | Seats | Seats | Views, geometry |
| **Risk** | Low. Mostly in the programs | The compositors' behaviour | High; legibility unknown until there is a device | Medium |
| **Tests without hardware** | All, at any size | The rule and a fake provider in CI; real plugs by hand | A simulated runtime | All |

**Recommendation: panes first, in stocks.** It is useful at once on hardware that is here; it needs no change to the
scene, to a backend or to how a widget draws; and its products (views as subtrees, the assignment, commands to move
among views, two pattern editors in synth) are all needed by each later step. Each view in stocks that asks for the
size of its pane and not of the display is a view that will work on a monitor and on a panel in VR.

What it leaves unproved is the half about outputs and seats. Monitors prove outputs next. Seats are proved last, since
one person is all that any present use has.

### The smallest useful version

> stocks on a large display: F11 makes it full screen and shows Markets, Portfolio, News and Top at once, each with its
> own sort, tag and selection. `Tab` goes from one to the next. F11 again returns to the window and its tabs. In a small
> window or terminal nothing has changed.

One output, one seat, stocks only. Not in it: other monitors, dividers moved by hand, remembered arrangements, synth.

Two things to look at once it runs, and not before: whether a chart should be a view that follows the selected row rather
than a dialog over everything, which on a large display is an obvious use of the room; and the default font size, as
rows across 43 inches are read from further away.

## 9. Migration

Each step leaves all three projects building and passing. stocks follows cellui's `main`, so a breaking change in cellui
needs the stocks change ready to merge with it; synth is pinned and follows when its pin moves. New calls are added
beside the old, and the old removed when both have moved.

| # | Step | cellui | synth | stocks |
|---|---|---|---|---|
| 1 | **Views and panes** in one output: `declareViews()`, division, headings, `show-view`, `next-view`, `expand` and `fold` to full screen | new `View.*`, `PaneLayout.*`; `Application.*` | — | — |
| 2 | **Contexts as views**, each with its table and tags; loading by union. One pane: looks as before | — | — | `Browser.*` divided; `TopPage.*`, tests |
| 3 | **stocks uses panes. First useful version** | — | — | `Browser.*`, `main.cpp`, guide |
| 4 | **Two pattern editors**, two views | — | `InteractiveUI.*` divided; `PatternEditor.*` (`setLiveMode()` goes), `UI.*`, the slot sinks, `ScopePanel.h` | — |
| 5 | **One loop for the process.** `Application` owns it; a backend is given it | `EventLoop.h`, `PlatformEventLoop.h`, `Backend.h`, `Application.*`, `term/TerminalSession.*`, `gtk/Window.*`, `gtk/GlibEventLoop.*`, `win32/`, `vulkan/`, `LineBackend.h`, `NoScreenBackend.h`, `TestBackend.h` | `InteractiveUI.cpp`, `WaitSources.h` | `main.cpp`, `Browser.cpp` |
| 6 | **`Presentation`**, then several. Root plane, hit areas, theme, charts and frame tick for each; a view handed from one to another | new `Presentation.*`; `Application.*`, `SurfacePlane.*`, `SceneMirror.*`, `StyleProvider.h`, `InputDispatcher.h`, `ImageSlot.*` | the slot sinks open again after a move | — |
| 7 | **Output provider**: the assignment over outputs, hot-plug, *all displays*. GTK first, then Win32, SDL. **Several monitors** | new `OutputProvider.h`, `OutputAssignment.*`; `gtk/Window.*`, `win32/`, `vulkan/SdlHost.*` | — | — |
| 8 | **VR**: Vulkan to an image; an OpenXR provider; rays | `vulkan/`, new `xr/` | — | — |
| 9 | **`Seat`** taken out of the dispatcher; `CommandContext`; dialogs by callback; `draw(Surface &)` widget by widget; **spectators' display, second person** | new `Seat.*`; `InputDispatcher.h`, `EventTypes.h`, `KeyReader.h`, `TooltipService.*`, `CommandPalette.*`, `CommandRegistry.h`, `UiContext.h`, `ModalDialog.*`, `DropDown.*`, then each widget in section 3 | `InteractiveUI.*`, dialogs, the widgets, `PatternEditor` last | `Browser.*`, the modals |

Steps 1 to 3 and step 4 are independent once 1 is in, and so are 5 to 7 of 4. Two parts of step 9 are worth taking earlier
if they come up: new dialogs take a callback, and a `Seat` with one instance can replace the dispatcher's fields whenever
the dispatcher is being changed.

A macOS window enters at step 5 or later, so that it is written once, against a loop it does not own.

### Order with the semantics and testing work

- **Steps 1 to 4 touch nothing of it** and can go on beside it.
- **Agree on the write-through surface before it is started.** That step gives each plane its node at creation, in one
  scene for good. Step 6 here needs a subtree of planes to change scene, and step 9 needs a widget to have several. If the
  write-through step is written as "a plane's nodes belong to a scene it can be taken out of", both follow; if not, it is
  undone. It rewrites `SurfacePlane` and `SceneMirror` as step 6 does, so the two must not be in work at once.
- **`MenuBarWidget`** takes keys through capture handlers on the root. The menu belongs to the output and not to a view, so
  with several views its root is the application's.
- **Moving fixtures off `TestBackend`** is not blocked by anything here.
- **Splitting `focused` out of `SemanticState`** goes with step 9.

## 10. Tests

In CI, with no display, on `ManualClock` and the real scene.

| Area | Test |
|---|---|
| **Division** | Tables of size to panes: 80 x 24, 384 x 108, tall, narrow, one view, more views than fit, a view too large for any grid. No pane is under its view's useful size, none overlap, all lie inside |
| **Panes** | At 384 x 108 the four views of stocks are found by name, each in its own rectangle; `Tab` goes round them and back; `show-view` for one that is showing moves the focus and changes no pane; for a hidden one it takes the focused pane |
| **Views are apart** | Sort one table: the others keep their order. Shrink to one pane and grow again: each has its sort, selection and top row |
| **Loading** | Two visible views want different histories: both are asked for, and none twice; hide one and only its own are dropped |
| **Expand, fold** | Window, full screen, all displays and back gives the first placement and focus. One view, one display |
| **Assignment** | `FakeProvider` with any geometry: a row, a square, unequal sizes, a ring of poses, more displays than views, ties. The same set listed in another order gives the same result |
| **Hot-plug** | Plug, unplug, unplug the active one, unplug and replug, unplug in the middle of a drag; three events in one turn give one change. No view in a pane changes output except when its own goes |
| **Wishes not granted** | The provider puts the window elsewhere, or not at all: no view is lost and none is shown twice |
| **A view changes scene** | An open inline edit survives with its text and caret; the table's top key is on top; no node is left in the old scene; the slot's worker goes on in the new one |
| **Two scenes, two sizes** | Changes reach both; a scroll in one does not move the other; each has its own frame tick |
| **Slow output** | One stops taking frames: the other's count is as without it, and on resuming it gets the newest and not the old ones |
| **Two seats, one scene** | Two focuses, two cursors; hover stays until the last pointer leaves; sort by either changes the one order; a half-typed `C-x` of one does not touch the other's `x` |
| **Two seats, two scenes** | Different sort orders of one table at once |
| **Dialogs of two seats** | A opens, B opens, A closes first and A's callback has run; B could work throughout |
| **Spectators** | A presentation with no seat shows the leader's choices and no focus, tooltip, dialog or message |
| **A seat goes** | With a button down, a drag, an open prompt: nothing dangles, and what was held is released (synth's notes) |
| **No scene** | Build the views with no output: names, values and actions work; add an output and the first frame shows the changed value |
| **No seat** | A command from MIDI runs; one that needs a cursor says so |

Real windows get a small test on what Xvfb can show: two windows in one process, one closed. Whether Xvfb can be made to
show GTK several monitors has to be tried. Taking displays, and plugging them, stay a written manual check on GNOME, KDE,
one wlroots compositor and Windows.

## 11. Questions

**Answered in review:** use cases and their order; people may work apart and together; the first version may be stocks only;
dialogs are seen by one seat and block nobody else; the program's end depends on how it was started; a macOS window will
come; synth's edit position and current track stay the song's for now, and may become the seat's later, which is outside
this proposal.

**Open:**

1. **A new display when no view is hidden.** All views are already in panes on one large display and another is plugged in.
   Should it stay empty (a view never moves by itself), or take one from the divided display?
2. **Which views will synth have?** Two to four at once are wanted, and there are two now. Should the pattern editor, the
   clip grid, the scopes or the messages become views of their own?
3. **The status line with several displays.** Proposed: only on the seat's home output, which is the operator's display if
   one is designated and otherwise the one where the person expanded from. A spectators' display never has one. How is a
   display designated for spectators: by a command, kept with the arrangement?
4. **Should a large window that is not full screen be divided too?** Proposed: no.
5. **A window for macOS**: a backend of its own like the Win32 one, or the SDL and Vulkan one brought over? The second also
   serves VR, but its Vulkan would run over a translation layer there.

## Sources

1. GTK 4, [`gtk_window_fullscreen_on_monitor()`](https://docs.gtk.org/gtk4/method.Window.fullscreen_on_monitor.html)
2. GTK 4, [migrating from GTK 3](https://docs.gtk.org/gtk4/migrating-3to4.html)
3. `wayland.xml`, `xdg-shell.xml` and `xdg-output-unstable-v1.xml`, from [Wayland](https://gitlab.freedesktop.org/wayland/wayland) and [wayland-protocols](https://gitlab.freedesktop.org/wayland/wayland-protocols)
4. Win32, [positioning objects on a multiple display setup](https://learn.microsoft.com/en-us/windows/win32/gdi/positioning-objects-on-a-multiple-display-setup) and [the virtual screen](https://learn.microsoft.com/en-us/windows/win32/gdi/the-virtual-screen)
5. AppKit, [`NSScreen`](https://developer.apple.com/documentation/appkit/nsscreen), [`screens`](https://developer.apple.com/documentation/appkit/nsscreen/screens), [the change notification](https://developer.apple.com/documentation/appkit/nsapplication/didchangescreenparametersnotification), [`NSEvent`](https://developer.apple.com/documentation/appkit/nsevent), [`setFrame(_:display:)`](https://developer.apple.com/documentation/appkit/nswindow/setframe(_:display:))
6. AppKit, [`toggleFullScreen(_:)`](https://developer.apple.com/documentation/appkit/nswindow/togglefullscreen(_:))
7. SDL 3, [`SDL_SetWindowPosition()`](https://wiki.libsdl.org/SDL3/SDL_SetWindowPosition), [`SDL_EventType`](https://wiki.libsdl.org/SDL3/SDL_EventType), [README-wayland](https://wiki.libsdl.org/SDL3/README-wayland) and [`SDL_SetWindowFullscreen()`](https://wiki.libsdl.org/SDL3/SDL_SetWindowFullscreen)
8. GDK 4, [`GdkMonitor`](https://docs.gtk.org/gdk4/class.Monitor.html), [`gdk_display_get_monitors()`](https://docs.gtk.org/gdk4/method.Display.get_monitors.html), [`GdkSeat`](https://docs.gtk.org/gdk4/class.Seat.html), [`gdk_event_get_seat()`](https://docs.gtk.org/gdk4/method.Event.get_seat.html), [`gdk_surface_set_device_cursor()`](https://docs.gtk.org/gdk4/method.Surface.set_device_cursor.html)
9. The RandR protocol, `randrproto.txt`, from [xorgproto](https://gitlab.freedesktop.org/xorg/proto/xorgproto)
10. Win32, [`WM_DISPLAYCHANGE`](https://learn.microsoft.com/en-us/windows/win32/gdi/wm-displaychange)
11. Win32, [`EnumDisplayDevices()`](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-enumdisplaydevicesa)
12. [GTK issue 6486](https://gitlab.gnome.org/GNOME/gtk/-/issues/6486)
13. [The XInput 2 protocol](https://www.x.org/releases/current/doc/inputproto/XI2proto.txt)
14. Win32, [Raw Input](https://learn.microsoft.com/en-us/windows/win32/inputdev/about-raw-input) and [keyboard input](https://learn.microsoft.com/en-us/windows/win32/inputdev/about-keyboard-input)
15. [OpenXR 1.1](https://registry.khronos.org/OpenXR/specs/1.1/html/xrspec.html), and `openxr.h`
16. [Monado](https://monado.freedesktop.org/), and [developing with it](https://monado.freedesktop.org/developing-with-monado.html)
