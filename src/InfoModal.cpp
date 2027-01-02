#include <cellui/InfoModal.h>

#include <algorithm>

namespace cellui {

InfoModal::InfoModal(Widget & root, Plane & screen, EventLoop & loop, std::string title, std::string markdown)
    : ModalDialog(root, screen, loop), screen_plane_(screen), title_(std::move(title)), markdown_(std::move(markdown)) {
  dialog_.setElevation(screen.getStyles().theme.elevation.modal);
}

void InfoModal::layout(Plane & screen, int rows, int cols) {
  dialog_.show(screen, title_, markdown_, std::min(60, cols), rows, &body_);
  dialog_.center(rows, cols);
  dialog_.drawText(screen);
}

void InfoModal::keyDown(const KeyDown & e) {
  // Only a press: the Enter that opened it is released after it is up.
  if (e.key == Key::Escape || e.key == Key::Enter || e.key == 'q' || (e.mods.ctrl && e.key == 'g')) return done(0);
  if (!dialog_.scrolls()) return;
  if (e.key == Key::Up) body_.scrollBy(-1);
  else if (e.key == Key::Down) body_.scrollBy(1);
  else if (e.key == Key::PageUp) body_.scrollBy(-body_.page());
  else if (e.key == Key::PageDown) body_.scrollBy(body_.page());
  else if (e.key == Key::Home) body_.home();
  else if (e.key == Key::End) body_.end();
  else return;
  relayout();
}

void InfoModal::mouseDown(const MouseDown & e) {
  if (e.button == 1 && dialog_.scrolls() && body_.press(e.row, e.col)) relayout();
}
void InfoModal::mouseMove(const MouseMove & e) {
  if ((e.buttons & 1u) && body_.drag(e.row, e.col)) relayout();
}
void InfoModal::mouseUp(const MouseUp & e) {
  if (e.button == 1 && body_.release(e.row, e.col)) relayout();
}
void InfoModal::wheel(const Wheel & e) {
  if (e.dy == 0 || !dialog_.scrolls()) return;
  body_.scrollBy((e.dy > 0 ? -1 : 1) * wheel_acceleration_.step(1, e, screen_plane_.uiNow()));
  relayout();
}

}  // namespace cellui

namespace cellui {

SemanticInfo InfoModal::semantics() const {
  SemanticInfo info;
  info.role = Role::Dialog;
  info.name = title_;
  info.value = markdown_;
  return info;
}

std::vector<SemanticPart> InfoModal::semanticParts() const {
  SemanticPart close;
  close.id = "close";
  close.role = Role::Button;
  close.name = "Close";
  close.actions = {Action::Press};
  return {close};
}

ActionResult InfoModal::performPart(const std::string & id, const ActionRequest & request) {
  if (id != "close") return ActionResult::Unavailable;
  if (request.action != Action::Press) return ActionResult::Unsupported;
  done(0);
  return ActionResult::Applied;
}

}  // namespace cellui
