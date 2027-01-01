#pragma once

#include <cellui/Color.h>
#include <cellui/EventTypes.h>
#include <cellui/CommandRegistry.h>
#include <cellui/Input.h>
#include <cellui/InputEvents.h>
#include <cellui/KeyStroke.h>
#include <cellui/KeyStrokeNames.h>
#include <cellui/Keymap.h>
#include <cellui/Plane.h>
#include <cellui/Semantics.h>

#include <algorithm>
#include <cassert>
#include <chrono>
#include <cstddef>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace cellui {

class ModalDialog;
class InputDispatcher;

class Widget;

// `Button b(parent, ...)` with a widget as the parent: the drawing parent and the event parent are both `parent`
// (see Widget(ChildOf)).
struct ChildOf {
  ChildOf(Widget & widget) : parent(widget) { }
  Widget & parent;
};

// A widget: owns a plane, draws through it, and dispatches key shortcuts to
// named commands.
class Widget {
 public:
  explicit Widget() { table_->widget = this; }
  // The ordinary way to put a child in a container: its plane is made on the parent's plane (none when the parent has
  // none, a keyboard-only widget) and it is attached to the parent in the widget tree, so it is drawn, hit, focused and
  // asked for frames with no further call. It only enrolls: the child is the caller's, as with attach(), and
  // goes from the tree when it is destroyed. For a child whose drawing and event parents differ (an overlay, a layout
  // helper) use Widget(Plane &) and attach().
  Widget(ChildOf parent) {
    table_->widget = this;
    if (parent.parent.plane_) setPlane(parent.parent.plane_->createChild());
    attach(parent.parent);
  }
  explicit Widget(Plane & parent) {
    table_->widget = this;
    setPlane(parent.createChild());
  }
  virtual ~Widget();

  // --- The widget tree. Links only: a widget does not own its children, and
  // one that goes away leaves its children as roots of their own trees.
  Widget * parent() const { return parent_; }
  const std::vector<Widget *> & children() const { return children_; }
  // Makes this the last child of `parent`, leaving its current parent.
  void attach(Widget & parent) {
    leaveRootRegistry();
    detach();
    parent_ = &parent;
    if (!plane_) setUiContext(parent.uiContext());
    parent.children_.push_back(this);
    root().epoch_++;
    registerSubtree(*this);
    parent.semanticsChanged(SemanticChange::Children);
  }
  void detach() {
    if (!parent_) return;
    Widget & old_root = root();
    auto * old_parent = parent_;
    auto & siblings = parent_->children_;
    siblings.erase(std::remove(siblings.begin(), siblings.end(), this), siblings.end());
    parent_ = nullptr;
    old_root.epoch_++;
    epoch_++;
    registerSubtree(*this);
    old_parent->semanticsChanged(SemanticChange::Children);
  }
  Widget & root() {
    Widget * widget = this;
    while (widget->parent_) widget = widget->parent_;
    return *widget;
  }

  // The modal dialog that has the input, kept on the root of the tree
  // (ModalDialog::showModal() sets and clears it). Null when there is none.
  ModalDialog * activeModal() { return root().modal_; }
  void setActiveModal(ModalDialog * dialog);
  // Makes this widget and those in it a part of a dialog (null: of none): it can be acted on while that dialog has the
  // input, as other widgets can while no dialog has. Only compared, never followed.
  void setDialog(const ModalDialog * dialog) { dialog_ = dialog; }

  // --- Posted events (see EventTypes.h). An event is any struct.

  // Installs a handler for events of type E; it stays until the Connection
  // is destroyed or disconnected (or this widget goes). A bubble handler
  // also runs for a root post; `phase` only matters to a targeted one.
  template <class E>
  [[nodiscard]] Connection on(std::function<Handled(const E &, EventContext &)> fn, Phase phase = Phase::bubble) {
    return detail::ConnectionAccess::make(table_, install<E>(std::move(fn), phase));
  }

