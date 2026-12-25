# Views, outputs and seats

**Design proposal, for discussion. Nothing here is built.** Fifth version, after four reviews.

How a cellui application fills one large display with several views, takes over several
displays, and in the end surrounds a person in VR; and which of these to build first.

Read against cellui `1912b88`, synth `9950cf2` and stocks `e2a6a54`. Based on reading the
sources and the platforms' documentation; nothing was built or run for it except where it
says so. It extends [concurrent-scene-proposal.md](concurrent-scene-proposal.md) and
[separation-semantics-testing-proposal.md](separation-semantics-testing-proposal.md) (called
"the semantics proposal" below).

## Summary

| Question | Answer |
|---|---|
| The use cases, in order | stocks on one large display (43 inches), several views at once; synth the same; both over several monitors; VR, which is the goal. Remote sessions have no use now |
| How are views shown? | An output is divided into **panes**, each showing one view. One layout manager places the views over all panes of all outputs |
| When is a display divided? | When its panes would be large enough both in **cells** (the content fits) and in **millimetres** (it can be read, and one view would waste the width) |
| When a display is plugged in | The layout is worked out again, and is rebuilt if the new one is better. Views may move |
| What is a seat? | **A UI thread with its own stack of event loops, its own widget tree and its own outputs.** It is what `Application` is today |
| Who draws? | **A render thread**, which sleeps until the scene changes. With GTK it is GTK's own thread, elsewhere there is one for each output. The UI thread sends commits and never waits for a display |
| Several applications in one VR world | Each stays a process of its own and gets its panels from a **host** process, which has the headset |
| Where is state? | Shared: in the model. One person's: in their widget tree, where it is now. No widget has to know about seats |
| Dialogs | Nested loops stay. Each seat has its own stack, so nobody waits for another's dialog |
| Build first | **Panes in one window, in stocks**, and beside it a test with two seats. Then the render thread, several monitors, VR against a simulated runtime, and the VR host |

## Terms

| Term | Meaning |
|---|---|
| **View** | A named part of the application that can be shown alone: a widget subtree. stocks' Markets, Portfolio, News, Top; synth's Arrangement and Live |
| **Output** | A place to present on: a monitor or a window on it, a terminal, a panel in VR. It has a size in cells, a physical size where that is known, a position, and capabilities |
| **Pane** | A rectangle of an output that shows one view. An output has one or more |
| **Primary output** | The one of a seat's outputs that has the status line and the prompt |
| **Output provider** | What finds outputs, takes them and gives them back: a window system, one terminal, a VR runtime |
| **Presentation** | The scene of one output in use, with its compositor and its panes |
| **World** | The space around a person in VR, with the panels of one or more applications |
| **Host** | The process that has the headset and shows the panels of the applications |
| **Seat** | One person's session in one application: thread, loops, widget tree, outputs, and all that they have focused, selected, sorted and filtered |
| **Pointer** | What a mouse or a hand moves |
| **Cursor** | The current row or cell of a table, a grid or a list. Not the pointer |

## 1. The model

```
model (shared, any thread)
  seat (UI thread, stack of loops, widget tree)
    view ... view
    output -> presentation (scene) -> panes -> one view each
    output -> presentation (scene) -> panes -> one view each
  seat ...
```

### Panes

A 43-inch display and four small monitors ask for the same thing: show more views, in places that make
sense, with nobody arranging windows. So there is one mechanism for both.

**How large a pane must be** is two questions, and neither answers the other:

- **In cells**: does the content fit? A view declares the smallest size at which it is useful *beside another*
  (`useful`), and the size beyond which more room gives it nothing (`roomy`). stocks' market table gets its last
  columns at a width of 140 (`kWideCols`), and wider than that only the space in the name column grows.
- **In millimetres**: can it be read, and is there any point in dividing? The number of cells does not say. With a
  cell of 10 x 20 pixels, *every* display of 3840 x 2160 pixels is 384 x 108 cells:

| Display, 3840 x 2160 | Width x height | A quarter of it | Panes |
|---|---|---|---|
| 14 inches | 310 x 174 mm | 155 x 87 mm: a postcard, with text a third of the size on the 43-inch one | 1 |
| 27 inches | 598 x 336 mm | 299 x 168 mm | 1 or 2 |
| 43 inches | 952 x 535 mm | 476 x 268 mm: as large as a 21-inch monitor | 4 |

So a display is divided only while each pane keeps at least a certain physical size. As a start, 350 x 200 mm: one pane
at 24 and 27 inches, two side by side on a 34-inch ultrawide, two by two at 43. The number is to be tuned on the real
display, and is a setting, since what matters in the end is the *angle* the pane fills, and the distance of the viewer is
not known. In VR it is known, and the angle is used itself.

**Where the physical size comes from** is in section 6. It can be missing (a projector reports zero) or wrong. The order is:
what the person has set for this output; what the platform reports, unless it is zero or not of the shape of the pixels; an
estimate from the display's scale, which the platform or the person chose to make text readable (96 pixels to the inch
times the scale); and for a terminal, which knows none of these, the cells alone.

A window that is not full screen is treated in the same way with the part of the display that it covers, so a large
window is divided too. Neither bound limits a view that is alone: an 80 x 24 terminal is as now.

**Changing what a pane shows.** `show-view NEWS` with News on screen moves the focus to its pane. Otherwise the focused
pane shows News instead, and the view it had becomes a tab. So `Tab` in stocks does the same with one pane as today, and
with four it moves between them.

**A view is in one pane at a time.** An application that wants something in two places, such as a copy for an audience,
declares two views with the same builder and lets them share what they should share.

### The layout manager

It is a pure function. In go the outputs (cells, physical size, position), the views (`useful`, `roomy`, order), which view
is active, and the present layout. Out comes a layout: which output is divided how, and which view is in which pane.

Layouts are compared by these, in order:

1. **More views showing**, up to all, with both bounds kept.
2. **Less crowding.** A view's room is its pane's size over its `roomy` size, at most 1. Compare the most crowded view of
   each layout, then the next. Beyond `roomy` more room counts for nothing, so a display is not used merely because it is there.
3. **Closer to the order of the views**: neighbours in the tab order on neighbouring panes and outputs, reading order within
   an output, the active view where the person is. Ties go right, down, left, up, never by the order in which the platform
   lists its monitors.
4. **Fewer views moved** from the present layout.

**A layout is replaced** when the present one is no longer possible, when the new one shows more views, or when it is
*clearly* less crowded: a quarter more room for the most crowded view, as a start. Without such a threshold a window being
resized would rearrange itself at every few columns. For the same reason a pane is added only when there is a tenth more
room than the bound, and removed at the bound.

