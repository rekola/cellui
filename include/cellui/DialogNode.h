#pragma once

#include <cellui/Widget.h>

#include <functional>

namespace cellui {

// A dialog's place in the widget tree while it is up: a widget with no plane, a child of the root, that says what the dialog
// says (Widget::semantics(), semanticParts()) and acts on it, so a dialog is found and operated like any other control, and one that
// opens another is a node beside it, not hidden by it. Only the dialog that has the input acts: an outer one reads as disabled
// and its actions are Unavailable until the inner one ends. It is made and dropped by the dialog (ModalDialog, the command
// palette); a program never makes one.
class DialogNode : public Widget {
 public:
  // `active` says whether the dialog has the input now.
  DialogNode(Widget & root, SemanticDialog & dialog, std::function<bool()> active) : dialog_(dialog), active_(std::move(active)) {
    attach(root);
  }

  SemanticInfo semantics() const override {
    SemanticInfo info = dialog_.semantics();
    if (info.role != Role::None) info.state.enabled = active_();
    return info;
  }
  std::vector<SemanticPart> semanticParts() const override { return dialog_.semanticParts(); }
  ActionResult performPart(const std::string & id, const ActionRequest & request) override {
    if (!active_()) return ActionResult::Unavailable;
    return dialog_.performPart(id, request);
  }

 private:
  SemanticDialog & dialog_;
  std::function<bool()> active_;
};

}  // namespace cellui