  // A handler for this widget's own events that lives as long as the widget: no Connection to keep, since the
  // widget's table is killed with it. Not for a handler installed on another widget (that one needs on()'s Connection).
  template <class E>
  void handle(std::function<Handled(const E &, EventContext &)> fn, Phase phase = Phase::bubble) {
    install<E>(std::move(fn), phase);
  }

  // Targeted: capture handlers from the root down to this widget (each may
  // intercept by returning Handled::yes), then bubble handlers from this
  // widget up to the root, until one returns Handled::yes. Returns whether
  // some handler did.
  template <class E>
  Handled post(const E & event) {
    return dispatchTargeted(typeKey<E>(), &event);
  }

  // Untargeted: every handler for E in the tree, in tree pre-order
  // (ancestors before descendants, siblings in child order, a widget's own
  // in the order they were installed), until one returns Handled::yes.
  // Capture and bubble handlers alike run, with the phase set to bubble.
  template <class E>
  Handled postToRoot(const E & event) {
    return root().dispatchRoot(typeKey<E>(), &event);
  }

  // A notice, not a request: every handler for E in the tree hears it, in the same order as postToRoot(), whatever
  // the others return. For what has happened (the display changed size, the style changed, cells were drawn), where
  // an unrelated handler answering Handled::yes must not keep a later widget from hearing it.
  template <class E>
  void broadcast(const E & event) {
    root().dispatchRoot(typeKey<E>(), &event, true);
  }

  // Only this widget's own handlers, capture and bubble alike, no ancestors:
  // for events that do not travel, such as Enter and Leave.
  template <class E>
  Handled postDirect(const E & event) {
    EventContext ctx;
    ctx.source = this;
    ctx.time = now();
    ctx.phase = Phase::bubble;
    auto table = table_;
    if (!table->widget) return Handled::no;
    Handled handled = table->run(typeKey<E>(), std::nullopt, &event, ctx);
    return handled;
  }

  // Expires when the widget is destroyed: for whoever holds a Widget
  // pointer across a time the widget may go.
  std::weak_ptr<void> life() const { return alive_; }

  // Whether the keyboard focus may rest here (InputDispatcher).
  void setFocusable(bool focusable) {
    if (focusable_ == focusable) return;
    focusable_ = focusable;
    semanticsChanged(SemanticChange::State);
  }
  bool focusable() const { return focusable_; }

  // An inherited interaction state. Disabling a container also disables its
  // descendants for hit routing, keyboard traversal and semantic actions.
  void setEnabled(bool enabled) {
    if (enabled_ == enabled) return;
    enabled_ = enabled;
    semanticsChanged(SemanticChange::State);
    announceEnabled();
  }
  bool enabled() const {
    for (auto * widget = this; widget; widget = widget->parent_) if (!widget->enabled_) return false;
    return true;
  }


  // Emacs-style named-command dispatch: subclasses populate keymap_/
  // commands_ (typically in their constructor) and call dispatchCommand()
  // from their own offerInput() wherever a migrated binding should take
  // effect. executeCommand() is the public entry point used to invoke a
  // command directly by name (e.g. from an command palette).
  bool executeCommand(std::string_view name) { return commands_.execute(std::string(name)); }

  // Requests an application command by name, through the widget tree or the display UI context.
  // Unlike executeCommand(), this does not look in the widget's private registry.
  bool invokeCommand(Command command) {
    if (command.empty()) return false;
    auto alive = life();
    if (post(command) == Handled::yes) return true;
    if (alive.expired()) return false;
    auto context = context_;
    return context && context->invokeCommand(command);
  }

  // Read-only counterpart to executeCommand() - every name in this
  // element's own registry starting with `prefix` (autocomplete support
  // for a command prompt).
  std::vector<std::string> commandNames(std::string_view prefix) const {
    return commands_.matching(std::string(prefix));
  }

