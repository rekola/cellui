#include <cellui/ModalDialog.h>

#include <cellui/DialogNode.h>
#include <cellui/Fade.h>
#include <cellui/InputEvents.h>

#include <algorithm>
#include <climits>

namespace cellui {

ModalDialog::~ModalDialog() {
  // A dialog destroyed while up (an exception, a test) must not stay the one
  // that has the input.
  if (root_.activeModal() == this) root_.setActiveModal(nullptr);
}

template <class E>
void ModalDialog::take(void (ModalDialog::*handler)(const E &)) {
  // Every event is the dialog's: the handlers sit on the root, ahead of the widget an event is aimed at. With one
  // dialog over another only the upper one (the active one) takes them. A closing dialog takes them and does nothing.
  connections_.push_back(root_.on<E>([this, handler](const E & e, EventContext &) {
    if (root_.activeModal() != this) return Handled::no;
    if (state_ != GrowState::CLOSING) (this->*handler)(e);
    return Handled::yes;
  }, Phase::capture));
}

void ModalDialog::connect() {
  take<Paste>(&ModalDialog::paste);
  take<KeyDown>(&ModalDialog::keyDown);
  take<KeyUp>(&ModalDialog::keyUp);
  take<MouseDown>(&ModalDialog::mouseDown);
  take<MouseUp>(&ModalDialog::mouseUp);
  take<MouseMove>(&ModalDialog::mouseMove);
  take<Wheel>(&ModalDialog::wheel);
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
}

int ModalDialog::showModal() {
  ModalDialog * previous = root_.activeModal();
  root_.setActiveModal(this);
  node_ = std::make_unique<DialogNode>(root_, *this, [this] { return root_.activeModal() == this; });
  result_ = kClosed;
  connect();
  if (!origin_) origin_ = root_.recentActivation();
  if (origin_ && !origin_->empty() && grow_duration_.count() > 0 && !screen_.getStyles().reduced_motion) {
    state_ = GrowState::OPENING;
    progress_ = 0.0;
    last_tick_ = std::chrono::steady_clock::now();
    before_ = screen_.childPlanes();
  } else {
    state_ = GrowState::STATIC;
  }
  relayout();
  auto frame = loop_.onFrame([this] {
    if (animating()) relayout();
    // Shrunk into the origin: it is gone.
    if (state_ == GrowState::CLOSING && progress_ <= 0.0) loop_.quit();
  });
  // A turn must run to show it, with no event to start one.
  root_.invalidate();
  loop_.wake();
  loop_.run(this);
  frame.disconnect();
  connections_.clear();
  node_.reset();
  shifted_.clear();
  state_ = GrowState::STATIC;
  root_.setActiveModal(previous);
  scrim_.close();
  close();
  root_.invalidate();
  const int result = result_;
  finished(result);
  return result;
}

void ModalDialog::done(int result) {
  if (state_ == GrowState::CLOSING) return;
  result_ = result;
  if (state_ == GrowState::STATIC) {
    loop_.quit();
    return;
  }
  // It shrinks back into where it grew from, from as far as it had grown, and the run ends when it is gone.
  state_ = GrowState::CLOSING;
  last_tick_ = std::chrono::steady_clock::now();
  root_.invalidate();
  loop_.wake();
}

void ModalDialog::relayout() {
  auto [rows, cols] = screen_.getDim();
  if (dimsScreen()) scrim_.show(screen_, rows, cols, screen_.getStyles().theme.modal_backdrop);
  releaseGrow();
  layout(screen_, rows, cols);
  applyGrow();
}

void ModalDialog::releaseGrow() {
  // Back where it was laid out, so a layout that leaves a plane where it is does not move it twice.
  for (auto & [plane, by] : shifted_) {
    plane->clearClipRect();
    screen_.placeChild(*plane, plane->getPosition().first - by.first, plane->getPosition().second - by.second);
  }
  shifted_.clear();
}

void ModalDialog::applyGrow() {
  if (state_ == GrowState::STATIC || state_ == GrowState::OPEN) return;
  const auto now = std::chrono::steady_clock::now();
  const double step = std::chrono::duration<double>(now - last_tick_).count() / std::chrono::duration<double>(grow_duration_).count();
  last_tick_ = now;
  if (state_ == GrowState::OPENING) {
    progress_ = std::min(1.0, progress_ + step);
    if (progress_ >= 1.0) {
      state_ = GrowState::OPEN;
      return;
    }
  } else {
    progress_ = std::max(0.0, progress_ - step);
  }
  // The planes the dialog made: the screen's now, but not the scrim, and not those it had before.
  std::vector<Plane *> planes;
  for (Plane * plane : screen_.childPlanes()) {
    if (plane == scrim_.plane() || std::find(before_.begin(), before_.end(), plane) != before_.end()) continue;
    if (plane->getDim().first <= 0 || plane->getDim().second <= 0) continue;
    planes.push_back(plane);
  }
  if (planes.empty()) return;
  int top = INT_MAX, left = INT_MAX, bottom = INT_MIN, right = INT_MIN;
  for (Plane * plane : planes) {
    top = std::min(top, plane->getPosition().first);
    left = std::min(left, plane->getPosition().second);
    bottom = std::max(bottom, plane->getPosition().first + plane->getDim().first);
    right = std::max(right, plane->getPosition().second + plane->getDim().second);
  }
  // The origin is in screen cells, the planes in the screen plane's own.
  const auto [screen_row, screen_col] = screen_.screenPosition();
  const CellRect origin{origin_->row - screen_row, origin_->col - screen_col, origin_->rows, origin_->cols};
  const auto [anchor_row, anchor_col] = growAnchor();
  const GrowFrame frame = growFrame(origin, CellRect{top, left, bottom - top, right - left}, Fades::ease(static_cast<float>(progress_)), anchor_row, anchor_col);
  for (Plane * plane : planes) {
    const int row = plane->getPosition().first + frame.shift_row, col = plane->getPosition().second + frame.shift_col;
    screen_.placeChild(*plane, row, col);
    plane->setClipRect(CellRect{frame.window.row - row, frame.window.col - col, frame.window.rows, frame.window.cols});
    shifted_.push_back({plane, {frame.shift_row, frame.shift_col}});
  }
  // Another frame is due while it moves.
  root_.invalidate();
}

}  // namespace cellui
