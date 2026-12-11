#include <cellui/TooltipService.h>

#include <cellui/InputDispatcher.h>

#include <algorithm>
#include <utility>

namespace cellui {

namespace {

std::unique_ptr<TooltipContent> contentOf(const std::string & text) {
  TooltipTable::Cells lines;
  size_t from = 0;
  for (;;) {
    const size_t end = text.find('\n', from);
    lines.push_back({text.substr(from, end == std::string::npos ? std::string::npos : end - from)});
    if (end == std::string::npos) break;
    from = end + 1;
  }
  return std::make_unique<TooltipTable>(std::move(lines));
}

}  // namespace

TooltipService::TooltipService(Plane & screen, InputDispatcher & input, std::function<void()> request_frame)
    : screen_(screen), input_(input), request_frame_(std::move(request_frame)), popup_(screen) {
  // Over a modal dialog too: nothing is above a tooltip.
  popup_.setElevation(screen.getStyles().theme.elevation.modal + screen.getStyles().theme.elevation.overlay);
}

void TooltipService::setEnabled(bool enabled) {
  if (enabled == enabled_) return;
  enabled_ = enabled;
  if (!enabled) {
    hideIfShown();
    cancel();
  }
}

void TooltipService::cancel() {
  target_ = {};
  due_.reset();
}

void TooltipService::hideIfShown() {
  if (!popup_.visible()) return;
  popup_.hide();
  shown_text_.clear();
  changed();
}

void TooltipService::arm(Source source, Widget * widget, int row, int col, Clock::time_point now) {
  target_.source = source;
  target_.widget = widget;
  target_.life = widget->life();
  target_.row = row;
  target_.col = col;
  due_ = now + (source == Source::HOVER ? hover_delay_ : focus_delay_);
}

void TooltipService::pointerMoved(int row, int col, bool button_held, Clock::time_point now) {
  if (!enabled_) return;
  if (button_held || input_.dragging()) {
    // A drag: the pointer is busy with something else.
    if (target_.source == Source::HOVER) {
      hideIfShown();
      cancel();
    }
    return;
  }
  Widget * over = input_.hitTest(row, col);
  if (over && (over->tooltip().empty())) over = nullptr;
  if (!over) {
    dismissed_ = nullptr;
    if (target_.source == Source::HOVER) {
      hideIfShown();
      cancel();
    }
    return;
  }
  if (dismissed_ && !dismissed_life_.expired() && dismissed_ == over) return;
  dismissed_ = nullptr;
  if (target_.source == Source::HOVER && target_.get() == over) {
    // Shown, it stays where it opened; waiting, it waits again from this move: the pointer is not at rest yet.
    if (due_) due_ = now + hover_delay_;
    return;
  }
  hideIfShown();
  arm(Source::HOVER, over, row, col, now);
}

void TooltipService::pointerLeft() {
  dismissed_ = nullptr;
  if (target_.source != Source::HOVER) return;
  hideIfShown();
  cancel();
}

void TooltipService::dismiss() {
  if (target_.source == Source::HOVER) {
    dismissed_ = target_.get();
    if (dismissed_) dismissed_life_ = dismissed_->life();
  }
  hideIfShown();
  cancel();
}

void TooltipService::focusMayHaveChanged(Clock::time_point now, bool by_pointer) {
  Widget * focus = input_.focused();
  if (focus == focus_seen_ && (!focus || !focus_life_.expired())) return;
  focus_seen_ = focus;
  if (focus) focus_life_ = focus->life();
  if (!enabled_) return;
  // What the old focus showed or waited with goes; the pointer's own tooltip is not the focus's to take away.
  if (target_.source == Source::FOCUS) {
    hideIfShown();
    cancel();
  }
  if (by_pointer || !focus || focus->tooltip().empty()) return;
  if (target_.source == Source::HOVER && target_.get()) return;  // the pointer's tooltip wins
  arm(Source::FOCUS, focus, 0, 0, now);
}

void TooltipService::show(Clock::time_point) {
  Widget * widget = target_.get();
  if (!widget) return;
  if (target_.source == Source::FOCUS) {
    // Under the widget's last row, from its left edge, wherever it is now.
    const auto [row, col] = widget->screenPosition();
    target_.row = row + std::max(1, widget->getDim().first) - 1;
    target_.col = col;
  }
  shown_text_ = widget->tooltip();
  popup_.show(target_.row, target_.col, contentOf(shown_text_));
  due_.reset();
  changed();
}

bool TooltipService::tick(Clock::time_point now) {
  if (!enabled_) return false;
  const bool was_changed = changed_;
  changed_ = false;
  focusMayHaveChanged(now);
  if (target_.source != Source::NONE) {
    Widget * widget = target_.get();
    if (!widget || widget->tooltip().empty()) {
      hideIfShown();
      cancel();
    } else if (due_) {
      if (now >= *due_) show(now);
    } else if (widget->tooltip() != shown_text_) {
      show(now);  // the text changed while it shows
    }
  }
  const bool now_changed = changed_;
  changed_ = was_changed || now_changed;
  return now_changed;
}

}  // namespace cellui
