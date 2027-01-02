#include <cellui/ModalDialog.h>

#include <cellui/DialogNode.h>
#include <cellui/InputEvents.h>

namespace cellui {

ModalDialog::~ModalDialog() {
  // A dialog destroyed while up (an exception, a test) must not stay the one
  // that has the input.
  if (root_.activeModal() == this) root_.setActiveModal(nullptr);
}

void ModalDialog::connect() {
  // Every event is the dialog's: the handlers sit on the root, ahead of the
  // widget an event is aimed at. With one dialog over another only the upper one (the active one) takes them.
  connections_.push_back(root_.on<Paste>([this](const Paste & e, EventContext &) { if (root_.activeModal() != this) return Handled::no; paste(e); return Handled::yes; }, Phase::capture));
  connections_.push_back(root_.on<Composition>([this](const Composition & e, EventContext &) { if (root_.activeModal() != this) return Handled::no; compose(e); return Handled::yes; }, Phase::capture));
  connections_.push_back(root_.on<KeyDown>([this](const KeyDown & e, EventContext &) { if (root_.activeModal() != this) return Handled::no; keyDown(e); return Handled::yes; }, Phase::capture));
  connections_.push_back(root_.on<KeyUp>([this](const KeyUp & e, EventContext &) { if (root_.activeModal() != this) return Handled::no; keyUp(e); return Handled::yes; }, Phase::capture));
  connections_.push_back(root_.on<MouseDown>([this](const MouseDown & e, EventContext &) { if (root_.activeModal() != this) return Handled::no; mouseDown(e); return Handled::yes; }, Phase::capture));
  connections_.push_back(root_.on<MouseUp>([this](const MouseUp & e, EventContext &) { if (root_.activeModal() != this) return Handled::no; mouseUp(e); return Handled::yes; }, Phase::capture));
  connections_.push_back(root_.on<MouseMove>([this](const MouseMove & e, EventContext &) { if (root_.activeModal() != this) return Handled::no; mouseMove(e); return Handled::yes; }, Phase::capture));
  // The screen changed size: a dialog is laid out for the size it was opened at, so it lays itself out again (and a
  // dialog that wraps its text wraps it for the new width). Not taken, so every handler of the tree hears it.
  connections_.push_back(root_.on<Resize>([this](const Resize &, EventContext &) {
    relayout();
    return Handled::no;
  }));
  connections_.push_back(root_.on<StylesChanged>([this](const StylesChanged &, EventContext &) {
    relayout();
    return Handled::no;
  }));
  connections_.push_back(root_.on<Wheel>([this](const Wheel & e, EventContext &) { if (root_.activeModal() != this) return Handled::no; wheel(e); return Handled::yes; }, Phase::capture));
}

int ModalDialog::showModal() {
  ModalDialog * previous = root_.activeModal();
  root_.setActiveModal(this);
  node_ = std::make_unique<DialogNode>(root_, *this, [this] { return root_.activeModal() == this; });
  result_ = kClosed;
  connect();
  relayout();
  auto frame = loop_.onFrame([this] {
    if (!animating()) return;
    relayout();
    // Asks for the next frame: nothing else wakes a loop that waits while this one moves.
    root_.invalidate();
  });
  // A turn must run to show it, with no event to start one.
  root_.invalidate();
  loop_.wake();
  loop_.run(this);
  frame.disconnect();
  connections_.clear();
  node_.reset();
  root_.setActiveModal(previous);
  scrim_.close();
  close();
  root_.invalidate();
  const int result = result_;
  finished(result);
  return result;
}

void ModalDialog::done(int result) {
  result_ = result;
  loop_.quit();
}

void ModalDialog::relayout() {
  auto [rows, cols] = screen_.getDim();
  if (dimsScreen()) scrim_.show(screen_, rows, cols, screen_.getStyles().theme.modal_backdrop);
  layout(screen_, rows, cols);
}

}  // namespace cellui