  Widget & putstr(int y, int x, const std::string & s, const TextFace & face = {}) {
    if (plane_) plane_->putstr(y, x, s, face);
    return *this;
  }
  // See Plane::putText().
  Widget & putText(int y, int x, int cols, const std::string & text, const TextStyle & style = {}) {
    if (plane_) plane_->putText(y, x, cols, text, style);
    return *this;
  }
  // See Plane::putEmphasisedText().
  Widget & putEmphasisedText(int y, int x, int cols, const std::string & text, const TextStyle & style, const TextEmphasis & emphasis) {
    if (plane_) plane_->putEmphasisedText(y, x, cols, text, style, emphasis);
    return *this;
  }
  Widget & putstr(int y, int x, char c, const TextFace & face = {}) {
    if (plane_) {
      std::string s;
      s += c;
      plane_->putstr(y, x, s, face);
    }
    return *this;
  }
  Widget & move(int y, int x) {
    if (plane_) plane_->move(y, x);
    return *this;
  }
  // Puts the widget at (row, col), row first, in the cells of the plane it was made on. The same as move().
  Widget & place(int row, int col) { return move(row, col); }
  // See Plane::moveToTop()'s own comment - raises this widget's plane
  // above every sibling under the same parent.
  Widget & moveToTop() {
    if (plane_) plane_->moveToTop();
    return *this;
  }
  // The widget's plane height (Plane::setElevation()), in cell widths: a widget on a raised plane is
  // drawn over that plane's own cells only at its height or above.
  Widget & setElevation(float elevation) {
    if (plane_) plane_->setElevation(elevation);
    return *this;
  }
  // See Plane::setElevationArea(): false keeps a raised widget from casting a shadow or lighting an edge of its own, for
  // one that is part of the surface it sits on.
  Widget & setElevationArea(bool area) {
    if (plane_) plane_->setElevationArea(area);
    return *this;
  }
  // The widget's tooltip: shown by the application's tooltip service where the pointer rests over the
  // widget or the widget has the focus. Empty is none.
  Widget & setTooltip(std::string text) {
    setDescription(std::move(text));
    return *this;
  }
  virtual std::string tooltip() const { return description_; }
  void setDescription(std::string text) {
    if (description_ == text) return;
    description_ = std::move(text);
    semanticsChanged(SemanticChange::Properties);
  }
  void setAccessibleName(std::string name) {
    if (accessible_name_ == name) return;
    accessible_name_ = std::move(name);
    semanticsChanged(SemanticChange::Properties);
  }

  // UI thread only. Derived controls project their live model and reuse their
  // ordinary input handlers. The hook is local; no publication/notification yet.
  virtual SemanticInfo semantics() const;
  virtual ActionResult perform(const ActionRequest & request);
  // The parts of a composite control, read from its model when asked (UI thread), and an action on one by its id.
  // Parts are nested (a row's cells are its children). A control with none says so and answers Unsupported.
  virtual std::vector<SemanticPart> semanticParts() const { return {}; }
  virtual ActionResult performPart(const std::string & /*id*/, const ActionRequest & /*request*/) { return ActionResult::Unsupported; }

  // Caps Lock is a key of this widget's: while it, or a widget inside it, has the focus, a press of
  // Caps Lock does not leave the lock on where the display can prevent that.
  Widget & setCapsLockKey(bool key) {
    caps_lock_key_ = key;
    return *this;
  }
  bool capsLockKey() const { return caps_lock_key_; }
  Widget & setName(std::string name) {
    name_ = std::move(name);
    return *this;
  }
  const std::string & name() const { return name_; }
  const std::shared_ptr<UiContext> & uiContext() const { return context_; }
  // The display's UI time (UiClock.h); the real clock for a widget with no context.
  // A widget with no context of its own reads its tree root's.
  std::chrono::steady_clock::time_point uiNow() const {
    if (context_) return context_->now();
    const Widget * top = this;
    while (top->parent_) top = top->parent_;
    return top->context_ ? top->context_->now() : std::chrono::steady_clock::now();
  }
  void setUiContext(std::shared_ptr<UiContext> context) {
    context_ = std::move(context);
    for (Widget * child : children_) if (!child->plane_) child->setUiContext(context_);
  }

