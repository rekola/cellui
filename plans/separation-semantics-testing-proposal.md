# Scene/widget separation, semantics and application testing

**Design proposal — for discussion, not an implementation plan approved for execution.**

Audit bases: cellui `5723f66b227d1456d48d8da10fa035320030a944` (main, #224) and synth `2d59023c06f82e02fb25142abc5d275abe0a2e18` (main, #634). synth's CMake currently pins cellui `352dfaf0d0ee1f2b14a41984bc419ba8e5e65821`, rather than the audited cellui HEAD. Account for that during migration. This proposal is based on reading the sources and tests, not on running builds. It extends [concurrent-planes-notes.md](concurrent-planes-notes.md), [concurrent-scene-proposal.md](concurrent-scene-proposal.md) and [events-without-a-widget-tree.md](events-without-a-widget-tree.md).

## 1. Decisions

The widget tree owns interaction and meaning. The scene owns **what is drawn, where it is drawn, and the lifetime of published visual content**, not what that content means. Neither tree is a substitute for the other. The line interface needs commands and domain data, not a simulated display or hidden widget tree.

| Starting position | Decision |
|---|---|
| Handles and transactions down; snapshots, frames and opaque owner tags up | Agree. The handle can retain a small publisher state block, never a pointer into the tree. Owner tags are integers allocated above the boundary, not encoded addresses. No widget callbacks in scene operations. |
| Widgets remember parents, geometry, visibility without reading the scene | Agree for layout authority. Keep logical widget parentage separate from the UI-side drawing surface's visual placement. Do not duplicate every surface property in Widget. Actual presented clipping and hit bounds are observations, not layout authority. A writer may read its immutable drawing snapshot. |
| Focus, reader, keys, names, tooltip and commands above; visible caret below | Agree. The caret is a visual node property, not the editor's logical insertion/selection state. Mouse cursor shape is likewise a visual property; deciding it is UI policy. |
| Independent scene target, no widget headers | Agree, including transitive includes and build/link tests without any backend. Further separate the compositor dependency so the UI can submit and drain commits without composing. |
| Real scene with commit log, no mock scene | Agree. Assert on applied operations/snapshots and failures; no fake implementation. |
| Widget tree is semantic tree; role/name/value/state; require interactive names | Agree as single source of meaning, not as a one-to-one mapping between widgets and platform objects. Composite controls expose typed semantic parts from their own models. Test all reachable user-operable parts, including icon-only and keyboard-operable controls. Internal non-interactive routing objects are not user controls. |
| Decoration is never a widget or node; layout containers group/none | Agree that decoration has no separate semantic widget and ordinary shadows/borders are node effects. Disagree with forbidding visual-only nodes: independently positioned scrims, scrolling layers, pictures, tooltips and drag ghosts can need their own lifetimes/clip/order. They must not be announced as controls. Flatten role none; do not hide its meaningful descendants. |
| Generic model-backed tables and charts; no virtual child widgets | Agree. There is already a TableModel. Extend it, not replace it wholesale. Query selection and ordering are explicit; line commands select concrete data from the same model or its domain source, not a screen view's visible range. Platform objects can be derived on demand. An immutable/versioned model view is necessary for cross-thread use. |
| Platform adapters are backend work; immutable snapshot | Agree. No adapter designs in this proposal. Requests that change UI are marshalled back to the UI thread, not performed during an external snapshot read. |
| Non-widget content invisible to accessibility | Agree. A meaningful meter can have a semantic widget even though a thread other than the UI thread paints its nodes. No accessibility obligation for unowned decorative visuals. |
| TestBackend private, application tests commands over pipes and role/name driver | Agree. Migrate consumers before deleting the installed header. Keep the driver in a public, opt-in testing target, not a new public Backend subclass. |
| Applications do not test cells except one golden per widget state; scene independent | Agree with the default, disagree with the universal determinism premise. Theme, display metrics/capabilities, clocks, animation and concurrent producers also affect content. Text goldens cannot detect color, picture clipping, hit areas, compositing or fractional scrolling errors. Retain focused visual-contract and input-routing integration tests as well as state-based drawing goldens. |
| Non-widget painter unit tests | Agree, but a separate publication/visibility/pacing integration test is necessary when a worker publishes asynchronously. Painter tests alone cannot detect missed wakes, starvation or publishing over a destroyed slot. |


### Reviewed first cut (implementation scope)

The reviewed sequence supersedes the older implementation list below: target split;
opaque owner tags; UI reader/caret/context boundary; live basic-widget semantics and
root registration; injectable UI clock; opt-in driver and real pipe tests; composite
models/semantic coverage; remaining mirror cleanup; fixture migration and removal of
public TestBackend. Each step retains the existing tests until the last migration.
There is no compatibility release for TestBackend.

Step 4 is **UI-thread-only**: live role/name/description/value/state, the seven
reviewed actions (Press, Toggle, Focus, SetValue, Select, Expand, Collapse), and a
local change hook. The widget tree is the source of meaning. A named set of actions
is supported only where the widget has an existing input path. Command short labels
are optional and descriptions are shared with help and tooltips. A semantic name
does not come from a debug label or icon glyph. No describe-focus command.
A publication-only SurfacePlane and the widget test target use the real scene and
its commit log without linking the compositor; this is a narrow extraction, not
the remaining mirror cleanup.

**Deferred until a platform adapter is started:** published immutable cross-thread
semantic snapshots, posted actions and completion tokens, change notifications and
announcements, immutable versioned table data, model versions on action requests,
screen bounds/presentation epochs, and text redaction. The detailed designs for
these remain below as future directions, not step 4 requirements. In step 7, extend
the existing TableModel and read headers, stable row keys where present, cell text
and numeric value and view state from the live UI-thread model. Line queries read
the full model/domain, never the screen's visible range.

## 2. Source audit: how far the scene work has got

The new scene is not speculative. It is the renderer's input today, even though its producer is still mostly the old plane tree.

- `include/cellui/scene/Scene.h`, `src/scene/Scene.cpp`, `SceneCore.h`: independent runtime tree, move-only Owner, copyable Node and Publisher, immutable cell grids and images, transactions with sequence numbers and strict failures, queue, per-operation validation, publisher snapshots and coalescing. A commit is ordered but **not** an all-or-nothing transaction (invalid operations are rejected individually). The scene does not intrinsically know what a widget is.
- `src/scene/SceneCompositor.{h,cpp}`: composes NodeInfo and Display into SceneFrame (cells, text runs, pictures, layers, elevation, borders, pointer shapes, numeric hits, slot/covered keys). The compositor is already the actual compositor. Backdrop properties are represented in content cells, not uniformly as a node effect. A scene caret op exists and is stored, but is not yet used to choose the presented caret. Frame has no commit/presentation version.
- `src/SceneMirror.{h,cpp}`: SurfacePlane owns this bridge at the root. On refresh the mirror walks the old tree, diffs positions, dimensions, content and effects, creates/removes corresponding scene nodes, drains transactions and composes. Pictures and slots are child nodes; the bridge maps picture keys to nodes. `verify()` compares the scene back against the old tree and assumes the mirrored nodes account for the scene. The mirror is **not** incremental write-through ownership by each surface yet.
- `ImageSlot.h/.cpp`: ImageSlotWriter already delegates to scene::Publisher. Slot attach/close/pause and geometry are still wired through Plane, SlotLink, SlotHost and the mirror. Workers have no need to dereference widgets to publish. synth's meter, spectrum and heatmap slot sinks already exercise that route. `Owner::consume()`, pause/backdrop pause policy and writer counters are separate from the content transaction history.
- `SurfacePlane.h/.cpp` and `FrameState.h`: own the private drawing buffer and pen, visual tree, old shared-picture cache, reader/editor state, UI-facing callbacks and final composed data as well as the mirror. `composeFromScene()` copies/moves the SceneFrame into the old target/frame structures. The root is still the de facto display and composition host.
- `Widget.h`: there is **already** a logical parent/child tree, non-owning links, event handlers, focus eligibility and lifetime tokens independent of scene nodes. ChildOf associates both relationships by default, while Widget(Plane&) can have a different visual parent and later be attached logically. Widgets can have no plane. Thus the semantic tree has a good starting point, but surface ownership and the input path remain coupled.
- `CMakeLists.txt` builds the scene, compositor, mirror, SurfacePlane, Application and TestBackend into the same cellui STATIC target; the main test executable links cellui (including SceneTests and SceneMirrorTests). There is no independent build guarantee today.
- In the concurrent scene proposal's sequence, replacing the compositor and moving pictures/slots onto the scene are substantially done; direct surface transactions replacing the mirror, removing the remaining document/UI state, opening scene access independently of a root plane and moving the composition work to its own thread are not complete. Do **not** make a compositor thread a prerequisite for semantics or the test driver.

Two specific gaps matter for replay. `Op` has shared NodeState/parent_state for runtime apply, and Display/NodeSnapshot have a shared polymorphic StyleProvider snapshot. Neither is a portable log record. `Owner::setLog` observes applied commits after coalescing; pause, consume and presentation are not recorded as commit operations. A commit log is already useful for widget tests, but replay of a full production session, including writer acceptance and frame boundaries, is not guaranteed by the present log. Define an ID/value-only applied-operation record; capture immutable grid/image resources by value or content ID, record drop outcomes and display properties, and record presentation/consume/pause decisions when testing publisher replay. Do not record arbitrary application model pointers or execute callbacks in a replayer. StyleProvider currently travels as an immutable object to publishers (including synth's derived provider); split visual display settings from the immutable drawing context when making the portable record. Keep the existing snapshot behavior working for workers; no need to serialize application-specific theme subclasses to replay already-resolved cells/images.

## 3. Boundary inventory and ownership destinations

The following is an inventory of crossing **mechanisms and API families**, with their callers. Repeated draw calls (putstr, pen color, putText, drawImage, etc.) are not individual violations: they belong to the private UI-side drawing surface. Its publication, rather than each drawing primitive, is the crossing. Below denotes scene/core/compositor, not every class currently named Plane.

### cellui

| Current crossing or coupling | Where it goes |
|---|---|
| `Widget(ChildOf)`, `Widget(Plane&)`, `setPlane`, destructor and reattachment in Widget.h call createChild/setOwner; Plane.h stores Widget* owner | A logical Widget links to a UI-owned Surface with a scene::Node. UI registry associates an opaque nonreused tag to widget identity. Drop Plane's Widget*; parent association and disposal above the boundary. Keep visual and logical parent selection distinct (overlays). |
| `SceneMirror::tagOf` casts SurfacePlane* to uint64_t; update uses owner() to set Effects::hit; `SurfacePlane::composeFromScene` casts each hit tag back to SurfacePlane*, gets Widget* and life() and builds HitArea | This is an encoded address, not the desired opaque owner tag. A stale hit can name a different object if the address is reused. Register a numerical tag for each interactive owner before publishing it. Preserve numeric hits through Frame; resolve only in UI routing, with tag lifetime and frame validation. Never reinterpret_cast. |
| `PlaneInfo.h` mixes PlaneInfo inspection, TextRun, visual areas, HitArea (Widget* and weak lifetime), FrameInfo; Scene.h and SceneCompositor.h include it; FrameState includes SurfacePlane and holds HitArea | Split visual types into scene-owned headers. Move pointer-based hit resolution entirely into InputDispatcher/UI host; remove Widget forward declaration from the visual header closure. FrameInfo plane tree/focus diagnostics belong to a UI debug inspector, not presentation. Keep necessary visual fields for backends. |
| Widget move/placeIn/resize/getDim/getPosition/screenPosition/localCell and shown/setVisible delegate to Plane; SurfacePlane's parent tree supplies bounds and inherited visibility, z-order, screen transforms | Maintain local geometry/visual parent/clip/effects on Surface (UI-only; no scene readback for layout). Logical parent and effective eligibility on Widget. Surface setters submit node ops. No-surface widgets have logical visibility of their own. Layout needs no compositor. Input coordinate transforms use the presented frame's hit geometry or the corresponding immutable geometry epoch. |
| SurfacePlane constructors/destructor, createChild, moveToTop, resize, move, visibility, clear, text-run cache and image cache mutate old graph; refresh calls mirror, which traverses/diffs all | Retain pen, grid and picture staging as Surface private drawing data; parent/size/order/visibility/effects write through as transactions, batch dirty content publication at UI turn boundary. No global plane walk for scene truth. Remove duplicate composition target ownership from surfaces. |
| `SceneMirror::verify`, `enableSceneChecks`, `SceneMirror::owner` and plane/frame accessors compare/read scene nodes | Transitional check remains during direct-write migration; later test only the surfaces' own submitted IDs/commit log. Scene inspector must accept nodes not created by UI. Widget layout never asks Owner::describe(). Scene inspection is a diagnostic/test facility. |
| Plane's setName, getAppContext, getStyles, tooltip, CapsLock policy, invokeCommand/bindingFor and keymapProfile; SurfacePlane root carries style, context, callbacks, display flags, frame requester | Named/debug semantic properties, tooltip/description, key policy and command registry live on Widget/UIContext; application context lives in UIContext or explicit injected domain/controller ref. Surface receives immutable drawing context and text measurement service, display metrics/capabilities and request-frame service. A visual label for debugging is optional scene data, never inferred accessible name. |
| Plane pixelSize, cellPixelSize, displayScale, hdrPictures, smoothScroll, cellBorders, frostedPopups, textWidth, getStyles; Application::configurePlane and restyleSlots push backend capabilities/theme | These are legitimate drawing inputs, not compositor results. Provide them through UI drawing context (and immutable publisher context for workers). Text measuring is a UI/backend service; resolved text runs and positions cross as data, not callbacks. |
| Plane setElevation, setBorder, setBackdrop, setBand, setLift, setBlend, mouseCursor, scroll offsets, scrim, transparency; SurfacePlane draws cells/images/clip/fitted images | Visual node attributes or resolved contents. Leave pen/rasterizer/input-to-visual decisions above. Do not require Widget types to draw a shadow; keep decor-only visual surfaces where independent layer/clip/order is needed. Renderers may degrade effects. |
| Plane offerKey/showReader/closeReader/readerActive/get/setReaderContents/indicator; SurfacePlane tracks editor, active_reader_, reader plane; Application paste and cursor handling; StatusLine directly drives reader | Move LineEditor/TextField/InlineEditor behavior to widget-layer text/reader service, with prompts, selection, clipboard, key offering and completion. Convert StatusLine to a real prompt text control when open. Application routes keys/paste to focused editor, not root plane. Renderer only receives visual caret op and text content. Retire reader API (including HeadlessPlane overrides in synth). |
| `Application::present`: tooltips/palette/frame hooks, root refresh, input hit areas, CursorRequest from SurfacePlane::cursorPosition and FrameInfo; backend presents CellBuffer and FrameInfo | Application/host owns UI turn and input; surface flush then scene drain/compose/present via a presentation host. Expose one plain Frame with commit/present epoch, caret, hits and visual parts. Keep backend compatibility converter until GTK, terminal, Vulkan and Win32 are migrated. Snapshot publication after semantic/layout turn; presented geometry joined by epoch. |
| InputDispatcher.h: one root, filters HitArea widget pointers/life with inTree, focus, capture/bubble, grab, hover/drag; Application setRootWidget replaces dispatcher, own_root_widget_ also used for some dispatch | Dispatcher/host owns all widget pointers, lifetime checking, event propagation and focus. Introduce explicit root registration; no tree assumptions below. Dispatch from presented tag and coordinates; existing keymap and modal priority preserved. |
| TooltipService.cpp reads widget tooltip/screen position, creates tooltip visuals; MenuBar, PopupMenu, ModalDialog, CommandPalette, ChoiceDialog, FormModal, InfoDialog, CardView, TreeView and helper surfaces create/manipulate their own visual planes; DragDrop.h/DialogPanel.h/Scrim/ScrollBody manage non-widget planes | Rendering helpers stay above scene and use Surface handles. Meaningful composites publish their role, rows/parts/state from existing data; where no widget root exists add one. Visual-only surfaces need neither a Widget nor a hit tag. Semantically attach modal/menu/palette controls to active host scope, not necessarily their visual parent. Tooltip naming described in §7. |
| Button.cpp, MenuBar.cpp, ModalDialog.h, PopupMenu.cpp use named commands through planes/context; Application::shellHost, CommandSource, keymap provide command dispatch and binding labels | Use Widget/UIContext's command service. Preserve typed Command and Shortcut and the single handler path for click, menu, key, palette and line interface. No command handler or keymap in scene. |
| ImageSlot constructor takes Plane&, SlotLink includes scene node/host, `SceneMirror::attachSlot` updates/drains old tree and creates nodes; pause/consume, `restyleSlots` reach scene Owner | Keep the worker-facing Writer/Publisher compatibility; use explicit Node/Publisher allocation under a visual parent and transaction-driven attach/detach. Presentation host consumes displayed slots and controls pause-under-backdrop. Expose a readiness snapshot, not an owner pointer. UI owns slot lifetime, workers may outlive handles safely. |
| TestBackend, SurfacePlane and scene mirror tests inspect composed arrays, plane tree and focus names | Separate semantic inspection, composited visual assertions and backend/loop timing. Private backend mock gets pure frames; no Widget*. Scene tests use actual scene and log; driver uses widget snapshot/action APIs. See §8. |

Additional lower-layer dependency to remove: application-specific StyleProvider snapshots in Display/NodeSnapshot are worker inputs, not UI object graph links, but keep the scene core ignorant of widget headers (a forward declaration is not a widget pointer). Prefer a neutral immutable drawing-context resource and explicit display fields; the compositor uses resolved colors, not StyleProvider virtual calls. The logging DTO excludes runtime resource ownership blocks.

### synth

synth does not directly edit the scene tree today; its main cross-thread scene access is through ImageSlotWriter. Most UI-to-plane reads are the same Surface API families as above. The exceptions below need explicit migration, not merely a header rename.

| Files / coupling | Destination |
|---|---|
| `src/ui/UIElement.h`: derives Widget, gets Controller from `getPlane().getAppContext()`, style from plane via synthStyles, has host_ for overlays | Inject synth's shared Controller/domain context independently of Surface. Separate overlay visual parent from logical owner and scope. Supply synth StyleProvider/drawing context independent of plane. |
| `UI.h/.cpp`, `HeadlessUI.h/.cpp`: UI inherits UIElement, HeadlessPlane no-op drawing, creates child pseudo-planes, carries style/context and no-op reader methods; UI::setStatus conditions message logging on hasPlane/context | Keep command execution, buffer selection, controller, logger/status history in a display-independent service. Headless/line UI must not need fake surfaces or scene: reporting always updates message history and line output. Preserve prompts/errors and command availability. |
| `InteractiveUI.h/.cpp`: root_plane_ reference from Application root, setAppContext then setPlane(root.createChild), setRootWidget; custom focus/capture, view switches, event/loop hooks, focus-name strings, top-level visual ordering, overlays and slot creation | Use UIContext/root registration plus Surface creation under app scene root. Use semantic name and stable IDs (debug focus name can remain diagnostic while tests migrate). Keep domain-specific focus cycling, view switches and command ordering in UI. Separate loop initialization from audio/device startup. |
| `PatternEditor.h/.cpp`, `ArrangementGrid.h/.cpp`, `ClipGrid.h/.cpp`, `OutlineView.h/.cpp`, `MessagesView.h/.cpp`: getPlane, private child planes/painters, plane debug names, screen positions, scroll/clip/drag/hover/band/pixel geometry; inline editor and context menus | Keep the paint/layout code on private surfaces; read geometry from local UI layout. Attach semantic row/cell/control parts from existing PatternSource, arrangement/clip/track, tree and message models; never parse rendered cells. Resolve pointer targets using presented hit geometry and the widget's own layout epoch. |
| `InfoLine.h`, `TransportButton.h`, ClipLengthStrip and TerminalMenu in InteractiveUI.cpp, `ChannelMeter.h/.cpp`: direct style and child-plane usage; TransportButton/ClipLengthStrip are custom composite controls | Use the same Surface and UIContext, expose actual transport actions/selection, labels and control values; don't use glyphs as names. Info line uses structured status data. Channel meter can be semantic even when painted by worker. |
| `TrackNameEdit.h`, `ClipCard.h`, `ClipLamp.h`, `ContextMenu.h`, `SongSettings.cpp` and related helper/painter objects | Keep painters, turn actual editors/menu items/form fields into named semantic parts or widgets. Stable track/scene/clip IDs rather than displayed coordinates for test selectors. |
| `MeterSlotSink.{h,cpp}`, `SpectrumSlotSink.{h,cpp}`, `HeatmapSlotSink.{h,cpp}`, slot attachment in InteractiveUI plus painting in ChannelMeter/SpectrumCurve/LevelMeter | Existing producer interface mostly survives. Create slot node through host; associate optional semantic owner above. All worker-visible data immutable (including derived synth style snapshot); publish through Publisher and frame requester. No lookup of live widgets or Controller from scene or worker publisher. |
| `CommandDescriptions.{h,cpp}`, Controller commands, InteractiveUI::setCommandSource, TerminalMenu and status prompt | Controller's command registry/description source remains the same for dumb shell, palette/menus, keyboard and actions. Bind controls by Command, obtain label/description/shortcut from typed registry. Commands that require UI interaction must still explain or supply a line implementation, not draw a fake screen. |
| `tests/InteractiveUIFixture.h`, three consumers, friend `UILoopAccess` in InteractiveUI.h | Switch to public driver and shared initialization/turn hooks, private frame/loop probes as appropriate (§8–9). Remove friend when the real loop uses normal public application lifecycle. |

Migration search roots: `Plane.h` virtual interface and Widget.h forwarding methods; `rg 'owner\(|setOwner|HitArea|SceneMirror|readerActive|showReader|setAppContext|getAppContext|invokeCommand|bindingFor|setName|setTooltip|attachImageSlot|cursorPosition|screenPosition' include src tests` in cellui; same names plus getPlane/root_plane_/ImageSlotWriter in synth/src and tests. The important distinction is **local UI-side surface reads versus scene readback**. Most synth drawings are not scene readback, and need not be rewritten merely to enforce separation.

## 4. Boundary API and ownership

Reuse the existing scene::Node, Transaction, Publisher, NodeSnapshot and Owner instead of a new scene abstraction. The following are proposed header-level shapes, using names from the existing API where possible. They are illustrative declarations, not compile-ready patches.

```cpp
// cellui/scene/Scene.h (no Widget, Plane, input events, Application)
namespace cellui::scene {
using OwnerTag = uint64_t;   // 0 = no owner; opaque, never an address
using Sequence = uint64_t;

// Existing Node::begin(), Transaction::{create,destroy,reparent,place,
// resize,show,order,effects,scroll,caret,tag,content,commit}, Publisher.
// NodeInfo and NodeSnapshot remain immutable observation APIs.

// Move-only Owner stays with the scene host, not with a widget.
// Owner::root(), begin(), drain(), describe(), display(), counters().
// Add data-only log and a snapshot with a coherent sequence.
struct AppliedCommit;       // IDs, immutable resources, operation outcomes
struct SceneSnapshot {
  Sequence through;
  Display display;
  std::vector<NodeInfo> nodes;
};
}

 // cellui/scene/Frame.h: plain presentation data, based on SceneFrame.
namespace cellui::scene {
struct Hit {
  OwnerTag tag;
  uint64_t node;           // visual identity; not widget identity
  Rect clipped;            // presented cell rectangle
  Position origin;         // local coordinates relative to this visual surface
  Scroll offset;           // fractional shift where supported
  // Additional clip/transform information as needed by existing backends.
};
struct Frame {
  Sequence through;
  uint64_t presentation;   // host assigns presentation epoch
  CellBuffer cells;
  std::vector<TextRun> text_runs;
  std::vector<ImagePlacement> placements;
  std::vector<BackdropLayer> layers;
  std::vector<ElevatedArea> elevations;
  std::vector<CellBorder> borders;
  std::vector<CursorArea> mouse_cursors;
  std::optional<PresentedCaret> caret;
  std::vector<Hit> hits;    // back to front
  std::vector<uint64_t> slots, covered; // picture publication keys
};
class Compositor {
public:
  Frame compose(const SceneSnapshot&);
};
}
```

Rect and PresentedCaret here stand for plain geometry and caret position/shape/visibility values. Effects::hit remains a visual hit-participation flag independent of the tag. A non-widget node can be visually opaque yet input-transparent; if input blocking is needed, an explicit hit-blocking flag (including tag 0) is permitted, never an inferred widget. Caret priority is specified above the boundary by publishing one visible input caret per active scope and clearing old ones; no scene focus algorithm. The compositor transforms/clips it like other geometry. Backends can omit a caret where unsupported.

```cpp
// UI-only headers; may include cellui/scene/Scene.h.
namespace cellui {
class UiContext;  // display/drawing, clock, command dispatcher, frame request
class Widget;
struct SurfacePlacement {
  scene::Node parent;
  scene::Position position;
  scene::Size size;
  bool shown = true;
  int order = 0;
};
class Surface {
public:
  // Private to UI thread. Existing Plane drawing interface can be retained
  // during migration (pen, cells, text, images); it has no Widget pointer.
  scene::Node node() const;
  const SurfacePlacement& placement() const;
  void place(scene::Position);
  void resize(scene::Size);
  void reparent(scene::Node);
  void show(bool);
  void order(int);
  void effects(scene::Effects);
  void scroll(scene::Scroll);
  void caret(std::optional<scene::Caret>);
  void tag(scene::OwnerTag);
  void publish(scene::Transaction&); // freezes dirty grid/picture staging
};
class SceneHost {
public:
  scene::Node root() const;
  // UI creates surfaces by handles; any producer can create its own scene
  // nodes by starting a transaction from an appropriate parent handle.
  std::unique_ptr<Surface> surface(scene::Node parent);
  void drain();                     // actual scene only, no compositor
  // Presentation host (separate) composes; UI receives immutable presented
  // frames. Widget tests use the same scene without a presentation host.
};
}
```

The concrete host can take the root Node and owner at construction rather than add a public virtual scene factory. Widget receives UiContext and optional Surface; it holds logical parent/children, state and UI-side local geometry (possibly SurfacePlacement for visual geometry). Parent/child visual surfaces may differ from widget tree. Surface setters record desired visual state immediately, batch commits on the UI turn, and strict transactions report errors in tests. Destruction queues destroy before the handle is forgotten; pending worker publishes are discarded as today. Root/display mutation is Owner-only; other producers have a supplied parent Node. Direct node transactions are ordinary scene API, not widget callbacks. Never expose a mutable NodeInfo.

A presentation host drains/snapshots/composes (today on the UI thread; later another thread), consumes slots and presents frames. Widget tests drain only and read applied commits; no presentation host, renderer, terminal or GPU. Presented hit/caret/bounds information is an input to interaction and accessibility, not a readback for application layout. A test using actual pointer coordinates or verifying drawing asks the presentation host to compose. The production backend may continue to receive the old `present(CellBuffer, FrameInfo, ...)` signature via an adapter for one release; the direction of dependencies must change now.

Build:
- `cellui_scene` / `cellui::scene`: scene core and pure visual value dependencies (CellBuffer, Color, BlendMode, Utf8, frame requester, image and geometry definitions); no event layer, backend, widget or plane headers.
- `cellui_compositor` / `cellui::compositor`: scene compositor + pure visual helpers. Depends on scene; no UI.
- `cellui`: widget/UI services and supported backends; scene underneath; presentation host is the only composition entry point. Separate UI-core target/object library if needed so widget/commit tests link with scene alone; the link closure must actually omit compositor, not merely skip calling it.
- `cellui::testing`: opt-in public driver using the real UI core and a deterministic headless presentation host when requested; private mock implementation. Not installed as a new backend surface.

Use independent test binaries: move scene contract and compositor-only cases from SceneTests.cpp to appropriate targets, keep SceneMirrorTests.cpp in transition/bridge tests, and split test_main.cpp's SurfacePlane scene-check initialization from pure scene tests. Extend check_includes.cmake and independent consumer compilation to reject UI/Plane includes (including transitively) from scene target and headers. Do not include widgets to construct the scene fixture. Static linking alone is not a dependency check; build/test scene without compiling UI and verify link closures.

## 5. More than one tree and no tree at all

The scene is not a window manager for widgets. A single display/session host owns an association registry and input routing:

- A monotonically allocated OwnerTag identifies a registered input target for the **scene lifetime** (not a tree-local ID or a node ID). Reserve 0. Registry is UI-thread-only: tag -> {tree identity, stable WidgetId or semantic target ID, weak life token, UI pointer}. Never reuse a retired tag or wrap silently. Multiple visual nodes can carry the same tag; each carries its own hit geometry. Picture placement keys are separate. A stale frame can never activate a newly allocated widget at an old address. On destruction unregister before queuing visual destruction; stale/dead tags are ignored (do not dereference).
- Each enrolled logical root has its own remembered keyboard focus, focus traversal and command context. The host owns the **one active keyboard scope per display/session** and global pointer capture. Key events target that scope's focused widget, bubble through its own logical ancestors, then the correct command/keymap path. A root without focus is not a second simultaneous keyboard target. Click an eligible hit in another root activates that root; tab stays in the scope unless host explicitly supports moving between roots. Programmatic activation and per-display focus loss are host events. Resize/theme events reach all enrolled roots, not merely the one selected as Application::widgets().
- Hit resolution uses last actually presented order and geometry, topmost eligible hit, with modal scope and pointer-capture policy. Validate lifetime, current enabled/visibility and active modal scope, even if a stale visual hit persists; reject hits from the wrong root/epoch rather than route to a newly reused position. Drag continues with its captured logical owner until release/cancel, including outside bounds. Keep a presentation transform or matching UI layout epoch for converting coordinates; do not recompute offsets from a newly moved plane and assume they were on screen. An overlay's visual parent need not be its logical ancestor.
- A modal has a logical root/group and declared owner scope; by default it restricts that display's input, with explicit policy if a future app wants independent panes. Preserve nested-modal cancellation/focus restoration on quit. Assistive exploration can move its virtual focus independently; requesting keyboard focus uses the same eligibility/modal checks. No global semaphore embedded in the scene.
- A renderer without widgets calls makeScene, starts a transaction from root, creates nodes and publishes content. No registry exists; tag 0 and no hits are normal. A worker widgetless node in a mixed scene receives a parent Node, immutable drawing snapshot and Publisher; it has no Application, dispatcher, controller pointer or semantic role. Its parent dying invalidates its handle. If a level meter has meaningful value, a logical widget may expose that independently and optionally own the visual tag, without doing the painting on UI thread.
- Tests: create two separately rooted widget trees in one scene plus an unregistered node, overlapping positions; check transaction/log and composition with no assumption that all nodes are mirrored. Verify clicking/Tab/commands/focus restoration, old hit after destruction, independent node lifetime, unowned input-transparent and input-blocking cases. Also test zero widgets.

## 6. Semantic API

Role and descriptive properties belong in Widget. Do not store a second editable accessibility tree. Export a read-only projection of logical widgets and their own data views after a settled UI turn. A layout-only widget defaults to None; Group when it adds meaning. A hidden container hides descendants; None alone does not. Focusable actionable widgets and composite semantic items require nonempty human-readable names at test time; labels/hints and glyphs are not necessarily names. Keep stable IDs independent of name, translation, scene node and visual position. A label association (e.g. "Quantity" for a field) is allowed, resolved on the UI thread. Use a simple role vocabulary extensible as actual widgets demand it.

```cpp
// cellui/Semantics.h — no scene or backend types required
namespace cellui {
enum class Role {
  None, Window, Group, Dialog, MenuBar, Menu, MenuItem,
  Button, CheckBox, RadioButton, Tab, TabList, Text, TextInput,
  List, ListItem, Tree, TreeItem, Table, Row, ColumnHeader, Cell,
  Grid, SpinButton, Slider, ScrollBar, Meter, Chart, Image,
  Status, Log
};
using WidgetId = uint64_t;  // UI host's stable ID, never reused
using ItemKey = uint64_t;   // composite's stable key; model-version guard
struct Target {
  WidgetId widget;
  // Optional composite part: row/cell/control, menu item, tree item, etc.
  // Can be a path of model keys for hierarchical composites.
  std::vector<ItemKey> part;
};
struct RangeValue {
  double value, minimum, maximum;
  std::optional<double> step;
  std::string unit;
};
struct TextValue {
  std::string text;
  // Logical Unicode scalar offsets, not bytes or screen cells.
  std::optional<size_t> caret, anchor; // caret/selection end and anchor
  bool redacted = false;
};
using Value = std::variant<std::monostate, bool, int64_t, double,
                           std::string, TextValue, RangeValue>;
enum class CheckState { Unchecked, Checked, Mixed };
struct State {
  bool visible = true, enabled = true, focusable = false, focused = false;
  bool selected = false, pressed = false, read_only = false, invalid = false;
  bool busy = false, modal = false;
  std::optional<bool> expanded;     // absent if not expandable
  std::optional<CheckState> checked;
};
enum class Action {
  Press, Toggle, Focus, SetValue, ReplaceText, Select,
  Expand, Collapse, Increment, Decrement, ScrollIntoView, Sort
};
struct ActionRequest {
  Target target;
  Action action;
  Value argument;
  std::optional<uint64_t> model_version;
};
struct SemanticInfo {
  Role role = Role::None;
  std::string name, description;
  Value value;
  State state;
  std::vector<Action> actions;
  std::optional<Command> command;    // identity, not translated description
};
enum class SemanticChange {
  Properties, Value, State, Focus, Children, Model, Geometry, Announcement
};
enum class ActionResult { Applied, Unsupported, Stale, Unavailable };

class Widget { // additions to existing base
public:
  WidgetId id() const;
  void setAccessibleName(std::string);       // explicit override
  void setDescription(std::string);
  virtual SemanticInfo semantics() const;   // UI thread only
  virtual ActionResult perform(const ActionRequest&); // UI thread only
protected:
  void semanticsChanged(SemanticChange);     // schedule coalesced snapshot
};
}
```

SemanticInfo is a value built from actual fields (e.g. Checkbox::checked(), Spinner's value, Button's command plus enabled state, TextInput::text()). Do not duplicate every field in a second state structure stored on each widget; base derives effective visibility, focus and enabled state, derived widgets supply role/value/actions and overrides. State describes interaction, not animation/easing. For externally sourced getters/model values, notify via the existing change/invalidation signals or modelChanged. A UI turn coalesces changes and emits an immutable revision with additions/deletions and change reasons; test that state changes cause a new snapshot even without any visual invalidation. Do not rely solely on draw() to update meaning. Default actions use the same activation/edit/selection code as ordinary events. Press on a command-bound widget executes that command through normal UI dispatch, preserving enabled/modal checks and handling destruction during command execution. Not a second business handler.

Text indices are logical Unicode scalar positions; convert the current editor's internal byte/grapheme positions explicitly; editing still respects graphemes. Password/sensitive values are redacted (including logs/snapshots) and not leaked via accessible descriptions or test helpers. Status/log can announce meaningful changes, coalesced; don't broadcast every meter sample, scroll animation frame or playhead update. Expose their current values when queried at an appropriate UI sampling interval. Keyboard traversal and visible focus are necessary but not sufficient accessibility; name controls, use keyboard-operable actions, preserve user-visible errors and row/column context. Platform adapters remain future backend work.

### Tables, lists, trees and charts (live UI-thread first; immutable versions deferred)

There is a substantial TableModel already in Table.h: rowCount/text, numeric sort value, compare, optional rowKey, trace/light/span, icon/fallback/color, buttonShown; Table stores columns (titles, widths, layout/buttons), sorting, selection and view/cursor state. Do not introduce a parallel generic table that the screen doesn't use. Extend this existing model/split its semantic/read-only contract from optional drawing extensions, moving header definitions to the common model (or adapting existing setColumns into headers initially). Use durable row keys for live models and a stable column key. For rows without a durable domain key, index identity is valid only for the immutable model revision. Keep present sorting semantics (numeric values when available; existing compare overrides). Model order is not the same as sorted view order.

```cpp
// cellui/TableModel.h — common read-only contracts, usable without widgets
struct ModelHeader {
  ItemKey key;
  std::string title;
};
struct ModelCell {
  std::string text;                  // human-readable text, including units
  std::optional<double> number;      // no parsing of rounded display text
  // Optional named actions (icon buttons etc.) and image/trace descriptions.
  std::vector<SemanticInfo> actions;
};
class TableData {
public:
  virtual ~TableData() = default;
  virtual uint64_t revision() const = 0;
  virtual size_t rowCount() const = 0;
  virtual std::span<const ModelHeader> headers() const = 0;
  virtual std::optional<ItemKey> rowKey(size_t row) const = 0;
  virtual ModelCell cell(size_t row, size_t column) const = 0;
};
// TableModel is still the live UI-side model with current methods and
// optional draw-specific trace/icon/color functions. New snapshot method:
// std::shared_ptr<const TableData> snapshot() const;
//
// TableData has an immutable backing store and thread-safe const reads.
// No non-const TableModel pointer or callback to the UI thread in TableData.
struct TableViewState {
  // view row -> model row in this revision (identity/compact range possible)
  std::vector<size_t> order;
  std::optional<ItemKey> sort_column;
  SortOrder sort_order;
  std::vector<ItemKey> selected_rows;
  std::optional<Target> current_cell;
  size_t first_visible, visible_count;
};
struct TableSemantics {
  std::shared_ptr<const TableData> model;
  TableViewState view;
};
struct Series {
  ItemKey key;
  std::string name, x_unit, y_unit;
  std::shared_ptr<const SeriesData> points; // immutable x/y data
};
struct ChartSemantics {
  std::string summary; // e.g. range, peaks, latest value; not an image dump
  std::vector<Series> series;
};
```

The screen still asks the model for only visible rows. Build/reuse an immutable model version once on change, sharing unchanged backing data; a large table does not mean one Widget or one semantic snapshot object per cell. A bounded fallback can snapshot small existing models during migration; require large/live model implementations to supply an immutable backing version. Do not offer a lazy callback into a live UI model across threads. Consumer enumerates headers/rows/cells on demand with the exact revision and view order; cell buttons expose explicit names/actions even when glyph-only. Sort/select/edit requests carry stable row/column or model revision, not view coordinates, and go through the control on UI thread. A generic model exposes data, not commands specific to domain queries: stocks could select/sort ten best performers by period and pass those rows to a plain text formatter on the same data source. It must not instantiate a table or use its current selection/viewport for that query.

Likewise TreeView has TreeRow/path, expansion/cursor; ChoiceList/menu/palette have choices, selection and activation; expose read-only model plus view state, not per-row virtual widgets. synth grids need meaningful time/track/slot/note/FX coordinates, selection and action metadata. Column labels include track and note/FX column; cell values are notes/delays/clip names/state, not formatted border glyphs. Extend model types for tracker grids/heatmaps as required (a scalar table text contract is not enough for arbitrary multidimensional editing). Prefer existing domain IDs with stable composite keys (track ID, scene ID, clip ID, row or tick + column); do not change musical editing to fit generic Table. Use key actions/command execution for edits; direct model assertions can verify note data, while semantic view state verifies cursor/selection. Chart semantic series/axes come from underlying samples; heatmap can supply immutable axis/grid/summary data, meter a throttled meaningful numeric value. No worker accesses a live Widget from a Publisher.

### Snapshot and requests (deferred until a platform adapter)

```cpp
struct SemanticNode {
  WidgetId id, parent;                 // parent 0 = enrolled root
  std::vector<WidgetId> children;      // logical order
  SemanticInfo info;
  std::variant<std::monostate, TableSemantics, TreeSemantics,
               ListSemantics, ChartSemantics, GridSemantics> data;
  std::optional<ScreenBounds> bounds;   // presented/clipped, backend coordinates
  // Label/description relationships if not resolved to strings.
};
struct SemanticSnapshot {
  uint64_t revision, presentation;
  std::vector<WidgetId> roots;
  std::optional<Target> keyboard_focus, modal_scope;
  std::vector<SemanticNode> nodes;
  std::vector<SemanticNotification> changes;  // IDs + kind + optional announcement
};
using SnapshotPtr = std::shared_ptr<const SemanticSnapshot>;

// UI host publishes atomically, externally read without entering UI code.
SnapshotPtr semanticSnapshot() const;
// External caller posts a request; UI host resolves current ID/revision,
// validates lifetime/state/modal scope, invokes perform(), reports result.
void postSemanticAction(ActionRequest, CompletionToken);
```

TreeSemantics/ListSemantics/GridSemantics and notification/bounds tokens above are data contract placeholders for corresponding model views, not new independent mutable trees. Snapshot holds no live Widget, Surface, Controller or mutable TableModel, no foreign callable. Bounds can be absent (offscreen, no compositor, unknown current presented position) and have a matching presentation epoch; backend transforms from cell/scene into window/screen coordinates, preserves offscreen semantic rows. Snapshot includes enough data for adapter to navigate logical children, role, name/description, values/actions, focus, selection, sort and viewport, resolve on-demand model items and translate state/change notifications. Thread-safe shared snapshots may outlive widget destruction. Retired IDs cannot be acted on. Callback/result handling stays in host queue, not snapshot. Adapters AT-SPI, UI Automation and NSAccessibility are separate backend tasks, not specified here. Terminal/line modes do not require platform adapters; line command stdout is itself meaningful and must not require visual snapshots.

### Widget inventory (audited main)

No current class implements a uniform semantic contract. The following are the existing sources of meaning; “missing” means no reliable semantic field, not necessarily no visible text. The inventory includes interactive helpers that do not derive Widget, because otherwise the resulting tree would omit much of the interface. Backend-specific chart implementations inherit the roles/contracts of their public classes.

| cellui widget or control | Implicit role | Existing name / value / state | Missing or proposed |
|---|---|---|---|
| Widget, generic screen/root, ChildOf containers | None/group/window | Focusability, logical links, visibility through plane; optional plane debug name | Effective semantic state; real group/window names; never automatically treat debug name as label |
| Button | Button | ButtonFace text or glyph/image, Command, pressed/focus, clicked | Human name for glyph/image, command label fallback, enabled + semantic Press |
| Checkbox | Checkbox | Label, get/set bool callbacks, checked(), focused | Expose label, check state, Toggle, enabled |
| Spinner | SpinButton | Optional label, integer min/max or named options, get/set value, editor and wrong/focused state | Required name even without label, range/option value and step/edit actions; synth Octave tooltip is an existing naming source |
| TextInput | TextInput | TextField/LineEditor text, selection, hint, changed/submitted, focus, keyboard/paste | Label/accessible name (not hint), text range and actions; expose real logical caret |
| Label | Text | text(), rendering style | Text meaning; optional label-for association; no interactive name requirement |
| TagBar | TabList or list of choices (according to intended behavior) | Tag strings, selected index, activation | Group name and model parts, selected/action state; determine role by behavior rather than painted chip |
| Table | Table | Model, columns/title, numeric data, sort, selection, cursor and viewport, row/button actions | Table name, versioned data/keys, cell action names; expose actual sort/selection state |
| LineChart | Chart | setValues and range; concrete charts draw data | Name, axis/series/unit metadata, semantic series/summary; keep actual painter data |
| HeatmapChart | Chart | setGrid, markers, labels, brightness/saturation | Name, axes, immutable grid/summary, meaningful units from caller |
| StatusLine | Status + active TextInput/prompt | Message/styled line, reader/prompt text, completion, command callback | Retain plain message as state even when not painted, logical prompt widget, name and announcement policy |
| UIMenu | MenuBar | abstract buffers list (names/display names/active), open/activation API | Semantic menu model and sections/actions on concrete implementation, no-plane name/role |
| MenuBar, PopupMenu (non-Widget helper/modal) | MenuBar/menu/menu item | Section/item labels, Command, selected item, open/active state | Logical root, model-backed child names/bindings/actions, disabled state where supported |
| ModalDialog, FormModal, ChoiceModal, InfoModal, ChartModal | Dialog | Modal result, active dialog relationship, title/field captions in derived types, values/choices/charts | Semantic dialog root/name/description plus focus scope; actual form controls with labels, values, validation; modal base itself is not a Widget |
| ChoiceDialog, ChoiceList | List/list item | Choice strings/selection, viewport, pressed state | Owner widget or model view, names/actions, selection notification |
| CommandPalette | Dialog / TextInput + list | Command names/descriptions/bindings, query, selected row, completion | Named search field, filtered immutable result model, list activation through same command |
| InfoDialog | Dialog/text | Title, displayed text, scrolling | Readable document/value, scroll/close actions, focus |
| TreeView | Tree | TreeRow text/path, children, expanded state, cursor, selection/scroll | Tree name, item keys and action/expand/selection snapshot |
| CardView, Card | List/grid/card content | CardContent and CardState, titles/content/selection where supplied | Model-backed names and action state where operable; pure Card painter is not itself a widget |
| TextField, InlineEditor, LineEditor | Text editing helpers | Buffer/selection/caret, editor open/close/commit | Owned by named semantic TextInput or editing part; labels and actions from host, not a second editor widget for every drawing helper |
| Dial, Lamp, Digit, meter/scroll helpers, ScrollbarDrag | Slider/meter/status/scrollbar when used interactively; otherwise painters | Caller-provided value, geometry, animation/interaction state | Require host name, range/units and action if operable; no standalone role for visual-only helper |
| Tooltip, TooltipTable, TooltipService | Description, not normal focus target | Text/structured tooltip content and target | Use owner's accessible metadata; do not make focusable tooltip window just to expose redundant text |
| ScrollBody, Viewport, Scrim, DialogPanel, DragDrop and layout/paint helpers | None, or owner-provided group | Geometry, scroll position, drag visual | No separate semantic node unless actual user-operated scrolling/control is owned here; expose scroll action/view state from owner |

| synth class / control | Implicit role | Existing name/value/state | Missing or proposed |
|---|---|---|---|
| UIElement, UI, InteractiveUI | Group/window | Domain controller, current LIVE/ARRANGEMENT view, active element, outline visibility, theme | Window and view names, grouping, semantic focus; separate domain from rendering |
| HeadlessUI | None | Command-driven domain/status, pseudo-plane | No semantic widget or dummy plane required for dumb mode |
| PatternEditor | Grid | PatternSource, track/row/column cursor, selection, edit width/step/armed state, note/FX values, chord palette/open inline editor | Name "Pattern editor", model rows/columns, textual notes/selection, edit state, named chord picker and inline field parts; preserve musical commands and physical key releases |
| ArrangementGrid | Grid | Track names, time/bar and placement model, cursor, locator, scrolling/selection, drag state | Named arrangement, track/time labels, placements with duration/state, stable keys, action targets |
| ClipGrid | Grid + controls | Track and clip identity/names/state, cursor, stop/launch, sends/direction/dial data, editing/drag state | Named live clip grid; rows/columns and per-slot launch/stop actions; name sends/dials with track/bus and units, selected state and clip length |
| OutlineView | Tree/list | TreeView rows/path, track/instrument/rhythm labels, selection, expansion and chooser state | Named outline, hierarchy, stable IDs, child action, modal chooser model |
| MessagesView | Log | Message log lines, selectedText, firstRow/selection, styled messages, cursor | Named Messages log, logical text/selection, scroll and copy actions, announcement policy |
| InfoLine | Status/group | Buffer name/modified/read-only, transport position, tempo/time signature, voice/latency and other status from controller | Structured named values rather than parse status line; only meaningful changes announced |
| TransportButton | Status/transport indicator as implemented | Playing bool, play/square glyph; render() only, not a complete actionable Button | Name/value "Transport status", expose playing/stopped; if promoted to a control bind explicit Play/Pause commands rather than infer a toggle from its glyph |
| ClipLengthStrip (InteractiveUI.cpp) | Group / numeric edit | Identity, length rows, duration string, shown/editor state; rendered field column | Named Clip length, current rows/duration, edit action/validation from selected clip |
| TerminalMenu (InteractiveUI.cpp, UIMenu) | MenuBar | MenuBar sections/items, controller command names, buffer names, active item | Common menu semantics, explicit command labels, no duplicate mapping |
| ChannelMeter | Meter | Levels/peak/rest, painter, worker sink, channel identity by placement | Name by channel, meaningful dB/peak/clip state from safe sampled data, not reconstruct from colors/pixels |
| Scope LineChart/HeatmapChart, spectrum and heatmap slot sinks | Chart | Analysis data, scope values/labels; pictures can be produced asynchronously | Named Spectrum/heatmap with unit/axes/summary, immutable sample version; worker visuals need no extra widget |
| StatusLine and octave Spinner (reused cellui widgets), form dialog controls including Checkbox/Spinner/TextInput where used | Inherited roles | Prompt/message, octave control explicitly setTooltip("Octave"), field captions/getters/setters | Supply actual names (including octave via shared metadata), value and field error state |
| TrackNameEdit, inline editors, chord palette, song settings, ClipCard/ClipLamp, ContextMenu, selection and drag helpers | TextInput/list/dialog/item/status or none | Contextual row/track names, editor buffers, command choices, clip playback state | Semantic parts provided by owning widget or modal, not a Widget for each rendered cell. Drawable ghosts/lamps with no interaction remain visual. |

Some labels (e.g. "Play", "Pattern editor") in this inventory are proposed user-facing names, not claims that current code exposes those accessible names. Inventory covers all Widget subclasses found in the audited headers/sources and the main non-widget composites; helpers such as PatternSource provide data rather than additional semantic nodes. Add a test fixture that creates all public controls, including image faces and unnamed/default forms, and verifies that the application supplies a name for every user-operable control. Apply the same coverage to synth's custom widgets and modal branches.

## 7. Names, help, tooltips and commands

Keep Command as the typed identity already introduced (`Command{"increment"}`), not a mutable description or translation object. Shortcut remains the typed binding and offers the appropriate GUI/Emacs notation. Keybinding remains on the command/keymap in its scope, not stored independently for each menu item. Existing Application::command, CommandSource, CommandPalette and LineShell::Host already share a command description lookup; synth has CommandDescriptions.cpp for controller commands. There is no need to invent a new accessibility-only catalog.

Add a single metadata record accessible through the UI command service, with a default human-facing label and description plus optional detailed help. Keep description a string, independent of Command identity.

```cpp
struct CommandInfo {
  Command command;
  std::string label;       // short: "Play"
  std::string description; // "Start playback from the current position"
  // optional long help; binding is obtained for the current scope/profile,
  // not another independent property of the menu item.
};
std::optional<CommandInfo> commandInfo(const Command&) const;
```

Preserve current command() overloads; default label may be provided by registry metadata incrementally, or explicit text face/menu label until localized labels exist. Do not silently turn kebab-case command ID into a claimed descriptive accessible name for an icon-only control. A command-bound control uses explicit contextual label if supplied, else the shared label, else a meaningful textual face. One description serves semantic description, tooltip content and help command, with the binding appended by the menu/palette/tooltip according to profile. Tooltip can use the label alone when description is absent; avoid repeating an identical label and description. Plain description need not be duplicated in a widget tooltip field. Non-command controls (e.g. numeric octave) own their label/description in Widget; existing setTooltip can be a compatibility alias for contextual help, not a substitute for a label in every case. Rich contextual tooltips may add live data or formatting while sharing the base metadata.

Example:
```cpp
app.command(Command{"play"}, "Start playback from the current position",
            Shortcut{/* current bindings */}, play);
app.setCommandLabel(Command{"play"}, "Play"); // optional proposed API
button.bind(Command{"play"});
// Label, tooltip, semantic Press and menu action refer to that command.
// M-x play, help play and line prompt 'play' use the same registry.
```
Names need not literally equal the longer help description: they answer different questions. Do not require a separate tooltip string or a separate description for accessibility. When localization is needed replace the metadata source with locale-resolved text using stable command ID (and explicit contextual labels), not translations inside Command. For synth, reuse CommandDescriptions rather than duplicate descriptions in TerminalMenu/tooltip. A contextual help facility for currently focused controls could consult the same semantic snapshot; don't introduce a second command list or require a widget for ordinary `help` in dumb mode. Whether to add a general `describe-focus` command is a separate choice.

## 8. Testing audit and intended destinations

### Count method and results

Count **TEST(...) declarations that use TestBackend directly or through a fixture**, not all declarations in the file, number of assertions, or uses of the string TestBackend. Includes tests that never inspect a frame but rely on the fixture for input/lifecycle. Classify each counted case once by its *primary* contract, not its current assertion mechanism. Mixed cases should be split when migrated. Meaning covers command/domain results, logical focus, selection, input/edit behavior and modal/visibility state; visual covers layout, appearance, clipping, composition and display fidelity; loop covers wake, lifetime, pacing, publication, event loop and device/backend integration. This is a migration inventory from static inspection, not pass/fail results. The ordinals below make the classification reviewable.

| Repository / test file | All cases | TestBackend cases | Meaning | Visual/layout | Loop/lifecycle |
|---|---:|---:|---:|---:|---:|
| cellui ApplicationTests.cpp | 45 | 44 | 24 | 5 | 15 |
| cellui FrameRequestTests.cpp | 4 | 4 | 0 | 0 | 4 |
| cellui LinkStatusTests.cpp | 19 | 1 | 0 | 0 | 1 |
| cellui TestBackendTests.cpp | 10 | 10 | 0 | 4 | 6 |
| cellui TextInputTests.cpp | 6 | 6 | 5 | 1 | 0 |
| **cellui total in these files** | **84** | **65** | **29** | **10** | **26** |
| synth ChordEntryTests.cpp | 108 | 106 | 106 | 0 | 0 |
| synth InteractiveUITests.cpp | 49 | 44 | 30 | 11 | 3 |
| synth InteractiveUIViewTests.cpp | 121 | 118 | 68 | 33 | 17 |
| **synth total in these files** | **278** | **268** | **204** | **44** | **20** |

Audit trail: `rg -l 'TestBackend|UILoopAccess|UIFixture' tests` plus following fixture construction (ChordFixture and HeightFixture inherit UIFixture; cellui FocusFixture, TipFixture and StackedModals use Fixture). For the classification manifest, number the `^TEST\(` declarations in each file from 1, in source order at the audited SHA. All not excluded or listed under Visual/Loop are Meaning, except TestBackendTests (all currently test the backend itself; retain equivalent private implementation checks).

| File | Excluded (no TestBackend) | Visual/layout ordinals | Loop ordinals |
|---|---|---|---|
| ApplicationTests | 31 | 1,2,10,14,17 | 8,9,11,15,16,18,20,28,30,33,34,37,38,41,43 |
| FrameRequestTests | none | none | 1–4 |
| LinkStatusTests | all except `test_backend_link_status_is_what_the_test_sets` | none | that case |
| TestBackendTests | none | 6,7,8,10 | 1–5,9 |
| TextInputTests | none | 3 | none |
| ChordEntryTests | 63,83 | none | none |
| InteractiveUITests | 23,24,26–28 | 1,3,4,8–11,14,34,47,48 | 22,25,49 |
| InteractiveUIViewTests | 70–72 | 5,14–21,50–64,68,73,77,78,81,85,86,89,102 | 65–67,69,74–76,79,80,82–84,87,88,119–121 |

The 106 chord fixture cases are mostly musical domain/editor behavior, even when they inspect a status string or chord palette contents and drive physical key presses and releases. Some have both view and domain checks; clicking a palette row is a meaningful action, but keep a separate coordinate-driven regression for the hit path. Likewise the drag and track reorder cases primarily verify domain changes and cancellation, not exact ghost layout; preserve an integrated pointer test for each distinct drag mechanism. The remaining tests outside the listed source files include many existing direct SurfacePlane/Widget/drawing and domain tests, not TestBackend users. They are valuable and need not be forced into the driver.

### Where each group moves

| Group | cellui examples | synth examples | Destination |
|---|---|---|---|
| Meaning | Application focus/hidden/command buttons/menu/keymaps/palette; TextInput typing, copy, selection, pointer editing | chord entry and key releases, buffer switching, edit arm, view focus, scale/key settings, context menus, rename, clip length, commands, note entry/drag changes | Widget semantic/action tests and driver tests (read state/model/selected item); pipe tests for public commands and results; test domain model directly for notes/undo etc. For event behavior use sendKeys or pointer path, not only direct Action. |
| Visual | root resize, theme and frame fidelity, hint appearance; existing SurfacePlane / Table / Button / Chart / scene tests | smooth scrolling under headings, cursor bands/fade, backdrop, clip dials/positions, note-arrow colors, visible/fallback scope images | Pure scene/compositor tests and isolated widget drawing goldens where appropriate. Retain integrated presentation tests for interactions of multiple widgets, clipping, overlays and fractional transforms. Use structural Frame/color/image assertions or renderer-specific goldens where text cannot express the contract. |
| Loop | FrameRequest coalescing/deadlines, worker posts/lifetime, quit/unwind, delay tooltip, TestBackend method contracts | link change frame request, CapsLock/hover reporting, scope writers, pause/resume and real 15 fps cap (UILoopAccess) | Private backend mock and actual loop/pacing tests; synth publisher+painter/host integration tests with an opt-in test runtime, separate from ordinary app assertions. Do not replace real contention tests with a simulated clock. |

A test for `application_named_button_uses_the_same_command_as_the_keymap_and_palette` should exercise three routes and compare handler results, not cell positions. For synth `terminal_ui_song_settings_shows_every_setting_and_applies_the_choices`, look up Dialog "Song settings", use labeled fields, press confirmation, then inspect Song and focus restoration. For `terminal_ui_smooth_scroll_moves_the_pattern_editor_rows_under_their_headings`, use composition or hit/bounds/transform assertions—not a role/name lookup that would pass even with broken scroll clipping. For `the_real_loop_shows_at_most_15_frames_a_second_for_three_writers_fed_flat_out`, keep genuine producer threads and actual frame-count/clock observation; assert against the real loop with fake devices, not a screenshot or direct scene commit. For `play_and_pause_do_not_toggle`, line pipe and command/controller assertions are more direct than a representation of a toolbar.

Test layers:
1. Scene core tests: operations, ordering, validation, concurrency, snapshots, replay/commit stream, stale handles, independent visual-only nodes; no widget headers.
2. Compositor tests: plain scene snapshots in, Frame out; clipping/layers/hits/caret/images; no widgets.
3. Widget contract tests: real scene with log/no compositor; assert submitted ops and stored layout, focus, events, semantic changes/action dispatch; no TestBackend. Meaning and layout authority separable.
4. Isolated drawing tests: deterministic size/theme/clock/capabilities and explicit widget states (normal, focused/selected, disabled, pressed, open, etc.). Snapshot Frame as text for cells, using existing tests/golden infrastructure where suitable. Parameterize distinct visual profiles where meaningful, not Cartesian explosion. Include small focused visual metadata/image/color assertions for unsupported-by-text properties, and backend-specific raster tests as appropriate. For worker-only content, test the painter separately and publication contract separately.
5. Application tests: (a) launch real binary with TERM=dumb/no GUI, pipe commands, close stdin and assert stdout and exit status; no test-only protocol, ANSI art or API. Include help, errors, prompts, representative query/mutation and quit. (b) use public driver on logical widgets and model (same initialization as production); assert names, states, actions, command output and domain model. No scene-commit assertions in app tests. (c) a deliberately small set of visual and loop integration tests for cases not expressible by (a)/(b).
6. Backend-specific tests: actual terminal decoding, GTK, Win32, Vulkan and presentation input/loop tests remain. Private MockBackend may receive a plain Frame to test event routing/pacing/present calls. It is not the public screen-reader interface.

### Small public test driver

The UI core supports test runs against a real scene even without a compositor. A driver runs at the application level on a synthetic display with deterministic capabilities and no OS window/tty. This is **not** Backend::DUMB or headless command mode: it constructs the same widgets as a displayed session. Expose a stable value handle (Target) that can be inspected on subsequent turns; role/name finds exactly one within an optional scope, otherwise produces a clear missing/ambiguous test failure. No raw Widget*, plane, internal backend subclass or arbitrary widget casts. Allow inspecting composite items through the same snapshot/model; repeated identical names need a scope or explicit stable model key. The driver acts via the same semantic action and input routes as accessibility and real input.

```cpp
// cellui/testing/Driver.h — public opt-in testing target
namespace cellui::testing {
struct Options {
  scene::Size size{40, 120};
  DisplayInfo display;      // choose terminal/desktop keyboard & visual profile
  bool compose = false;     // enable when testing pointer path or drawing
};
class Driver {
public:
  explicit Driver(Options = {}, ApplicationOptions = {});
  Application& app();       // construct real app UI and register commands
  Target find(Role, std::string_view name,
              std::optional<Target> within = {}) const;
  SnapshotPtr snapshot() const;
  SemanticInfo read(Target) const;
  ActionResult act(Target, Action, Value = {});
  ActionResult press(Target t); // convenience: act(t, Action::Press)
  void type(std::string_view text); // normal focused text input
  void sendKeys(std::span<const Input>); // normal input paths incl. releases
  void advance(std::chrono::milliseconds);
  void settle();            // bounded drain of pending work, no time advance
  // Schedule next actions after a dialog opens in a nested loop; executes
  // on the next appropriate test turn, not from a real worker thread.
  void nextTurn(std::function<void()>);
  // Optional visual-test operations, using same presentation host:
  std::string frameText() const;
  void pointer(const Input&); // coordinates for genuine hit/drag tests only
  void resize(scene::Size);
};
}
```

Use read(target).value, read(target).state for normal assertions. Focus via act(Focus), edit via SetValue/ReplaceText or focused type/sendKeys; direct actions test accessibility/control semantics, keystrokes test keyboard/keymap precedence and physical releases. `sendKeys` must not silently convert paste, text input and key events into one another. FrameText is an explicit drawing-test facility which serializes last composed cells, not a way to find widgets. Display profile is chosen by test, fake clock starts deterministic, animations advance only when instructed. Tests that need colors/images use the composed Frame in a dedicated drawing/scene test helper, not a public TestBackend::frame() replacement on Driver. Pointer/resize can be confined to a visual extension/header if core driver should be smaller. No general public fake Scene or fake Widget.

Nested modals are currently synchronous: showModal() runs another EventLoop. Preserve synchronous public behavior, allow queued next-turn scripts to run after modal registration; driver schedules exactly as the production loop processes input. Bound turns and report unclosed modal/pending actions instead of waiting forever. No automatic dismissal or implicit sleep in the real driver. Actions may synchronously destroy targets, close dialog, or open a new one; after action, resolve handle afresh. Model key and revision validated by action path.

Existing Application seams:
- Public adopt(backend, options), screen/widgets/setRootWidget, handle(BackendEvent), keyReader, setBeforeTurn/AfterTurn/FrameHook, beforeRefresh, present, run, step, settle, uiPoster/frameRequester and event loop already provide most lifecycle wiring. Do **not** expose another public startUI-style method just for testing.
- Missing: construct an application/runtime with an internal headless display and optional compositor without supplying a public fake backend; authoritative semantic query/action interface and lifetime registry; present/frame observation independent of backend; a single injectable monotonic clock and deterministic timer/input queue/turn scheduler used by the normal loop, including nested loops and deadline handling. Add a narrow internal runtime factory used by Driver with ordinary Application initialization instead of widening all private methods.
- KeyReader already permits replacing now; synth ChordFixture uses it only for Escape and sleeps for chord timing. Application uses steady_clock::now for prompt/escape deadlines and frame timing; Widget event clock, Spinner animation, TooltipService deadlines, EventLoop/backend deadline/frame pacer and other animations must consistently use the injected UI clock. Preserve a separate wall clock for timestamps and real/audio clocks; a fake UI clock must not alter real-time audio processing. Inject the domain chord-grouping clock in synth where needed, rather than sleep 130ms per test or globally fake time.
- synth UIFixture creates app via adopt(TestBackend), casts backend, initializes InteractiveUI, calls ui->step on each injection, turns reduced motion on, hooks eventLoop().setBefore/onFrame to run modal bodies and forcibly quit. Tests read terminal.text/lines/line/bg, frame and info().focus/planes, counters, display toggles. These are precisely the two separable seams: real runtime construction and logical snapshot/interaction. synth InteractiveUI::initialize and step already public; private startUI installs wait sources/hooks, real loop pacing and device work. Extract normal reusable UI loop setup/turn behavior from startUI (without opening actual audio/MIDI/Launchpad), and feed fake dependencies for application tests. Driver app runs the same turn path. Remove friend UILoopAccess in InteractiveUI.h after replacing the real-loop test (InteractiveUIViewTests.cpp near line 3021) with the normal lifecycle seam. Keep real concurrency stress test with actual clock/threads and no hidden private access.
- An opt-in **internal-to-test-runtime** presentation observer records shown frames/timestamps/counts for loop integration tests, usable without public MockBackend. If synth needs a small public testing-only frame observer (to assert throttling under actual app load), separate it from ordinary Driver and return value metrics, not backend object or cells. Don't make counters or fixture behavior required in production Application's API.

## 9. Incremental migration (each step can be reviewed and merged alone)

No need to start adapters or revise both application trees at the same time. Keep current build, examples and synth behavior working at each step. During compatibility period run old and new tests together; do not remove an assertion until its real contract has coverage. File lists are the main edit roots, plus mechanically affected consumers and tests. Introduce names and types gradually rather than copying all Widget state into new objects.

1. **Make scene a real library and split visual types.** Edit cellui CMakeLists.txt, include/cellui/scene/Scene.h, PlaneInfo.h (split pure types/diagnostic/UI hits), src/scene/Scene{.cpp,Core.h,Compositor.h,Compositor.cpp}, src/FrameState.h, tests/SceneTests.cpp, SceneMirrorTests.cpp, test_main.cpp, check_includes.cmake and ConsumerSmoke.cpp. Add independent scene and compositor targets/tests; same algorithms, no backend changes beyond necessary include fixes. Keep old FrameInfo facade at host boundary. Test pure scene build with UI and compositor excluded, pure compositor build without widget; existing full suite. Define snapshot/commit sequence and data-only applied log, test replay of resolved visuals and record/pin only needed resources. Defer complete production publication replay until pause/consume events recorded.
2. **Remove address hits and old owner pointer.** Edit Plane.h, SurfacePlane.h/.cpp, Widget.h, InputDispatcher.h, PlaneInfo.h/FrameState.h, SceneMirror.h/.cpp, Application.h/.cpp; new UI registry, resolved presentation geometry/epoch, lifetime cleanup. Establish opaque tags at widget registration and translate temporarily to existing UI event dispatch above boundary; keep debug names for tests. Test old-frame/destroy/recreate, capture and pointer transforms in ApplicationTests/WidgetTests/InputTests/SceneMirrorTests; no scene pointer to widget or disguised address. synth keeps old constructor API; verify input, pointer drag and modal tests.
3. **Move reader, caret and contextual services above scene.** Edit Plane.h, SurfacePlane.h/.cpp, StatusLine.h, TextField/InlineEditor/LineEditor headers/src, Widget.h, Application.h/.cpp, TooltipService, ModalDialog, Button, MenuBar, PopupMenu and CommandPalette. Add UiContext for command service, semantic/debug names, input policy, drawing context and controller attachment. Use node caret now with compatible backend CursorRequest; preserve logical reader selection/completion/paste. Keep deprecated UI-side forwarding facade until migration of clients. In synth edit UIElement.h, UI.h/.cpp, HeadlessUI.h/.cpp, InteractiveUI.h/.cpp, and inline editors/Form/menus as needed; remove fake HeadlessPlane when controller/status independent. Tests LineEditor/StatusLine/TextInput/Application/Tooltip/Modal plus synth command/line smoke. No line mode dependency on surface.
4. **Replace mirror with write-through Surface and independent scene host.** Edit SurfacePlane.h/.cpp, SceneMirror.h/.cpp (retire after parity), ImageSlot.h/.cpp, scene::Owner/Publisher, Application.h/.cpp, visual helper headers and drawing paths. Preserve public Plane drawing facade as UI-thread-only Surface during deprecation. Assign node at creation; place/resize/reparent/show/order/effects/caret via batched ops; freeze only dirty grids/images. Move compositor/drain/slot consumption to presentation host; keep explicit pause/backdrop policy and generation accounting. Replace mirror verification with commit contract tests; split build UI-core test closure without compositor. Open direct scene nodes under any supplied parent. synth InteractiveUI and three slot sinks change attachment only; preserve worker thread performance, no new synchronization with audio. Run SceneTests, SurfacePlaneTests, PictureSettleTests, ImageSlotTests, hit/frame/backdrop tests and synth ContentPublishing/VisualizationThread/InteractiveUIView tests. No requirement to add a compositor thread in this step. *Done* (`SurfaceScene`, `PresentationHost`, `tests/SurfaceCommitTests.cpp`), but for batching the setters' commits and having callers construct the host.
5. **Root registration and semantic foundation.** Edit Widget.h, InputDispatcher.h, Application.h/.cpp, UIContext/host; new Semantics.h/.cpp and immutable snapshot publisher/action router. Support zero/one/multiple roots, active scopes and focus. Add role/name/value/state and change hook, effective visibility/enabled, no-plane logic, test missing-name cases. Start Button, Checkbox, Label, TextInput, Spinner, StatusLine, TagBar, UIMenu; command metadata in command registry/Application/LineShell/CommandPalette, TooltipService and MenuBar. Existing labels are defaults; application code only names controls needing context. Add semantic contract and data-only widget-log tests in new test target plus existing UI suite. No platform adapters.
6. **Composite models and semantic coverage.** Edit Table.h/.cpp, TreeView, CardView, ChoiceList/ChoiceDialog, MenuBar/PopupMenu/ModalDialog, FormModal/ChoiceModal/InfoDialog/ChartModal, CommandPalette, LineChart/HeatmapChart. Add neutral immutable model interface, table snapshot/version, chart/heatmap view, model-backed semantic parts. Maintain existing TableModel compatibility adapter for existing applications (stocks uses Table), test small/live/large model revisions and stale action targets, hidden/offscreen rows, sorting/selection, menu item descriptions, modal scope. In synth edit PatternSource/ArrangementPatternSource/ScenePatternSource, PatternEditor, ClipGrid, ArrangementGrid, OutlineView, MessagesView, InfoLine, TransportButton, ChannelMeter, InteractiveUI/TerminalMenu/ClipLengthStrip, SongSettings/TrackNameEdit/ContextMenu; add stable named semantic parts from domain data and explicit names on reused controls. Preserve commands and line output. Keep semantic coverage inventory as acceptance tests, not decorative metadata.
7. **Public driver and runtime seam.** Add include/cellui/testing/Driver.h and testing library/implementation and CMake export target. Edit Application, EventLoop/PollEventLoop, KeyReader, TooltipService, Widget event clock, timing/pacer and animation call sites, private mock/presentation host. Design fake monotonic clock, next-turn modal scripts, event input and semantic queries. Migrate cellui ApplicationTests/TextInputTests and targeted widget tests to driver/log/visual cases; keep FrameRequestTests/LinkStatusTests/TestBackendTests internal. Add READMEs/examples only when user-facing instructions accurately describe supported API. In synth InteractiveUI/WaitSources/UI startup, Controller or chord timing where necessary, unify test and normal turn setup; remove friend when real-loop seam covered. Add pipe smoke tests against actual executable in both repos (build/CTest wiring and existing CLI fixtures).
8. **Migrate synth fixtures, retire public TestBackend.** Edit synth/tests/InteractiveUIFixture.h, ChordEntryTests.cpp, InteractiveUITests.cpp, InteractiveUIViewTests.cpp, tests/CMakeLists.txt; port meaning checks to model/semantic state, separate painter/visual and real-loop integration, preserve domain and input assertions including drag coordinates where justified. Then audit other consumers (including stocks) for installed TestBackend, remove include/cellui/TestBackend.h and src/TestBackend.cpp from production target; move required mock into cellui/tests (and private runtime implementation for driver). Update consumer smoke, install/export tests. A compatibility/deprecation release before deletion is sensible if users outside these repos exist.
9. **Adapter readiness and validation.** Verify snapshots are immutable/thread-safe, no Widget pointers below UI boundary, no mutable model callbacks in cross-thread snapshots, complete names/actions with no inaccessible modal controls, keyboard and line mode work. Verify independent scene and widget-without-compositor build tests, mixed/unowned scene tests, deterministic visuals, real publisher stress, synth application tests. Platform adapter implementations for Linux/Windows/macOS are backend projects beyond this proposal; no claim of screen reader support merely from the semantic API.

Build gates: normal existing cellui tests/consumer smoke + synth pinned build at each coordinated change; when independent targets exist, build/test them without optional GTK/Vulkan/Win32 and run platform CI normally. Compare fixed-size/filter-profile drawing goldens and test meaningful accessibility state separately; require no user-observable command regressions. Pin synth to a specific merged cellui commit after each dependency-changing step, not a moving branch. Keep migrations scoped, particularly the public Plane retirement and any compositor threading evolution.

## 10. Questions for approval

1. **Visual-only layers and test exceptions.** May we explicitly allow decoration-only scene nodes (scrim/tooltip/drag ghost and independently clipped pictures), while ordinary borders/shadows remain attributes and no redundant semantic widget exists? May we retain a small class of multi-widget visual and real-loop integration tests rather than insist that every non-domain assertion be one widget's text golden?
2. **Boundary and build.** Accept keeping Plane as a UI-side drawing facade temporarily while moving the host/scene ownership out of it? Agree that commit replay must separate portable visual records from runtime publisher state and that full timing/acceptance replay can be later? Recommend preserving application-specific immutable StyleProvider snapshots for workers while making the display/log fields neutral.
3. **Multiple roots.** Is one active keyboard scope per display, each tree remembering its own focus, with modal scope display-wide by default and Tab staying in the active scope, the intended policy? Should the host have a binding to cycle independent roots, or leave this to applications?
4. **Semantics.** Are model-backed semantic parts (not separate widgets or independently maintained mutable tree) the preferred representation for composite menus, tables, tracker grids and forms? Require names only of user-operated parts, rather than internal routing-only widgets? For synth, would a named tracker grid with track/row/column identities and current selection plus model cells be the right baseline before adding richer music-specific navigation?
5. **Model snapshot.** Agree to extending existing TableModel with immutable versioned data, stable keys for live models and small compatibility adapter, rather than replacing it? Can the view expose row/column/cell actions and unit-bearing value summaries, with line queries independent of view state?
6. **Names and help.** Should we add optional short command label metadata separate from the existing description, leaving Command the identity and Shortcut the binding? Would you want a `describe-focus`/context help command using control semantics, or just existing `help` and tooltips in this phase?
7. **Testing API.** Is the proposed Driver in an opt-in testing target, action vs real input distinctions, bounded settle/advance and optional frameText/pointer extension acceptable? For synchronous modals, approve a scheduled next-turn script rather than redesigning them now? Keep a narrow presentation metrics observer for real-loop application tests?
8. **Migration priority.** Recommend steps 1–3 immediately after approval, then 4/5 in coordination with concurrent scene work, then composites/driver and synth migration (steps 6–9). Preserve TestBackend until synth and other consumers have migrated. Any compatibility release requirement, or should we remove it immediately after verifying all known consumers?

The proposal deliberately does not implement any of these changes. It seeks agreement on the interfaces, ownership and migration order before code work begins.
