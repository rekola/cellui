#pragma once

#include <cellui/DragDrop.h>
#include <cellui/Input.h>
#include <cellui/InputEvents.h>
#include <cellui/PlaneInfo.h>
#include <cellui/Widget.h>

#include <algorithm>
#include <cmath>
#include <memory>
#include <optional>
#include <vector>

namespace cellui {

// Turns a display's input into events on its registered widget trees.
//
// - Keys go to the focused widget (the root when none is), as targeted
//   posts: capture from the root down, bubble back up.
// - A pointer event goes to the topmost widget under it, found in the hit
//   areas of the last frame (SurfacePlane::takeHitAreas(), handed over with
//   setHitAreas()). The press that starts a gesture grabs the pointer: the
//   moves and the release go to the widget it hit until the last button is
//   up, wherever the pointer is.
// - Enter and Leave follow the widget under the pointer (or the grabbing
//   one); a press moves the focus to the nearest focusable widget it is on.
//
// Widgets may be destroyed at any time, in a handler included; the
// dispatcher keeps only pointers it can tell are alive. Roots unregister on destruction.
class InputDispatcher {
 public:
  explicit InputDispatcher(Widget & root) { registerRoot(root); }
  ~InputDispatcher() {
    for (auto & scope : roots_) scope.root->dispatcher_ = nullptr;
  }
  InputDispatcher(const InputDispatcher &) = delete;
  InputDispatcher & operator=(const InputDispatcher &) = delete;

  // One registry per display. No implicit keyboard binding for cycling scopes.
  bool registerRoot(Widget & root) {
    if (root.parent() || root.dispatcher_) return false;
    root.dispatcher_ = this;
    roots_.push_back(Scope{&root, {}, false,
      root.on<StartDrag>([this](const StartDrag & e, EventContext &) {
        return startDrag(e) ? Handled::yes : Handled::no;
      }), {}});
    if (!root_) root_ = &root;
    modalChanged(root);
    return true;
  }
  void unregisterRoot(Widget & root) {
    if (root.dispatcher_ != this) return;
    root.dispatcher_ = nullptr;
    std::erase_if(modals_, [&](const Modal & modal) { return modal.root == &root; });
    std::erase_if(roots_, [&](const Scope & scope) { return scope.root == &root; });
    if (root_ == &root) {
      root_ = nullptr;
      focus_.set(nullptr);
      if (auto * modal = modalRoot()) activateRoot(*modal);
      else if (!roots_.empty()) activateRoot(*roots_.front().root);
    }
  }
  // An existing synchronous dialog captures input at its logical root, even
  // if another root was active when the modal opened.
  ModalDialog * activeModal() const { return modals_.empty() ? nullptr : modals_.back().dialog; }
  // Whether `dialog` is up, on top or under another.
  bool modalOpen(const ModalDialog * dialog) const {
    return std::any_of(modals_.begin(), modals_.end(), [&](const Modal & modal) { return modal.dialog == dialog; });
  }
  void modalChanged(Widget & root) {
    auto * dialog = root.activeModal();
    // Closing a nested dialog restores the earlier entry, without raising
    // it above intervening dialogs of other trees.
    auto previous = std::find_if(modals_.begin(), modals_.end(), [&](const Modal & modal) {
      return modal.root == &root && modal.dialog == dialog;
    });
    if (previous != modals_.end()) {
      modals_.erase(std::remove_if(std::next(previous), modals_.end(), [&](const Modal & modal) {
        return modal.root == &root;
      }), modals_.end());
    } else if (dialog) modals_.push_back({&root, dialog});
    else std::erase_if(modals_, [&](const Modal & modal) { return modal.root == &root; });
  }
  bool activateRoot(Widget & root) {
    if (!scopeFor(&root) || (modalRoot() && (modalRoot() != &root || (root_ && root_ != &root)))) return false;
    if (root_ == &root) return true;
    const Ref old = focus_;
    if (auto * previous = scopeFor(root_)) {
      previous->remembered = focus_;
      previous->needs_focusable = focus_needs_focusable_;
    }
    auto * next = scopeFor(&root);
    root_ = &root;
    focus_ = next->remembered;
    focus_needs_focusable_ = next->needs_focusable;
    if (auto * widget = focus_.get(); !inTree(widget) || &widget->root() != root_ ||
        !widget->shown() || !widget->enabled() || (focus_needs_focusable_ && !widget->focusable())) focus_.set(nullptr);
    notifyFocus(old, focus_);
    return true;
  }