  Widget & setVisible(bool visible) {
    if (plane_) plane_->setVisible(visible);
    semantic_visible_ = visible;
    semanticsChanged(SemanticChange::State);
    return *this;
  }
  // Says the application that what this widget shows changed, so a frame is presented: call it after drawing. The
  // widgets of this library do it themselves. Reaches the application only through the widget tree it is attached to.
  void invalidate() { broadcast(Invalidated{}); }
  // Whether the widget is drawn: its plane and the planes above it are visible, and so are those of the widgets above
  // it in the tree. A widget with no plane is never hidden, so a keyboard-only one stays eligible for the focus.
  bool shown() const {
    for (const Widget * widget = this; widget; widget = widget->parent_) {
      if (widget->plane_ ? !widget->plane_->isShown() : !widget->semantic_visible_) return false;
    }
    return true;
  }
  // Whether the focus may rest here and keys go here: focusable and shown.
  bool canFocus() const { return focusable_ && shown() && enabled(); }
  Widget & resize(int rows, int cols) {
    if (plane_) plane_->resize(rows, cols);
    onResize();
    return *this;
  }
  Widget & erase() {
    if (plane_) plane_->erase();
    return *this;
  }
  Widget & fill() {
    if (plane_) {
      auto [rows, cols] = getDim();
      std::string s(static_cast<size_t>(cols), ' ');
      for (auto i = 0; i < rows; i++) plane_->putstr(i, 0, s);
    }
    return *this;
  }
  Widget & setFgColor(int r, int g, int b) { return setFgColor(Color(r, g, b)); }
  Widget & setBgColor(int r, int g, int b) { return setBgColor(Color(r, g, b)); }
  Widget & setFgColor(const Color & color) {
    if (plane_) plane_->setFgColor(color);
    return *this;
  }
  Widget & setBgColor(const Color & color) {
    if (plane_) plane_->setBgColor(color);
    return *this;
  }
  Widget & setFgDefault() {
    if (plane_) plane_->setFgDefault();
    return *this;
  }
  Widget & setBgDefault() {
    if (plane_) plane_->setBgDefault();
    return *this;
  }
  Widget & setUnderline(bool b) {
    if (plane_) plane_->setUnderline(b);
    return *this;
  }
  Widget & setLift(float lift, bool joins_above = false, bool casts_shadow = true) {
    if (plane_) plane_->setLift(lift, joins_above, casts_shadow);
    return *this;
  }

  // Where the widget's plane is in its parent (the screen, in a flat tree).
  std::pair<int, int> getPosition() const {
    if (plane_) return plane_->getPosition();
    else return std::pair(0, 0);
  }
  // A pointer position (screen cells) in this widget's own cells: the one conversion, so no widget subtracts a parent-relative
  // position by hand.
  std::pair<int, int> localCell(int screen_row, int screen_col) const {
    const auto [row, col] = screenPosition();
    return {screen_row - row, screen_col - col};
  }
  // Whether the pointer was on this widget when it was let go or moved, for a control that took the press.
  template <class E> bool pointerOver(const E & event) const {
    if (event.over) return *event.over;
    const auto [row, col] = localCell(event.row, event.col);
    const auto [rows, cols] = getDim();
    return row >= 0 && row < rows && col >= 0 && col < cols;
  }
  // The screen cell its text cursor is on while what is typed goes into it, none while it takes no text. The
  // application asks the focused widget each frame (CursorRequest::takes_text): a widget that edits text says it here
  // and has nothing to clear when it loses the focus, is hidden or goes.
  virtual std::optional<std::pair<int, int>> textCursor() const { return std::nullopt; }
  // Whether it holds text an input method is composing. A widget that takes Composition says so here: once it does not,
  // or the input has gone elsewhere, the application has the input method give the text up.
  virtual bool composing() const { return false; }
  // Where it is on the screen, which is what a pointer position is in: turn one into the widget's own cells
  // with this, never with getPosition().
  std::pair<int, int> screenPosition() const {
    if (plane_) return plane_->screenPosition();
    else return std::pair(0, 0);
  }
  // Puts `child`, a plane made from this widget's plane, at (row, col) in the widget's own cells.
  void placeChild(Plane & child, int row, int col) const {
    if (plane_) plane_->placeChild(child, row, col);
  }
  // Puts the widget at (row, col) in the cells of `parent`, the plane it was made on. move() is that only where
  // `parent` is the screen's own size at the origin.
  Widget & placeIn(const Plane & parent, int row, int col) {
    if (plane_) parent.placeChild(*plane_, row, col);
    return *this;
  }
  
