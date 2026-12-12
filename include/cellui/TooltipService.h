#pragma once

#include <cellui/Tooltip.h>
#include <cellui/Widget.h>

#include <chrono>
#include <functional>
#include <memory>
#include <optional>
#include <string>

namespace cellui {

class InputDispatcher;

// The one service that shows the tooltips widgets declare (`Widget::setTooltip()`); the application owns it
// (`Application::tooltips()`) and feeds it the input it sees, so no widget handles hover for it.
//
// - The pointer resting over a widget that has a tooltip (found in the dispatcher's hit areas, the widget on top) shows it,
//   under the pointer, after `hoverDelay()`. Every move restarts the wait, so a pointer going across a screen shows nothing.
// - The focused widget's tooltip is shown after `focusDelay()` from the focus arriving, under the widget, for a terminal
//   that reports no motion (a slow link asks for none) and for the keyboard. It is shown once for each arrival: a key press
//   hides it, and typing does not bring it back.
// - It is hidden when the pointer leaves the widget (or the display), on a key press, a click and the wheel. After
//   one of those the pointer's tooltip does not come back until the pointer has been over another widget or left.
// - The popup is an ordinary plane over everything (`Tooltip`: overlay height, kept on the screen, over the cell where there is
//   no room under), made on the application's root plane, takes no input and is in no hit area.
// - While it shows, the widget's tooltip text is read again on every `tick()` and the popup follows a change; no text,
//   or a widget that has gone, hides it.
//
// Time is the caller's: every call takes `now`, so a test needs no clock. `due()` is when the next `tick()` is wanted.
class TooltipService {
 public:
  using Clock = std::chrono::steady_clock;
  static constexpr std::chrono::milliseconds kHoverDelay{500};
  static constexpr std::chrono::milliseconds kFocusDelay{1000};

  // `screen` is the plane the popup is made on, `input` finds the widget under the pointer and the focus, `request_frame` is
  // called when what shows changed.
  TooltipService(Plane & screen, InputDispatcher & input, std::function<void()> request_frame = {});

  void setHoverDelay(std::chrono::milliseconds delay) { hover_delay_ = delay; }
  void setFocusDelay(std::chrono::milliseconds delay) { focus_delay_ = delay; }
  std::chrono::milliseconds hoverDelay() const { return hover_delay_; }
  std::chrono::milliseconds focusDelay() const { return focus_delay_; }
  // Off (a modal that must have the screen to itself, the command palette): hides what shows and shows nothing.
  void setEnabled(bool enabled);

  // The pointer is at (row, col) in screen cells with no button held, as the display reports; one with a button held is a drag
  // and hides it.
  void pointerMoved(int row, int col, bool button_held, Clock::time_point now);
  // The pointer left the display.
  void pointerLeft();
  // A key press, a click or the wheel: hides it.
  void dismiss();
  // Looks at the focus (call after anything that may have moved it, and on every tick), hides the focus tooltip
  // of a widget that is no longer focused and starts the wait of a new one.
  // `by_pointer` says a click moved it: the person is looking at the widget already, so it arms nothing.
  void focusMayHaveChanged(Clock::time_point now, bool by_pointer = false);
  // Shows what is due and brings what shows up to date. True when the popup changed.
  bool tick(Clock::time_point now);
  // When the next tick is wanted (the wait of a tooltip not yet shown); none when nothing waits.
  std::optional<Clock::time_point> due() const { return due_; }

  bool visible() const { return popup_.visible(); }
  const Tooltip & popup() const { return popup_; }
  // The text shown, "" when hidden.
  const std::string & shownText() const { return shown_text_; }
  // True once since the popup last changed what it draws (a frame hook that skips frames asks).
  bool takeChanged() {
    bool was = changed_;
    changed_ = false;
    return was;
  }

 private:
  enum class Source { NONE, HOVER, FOCUS };
  struct Target {
    Source source = Source::NONE;
    Widget * widget = nullptr;
    std::weak_ptr<void> life;
    int row = 0, col = 0;  // the cell the popup goes under
    Widget * get() const { return widget && !life.expired() ? widget : nullptr; }
  };

  void cancel();
  void hideIfShown();
  void arm(Source source, Widget * widget, int row, int col, Clock::time_point now);
  void show(Clock::time_point now);
  void changed() {
    changed_ = true;
    if (request_frame_) request_frame_();
  }

  Plane & screen_;
  InputDispatcher & input_;
  std::function<void()> request_frame_;
  Tooltip popup_;
  std::chrono::milliseconds hover_delay_ = kHoverDelay, focus_delay_ = kFocusDelay;
  bool enabled_ = true;
  Target target_;                       // what waits or shows
  std::optional<Clock::time_point> due_;  // when `target_` is to show; none once shown or when nothing waits
  std::string shown_text_;
  bool changed_ = false;
  // A hover tooltip that was dismissed stays so until the pointer is over something else.
  Widget * dismissed_ = nullptr;
  std::weak_ptr<void> dismissed_life_;
  // The widget whose focus tooltip was handled (shown, or dismissed): not armed again until the focus is elsewhere.
  Widget * focus_seen_ = nullptr;
  std::weak_ptr<void> focus_life_;
};

}  // namespace cellui