  template <class E> void broadcast(const E & event) {
    std::vector<Ref> roots;
    for (auto & scope : roots_) { Ref ref; ref.set(scope.root); roots.push_back(ref); }
    for (const Ref & ref : roots) if (auto * root = ref.get(); scopeFor(root)) root->broadcast(event);
  }

  // Whether StartDrag begins a session (DisplayInfo::drag_drop); turning it
  // off ends the one running.
  void setDragDropEnabled(bool enabled) {
    drag_enabled_ = enabled;
    if (!enabled) endDrag(false, nullptr);
  }
  bool dragging() const { return drag_.has_value(); }

  void setHitAreas(std::vector<HitArea> areas) { areas_ = std::make_shared<const std::vector<HitArea>>(std::move(areas)); }
  // Those of a frame, shared; null: nothing is hit.
  void setHitAreas(std::shared_ptr<const std::vector<HitArea>> areas) { areas_ = std::move(areas); }

  // The topmost eligible widget of any registered tree at a cell.
  Widget * hitTest(int row, int col) const {
    if (!areas_) return nullptr;
    for (auto area = areas_->rbegin(); area != areas_->rend(); ++area) {
      if (row < area->row || row >= area->row + area->rows || col < area->col || col >= area->col + area->cols) continue;
      Widget * widget = Widget::resolveOwnerTag(area->tag);
      if (!inTree(widget) || !widget->shown() || !widget->enabled() || (modalRoot() && &widget->root() != modalRoot())) continue;
      return widget;
    }
    return nullptr;
  }

  // --- Focus

  Widget * focused() const {
    Widget * widget = focus_.get();
    return inTree(widget) && &widget->root() == root_ && widget->shown() && widget->enabled() && (!modalRoot() || modalRoot() == root_) ? widget : nullptr;
  }

  // Moves the focus (null clears it): FocusOut to the old widget, FocusIn to
  // the new. A registered tree can be activated; an unregistered one is ignored.
  void setFocus(Widget * widget) {
    Ref requested;
    requested.set(widget);
    if (widget && (!inTree(widget) || !widget->enabled() || !activateRoot(widget->root()))) return;
    if (widget) {
      widget = requested.get();
      if (!inTree(widget) || &widget->root() != root_) return;
    }
    const Ref old = focus_;
    if (old.get() == widget) return;
    focus_.set(widget);
    focus_needs_focusable_ = widget && widget->focusable();
    notifyFocus(old, focus_);
  }

  // The next or previous focusable widget in tree order, wrapping round.
  // False when there is none to move to.
  bool focusNext() { return moveFocus(1); }
  bool focusPrev() { return moveFocus(-1); }

  // --- Events

  Handled keyDown(const KeyDown & event) {
    if (drag_ && event.key == Key::Escape) {
      endDrag(false, nullptr);
      return Handled::yes;
    }
    return route(eligibleFocus(), event);
  }
  Handled paste(const Paste & event) { return route(eligibleFocus(), event); }
  Handled composition(const Composition & event) { return route(eligibleFocus(), event); }
  Handled keyUp(const KeyUp & event) { return route(eligibleFocus(), event); }

  Handled mouseDown(const MouseDown & event) {
    if (drag_ || after_drag_) {
      pressed_ |= bit(event.button);
      return Handled::yes;
    }
    Ref hit;
    hit.set(hitTest(event.row, event.col));
    if (pressed_ == 0) {
      grab_ = hit;
      if (auto * widget = hit.get(); widget && !modalRoot()) activateRoot(widget->root());
    }
    pressed_ |= bit(event.button);
    Ref to = grab_.get() ? grab_ : hit;
    updateHover(to.get(), event.row, event.col);
    if (!modalRoot() && hit.get() == to.get()) focusOn(to.get());
    return route(to.get(), event);
  }