  std::pair<int, int> getDim() const {
    if (plane_) return plane_->getDim();
    else return std::pair(0, 0);
  }
  
protected:
  SemanticInfo semanticInfo(Role role, std::string default_name = {}) const;
  bool semanticActionAvailable() const;
  virtual void semanticsChanged(SemanticChange) {}
  void setPlane(std::unique_ptr<Plane> plane) {
    if (plane_) plane_->setOwnerTag(0);
    plane_ = std::move(plane);
    if (plane_) {
      setUiContext(plane_->uiContext());
      plane_->setOwnerTag(owner_registration_.tag);
    }
  }
  Plane & getPlane() { return *plane_; }
  const Plane & getPlane() const { return *plane_; }
  bool hasPlane() const { return plane_ != nullptr; }

  // Called after every resize() (including the initial construction-time
  // resize/move calls), so subclasses that cache geometry-
  // dependent state (e.g. an image sized to the plane) can invalidate it.
  // `resize()` is not virtual (it's called through base-typed handles), so
  // this hook exists to still reach subclass-specific behavior on resize.
  virtual void onResize() { }
  // This widget, or one around it, was enabled or disabled: a widget that looks different when disabled draws again.
  virtual void enabledChanged() { }

public:
  // How `command` is bound in this widget's keymap on the display's profile
  // ("C-x C-s", "Ctrl+S"), the simplest of its bindings; "" if it has none.
  std::string bindingFor(const std::string & command) const { return keymap_.bindingFor(command, keymapProfile()); }

  // Whether this widget wants a bare Escape keypress delivered right away
  // (e.g. to close a popup), rather than only once the next key shows
  // whether it was the start of an Alt shortcut.
  virtual bool wantsBareEscape() const { return false; }
  // The Escape this widget was given at once turned out to be the prefix of a Meta key,
  // which follows next: undo what the Escape did.
  virtual void bareEscapeBecameMeta() { }
  // The Escape this widget was given at once stood alone: nothing followed within the deadline, or the next key was
  // no Meta key. What waited for that (a message the "ESC-" echo would have covered) can be said now.
  virtual void bareEscapeStood() { }

protected:

  bool dispatchCommand(const Input & input) {
    // RELEASE now reaches offerInput() (see Input::Kind's own doc
    // comment) - no keymap-bound command is meant to fire on key-up, so
    // ignore it here rather than have every widget's keymap guard against
    // it individually. REPEAT is untouched (still actionable, same as
    // before) - e.g. holding a transpose/kill-region binding should keep
    // repeating, unlike a widget's own raw note-entry keys, which
    // suppress repeat themselves.
    if (input.getKind() == Input::Kind::RELEASE) return false;
    return dispatchCommand(input.getId(), Modifiers{ input.hasShift(), input.hasCtrl(), input.hasAlt(), input.hasMeta() });
  }

  // The same for a key that went down (KeyDown::key and ::mods).
  bool dispatchCommand(int key, const Modifiers & mods) {
    // Alone it is no keystroke: the Shift of a sequence's second key leaves the prefix pending.
    if (isModifierKey(key)) return false;
    auto stroke = KeyStroke::pack(key, mods);

    // Two-key Emacs-style prefix sequences (C-x C-s, C-x C-c, ...) - a
    // pending prefix always consumes the very next keystroke one way or
    // another, matching Emacs's own "C-x <undefined-key>" behavior of
    // aborting the sequence rather than letting the second key fall
    // through to whatever it would otherwise have done (e.g. self-insert
    // in a text field) - a half-typed prefix should never silently do
    // something else instead.
    auto profile = keymapProfile();
    if (pending_prefix_) {
      auto prefix = *pending_prefix_;
      pending_prefix_.reset();
      if (auto command = keymap_.lookupPrefixed(prefix, stroke, profile)) return commands_.execute(*command);
      return true;
    }
    if (keymap_.isPrefix(stroke, profile)) {
      pending_prefix_ = stroke;
      return true;
    }

    if (auto command = keymap_.lookup(stroke, profile)) return commands_.execute(*command);
    return false;
  }