**By hand.** A change made by hand (a view put elsewhere, a divider moved) is kept under the set of outputs it was made
with, and wins over the rule while that set is there.

### Expand, fold and hot-plug

`expand` takes more room, `fold` gives it back: **window**, **full screen**, **all displays**. F11 is `expand` and, at the
end, back to the window. With one display, full screen is already all displays. The step says only which outputs may be
used; how they are divided is the layout manager's affair at each.

While all displays are in use, a display that is plugged in is offered to the layout manager, and one that goes is taken
from it. Then the comparison above decides:

- four views on the 43-inch display, each in its roomy size: a second display gains nothing and stays free;
- four crowded views on a smaller one: the layout is rebuilt over both, and views move;
- hidden views: they get the new display;
- the display goes: the layout is worked out for what is left.

**Alternatives considered:**

| Alternative | Verdict |
|---|---|
| Panes and outputs as two mechanisms | Rejected. Two sets of rules for "show me more" |
| Dividing by cells only | Rejected. The table above |
| Views never move by themselves | Rejected in review. It leaves a new display empty beside a crowded one |
| One window over all monitors | Rejected. Win32 and X11 can, Wayland cannot. One scale and one frame rate for unequal monitors |
| Windows placed by the person | Not a goal. Placing four takes too long |

### Seats

**A seat has a UI thread, a stack of event loops, a widget tree, and its outputs.** Seats share the model and nothing else.
That is what an `Application` is today, less what is global to the process, so there is no new class: a second seat is a
second `Application`, on a thread of its own.

What follows:

- **Dialogs block nobody.** `showModal()` runs a nested loop and returns the answer. With *one* stack for the process, A's
  dialog could not return before B's, if B's was opened later. With a stack for each seat the question does not arise, and
  `showModal()`, `DropDown` and `Application::showMessage()` stay as they are.
- **Widgets do not change.** Focus, cursor, selection, sort order, filter, period, open headings and drafts are one person's,
  and they are in the widgets of that person's tree, where they are now. No state is looked up by seat.
- **Apart or together** needs no rule. Everyone sees the same model and arranges their own view of it.
- **cellui is prepared for it.** `Widget.cpp` makes owner tags that are "unique even across displays on different UI threads"
  and resolves them only on the thread that registered them, and any thread may commit to a scene.
- **The cost moves to the model.** It has to be usable from several threads:

| | Now | For a second seat |
|---|---|---|
| **stocks** | Done. "Any thread may call anything: writes are serialised, and `snapshot()` never waits for one" (`Store.h`). The browser reads immutable snapshots | The change notice goes to every seat's inbox; the undo history and the wish for histories move out of `Browser` |
| **synth** | Half done. The audio thread reads an immutable `PlaybackContent`, which `Song::publishContent()` makes when the outermost `Song::Edit` closes. The UI reads and edits the live `Song` through `Controller`, which is written for one UI thread | One thread owns the model. Seats send it edits and read snapshots, published at the same point as those for the audio thread. A large change (`getSong()` stands in some 240 lines), and probably wanted (step 12) |

The alternative, one UI thread with one tree for everyone and each widget's state divided by seat and by scene, was what the
first two versions of this document proposed. It would touch every widget in three projects and need dialogs that answer by
callback. It buys one thing: two people with *separate* focus on the *same* scene, which has no use.

**Several people at one display** are one seat. They share a focus and a cursor, and if one of them sorts the table, it is
sorted for all, since there is one table to look at. If the platform gives them two pointers, hover is a set and not a
flag: a row is drawn hovered while any pointer is on it, and a tooltip is shown for the pointer that rested last. Nothing
more is planned for this case.

**The line prompt** is a seat with no output. What a session remembers, such as a period or a sort order for the
instruments table, is that seat's. **MIDI** has no seat: what it plays and turns is in the model.

### The primary output

One of a seat's outputs is primary: it has the status line, the prompt and the messages, whether or not the focus is on it.
It is the one the person expanded from, unless they or the application choose another, and the choice is kept with the set of
outputs. If it goes, the one with the focus becomes primary.

cellui has no notion of an audience. An application that wants displays for spectators decides itself what is shown there, by
declaring views for it and fixing them to an output; the status line is then on the operator's display because that is the
primary one.

A dialog opens on the output that has the focus. Its scrim covers that output; the views on the others go on updating, and a
click there is refused like one on the scrim.

### Declarations

Names are proposals; bodies and trivial members are left out.

```cpp
namespace cellui {

struct CellSize { int rows, cols; };
struct PhysicalSize { float width_mm, height_mm; };

struct ViewDeclaration {
  std::string id;                                // stable: "markets"
  std::string title;                             // the pane's heading, the tab
  CellSize useful;                               // the smallest size worth a pane beside others
  CellSize roomy;                                // more than this gives the view nothing
  std::function<void(Widget & root)> build;
  std::string output;                            // fixed to this output; empty: the layout manager's choice
};

class View {
 public:
  const std::string & id() const;
  Widget & root();                               // a widget root with a remembered focus
  Pane * pane() const;                           // null: a tab
};

class Pane {
 public:
  View & view() const;
  CellRect rect() const;
};

struct DesktopRect { int x, y, width, height; };
struct PanelPose { float position[3], orientation[4]; };
using Placement = std::variant<std::monostate, DesktopRect, PanelPose>;   // monostate: the provider does not say

// Where the views go. Pure functions: no scene, no widgets, no platform.
namespace pane_layout {

struct OutputSpace {
  std::string id;
  CellSize cells;
  std::optional<PhysicalSize> physical;
  Placement placement;
};
struct PaneSpace { std::string output, view; CellRect rect; };
using Layout = std::vector<PaneSpace>;
struct Limits { PhysicalSize smallest_pane{350, 200}; float add_margin = 0.1f, replace_gain = 0.25f; };

Layout arrange(std::span<const OutputSpace>, std::span<const ViewDeclaration>, std::string_view active,
               const Layout & present, const Limits &);
}

enum class Extent { WINDOW, FULL_SCREEN, ALL_OUTPUTS };

struct OutputDescription {
  std::string id;                                // stable over a replug where the platform has such a name
  std::string name;                              // for the person
  Placement placement;
  std::optional<PhysicalSize> physical;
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

// Today's Backend without its event loop.
class Output {
 public:
  const OutputDescription & description() const; // where it is now, not where it was asked to be
  const DisplayInfo & info() const;
  // rows(), cols(), present(), requestFrame(), linkStatus(), renderingBudget(), textWidth(), ...
};

// What Application keeps for its one display today.
class Presentation {
 public:
  Output & output();
  std::span<Pane> panes();
};

class Application {                              // a seat
 public:
  void declareViews(std::vector<ViewDeclaration>);
  void setExtent(Extent);
  Presentation & primary();
  // the rest as today
};
}
```

