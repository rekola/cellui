#pragma once

#include <cellui/EventLoop.h>
#include <cellui/Grow.h>
#include <cellui/Input.h>
#include <cellui/InputEvents.h>
#include <cellui/Plane.h>
#include <cellui/Scrim.h>
#include <cellui/Signal.h>
#include <cellui/Widget.h>

#include <chrono>
#include <memory>
#include <optional>
#include <vector>

namespace cellui {

// The base of a modal dialog. A dialog is made on the stack and shown with
// showModal(), which runs a nested event loop and returns with the dialog's
// result. Everything else is the dialog's own: the scrim behind it, taking
// every key and pointer event while it is up (the application's widgets get
// none), and ending when it calls done(). The application only needs to know
// that a modal dialog has the input (Widget::activeModal()) so as not to
// offer it the events itself.
class ModalDialog : public SemanticDialog {
 public:
  // `root` is the widget tree the events come through, `screen` the plane the
  // dialog is drawn under, `loop` the one showModal() runs.
  ModalDialog(Widget & root, Plane & screen, EventLoop & loop) : root_(root), screen_(screen), loop_(loop) { }
  virtual ~ModalDialog();
  ModalDialog(const ModalDialog &) = delete;
  ModalDialog & operator=(const ModalDialog &) = delete;

  // Result of a dialog that ended without done(): the loop was quit under it.
  static constexpr int kClosed = -1;

  // Shows the dialog and returns its result once it is done.
  int showModal();
  // Ends showModal() with `result`, after the turn it is called in.
  void done(int result);

  // The rectangle of screen cells it grows out of when it opens and shrinks back into when it closes: the cell that
  // opened it, so a person learns where it lives. Without one the cell the pointer last acted on is used (Widget::
  // noteActivation()), and with neither the dialog just appears. It grows by whole cells, so it is the same on every
  // display. No growth under reduced motion.
  void setOrigin(const CellRect & origin) { origin_ = origin; }
  // How long it takes to grow or shrink; zero shows and removes it at once.
  static constexpr std::chrono::milliseconds kGrowDuration{160};
  void setGrowDuration(std::chrono::milliseconds duration) { grow_duration_ = duration; }
  // Whether it is growing or shrinking at this moment.
  bool growing() const { return state_ == GrowState::OPENING || state_ == GrowState::CLOSING; }

  // Draws it again for the current screen size; the application calls it
  // when the screen is resized.
  void relayout();
  // Whether it is still moving, so another frame is due (a dialog that animates inside itself, a list that scrolls,
  // says so in movesItself()).
  bool animating() const { return growing() || movesItself(); }
  // Whether the display's own text selection should work over it, instead of
  // the application getting the pointer.
  virtual bool wantsNativeSelection() const { return false; }
  // Whether the screen is dimmed (and blurred, where the theme says) behind it: a dialog is, a menu that opens in place is not.
  virtual bool dimsScreen() const { return true; }

 protected:
  virtual bool movesItself() const { return false; }
  // (Re)draws the dialog on a screen of `rows` x `cols`, above the scrim.
  virtual void layout(Plane & screen, int rows, int cols) = 0;
  // Take the events; every event is the dialog's, whether it uses it or not.
  virtual void keyDown(const KeyDown &) {}
  virtual void keyUp(const KeyUp &) {}
  virtual void paste(const Paste &) {}
  virtual void mouseDown(const MouseDown &) {}
  virtual void mouseMove(const MouseMove &) {}
  virtual void mouseUp(const MouseUp &) {}
  virtual void wheel(const Wheel &) {}
  // Removes the dialog's planes.
  virtual void close() = 0;
  // Runs after the nested loop, input handlers and dialog planes are gone.
  virtual void finished(int) {}
  // The point of the dialog (0 to 1 down, 0 to 1 across) that stays at the same point of the growing window: the middle
  // for a dialog, an edge for a menu that hangs from the cell that opened it.
  virtual std::pair<double, double> growAnchor() const { return {0.5, 0.5}; }
  bool invokeCommand(const Command & command) {
    return root_.invokeCommand(command) || screen_.uiContext()->invokeCommand(command);
  }


 private:
  void connect();
  template <class E>
  void take(void (ModalDialog::*handler)(const E &));
  // Moves the dialog's planes toward the origin and cuts them to the window, as far along as the time says.
  void applyGrow();
  void releaseGrow();
  bool visibleAt(int row, int col) const;

  enum class GrowState { STATIC, OPENING, OPEN, CLOSING };

  Widget & root_;
  Plane & screen_;
  EventLoop & loop_;
  Scrim scrim_;
  int result_ = kClosed;
  std::unique_ptr<Widget> node_;  // its place in the widget tree while it is up (DialogNode)
  std::vector<Connection> connections_;
  std::optional<CellRect> origin_;
  std::chrono::milliseconds grow_duration_ = kGrowDuration;
  GrowState state_ = GrowState::STATIC;
  double progress_ = 1.0;  // 0: at the origin, 1: whole
  std::chrono::steady_clock::time_point last_tick_;
  // Only this dialog's layout is transformed, never unrelated screen planes.
  std::unique_ptr<Plane> content_;
  std::optional<GrowFrame> transform_;
  bool handling_pointer_ = false;
  unsigned pointer_buttons_ = 0;
};

}  // namespace cellui
