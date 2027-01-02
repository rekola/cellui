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

// A tree control: a TreeView as a focusable widget. It takes the keys as named commands (tree-previous, tree-next,
// tree-page-up, tree-page-down, tree-first, tree-last, tree-close-or-up, tree-open-or-in, tree-toggle-or-activate: the
// arrows, Page Up/Down, Home/End and Enter, and the Emacs keys under the terminal profile; no bare letter is bound, and
// a modified arrow is not taken), the wheel and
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

  // Semantics: the tree and its items, nested as the rows are, each named by its label and identified by its path of
  // labels; the cursor row is selected, a heading is expanded or collapsed, and an item can be selected, opened, closed
  // or activated.
  SemanticInfo semantics() const override { return semanticInfo(Role::Tree); }
  std::vector<SemanticPart> semanticParts() const override {
    std::vector<SemanticPart> roots;
    std::vector<SemanticPart *> stack;  // the open item at each level
    for (int i = 0; i < view_.count(); i++) {
      const TreeRow & r = view_.row(i);
      SemanticPart item;
      item.id = view_.path(i);
      item.role = Role::TreeItem;
      item.name = r.label;
      item.value = static_cast<int64_t>(r.level);
      item.state.selected = i == view_.cursor();
      item.actions = {Action::Select, Action::Press};
      if (view_.hasChildren(i)) {
        item.state.expanded = !view_.collapsed(i);
        item.actions.push_back(view_.collapsed(i) ? Action::Expand : Action::Collapse);
      }
      const size_t level = static_cast<size_t>(std::max(0, r.level));
      stack.resize(std::min(stack.size(), level));
      auto & into = stack.empty() ? roots : stack.back()->children;
      into.push_back(std::move(item));
      stack.push_back(&into.back());
    }
    return roots;
  }
  ActionResult performPart(const std::string & id, const ActionRequest & request) override {
    if (!semanticActionAvailable()) return ActionResult::Unavailable;
    for (int i = 0; i < view_.count(); i++) {
      if (view_.path(i) != id) continue;
      const bool heading = view_.hasChildren(i);
      switch (request.action) {
        case Action::Select: setCursor(i); return ActionResult::Applied;
        case Action::Press:
          setCursor(i);
          if (heading) view_.toggle(i);
          else activated.emit(i);
          render();
          return ActionResult::Applied;
        case Action::Expand:
          if (!heading) return ActionResult::Unsupported;
          setCursor(i);
          if (view_.collapsed(i)) view_.toggle(i);
          render();
          return ActionResult::Applied;
        case Action::Collapse:
          if (!heading) return ActionResult::Unsupported;
          setCursor(i);
          if (!view_.collapsed(i)) view_.toggle(i);
          render();
          return ActionResult::Applied;
        default: return ActionResult::Unsupported;
      }
    }
    return ActionResult::Unavailable;
  }

  // For an owner that holds the focus itself (setFocusable(false)): the keys and the wheel it passes on, and whether
  // the tree is drawn as focused. The pointer stays the tree's. They are what the widget's own handlers call.
  bool keyDown(const KeyDown & e) {
    const bool used = dispatchCommand(e.key, e.mods);
    if (used) drawLater();
    return used;
  }
  bool wheel(const Wheel & e) {
    const bool used = view_.wheel(e);
    if (used) drawLater();
    return used;
  }
  void setFocused(bool on) {
    if (focused_ == on) return;
    focused_ = on;
    render();
  }

  // Draws it now, if anything changed. The keys and the wheel wait for the next frame.
  void render() {
    draw_due_ = false;
    if (!hasPlane() || getDim().first <= 0 || getDim().second <= 0) return;
    // Only a draw asks for a frame: an owner may call this every frame.
    if (view_.render(getPlane().getStyles(), focused_)) invalidate();
  }

 protected:
  void onResize() override {
    view_.setArea(0, 0, getDim().first, getDim().second);
    render();
  }

 private:
  // Draws at the next frame, so that many steps taken at once are drawn once; at once in no widget tree, which hears of no frames.
  void drawLater() {
    if (!parent()) return render();
    draw_due_ = true;
    invalidate();
  }

  void defineCommands() {
    struct Entry {
      const char * name;
      const char * description;
      void (TreeView::*move)();
      const char * keys;      // both keymap profiles
      const char * emacs;     // terminal profile only
    };
    const Entry entries[] = {
        {"tree-previous", "Move to the previous row of the tree", &TreeView::previous, "Up", "C-p"},
        {"tree-next", "Move to the next row of the tree", &TreeView::next, "Down", "C-n"},
        {"tree-page-up", "Move a page up in the tree", &TreeView::pageUp, "PageUp", "M-v"},
        {"tree-page-down", "Move a page down in the tree", &TreeView::pageDown, "PageDown", "C-v"},
        {"tree-first", "Move to the first row of the tree", &TreeView::first, "Home", "M-<"},
        {"tree-last", "Move to the last row of the tree", &TreeView::last, "End", "M->"},
        {"tree-close-or-up", "Close the heading, else go up to the heading above", &TreeView::closeOrUp, "Left", "C-b"},
        {"tree-open-or-in", "Open the heading, else go in to its first row", &TreeView::openOrIn, "Right", "C-f"},
        {"tree-toggle-or-activate", "Open or close the heading, or activate the row", &TreeView::toggleOrActivate, "Enter", nullptr},
    };
    for (auto & e : entries) {
      commands_.define(Command{e.name}, e.description, [this, move = e.move] { (view_.*move)(); });
      keymap_.bind(e.keys, Command{e.name});
      if (e.emacs) keymap_.bind(KeymapProfile::TERMINAL, e.emacs, Command{e.name});
    }
    assertCommandBindingsValid();
  }

  void init() {
    setFocusable(true);
    defineCommands();
    activated_ = view_.activated.connect([this](int index) { activated.emit(index); });
    handle<FocusIn>([this](const FocusIn &, EventContext &) { return focus(true); });
    handle<FocusOut>([this](const FocusOut &, EventContext &) { return focus(false); });
    handle<StylesChanged>([this](const StylesChanged &, EventContext &) {
      view_.invalidate();
      render();
      return Handled::no;
    });
    handle<FrameStarted>([this](const FrameStarted &, EventContext &) {
      if (draw_due_ || view_.animating()) render();
      return Handled::no;
    });
    handle<KeyDown>([this](const KeyDown & e, EventContext &) { return keyDown(e) ? Handled::yes : Handled::no; });
    handle<Wheel>([this](const Wheel & e, EventContext &) { return wheel(e) ? Handled::yes : Handled::no; });
    handle<MouseDown>([this](const MouseDown & e, EventContext &) {
      if (e.button != 1) return Handled::no;
      view_.stopAt(e.row);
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
  bool draw_due_ = false;  // at the next frame
};

}  // namespace cellui