  Handled mouseMove(const MouseMove & event) {
    if (drag_) return dragMove(event);
    if (after_drag_) return Handled::yes;
    Ref hit;
    hit.set(hitTest(event.row, event.col));
    Ref to = grab_.get() ? grab_ : hit;
    updateHover(to.get(), event.row, event.col);
    Handled handled = route(to.get(), aimed(event, hit, to));
    // The move that started a session is its first one.
    if (drag_) return dragMove(event);
    return handled;
  }

  Handled mouseUp(const MouseUp & event) {
    if (drag_ || after_drag_) {
      // The release ends the session (a drop); the press and the buttons
      // still held after it belong to no widget.
      bool left = event.button == 1 && drag_;
      pressed_ &= ~bit(event.button);
      if (left) endDrag(true, &event);
      if (pressed_ == 0) {
        after_drag_ = false;
        grab_.set(nullptr);
        updateHover(hitTest(event.row, event.col), event.row, event.col);
      }
      return Handled::yes;
    }
    Ref hit;
    hit.set(hitTest(event.row, event.col));
    Ref to = grab_.get() ? grab_ : hit;
    pressed_ &= ~bit(event.button);
    if (pressed_ == 0) grab_.set(nullptr);
    Handled handled = route(to.get(), aimed(event, hit, to));
    if (pressed_ == 0) updateHover(hit.get(), event.row, event.col);
    return handled;
  }

  Handled wheel(const Wheel & event) { return route(hitTest(event.row, event.col), event); }

  // The pointer left the display: clear hover and the current drop target,
  // but keep the grab and any drag session until the gesture ends.
  void pointerLeft() {
    updateHover(nullptr, 0, 0);
    if (!drag_) return;
    Ref over = drag_->over;
    drag_->over.set(nullptr);
    drag_->accepted = false;
    if (Widget * widget = over.get()) widget->postDirect(DragLeave{});
  }

  Handled resize(const Resize & event) {
    broadcast(event);
    return Handled::no;
  }

  // The held buttons, bit n-1 for button n.
  unsigned pressedButtons() const { return pressed_; }

  // Translates a cellui::Input (the terminal's and the window's form: Key::
  // ids for the pointer, positions in cells) and dispatches it.
  Handled offer(const Input & input) {
    int id = input.getId();
    Modifiers mods{ input.hasShift(), input.hasCtrl(), input.hasAlt(), input.hasMeta() };
    int row = input.getY(), col = input.getX();
    float x = input.getFx(), y = input.getFy();
    auto kind = input.getKind();
    if (id == Key::Motion) return mouseMove(MouseMove{ x, y, row, col, pressed_, mods });
    if (id >= Key::Button1 && id <= Key::Button11) {
      int button = id - Key::Button1 + 1;
      if (button <= 3) {
        if (kind == Input::Kind::RELEASE) return mouseUp(MouseUp{ x, y, row, col, button, mods });
        return mouseDown(MouseDown{ x, y, row, col, button, mods });
      }
      if (button <= 7 && kind != Input::Kind::RELEASE) {
        // Wheel: 4 up, 5 down, 6 left, 7 right.
        Wheel wheel{ x, y, row, col, button == 7 ? 1 : button == 6 ? -1 : 0, button == 4 ? 1 : button == 5 ? -1 : 0, mods, input.getTimestamp() };
        return this->wheel(wheel);
      }
      return Handled::no;
    }
    if (id == Key::Resize) return Handled::no;
    if (kind == Input::Kind::RELEASE) return keyUp(KeyUp{ id, mods, input.getBaseId() });
    return keyDown(keyDownFor(input));
  }

  // The KeyDown a key press or repeat becomes, for a widget that is handed an
  // Input directly.
  static KeyDown keyDownFor(const Input & input) {
    Modifiers mods{ input.hasShift(), input.hasCtrl(), input.hasAlt(), input.hasMeta() };
    KeyDown down{ input.getId(), mods, "", input.getKind() == Input::Kind::REPEAT,
                  input.getKind() != Input::Kind::UNKNOWN, input.getTimestamp(), input.getBaseId() };
    int ch = input.getTrueCaseId();
    if (!mods.ctrl && !mods.alt && !mods.meta && ch >= 0x20 && ch != 0x7f && ch < Key::First) appendUtf8(down.text, ch);
    return down;
  }