  // The profile the display uses; bindings are looked up in it.
  KeymapProfile keymapProfile() const { return context_ ? context_->keymapProfile() : KeymapProfile::TERMINAL; }

  // Call after populating keymap_/commands_ in a subclass constructor to
  // catch a typo'd command name immediately instead of as a silently dead
  // keybinding.
  void assertCommandBindingsValid() const { assert(keymap_.allBoundIn(commands_)); }

  Keymap keymap_;
  CommandRegistry commands_;

  // Set by dispatchCommand() when the previous keystroke was a bound
  // prefix shortcut (e.g. C-x) - unset (no pending sequence) the rest of the
  // time. Per-instance, not shared - each widget that adopts prefix
  // bindings tracks its own in-progress sequence independently.
  std::optional<uint64_t> pending_prefix_;

  // Lets a widget with planes of its own draw on each through the ordinary
  // drawing helpers: exchanges the plane the helpers draw on with `other`. The plane swapped in becomes this widget's
  // (a hit area for it) unless `owned` is false, for a plane that must not take the pointer events over what lies under it.
  void swapPlane(std::unique_ptr<Plane> & other, bool owned = true) {
    plane_.swap(other);
    if (plane_ && owned) plane_->setOwnerTag(owner_registration_.tag);
  }

private:
  // The widgets of a tree that have a handler for each event type, kept on
  // the root so a root post visits the handlers, not the tree. Entries are
  // added when a handler is installed or a subtree is attached, and dropped
  // when found stale (the widget gone, moved to another tree, or with no
  // handler of that type left); each list is put in tree order only when the
  // tree changed since it last was.
  void announceEnabled() {
    enabledChanged();
    for (Widget * child : children_) child->announceEnabled();
  }

  struct Registry {
    struct Entry {
      std::vector<std::shared_ptr<detail::HandlerTable>> tables;
      uint64_t sorted_epoch = ~uint64_t(0);
    };
    std::unordered_map<TypeKey, Entry> by_type;
    std::unordered_map<const detail::HandlerTable *, size_t> order;
    uint64_t order_epoch = ~uint64_t(0);

    void add(TypeKey type, const std::shared_ptr<detail::HandlerTable> & table) {
      auto & entry = by_type[type];
      if (std::find(entry.tables.begin(), entry.tables.end(), table) != entry.tables.end()) return;
      entry.tables.push_back(table);
      entry.sorted_epoch = ~uint64_t(0);
    }
  };

  Registry & registry() {
    if (!registry_) registry_ = std::make_unique<Registry>();
    return *registry_;
  }

  static void collectInterest(Widget & widget, Registry & registry) {
    for (TypeKey type : widget.table_->types()) registry.add(type, widget.table_);
    for (Widget * child : widget.children_) collectInterest(*child, registry);
  }
  // After a subtree moved: its handlers are the new root's to visit.
  static void registerSubtree(Widget & widget) { collectInterest(widget, widget.root().registry()); }

  static void number(Widget & widget, size_t & next, std::unordered_map<const detail::HandlerTable *, size_t> & out) {
    out[widget.table_.get()] = next++;
    for (Widget * child : widget.children_) number(*child, next, out);
  }

