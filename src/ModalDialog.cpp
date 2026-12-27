#include <cellui/ModalDialog.h>

#include <cellui/DialogNode.h>
#include <cellui/Fade.h>
#include <cellui/InputEvents.h>

#include <algorithm>
#include <climits>
#include <type_traits>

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
    if (state_ == GrowState::CLOSING) return Handled::yes;
    if constexpr (std::is_same_v<E, MouseDown> || std::is_same_v<E, MouseUp> || std::is_same_v<E, MouseMove> || std::is_same_v<E, Wheel>) {
      const bool visible = visibleAt(e.row, e.col);
      if constexpr (std::is_same_v<E, MouseDown>) {
        if (!visible) return Handled::yes;
        if (e.button > 0 && e.button <= 32) pointer_buttons_ |= 1u << (e.button - 1);
      } else if constexpr (std::is_same_v<E, MouseUp>) {
        const unsigned bit = e.button > 0 && e.button <= 32 ? 1u << (e.button - 1) : 0;
        const bool captured = (pointer_buttons_ & bit) != 0;
        pointer_buttons_ &= ~bit;
        if (!visible && !captured) return Handled::yes;
      } else if constexpr (std::is_same_v<E, MouseMove>) {
        if (!visible && !pointer_buttons_) return Handled::yes;
      } else {
        if (!visible) return Handled::yes;
      }
      E local = e;
      if (transform_) {
        local.row -= transform_->shift_row;
        local.col -= transform_->shift_col;
        local.y -= transform_->shift_row;
        local.x -= transform_->shift_col;
      }
      if constexpr (std::is_same_v<E, MouseUp>) {
        if (!visible) {
          // Deliver a captured release, but never activate a hidden item.
          local.row = local.col = -1;
          local.x = local.y = -1;
        }
      }
      // Dialogs use both cached layout coordinates and children's
      // screenPosition(). Present both in the same, untransformed space.
      handling_pointer_ = true;
      releaseGrow();
      (this->*handler)(local);
      handling_pointer_ = false;
      applyGrow();
    } else {
      (this->*handler)(e);
    }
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
  const bool inferred = !origin_;
  if (inferred) origin_ = root_.recentActivation();
  pointer_buttons_ = 0;
  if (origin_ && !origin_->empty() && grow_duration_.count() > 0 && !screen_.getStyles().reducedMotion()) {
    state_ = GrowState::OPENING;
    progress_ = 0.0;
    last_tick_ = screen_.uiContext()->now();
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
  transform_.reset();
  state_ = GrowState::STATIC;
  root_.setActiveModal(previous);
  scrim_.close();
  close();
  content_.reset();
  if (inferred) origin_.reset();
  root_.invalidate();
  const int result = result_;
  finished(result);
  return result;
}

void ModalDialog::done(int result) {
  if (state_ == GrowState::CLOSING) return;
  result_ = result;
  if (state_ == GrowState::STATIC || screen_.getStyles().reducedMotion() || grow_duration_.count() <= 0) {
    loop_.quit();
    return;
  }
  // It shrinks back into where it grew from, from as far as it had grown, and the run ends when it is gone.
  state_ = GrowState::CLOSING;
  last_tick_ = screen_.uiContext()->now();
  root_.invalidate();
  loop_.wake();
}

void ModalDialog::relayout() {
  auto [rows, cols] = screen_.getDim();
  if (dimsScreen()) scrim_.show(screen_, rows, cols, screen_.getStyles().theme.modal_backdrop);
  if (!content_) {
    content_ = screen_.createChild();
    content_->setDebugLabel("modal-content");
  }
  releaseGrow();
  if (content_->getDim() != std::pair(rows, cols)) content_->resize(rows, cols);
  content_->moveToTop();
  layout(*content_, rows, cols);
  if (!handling_pointer_) applyGrow();
}

bool ModalDialog::visibleAt(int row, int col) const {
  if (!transform_) return true;
  const auto & window = transform_->window;
  const auto [screen_row, screen_col] = screen_.screenPosition();
  return row >= screen_row + window.row && row < screen_row + window.row + window.rows &&
         col >= screen_col + window.col && col < screen_col + window.col + window.cols;
}

void ModalDialog::releaseGrow() {
  if (!content_ || !transform_) return;
  content_->clearClipRect();
  screen_.placeChild(*content_, 0, 0);
  transform_.reset();
}

void ModalDialog::applyGrow() {
  if (state_ == GrowState::STATIC || state_ == GrowState::OPEN) return;
  if (screen_.getStyles().reducedMotion() || grow_duration_.count() <= 0) {
    releaseGrow();
    progress_ = state_ == GrowState::OPENING ? 1.0 : 0.0;
    if (state_ == GrowState::OPENING) state_ = GrowState::STATIC;
    else loop_.quit();
    return;
  }
  const auto now = screen_.uiContext()->now();
  const double step = std::max(0.0, std::chrono::duration<double>(now - last_tick_).count()) / std::chrono::duration<double>(grow_duration_).count();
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
  // The dialog owns its layout subtree. Read its children only while
  // calculating the bounds; never hold their addresses between frames.
  int top = INT_MAX, left = INT_MAX, bottom = INT_MIN, right = INT_MIN;
  for (const Plane * plane : content_->childPlanes()) {
    if (plane->getDim().first <= 0 || plane->getDim().second <= 0) continue;
    top = std::min(top, plane->getPosition().first);
    left = std::min(left, plane->getPosition().second);
    bottom = std::max(bottom, plane->getPosition().first + plane->getDim().first);
    right = std::max(right, plane->getPosition().second + plane->getDim().second);
  }
  if (top == INT_MAX) return;
  // The origin is in screen cells, the planes in the screen plane's own.
  const auto [screen_row, screen_col] = screen_.screenPosition();
  const CellRect origin{origin_->row - screen_row, origin_->col - screen_col, origin_->rows, origin_->cols};
  const auto [anchor_row, anchor_col] = growAnchor();
  const GrowFrame frame = growFrame(origin, CellRect{top, left, bottom - top, right - left}, Fades::ease(static_cast<float>(progress_)), anchor_row, anchor_col);
  screen_.placeChild(*content_, frame.shift_row, frame.shift_col);
  content_->setClipRect(CellRect{frame.window.row - frame.shift_row, frame.window.col - frame.shift_col, frame.window.rows, frame.window.cols});
  transform_ = frame;
  // Another frame is due while it moves.
  root_.invalidate();
}

}  // namespace cellui