 private:
  // A widget pointer that knows when the widget is gone.
  struct Ref {
    Widget * widget = nullptr;
    std::weak_ptr<void> life;
    Widget * get() const { return widget && !life.expired() ? widget : nullptr; }
    void set(Widget * w) {
      widget = w;
      if (w) life = w->life();
      else life.reset();
    }
  };

  static unsigned bit(int button) { return button >= 1 && button <= 32 ? 1u << (button - 1) : 0u; }

  struct Scope {
    Widget * root;
    Ref remembered;
    bool needs_focusable;
    Connection start_drag;
    std::vector<Connection> host_handlers;
  };
  Scope * scopeFor(Widget * root) {
    for (auto & scope : roots_) if (scope.root == root) return &scope;
    return nullptr;
  }
  bool inTree(Widget * widget) const {
    return widget && std::any_of(roots_.begin(), roots_.end(), [&](const Scope & scope) { return &widget->root() == scope.root; });
  }
  struct Modal { Widget * root; ModalDialog * dialog; };
  Widget * modalRoot() const { return modals_.empty() ? nullptr : modals_.back().root; }
  friend class Application;
  void setRootHandlers(Widget & root, std::vector<Connection> handlers) {
    if (auto * scope = scopeFor(&root)) scope->host_handlers = std::move(handlers);
  }
  // The event with whether what was hit is what it goes to, or in it.
  template <class E> static E aimed(E event, const Ref & hit, const Ref & to) {
    const Widget * target = to.get();
    const Widget * at = hit.get();
    while (at && at != target) at = at->parent();
    event.over = target && at;
    return event;
  }

  template <class E> Handled route(Widget * widget, const E & event) {
    Widget * modal = modalRoot();
    Widget * to = inTree(widget) && (!modal || &widget->root() == modal) ? widget : (modal ? modal : root_);
    return to && (modal || to->enabled() || widget == to) ? to->post(event) : Handled::no;
  }

  void notifyFocus(Ref old, Ref next) {
    if (old.get() == next.get()) return;
    if (Widget * widget = old.get()) {
      widget->semanticsChanged(SemanticChange::Focus);
      if (auto * alive = old.get()) alive->postDirect(FocusOut{});
    }
    if (Widget * widget = next.get(); widget && focus_.get() == widget) {
      widget->semanticsChanged(SemanticChange::Focus);
      if (auto * alive = next.get()) alive->postDirect(FocusIn{});
    }
  }

  static void appendUtf8(std::string & out, int cp) {
    if (cp < 0x80) out += static_cast<char>(cp);
    else if (cp < 0x800) {
      out += static_cast<char>(0xC0 | (cp >> 6));
      out += static_cast<char>(0x80 | (cp & 0x3F));
    } else if (cp < 0x10000) {
      out += static_cast<char>(0xE0 | (cp >> 12));
      out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
      out += static_cast<char>(0x80 | (cp & 0x3F));
    } else {
      out += static_cast<char>(0xF0 | (cp >> 18));
      out += static_cast<char>(0x80 | ((cp >> 12) & 0x3F));
      out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
      out += static_cast<char>(0x80 | (cp & 0x3F));
    }
  }

  // A press focuses the nearest focusable widget from the target up.
  void focusOn(Widget * widget) {
    for (; widget; widget = widget->parent()) {
      if (widget->canFocus()) {
        setFocus(widget);
        return;
      }
    }
  }

  std::vector<Widget *> focusOrder() const {
    std::vector<Widget *> out;
    auto walk = [&](auto & self, Widget * widget) -> void {
      if (widget->canFocus()) out.push_back(widget);
      for (Widget * child : widget->children()) self(self, child);
    };
    if (root_) walk(walk, root_);
    return out;
  }

  // The focused widget, or none once it has been hidden or made unfocusable: the focus is then cleared (FocusOut to it)
  // and the keys go to the root, as they do with nothing focused.
  Widget * eligibleFocus() {
    Widget * widget = focus_.get();
    if (modalRoot() && modalRoot() != root_) return nullptr;
    if (widget && (!inTree(widget) || &widget->root() != root_ || !widget->shown() || !widget->enabled() || (focus_needs_focusable_ && !widget->focusable()))) {
      setFocus(nullptr);
      return nullptr;
    }
    return widget;
  }

