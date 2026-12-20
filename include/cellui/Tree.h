#pragma once

#include <cellui/InputEvents.h>
#include <cellui/Signal.h>
#include <cellui/StyleProvider.h>
#include <cellui/TreeView.h>
#include <cellui/Widget.h>

#include <set>
#include <string>
#include <vector>

namespace cellui {

// A tree control: a TreeView as a focusable widget. It takes the keys (arrows, PageUp/PageDown, Enter), the wheel and
// the pointer itself, draws on its own size, eases with the frame (FrameStarted) and draws again when the focus or the
// styles change. A press on a row is shown pressed while the button is held, and the release over the same row puts
// the cursor there and opens or closes a heading. `activated` is Enter on a row with no children, with its shown index.
// The rows, what starts closed and the cursor are the TreeView's, reached through the same names.
class Tree : public Widget {
 public:
  explicit Tree(Plane & parent) : Widget(parent), view_(getPlane()) { init(); }
  // In a container widget: drawn and heard through it (Widget(ChildOf)).
  explicit Tree(ChildOf parent) : Widget(parent), view_(getPlane()) { init(); }

  bool setRows(std::vector<TreeRow> rows) {
    const bool changed = view_.setRows(std::move(rows));
    if (changed) render();
    return changed;
  }
  void setClosedByDefault(std::set<std::string> paths) {
    view_.setClosedByDefault(std::move(paths));
    render();
  }
  int count() const { return view_.count(); }
  const TreeRow & row(int index) const { return view_.row(index); }
  int cursor() const { return view_.cursor(); }
  void setCursor(int index) {
    view_.setCursor(index);
    render();
  }
  // The underlying view, for what the widget does not forward (paths, sourceIndex(), toggle()). Call render() after
  // changing it.
  TreeView & view() { return view_; }
  const TreeView & view() const { return view_; }

  // Enter on a row with no children: its shown index.
  Signal<int> activated;

  // For an owner that holds the focus itself (setFocusable(false)): the keys and the wheel it passes on, and whether
  // the tree is drawn as focused. The pointer stays the tree's. They are what the widget's own handlers call.
  bool keyDown(const KeyDown & e) {
    const bool used = view_.keyDown(e);
    if (used) render();
    return used;
  }
  bool wheel(const Wheel & e) {
    const bool used = view_.wheel(e);
    if (used) render();
    return used;
  }
  void setFocused(bool on) {
    if (focused_ == on) return;
    focused_ = on;
    render();
  }

  void render() {
    if (!hasPlane() || getDim().first <= 0 || getDim().second <= 0) return;
    view_.render(getPlane().getStyles(), focused_);
    invalidate();
  }

 protected:
  void onResize() override {
    view_.setArea(0, 0, getDim().first, getDim().second);
    render();
  }

 private:
  void init() {
    setFocusable(true);
    activated_ = view_.activated.connect([this](int index) { activated.emit(index); });
    handle<FocusIn>([this](const FocusIn &, EventContext &) { return focus(true); });
    handle<FocusOut>([this](const FocusOut &, EventContext &) { return focus(false); });
    handle<StylesChanged>([this](const StylesChanged &, EventContext &) {
      view_.invalidate();
      render();
      return Handled::no;
    });
    handle<FrameStarted>([this](const FrameStarted &, EventContext &) {
      if (view_.animating()) render();
      return Handled::no;
    });
    handle<KeyDown>([this](const KeyDown & e, EventContext &) { return keyDown(e) ? Handled::yes : Handled::no; });
    handle<Wheel>([this](const Wheel & e, EventContext &) { return wheel(e) ? Handled::yes : Handled::no; });
    handle<MouseDown>([this](const MouseDown & e, EventContext &) {
      if (e.button != 1) return Handled::no;
      view_.setPressed(view_.rowAt(e.row, e.col));
      render();
      return Handled::yes;
    });
    handle<MouseMove>([this](const MouseMove & e, EventContext &) {
      if (view_.pressed() < 0 || !(e.buttons & 1u)) return Handled::no;
      view_.setPressed(view_.rowAt(e.row, e.col));
      render();
      return Handled::yes;
    });
    handle<MouseUp>([this](const MouseUp & e, EventContext &) {
      if (e.button != 1 || view_.pressed() < 0) return Handled::no;
      const int pressed = view_.pressed();
      view_.setPressed(-1);
      if (view_.rowAt(e.row, e.col) == pressed) view_.click(pressed);
      render();
      return Handled::yes;
    });
  }

  Handled focus(bool on) {
    setFocused(on);
    return Handled::no;
  }

  TreeView view_;
  Connection activated_;
  bool focused_ = false;
};

}  // namespace cellui