`makeOutput()` is the whole difference between monitors, where the outputs are given and the views share them, and VR, where
each view gets a panel of the size it wants and no output is divided.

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
  {.id = "markets",   .title = "Markets",   .useful = {20, 110}, .roomy = {50, 150}, .build = buildMarkets},
  {.id = "portfolio", .title = "Portfolio", .useful = {12, 100}, .roomy = {30, 150}, .build = buildPortfolio},
  {.id = "news",      .title = "News",      .useful = {12, 90},  .roomy = {40, 160}, .build = buildNews},
  {.id = "top",       .title = "Top",       .useful = {20, 80},  .roomy = {50, 160}, .build = buildTop},
});
```

synth, with the views that are expected to come:

```cpp
app.declareViews({
  {.id = "arrangement",   .title = "Arrangement",   .useful = {40, 120}, .roomy = {60, 200}, .build = buildArrangement},
  {.id = "live",          .title = "Live",          .useful = {40, 120}, .roomy = {60, 200}, .build = buildLive},
  {.id = "mixer",         .title = "Mixer",         .useful = {24, 100}, .roomy = {40, 240}, .build = buildMixer},
  {.id = "visualization", .title = "Visualization", .useful = {16, 60},  .roomy = {60, 200}, .build = buildVisualization},
});
```

The sizes are guesses. Neither program creates a window, asks how many displays there are or handles one being plugged in.
The status line, the prompt and the menu are not part of a view: they are the primary output's.

### What the two programs have to change

**stocks.** The contexts are not subtrees now. One `Table`, one `TagBar` and one list of periods serve all four, and
`Browser` saves and restores a `View` record (tag, portfolio, sort, scroll, selection) as the context changes. As views each
has a table and tags of its own, and that code goes. What must be decided once and not four times is what to load:
`history_edges_` and `top_wanted_` follow what is on the screen, and with several views on it they are the **union** of what
the visible ones show. If each view set them in turn, two of them would cancel each other's subscriptions for ever.

**synth.** Three things:

- `InteractiveUI` owns one `PatternEditor`, and switching views calls `setLiveMode()`, which swaps the editor's
  `PatternSource`. Two views at once need two editors, one for each source. The sources are separate classes already, so the
  cut is along a seam; the state the editors share now (`buffer_states_`, the clipboard, held notes) has to be divided by hand.
- The **visualization** view is a good first one to add. The spectrum and heatmap are in both present views, each fed through
  one slot, so two views at once would want each slot twice. In a view of their own they are wanted once.
- The **mixer** view (tracks and buses, a deck for each effect with its sliders) is new and not a matter of layout: only its
  size matters here. Decks scroll sideways, so its `useful` width is a few decks and its `roomy` width all of them. cellui
  has a `Dial` and no slider yet.

## 2. Where today's state goes

Only what is per *output* moves. The rest stays in `Application`, which is the seat.

| Today | Goes to | Notes |
|---|---|---|
| `Application::root_plane_`, `buffer_`, `charts_` | `Presentation` | |
| `Application::backend_` | an `Output` from the `OutputProvider`, and the seat's own `EventLoop` | A backend owns a loop today; two of them are two loops |
| `Application::screen_`, `root_widget_` | The default `View` | |
| `Application::kind_`, `hasScreen()` | Is there an output *now* | stocks and synth read it as a constant |
| `Application::rows()`, `cols()` | The pane's size inside a view | The first thing to change: panes need it |
| `Application::quit_on_close_` | Applies to the seat's last output | The switch between a local program and a server exists already (section 7) |
| `styles_` | A theme for each presentation | `StyleProvider::quality_reduced_motion_` is the output's, `window_focused` the seat's |
| `FramePacer`, `NativeFrameGate`, `LinkMonitor`, `QualityClassifier`, `RenderingBudget` | Stay in the output | Already one for each backend |
| `FrameStarted` broadcast | Per presentation | Two outputs at 60 and 144 Hz would otherwise tick each animation at 204 Hz. Easing has to read the clock, not count frames |
| `InputDispatcher::areas_` | `Presentation` | Hit areas are of a frame, and each output has its frames |
| `InputDispatcher::focus_`, `grab_`, `drag_`, `roots_`, `modals_`, `hover_` | Stay | One for the seat, over all its outputs. `roots_`, with its remembered focus, serves for the views |
| `TooltipService`, `CommandPalette`, `KeyReader`, `StatusLine` | Stay | The status line is on the primary output, a tooltip on the one under the pointer |

**Process-wide state in cellui**, in the way of a second seat only:

| State | What to do |
|---|---|
| `LineEditor::killed()`, a static string that every editor writes | Into `UiContext`. A data race with two threads, and one person's cut text is not another's |
| `nextKey()` in `SurfacePlane.cpp`, a plain static counter | Atomic, or into the mirror |
| `g` in `TerminalSession.cpp`, the saved modes for signal handlers | One terminal in a process, as now. A second needs a list |
| `gtk_init_check()` and the default main context | See below |

### Threads

Today one thread does everything for a display: it runs the widgets, composes the scene, makes the frame and calls the toolkit. The scene was
made so that this can be divided, and the scene proposal left the compositor thread as "not planned". It is planned here:

```
UI thread (one per seat)          render thread
  events -> widgets -> commit  ->   woken by the commit
                                    takes all commits waiting
                                    composes one frame and shows it
  events <-  input, size, frame shown