  bool moveFocus(int step) {
    if (modalRoot()) return false;
    eligibleFocus();
    std::vector<Widget *> order = focusOrder();
    if (order.empty()) return false;
    auto at = std::find(order.begin(), order.end(), focus_.get());
    size_t n = order.size();
    size_t next;
    if (at == order.end()) next = step > 0 ? 0 : n - 1;
    else next = (static_cast<size_t>(at - order.begin()) + (step > 0 ? 1 : n - 1)) % n;
    if (order[next] == focus_.get()) return false;
    setFocus(order[next]);
    return true;
  }

  // The widgets from the root down to `widget`.
  std::vector<Widget *> pathTo(Widget * widget) const {
    std::vector<Widget *> path;
    for (; widget; widget = widget->parent()) path.push_back(widget);
    std::reverse(path.begin(), path.end());
    return path;
  }

  // Leave for what the pointer was over and no longer is (deepest first),
  // Enter for what it is over now (outermost first). The tree may change in
  // a handler, so each widget is looked at again just before it is posted to.
  void updateHover(Widget * over, int row, int col) {
    std::vector<Ref> next;
    for (Widget * widget : pathTo(over && inTree(over) ? over : nullptr)) {
      Ref ref;
      ref.set(widget);
      next.push_back(ref);
    }
    std::vector<Ref> old = std::move(hover_);
    hover_ = next;
    size_t common = 0;
    while (common < old.size() && common < next.size() && old[common].get() && old[common].get() == next[common].get()) common++;
    for (size_t i = old.size(); i-- > common;) {
      if (Widget * widget = old[i].get()) widget->postDirect(Leave{ row, col });
    }
    for (size_t i = common; i < next.size(); i++) {
      if (Widget * widget = next[i].get()) widget->postDirect(Enter{ row, col });
    }
  }

  // --- Drag and drop

  struct Drag {
    Ref source, over;
    DragPayload payload;
    bool accepted = false;
  };

  bool startDrag(const StartDrag & e) {
    if (!drag_enabled_ || drag_ || !(pressed_ & 1) || !e.source || !inTree(e.source)) return false;
    drag_ = Drag{};
    drag_->source.set(e.source);
    drag_->payload = e.payload;
    // The widgets under the pointer are no longer hovered; the source has the pointer.
    updateHover(nullptr, 0, 0);
    return true;
  }

  Handled dragMove(const MouseMove & e) {
    Widget * source = drag_->source.get();
    if (!source) {
      endDrag(false, nullptr);
      return Handled::yes;
    }
    Widget * hit = hitTest(e.row, e.col);
    Widget * old = drag_->over.get();
    if (old && old != hit) old->postDirect(DragLeave{});
    drag_->over.set(hit);
    drag_->accepted = hit && route(hit, DragOver{ drag_->payload, e.x, e.y, e.row, e.col, e.mods }) == Handled::yes;
    if (Widget * s = drag_->source.get()) s->postDirect(DragMove{ e.x, e.y, e.row, e.col, e.mods, drag_->accepted });
    return Handled::yes;
  }

  // Ends the session: a drop to the widget that accepted, if `up` says the
  // button went up over it, else a cancel. The source hears DragEnd either way.
  void endDrag(bool drop, const MouseUp * up) {
    if (!drag_) return;
    Drag d = std::move(*drag_);
    drag_.reset();
    after_drag_ = pressed_ != 0;
    Widget * over = d.over.get();
    bool dropped = false;
    if (drop && up && over && d.accepted) {
      dropped = route(over, Drop{ d.payload, up->x, up->y, up->row, up->col, up->mods }) == Handled::yes;
    }
    if (Widget * w = d.over.get()) w->postDirect(DragLeave{});
    if (Widget * s = d.source.get()) s->postDirect(DragEnd{ dropped });
  }

  Widget * root_ = nullptr;
  std::vector<Scope> roots_;
  std::vector<Modal> modals_;
  bool drag_enabled_ = false;
  std::optional<Drag> drag_;
  // After a cancel the button may still be held: its moves and release belong to nobody.
  bool after_drag_ = false;
  std::shared_ptr<const std::vector<HitArea>> areas_;
  Ref focus_;
  bool focus_needs_focusable_ = false;
  Ref grab_;
  unsigned pressed_ = 0;
  std::vector<Ref> hover_;
};

}  // namespace cellui