  // The handler tables of this root's tree for `type`, in tree order.
  std::vector<std::shared_ptr<detail::HandlerTable>> handlersInOrder(TypeKey type) {
    Registry & reg = registry();
    auto found = reg.by_type.find(type);
    if (found == reg.by_type.end()) return {};
    auto & entry = found->second;
    entry.tables.erase(std::remove_if(entry.tables.begin(), entry.tables.end(),
                                      [&](const std::shared_ptr<detail::HandlerTable> & table) {
                                        return !table->widget || &table->widget->root() != this || !table->has(type);
                                      }),
                       entry.tables.end());
    if (entry.sorted_epoch != epoch_) {
      if (reg.order_epoch != epoch_) {
        reg.order.clear();
        size_t next = 0;
        number(*this, next, reg.order);
        reg.order_epoch = epoch_;
      }
      std::sort(entry.tables.begin(), entry.tables.end(), [&](const std::shared_ptr<detail::HandlerTable> & a, const std::shared_ptr<detail::HandlerTable> & b) {
        return reg.order.at(a.get()) < reg.order.at(b.get());
      });
      entry.sorted_epoch = epoch_;
    }
    return entry.tables;
  }

  double now() { return std::chrono::duration<double>(uiNow().time_since_epoch()).count(); }

  Handled dispatchTargeted(TypeKey type, const void * event) {
    // Snapshots, so a handler may add or remove handlers and widgets.
    std::vector<std::shared_ptr<detail::HandlerTable>> path;
    for (Widget * widget = this; widget; widget = widget->parent_) path.push_back(widget->table_);
    EventContext ctx;
    ctx.source = this;
    ctx.time = now();
    ctx.phase = Phase::capture;
    for (auto table = path.rbegin(); table != path.rend(); ++table) {
      if ((*table)->widget && (*table)->run(type, Phase::capture, event, ctx) == Handled::yes) {
        ctx.accepted = true;
        return Handled::yes;
      }
    }
    ctx.phase = Phase::bubble;
    for (auto & table : path) {
      if (table->widget && table->run(type, Phase::bubble, event, ctx) == Handled::yes) {
        ctx.accepted = true;
        return Handled::yes;
      }
    }
    return Handled::no;
  }

  Handled dispatchRoot(TypeKey type, const void * event, bool to_all = false) {
    auto tables = handlersInOrder(type);
    EventContext ctx;
    ctx.time = now();
    for (auto & table : tables) {
      if (table->widget && table->run(type, std::nullopt, event, ctx) == Handled::yes && !to_all) {
        ctx.accepted = true;
        return Handled::yes;
      }
    }
    return Handled::no;
  }

  // Only UI input routing resolves the number. A registration also unwinds
  // if a widget constructor throws, before any stale frame can name it.
  friend class InputDispatcher;
  struct OwnerRegistration {
    explicit OwnerRegistration(Widget & widget);
    ~OwnerRegistration() { reset(); }
    void reset();
    uint64_t tag = 0;
  };
  static Widget * resolveOwnerTag(uint64_t tag);
  void leaveRootRegistry();
  OwnerRegistration owner_registration_{*this};
  std::shared_ptr<UiContext> context_;
  std::string name_, accessible_name_, description_;
  bool semantic_visible_ = true, enabled_ = true;
  InputDispatcher * dispatcher_ = nullptr;  // enrolled logical roots only
  bool caps_lock_key_ = false;
  std::unique_ptr<Plane> plane_;
  std::shared_ptr<void> alive_ = std::make_shared<int>(0);
  bool focusable_ = false;
  template <class E>
  uint64_t install(std::function<Handled(const E &, EventContext &)> fn, Phase phase) {
    uint64_t id = table_->add(typeKey<E>(), phase, [fn = std::move(fn)](const void * event, EventContext & ctx) {
      return fn(*static_cast<const E *>(event), ctx);
    });
    root().registry().add(typeKey<E>(), table_);
    return id;
  }
  std::shared_ptr<detail::HandlerTable> table_ = std::make_shared<detail::HandlerTable>();
  Widget * parent_ = nullptr;
  std::vector<Widget *> children_;
  // On a root: bumped whenever its tree changes shape.
  uint64_t epoch_ = 0;
  ModalDialog * modal_ = nullptr;
  const ModalDialog * dialog_ = nullptr;
  std::unique_ptr<Registry> registry_;
};

}  // namespace cellui