```

- **The render thread sleeps until something changes.** A commit wakes it. If ten commits wait, it applies them all and composes once. With
  nothing changed there is no frame and no tick.
- **The UI thread never waits for a display.**
- **The render thread is the thread that owns the toolkit**, where a toolkit has a rule about that:

| Platform | Render thread |
|---|---|
| GTK | One, GTK's own, for all windows: all calls must come "from the same thread" in which it was initialized [17]. It composes the scenes, makes the GSK nodes and gets the input |
| Win32 | One for each window is possible: a window's input goes to the thread that created it [19] |
| SDL | One: `SDL_CreateWindow()` "should only be called on the main thread" [7]. The program's `main()` is on that thread, so the UI has to be started on another |
| Terminal, OpenXR | One for each terminal or session |

- **With GTK, what matters is that the UI leaves GTK's thread.** To compose on a thread between the two was considered. It would take the cells off GTK's
  thread and leave the GSK nodes there, for one more handover in each frame. It is worth adding only if composing is measured to be a large part of a frame,
  and it can be added later without a change to the UI. The price of one thread is that all GTK windows share it, so a slow one can delay the others, but not
  the UI.
- **Two seats with GTK windows** need nothing more: both commit, and GTK's thread shows both.

What has to change for it. Each of these is a place where the UI thread uses the display as if it were its own:

| Today | Then |
|---|---|
| `Application::presentFrame()` ticks the animations, refreshes the planes, takes the hit areas and presents, in one call | Two halves. *UI*: tick, draw what changed, one commit. *Render*: apply, compose, present |
| Planes are written at any time and refreshed when a frame is made | **One commit for each turn of the UI loop**, so that a half-changed screen is never composed |
| `FrameStarted` is sent by the frame being made | The render thread asks for the next tick after a frame was shown, and only while an animation runs. An animation is then one frame behind; scrolling and fading could later move to the render thread, as `Scroll` and `Effects` are properties of a node |
| Hit areas are taken from the frame just composed | They come back with the frame's sequence number, so that a click is judged by what was on the screen |
| `textWidth()` asks the backend during layout | Font metrics on the UI thread. With Pango each thread has a font map of its own [20] |
| `rows()`, `cols()`, `display()`, `linkStatus()`, `fullscreen()` ask the backend | The UI keeps the values from the last event |
| `SceneMirror` holds the scene's `Owner` and applies its own commits at once (`owner_.drain()` after `commit()`) | The render thread holds the `Owner`, and nobody else applies anything |

The line prompt has no scene, and no render thread. The test driver composes on the calling thread as today, so that tests stay deterministic; the
threaded arrangement has tests of its own.

This cut is worth more than smooth drawing. When all that passes between the UI and an output is *commits one way and events the other*, the output can be
on another thread, in another process (the VR host, section 6) or on another machine (section 7) with the same UI code.

### Focus and the platform's focus

The platform decides which *window* gets the keys; the seat decides which *widget*. With a window on each of four monitors
they can disagree, and on Wayland a program cannot simply take the focus for another of its windows. The rule: **keys follow
the seat, not the window they arrived on.** When the person clicks or activates a window, the seat's focus moves to the view
there. When the program moves the focus to another monitor (`Tab`, `show-view`), it asks the platform to activate that window
and does not depend on the answer. The focus is drawn as active while *any* of the application's windows has the platform's.

## 3. Interaction state in every widget

All of S and V stays in the widgets. The table says what happens to it:

- **M, model**: shared by all seats. What is in a widget or a UI class now has to leave it before there is a second seat.
- **V, per pane**: follows from the size and the capabilities of where the view is. Worked out again when the view moves.
- **S, one person's**: goes with the view when it moves, untouched.

### cellui

| Widget | M | V | S |
|---|---|---|---|
| `Button` | face, command | fitted size | focus, pressed |
| `Checkbox` | the flag | drawn cache | focus |
| `Spinner` | the value | slide animation, rim plane, drawn cache | focus, pressed arrow, `editing_`, `edit_buffer_`, `wrong_` |
| `TextInput` (and `NumberInput`, `DateInput`), `TextField`, `LineEditor` | the committed text | horizontal scroll, `rest_` | the draft, `invalid_`, caret, anchor, drag, last press |
| `InlineEditor`, `Reader` | — | reader plane, indicator | open, draft, cursor |
| `Label` | text | size | — |
| `TagBar` | the tags | chip planes | the chosen tag, focus |
| `DropDown` | options, the chosen one | — | focus; the open list is a `PopupMenu` |
| `Table` | model, columns | `ScrollAxis`, wheel pace, column widths | sort column and order, row order, selected row and key, cursor column and button, pressed cell or heading, hover, thumb drag |
| `Tree`, `TreeView` | rows | viewport, drawn rows | opened and closed headings, cursor, pressed, wheel |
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

### synth

| Widget | M | V | S |
|---|---|---|---|
| `PatternEditor` | the song; the transport's position (arrangement cursor); current track; in Live View each track's position (`ScenePatternSource`) | rows, heading, column and cursor planes; `row_offset_`, `anim_top_`, `column_scroll_`; view and track detachment; playhead caches, fades | column within the row, selection (`selection_*`, `whole_song_*`), `pending_` nibbles, chord entry, escape and arm state, `hammer_*`, mouse anchor, drag scroll, inline editor and `renaming_track_id_` |
| ... its held notes (`active_keyboard_notes_`, `audition_`, `arpeggio_`) | the sound | — | which of a person's keys hold it. A seat that ends must release its notes |
| ... its clipboard | — | — | all |
| `EditingState` per buffer | song version, auto-record | scroll | cursor, selection, midi input. Today one struct holds all three kinds |
| `ArrangementGrid` | the arrangement | viewport, bars plane, fades | cursor bar and track, all drag fields, ghost |
| `ClipGrid` | clips | `scroll_x_`, both axes, header and body planes, meters | cursor track, send and row; clip clipboard; drags; inline editor; pressed |
| `ClipGrid::dials_` | the values | places | edit and drag state |
| `OutlineView` | tree rows, chosen target track | rows shown | click pending, pressed, held preview key, popup open, chooser |
| `MessagesView` | the log | wrapped rows, `first_`, `follow_` | selection (`mark_`, `point_`), dragging |
| `ScopePanel` | paused | fitted size | — |
| `InfoLine`, `TransportButton` | all | drawn cache | — |
| `UI` | — | which views are in panes (`view_`); theme by display | outline shown, prompt |
| `InteractiveUI` | `profile_` | layout, meter, spectrum and heatmap slots | `active_element_`, `escape_taker_`, `pointer_position_` |

The arrangement's cursor row *is* the transport's position (`cursorFollowsTransport()`), and the current track is the song's, which
connected Launchpads also move. This cursor is therefore in the model, for now.

`Controller` also holds what is *not* the model's: `clip_grid_focused_`, `focused_clip_id_` and `focused_clip_track_id_` say what a
person looks at, and the clip preview follows them. With one seat this does no harm.

### stocks

| Where | M | V | S |
|---|---|---|---|
| `Browser` | undo history | which contexts are in panes; `fit_` (columns by width), scroll in `views_[]` | tag, period, portfolio, sort, selection in `views_[]`, `hover_row_`, `hover_column_`, the price popup |
| ... `action_key_`, `action_portfolio_` | — | — | the row the menu was opened on, for the command being run; stays |
| ... `history_edges_`, `top_wanted_` | the union of what all visible views show | the rows shown there | — |
| `TopPage` | the lists | as `Cards` | `pressing_`, focus |
| `AttributeModal`, `TransactionsModal`, `SourceStatusModal` | the data | `body_` scroll, wrapped lines, `value_cols_`, widths | — |

## 4. Layout

**In one output.** A new layout places each visible view's root in its pane and resizes it, and the view lays itself out as it
does now. Panes are separated by a column, and by a row that is the lower one's heading. The heading names the view and shows
which pane has the focus.

What a program must stop doing is asking the *display* for its size. stocks' `Browser::layout()` picks columns by the display's
width; it has to be the pane's. The same goes for `getDim()` of the root and for `Application::rows()` and `cols()` anywhere
inside a view.

**The cost** has not been measured. What can be said:

- The layout manager is a search over a handful of views and outputs, on a resize or a plug. No widget is asked anything.
- Four views showing are drawn as four views change. A table costs the same as when it was the only one, so four cost four
  times one, and more of the store's changes are now visible.
- Composition is by output and goes over what changed. A cell is 120 bytes (`sizeof(CellBuffer::Cell)` on Linux x86-64,
  compiled for this proposal), so a grid of 384 x 108 is 5 MB, and an output keeps several of them. This is the number to
  measure first on the large display: the frame time with four live views at full size.
- Composition moves off the UI thread (section 2). Until then several outputs would be composed one after the
  other on the UI thread.

**A hidden view** keeps its planes, not shown: it is not drawn, is marked as changed once however much changes, and its slots
are paused as covered ones are now. It is laid out when it is next shown, since its pane may be another size.

**A view that moves within an output** is resized and moved.

**A view that moves to another output** changes scene, and nodes cannot change scene (the scene refuses a foreign handle). The
widgets must not be rebuilt, as a draft or an inline edit would be lost. The planes are objects on the UI side whose nodes the
mirror makes, so the subtree of planes can be handed from one root plane to another: nodes are destroyed in the old scene and
made in the new, and everything is marked as changed. Slots have to be opened again, as their writers hold a node of the old
scene; the widget is told, by a virtual call that the scopes in synth implement. The top row of a table is carried over by its
*key*, since the offset in another size of pane means something else. A drag in progress is cancelled; and while a button is
down, a new layout waits until it is released.

## 5. Semantics, the driver, the reader and the line prompt

**State of that work.** Most of it is merged: opaque owner tags, `UiContext`, the reader and names out of the plane,
`Semantics.h`, several widget roots, `UiClock` and `testing::Driver`. What remains is write-through surfaces in place of the
mirror, moving the fixtures, and the end of the public `TestBackend`.

With a tree for each seat, that proposal's semantics stand: `focused`, `pressed` and `selected` may be properties of a control,
synchronous modals stay, and an `ActionRequest` needs no origin. What is left:

| The semantics proposal | Here |
|---|---|
| "The host owns the **one active keyboard scope per display/session**" (section 5; question 3) | Per session, and not per display: one person over four monitors has one keyboard |
| "By default it restricts that display's input" (modals) | That seat's input, on all its displays |
| `visible` is derived from the plane | "Wants to be shown" is in the tree; "is on screen" depends on a pane. A control in a view that is a tab can still be operated by name |
| Deferred `SemanticSnapshot`: one `keyboard_focus`, `modal_scope`, bounds and epoch | One for each output, as the platforms' adapters expose a window each; at most one of them has the focus |
| Its step 4: planes assign a node at creation | The one real overlap. Section 9 says what has to be agreed |

- **Test driver.** Nothing is added for panes: `Options{.rows = 108, .cols = 384}` with a physical size is a large display. For
  several monitors, `driver.addOutput(...)`. A second seat is a second driver on the same model. A view's root is a named group,
  so a control can be looked for within it.
- **Screen reader.** Follows the seat's focus from pane to pane and monitor to monitor. The tree of an output is its panes, each a
  named group.
- **Line prompt.** `views` lists the views, and the commands that only present say that there is no screen here, as stocks'
  command-first rule has it.
- **No screen.** The tree without a scene is not quite true today. A platform without a screen has a root plane of 0 x 0, and
  synth does not have its widget tree there at all: `main.cpp` makes a `HeadlessUI` **or** an `InteractiveUI`. stocks makes its
  `Browser` in every mode.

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

### Physical size

| Platform | Finding | Source |
|---|---|---|
| Wayland | `wl_output.geometry` has the width and height in millimetres, and "can be set to zero if it doesn't make sense for this output (e.g. for projectors or virtual outputs)" | doc [3] |
| GTK 4 | `gdk_monitor_get_width_mm()`, `gdk_monitor_get_height_mm()` | doc [8] |
| Win32 | `GetDeviceCaps()` with `HORZSIZE` and `VERTSIZE`: "in millimeters, of the physical screen". Whether it is right for each of several monitors is *open*; `GetDpiForMonitor()` with `MDT_RAW_DPI` is the other way | doc [18] |
| SDL 3 | Nothing in the list of its video functions. The estimate from the scale, or the platform's own call | doc [7] |
| Terminal | The cell's size in pixels at best, and not the pixel's. Cells alone | |
| OpenXR | The application chooses the panel's size in metres | header [15] |

All of these repeat what the monitor says of itself, and monitors are known to be wrong now and then. Hence the check against the shape
of the pixels, and a setting that wins.

### Several pointers

With GTK on Linux an event names its seat (`gdk_event_get_seat()`), a `wl_seat` is "a group of keyboards, pointer and touch devices", and
XInput2 can have several master pointers, each with "a visible cursor on the screen" and a keyboard of its own; the person has to set this
up. Win32 has one keyboard focus shared "among all windows on the display", and although Raw Input can tell two mice apart, the application
would have to draw the second pointer itself. *(doc [3][8][13][14])* So one pointer is the rule, and two are possible on Linux.

### Terminals

A terminal is one output, and can be divided: a terminal filling a large display gets panes exactly as a window does.
It cannot open another, so *expand* in a terminal does nothing there. Two terminals in one
process are refused now (`TerminalSession` keeps its saved modes in one global); no planned use needs two.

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
- **Legibility** decides the size of a panel, by the headset's pixels per degree: the physical bound of section 1 as an angle.
- **The pointer** is where a ray from the hand or controller meets a panel. Two hands are two pointers of one seat.
- **Focus.** The session has input only in the state `FOCUSED`; in `VISIBLE` it is seen and gets none. This is the
  platform's focus of section 2. *(search [15])*
- **Two people in one world** are two headsets, so two runtimes. Each person has a seat with panels of their own; a panel that both look at is
  one scene, and what one of them sorts is sorted for both.
- **Without a device** the open runtime Monado has a simulated headset, and a driver that makes a virtual headset and
  controllers moved by keyboard and mouse (`QWERTY_ENABLE=1`). Enough to build and test the provider, the ray and the
  placing of panels, and not to judge legibility or comfort. *(search [16])*

### Several applications in one world

stocks and synth around the same person. They share no cellui scene: each panel has a scene of its own, made by its application. What they share is the
**world**: the headset, the poses, the rays, which panel has the keyboard, and the 16 layers that a runtime must accept.

It is what a window system does for windows on a desktop, and each application remains as it is: a seat of its own, with its own primary panel, commands
and dialogs. Something has to play the part of the window system:

| Option | For | Against |
|---|---|---|
| **A host process**: it has the OpenXR session; applications connect and ask it for panels | Applications start, stop and crash on their own. One place decides poses and focus. The same cut as the render thread's | A protocol and a program more |
| One process with both applications linked in | No protocol; two seats on two threads | A crash in one stops the sound of the other. Both must be built with one version of cellui, and synth is pinned to one while stocks follows `main` |
| Each application with an OpenXR session, combined by the runtime | Nothing to write | Rests on `XR_EXTX_overlay`, an experimental extension. Monado has it; with another runtime a user reports that the second session ends the first. Neither application knows where the other's panels are *(search [21])* |
| An existing VR desktop, showing the ordinary windows: WayVR is an overlay for Wayland and X11 desktops, Stardust XR a display server for headsets | **Needs nothing from cellui.** Works with any program *(doc [22])* | Flat windows of a size the desktop chooses; no panel for each view, and the application knows nothing of space |

**Recommendation:** the host as the goal. The last option is the thing to try on the day there is a headset, since it shows at once how legible the text is.

How the host works:

- **It is an `OutputProvider` on the application's side**, over a local socket. `makeOutput()` asks for a panel of a size in cells; the host chooses the pose
  and tells it. In the application's code there is no difference between a monitor, a panel in its own session and a panel in the host.
- **Commits go over, not pixels.** `scene::Commit` is a list of `Op`, "as plain data", apart from two pointers that are for applying it, and the cells and pictures it refers to are immutable. The host composes and
  draws at the headset's resolution, and moves the panels at the headset's rate even if the application is slow or hangs. Pictures go through shared memory.
- **Layout.** The host places the applications as groups, each group's panels side by side in tab order, on a ring. No panel is divided, so the layout manager
  of section 1 has nothing to do. What the person moves is kept by application and view.
- **Focus.** The keyboard belongs to the panel last selected with the ray, across applications. An application is told when it gains and loses it, as by a window system.
- **When an application ends** its panels go. When the host ends the applications have lost their outputs: a local program ends, one started as a server goes on
  (section 7), and either can be connected to a new host.
- **It can be built without a headset**: a host that shows the panels in one ordinary window, flat, tests all but the poses.

## 7. Remote sessions: not planned, not prevented

There is no use for them now. A remote client would be the VR host's protocol over a network, with a screen at the other end in place of a headset. That protocol
now has a use of its own, so remote sessions come nearer without being a goal: what they would add is a login, encryption, and commits small enough for the line.

**Playing an instrument remotely is not a goal.** The key would have to be heard within some ten milliseconds, there and back. The
only way around that is to predict what the other player will do, and then each participant hears a different performance. What
could be possible is *listening* to what a server plays and controlling it, where a buffer of some hundred milliseconds does no harm.

What is kept, because it is cheap to keep and expensive to restore:

1. pacing, quality, link class and capabilities are per output, as they are per backend now;
2. a frame holds no pointers into the application and no platform handles;
3. one output that is slow is simply not drawn, with no queue to grow, and nothing on the UI thread waits for it;
4. nothing in layout asks the display and waits, `textWidth()` included: a condition of the render thread already.

**The life of the program** depends on how it was started. As a local program it ends with its last output: synth stops playing
when its window closes. As a server it goes on until told to stop. `Application` has this switch for its one display
(`quit_on_close_`), and headless mode is the second case today.

## 8. What to build first

| | Panes on one display | Several monitors | VR | A second seat |
|---|---|---|---|---|
| **Use now** | stocks on a 43-inch display; synth on a large one | synth and stocks, four monitors | The goal; no device yet | None; later probably two people in synth |
| **Needs in cellui** | Views, panes, the layout manager, physical sizes | Several outputs on one loop, a presentation for each, render threads, a GTK provider, moving views between scenes | The same, rendering to an image, OpenXR, rays; for several applications a host and its protocol | The process-wide state gone; render threads if both have GTK windows |
| **Needs in the programs** | Contexts of stocks as views; two pattern editors in synth | Nothing more | Nothing more, if it holds that no program knows its outputs | stocks: little. synth: a model with an owner thread |
| **Proves** | Views; focus over several; loading by union; the layout manager | Outputs, positions, hot-plug, several scenes | Poses, outputs made on demand | Seats |
| **Risk** | Low. Mostly in the programs | The compositors' behaviour | High; legibility unknown until there is a device | High in synth |
| **Tests without hardware** | All, at any size | The rule and a fake provider in CI; real plugs by hand | A simulated runtime | All |

**Recommendation: panes first, in stocks.** It is useful at once on hardware that is here; it needs no change to the scene or to how
a widget draws, and one number from a backend; and its products (views as subtrees, the layout manager, commands to move among views)
are all needed by each later step. A view that asks for the size of its pane and not of the display will work on a monitor and on a
panel in VR.

### Starting with seats instead

The order is free, so this was weighed: a second seat first, for instance as a remote client.

- **What speaks for it**: usually, what is hard to add later should come first. If each widget had to divide its state by seat, that would
  decide it. With a tree and a thread for each seat, widgets do not change, so waiting costs almost nothing.
- **What speaks against it**: in synth it begins with a model that several threads can use, which is large and shows nothing on the screen.
  In stocks a second person can run a stocks of their own against the same market-data server. And a remote client needs a protocol, which
  is the VR host's (step 11) and rests on the render thread's cut (step 8).
- **What is worth taking early** is the proof. That an `Application` can be a seat is read from the sources and not tried. Two of them on
  two threads over one stocks store, in a test with no display, tries it for the price of three small repairs in cellui. If it fails, it is
  better known before steps 6 and 7 change what `Application` owns. So this is step 2 below, and remote clients are not.

### The smallest useful version

> stocks on a large display: where there is room, Markets, Portfolio, News and Top are shown at once, each with its own sort, tag and
> selection. `Tab` goes from one to the next. Made smaller, the window goes back to fewer panes and tabs. On a laptop, whatever its
> resolution, and in a small terminal nothing has changed.

One output, one seat, stocks only. Not in it: other monitors, dividers moved by hand, remembered layouts, synth.

Two things to look at once it runs, and not before: whether a chart should be a view that follows the selected row rather than a
dialog over everything, which on a large display is an obvious use of the room; and the default font size, as rows across 43 inches
are read from further away.

## 9. Migration

Each step leaves all three projects building and passing. stocks follows cellui's `main`, so a breaking change in cellui needs the
stocks change ready to merge with it; synth is pinned and follows when its pin moves. New calls are added beside the old, and the old
removed when both have moved.

| # | Step | cellui | synth | stocks |
|---|---|---|---|---|
| 1 | **Views and panes** in one output: `declareViews()`, `pane_layout::arrange()`, headings, `show-view`, `next-view`; the physical size | new `View.*`, `PaneLayout.*`; `Application.*`, `DisplayInfo.h`, `gtk/Window.*`, `win32/`, `vulkan/SdlHost.*` | — | — |
| 2 | **Two seats in a test**: two applications on two threads, one store, under the thread sanitizer | `LineEditor.*`, `UiContext.h`, `SurfacePlane.cpp`, and what the test finds | — | a test; the change notice to several inboxes |
| 3 | **Contexts as views**, each with its table and tags; loading by union. One pane: looks as before | — | — | `Browser.*` divided; `TopPage.*`, tests |
| 4 | **stocks uses panes. First useful version** | — | — | `Browser.*`, `main.cpp`, guide |
| 5 | **synth's views**: two pattern editors, visualization in a view of its own | — | `InteractiveUI.*` divided; `PatternEditor.*` (`setLiveMode()` goes), `UI.*`, the slot sinks, `ScopePanel.h` | — |
| 6 | **The loop is the application's.** A backend is given it | `EventLoop.h`, `PlatformEventLoop.h`, `Backend.h`, `Application.*`, `term/TerminalSession.*`, `gtk/Window.*`, `gtk/GlibEventLoop.*`, `win32/`, `vulkan/`, `LineBackend.h`, `NoScreenBackend.h`, `TestBackend.h` | `InteractiveUI.cpp`, `WaitSources.h` | `main.cpp`, `Browser.cpp` |
| 7 | **`Presentation`**, then several. Root plane, hit areas, theme, charts and frame tick for each; a view handed from one to another; the primary output | new `Presentation.*`; `Application.*`, `SurfacePlane.*`, `SceneMirror.*`, `StyleProvider.h`, `InputDispatcher.h`, `ImageSlot.*` | the slot sinks open again after a move | — |
| 8 | **Render thread**: UI and output exchange only commits and events | `Application.*`, `Backend.h`, `Presentation.*`, `SceneMirror.*`, `InputDispatcher.h`, `scene/`, `gtk/Window.*`, `vulkan/`, `win32/`, `term/`, a font measure for the UI thread | `InteractiveUI.*`: what it does in frame hooks | — |
| 9 | **Output provider**: hot-plug, *all displays*. GTK first, then Win32, SDL. **Several monitors** | new `OutputProvider.h`; `gtk/Window.*`, `win32/`, `vulkan/SdlHost.*` | — | — |
| 10 | **VR, one application**: Vulkan to an image; an OpenXR provider in the process; rays | `vulkan/`, new `xr/` | — | — |
| 11 | **VR host**: the provider of step 10 in a process of its own; the protocol; stocks and synth in one world | `xr/`, new `host/`; `scene/`, `ImageSlot.*` | an option to connect | an option to connect |
| 12 | **Two people editing in synth**: a thread that owns the model; the UI reads snapshots | — | `Controller.*`, `model/`, then all that calls `getSong()` | — |

Steps 1, 3 and 4 are the first version. Step 2 depends on nothing and has to be done before 6. Step 5 needs step 1, and is independent of 6 to 9.
Steps 8 and 9 could be exchanged; in this order the providers for monitors are written once, against the threads they will have. Step 12 needs step 2 only, and
can be done by parts at any time after it.

Three habits help from now on: no new process-wide state in cellui; no new call in layout or drawing that asks the backend and waits; and in synth no new state in
`Controller` that says what a *person* looks at, and no new code that keeps a reference into the live song.

### Order with the semantics and testing work

- **Steps 1 to 5 touch next to nothing of it** and can go on beside it.
- **Agree on the write-through surface before it is started.** That step gives each plane its node at creation, in one scene for good.
  Step 7 here needs a subtree of planes to change scene. If the write-through step is written as "a plane's nodes belong to a scene it
  can be taken out of", this follows; if not, it is undone. It rewrites `SurfacePlane` and `SceneMirror` as step 7 does, so the two
  must not be in work at once.
- **The render thread comes after the write-through surface.** The mirror applies commits on the UI thread; without a mirror there is less to undo.
- **`MenuBarWidget`** takes keys through capture handlers on the root. The menu belongs to the application and not to a view, so with
  several views its root is the application's.

## 10. Tests

In CI, with no display, on `ManualClock` and the real scene.

| Area | Test |
|---|---|
| **Layout, one output** | Tables of size to panes. The same 384 x 108 cells at 310, 598 and 952 mm give one, one and four panes. 80 x 24, tall, narrow, one view, more views than fit, physical size unknown, zero or absurd. No pane is under either bound, none overlap, all lie inside |
| **Layout, several** | A row, a square, unequal sizes, a ring of poses, more displays than views, ties. The same set listed in another order gives the same result |
| **When it is rebuilt** | A second display beside four roomy views: nothing moves. Beside four crowded ones: rebuilt over both. Beside hidden views: they get it. A gain under the threshold: nothing moves |
| **Stability** | A window made wider and narrower by one column across a bound does not go back and forth. The same input twice gives the same layout |
| **Panes** | On the large display the four views of stocks are found by name, each in its own rectangle; `Tab` goes round them and back; `show-view` for one that is showing moves the focus and changes no pane; for a hidden one it takes the focused pane |
| **Views are apart** | Sort one table: the others keep their order. Shrink to one pane and grow again: each has its sort, selection and top row |
| **Loading** | Two visible views want different histories: both are asked for, and none twice; hide one and only its own are dropped |
| **Expand, fold** | Window, full screen, all displays and back gives the first layout and focus. One view, one display |
| **Hot-plug** | `FakeProvider`: plug, unplug, unplug the active one, unplug and replug, unplug in the middle of a drag; three events in one turn give one change |
| **Wishes not granted** | The provider puts the window elsewhere, or not at all: no view is lost and none is shown twice |
| **A view changes scene** | An open inline edit survives with its text; the table's top key is on top; no node is left in the old scene; the slot's worker goes on in the new one |
| **Several outputs** | Each has its own frame tick; one stops taking frames: the other's count is as without it, and on resuming it gets the newest and not the old ones |
| **Render thread** | Under the thread sanitizer. Many commits before a frame give one frame with the last state. Nothing changed: no frame and no tick. A turn that changes two widgets is never seen half done. A render thread that hangs: the UI loop goes on turning. A click while a new layout waits to be shown goes to what was on the screen. The final frame equals that of the driver without threads |
| **Host** | Two applications in two processes and a flat host: each has its panels; one killed, the other goes on; the host killed, a local program ends and a server stays; the keyboard goes to one of them only. A commit written, read and applied gives the same frame |
| **Dialog, several outputs** | It is on the output with the focus; the others go on updating and refuse clicks |
| **Primary output** | The status line stays there when the focus goes elsewhere; unplug it and another has it |
| **No screen** | Build the views with no output: names, values and actions work |
| **Two seats** | Two drivers on two threads and one store (stocks), under the thread sanitizer: each has its sort and its open dialog, and the first one opened returns first. Step 2 of section 9 |

Real windows get a small test on what Xvfb can show: two windows in one process, one closed. Whether Xvfb can be made to show GTK
several monitors has to be tried. Taking displays, plugging them, and the reported physical size stay a written manual check on GNOME,
KDE, one wlroots compositor and Windows.

## 11. Questions

**Answered in review:** the use cases and their order; the first version is stocks only; displays are divided by physical size too, and so
are large windows; views may move when a better layout is possible; a seat has its own thread and stack of loops, and a shared scene
shares its sort order; spectators are an application's own affair, and cellui has a primary output; the program's end depends on how it
was started; remote playing is not a goal; synth's edit position stays the song's for now; a macOS window is planned, and outside this
proposal.

A pane is at least 350 x 200 mm to begin with; two people will probably edit in synth; drawing belongs on a thread of its own; and one VR world may hold several
applications, probably started and stopped independently, hence the host process.

**Open**, and it does not stop step 1:

1. **Undo with two people in synth.** Does undo take back one's own last edit, or the song's last edit, whoever made it? The first is what people expect, and is much
   harder when both have edited the same cells. It decides what the thread that owns the model has to keep, so it has to be answered before step 12 and not earlier.

## Sources

1. GTK 4, [`gtk_window_fullscreen_on_monitor()`](https://docs.gtk.org/gtk4/method.Window.fullscreen_on_monitor.html)
2. GTK 4, [migrating from GTK 3](https://docs.gtk.org/gtk4/migrating-3to4.html)
3. `wayland.xml`, `xdg-shell.xml` and `xdg-output-unstable-v1.xml`, from [Wayland](https://gitlab.freedesktop.org/wayland/wayland) and [wayland-protocols](https://gitlab.freedesktop.org/wayland/wayland-protocols)
4. Win32, [positioning objects on a multiple display setup](https://learn.microsoft.com/en-us/windows/win32/gdi/positioning-objects-on-a-multiple-display-setup) and [the virtual screen](https://learn.microsoft.com/en-us/windows/win32/gdi/the-virtual-screen)
5. AppKit, [`NSScreen`](https://developer.apple.com/documentation/appkit/nsscreen), [`screens`](https://developer.apple.com/documentation/appkit/nsscreen/screens), [the change notification](https://developer.apple.com/documentation/appkit/nsapplication/didchangescreenparametersnotification), [`NSEvent`](https://developer.apple.com/documentation/appkit/nsevent), [`setFrame(_:display:)`](https://developer.apple.com/documentation/appkit/nswindow/setframe(_:display:))
6. AppKit, [`toggleFullScreen(_:)`](https://developer.apple.com/documentation/appkit/nswindow/togglefullscreen(_:))
7. SDL 3, [`SDL_CreateWindow()`](https://wiki.libsdl.org/SDL3/SDL_CreateWindow), [`SDL_SetWindowPosition()`](https://wiki.libsdl.org/SDL3/SDL_SetWindowPosition), [`SDL_EventType`](https://wiki.libsdl.org/SDL3/SDL_EventType), [video functions](https://wiki.libsdl.org/SDL3/CategoryVideo), [README-wayland](https://wiki.libsdl.org/SDL3/README-wayland) and [`SDL_SetWindowFullscreen()`](https://wiki.libsdl.org/SDL3/SDL_SetWindowFullscreen)
8. GDK 4, [`GdkMonitor`](https://docs.gtk.org/gdk4/class.Monitor.html), [`gdk_monitor_get_width_mm()`](https://docs.gtk.org/gdk4/method.Monitor.get_width_mm.html), [`gdk_display_get_monitors()`](https://docs.gtk.org/gdk4/method.Display.get_monitors.html), [`GdkSeat`](https://docs.gtk.org/gdk4/class.Seat.html), [`gdk_event_get_seat()`](https://docs.gtk.org/gdk4/method.Event.get_seat.html)
9. The RandR protocol, `randrproto.txt`, from [xorgproto](https://gitlab.freedesktop.org/xorg/proto/xorgproto)
10. Win32, [`WM_DISPLAYCHANGE`](https://learn.microsoft.com/en-us/windows/win32/gdi/wm-displaychange)
11. Win32, [`EnumDisplayDevices()`](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-enumdisplaydevicesa)
12. [GTK issue 6486](https://gitlab.gnome.org/GNOME/gtk/-/issues/6486)
13. [The XInput 2 protocol](https://www.x.org/releases/current/doc/inputproto/XI2proto.txt)
14. Win32, [Raw Input](https://learn.microsoft.com/en-us/windows/win32/inputdev/about-raw-input) and [keyboard input](https://learn.microsoft.com/en-us/windows/win32/inputdev/about-keyboard-input)
15. [OpenXR 1.1](https://registry.khronos.org/OpenXR/specs/1.1/html/xrspec.html), and `openxr.h`
16. [Monado](https://monado.freedesktop.org/), and [developing with it](https://monado.freedesktop.org/developing-with-monado.html)
17. GTK 4, [questions about GTK](https://docs.gtk.org/gtk4/question_index.html)
18. Win32, [`GetDeviceCaps()`](https://learn.microsoft.com/en-us/windows/win32/api/wingdi/nf-wingdi-getdevicecaps) and [`GetDpiForMonitor()`](https://learn.microsoft.com/en-us/windows/win32/api/shellscalingapi/nf-shellscalingapi-getdpiformonitor)
19. Win32, [messages and message queues](https://learn.microsoft.com/en-us/windows/win32/winmsg/about-messages-and-message-queues)
20. PangoCairo, [the default font map](https://docs.gtk.org/PangoCairo/type_func.FontMap.get_default.html)
21. Collabora, [multi-application support in Monado](https://www.collabora.com/news-and-blog/news-and-events/monado-multi-application-support-with-xr-extx-overlay.html), and a Khronos forum thread on [simultaneous applications](https://community.khronos.org/t/better-support-for-mutliple-simultaneous-applications/108932)
22. [WayVR](https://github.com/wayvr-org/wayvr) and the [Stardust XR server](https://github.com/StardustXR/server)
