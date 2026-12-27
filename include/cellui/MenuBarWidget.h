#pragma once

#include <cellui/MenuBar.h>
#include <cellui/Widget.h>

#include <string>
#include <vector>

namespace cellui {

// A MenuBar as a widget, as Tree is for TreeView: a plane of its own across the top of its parent, the keys (Alt and a
// section's mnemonic, then the arrows, Enter and Escape), the click and the wheel taken ahead of the focused widget while it
// has anything to say to them (root capture handlers, so the bar needs no focus; none is taken while it is hidden,
// disabled or under a dialog), drawn again on a change of style or size.
// Semantics: a Role::Menu named by `setAccessibleName()` with the bar's sections as its parts (MenuBar::semanticParts()).
// An item with no command is reported by `activated(section, item)`.
class MenuBarWidget : public Widget {
 public:
  explicit MenuBarWidget(ChildOf parent) : Widget(parent), bar_(getPlane()) { init(); }

  MenuBar & bar() { return bar_; }
  const MenuBar & bar() const { return bar_; }
  void setSections(std::vector<MenuBar::Section> sections) {
    bar_.setSections(std::move(sections));
    redraw();
  }
  void setColors(const MenuBar::Colors & colors) {
    bar_.setColors(colors);
    redraw();
  }

  // An item with no command was chosen: its section and place.
  Signal<int, int> activated;

  SemanticInfo semantics() const override { return semanticInfo(Role::Menu); }
  std::vector<SemanticPart> semanticParts() const override { return bar_.semanticParts(); }
  ActionResult performPart(const std::string & id, const ActionRequest & request) override {
    if (!semanticActionAvailable()) return ActionResult::Unavailable;
    const ActionResult result = bar_.performPart(id, request);
    afterChange();
    return result;
  }

 protected:
  void onResize() override { redraw(); }

 private:
  void redraw() {
    if (!hasPlane()) return;
    bar_.layout(parent() ? parent()->getDim().second : 0);
    bar_.draw();
    invalidate();
  }
  // Draws what an action or an event changed and reports an item chosen without a command.
  void afterChange() {
    redraw();
    if (auto chosen = bar_.takeActivated()) activated.emit(chosen->first, chosen->second);
  }
  Handled took(bool used) {
    if (!used) return Handled::no;
    afterChange();
    return Handled::yes;
  }
  void init();

  MenuBar bar_;
  Connection key_, mouse_, wheel_;
};

}  // namespace cellui
