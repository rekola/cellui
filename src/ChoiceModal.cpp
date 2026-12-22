#include <cellui/ChoiceModal.h>

namespace cellui {

ChoiceModal::ChoiceModal(Widget & root, Plane & screen, EventLoop & loop, std::string title, std::vector<std::string> labels, int current)
    : ModalDialog(root, screen, loop) {
  dialog_.setElevation(screen.getStyles().theme.elevation.modal);
  dialog_.open(std::move(title), std::move(labels), current);
}

void ChoiceModal::layout(Plane & screen, int rows, int cols) {
  dialog_.show(screen, rows, cols);
}

void ChoiceModal::handle(ChoiceDialog::Result result) {
  switch (result) {
    case ChoiceDialog::Result::NONE: relayout(); break; // the selection moved
    case ChoiceDialog::Result::CHOSEN: done(dialog_.selected()); break;
    case ChoiceDialog::Result::CANCELLED: done(kClosed); break;
  }
}

void ChoiceModal::keyDown(const KeyDown & e) { handle(dialog_.key(e)); }
void ChoiceModal::mouseDown(const MouseDown & e) {
  if (e.button == 1) handle(dialog_.press(e.row, e.col));
}
void ChoiceModal::mouseMove(const MouseMove & e) {
  if (e.buttons & 1u) handle(dialog_.drag(e.row, e.col));
}
void ChoiceModal::mouseUp(const MouseUp & e) {
  if (e.button == 1) handle(dialog_.click(e.row, e.col));
}
void ChoiceModal::wheel(const Wheel & e) {
  if (e.dy != 0) handle(dialog_.wheel(e.dy > 0));
}

}  // namespace cellui

namespace cellui {

namespace {
std::string itemId(size_t i) { return "i" + std::to_string(i); }
}  // namespace

SemanticInfo ChoiceModal::semantics() const {
  SemanticInfo info;
  info.role = Role::Dialog;
  info.name = dialog_.title();
  return info;
}

std::vector<SemanticPart> ChoiceModal::semanticParts() const {
  std::vector<SemanticPart> parts;
  const auto & labels = dialog_.labels();
  for (size_t i = 0; i < labels.size(); i++) {
    SemanticPart item;
    item.id = itemId(i);
    item.role = Role::ListItem;
    item.name = labels[i];
    item.state.selected = static_cast<int>(i) == dialog_.selected();
    item.state.checked = static_cast<int>(i) == dialog_.current();
    item.actions = {Action::Select, Action::Press};
    parts.push_back(std::move(item));
  }
  return parts;
}

ActionResult ChoiceModal::performPart(const std::string & id, const ActionRequest & request) {
  const auto & labels = dialog_.labels();
  for (size_t i = 0; i < labels.size(); i++) {
    if (id != itemId(i)) continue;
    if (request.action == Action::Select) {
      dialog_.select(static_cast<int>(i));
      relayout();
      return ActionResult::Applied;
    }
    if (request.action == Action::Press) {
      dialog_.select(static_cast<int>(i));
      done(static_cast<int>(i));
      return ActionResult::Applied;
    }
    return ActionResult::Unsupported;
  }
  return ActionResult::Unavailable;
}

}  // namespace cellui
