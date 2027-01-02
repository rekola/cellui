#pragma once

#include <cellui/CellArea.h>
#include <cellui/EventLoop.h>
#include <cellui/Input.h>
#include <cellui/InputEvents.h>
#include <cellui/Plane.h>
#include <cellui/Scrim.h>
#include <cellui/Signal.h>
#include <cellui/Widget.h>

#include <memory>
#include <optional>
#include <utility>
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
  friend class Application;  // composed text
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

  // Draws it again for the current screen size; the application calls it
  // when the screen is resized.
  void relayout();
  // The screen cell of the text cursor of the field that has the dialog's keys, as Widget::textCursor().
  virtual std::optional<std::pair<int, int>> textCursor() const { return std::nullopt; }
  // As Widget::composing().
  virtual bool composing() const { return false; }
  // Whether it is still moving, so another frame is due.
  virtual bool animating() const { return false; }
  // One step of it. By default the whole of it is laid out again.
  virtual void animate() { relayout(); }
  // Whether the display's own text selection should work over it, instead of
  // the application getting the pointer.
  virtual bool wantsNativeSelection() const { return false; }
  // The cells of it that take the pointer all the same, such as a scrollbar: a drag begun there selects nothing.
  virtual CellArea pointerControl() const { return {}; }
  // Whether the screen is dimmed (and blurred, where the theme says) behind it: a dialog is, a menu that opens in place is not.
  virtual bool dimsScreen() const { return true; }

 protected:
  // (Re)draws the dialog on a screen of `rows` x `cols`, above the scrim.
  virtual void layout(Plane & screen, int rows, int cols) = 0;
  // Take the events; every event is the dialog's, whether it uses it or not.
  virtual void keyDown(const KeyDown &) {}
  virtual void keyUp(const KeyUp &) {}
  virtual void paste(const Paste &) {}
  // An empty text ends the composition in whichever field holds one.
  virtual void compose(const Composition &) {}
  virtual void mouseDown(const MouseDown &) {}
  virtual void mouseMove(const MouseMove &) {}
  virtual void mouseUp(const MouseUp &) {}
  virtual void wheel(const Wheel &) {}
  // Removes the dialog's planes.
  virtual void close() = 0;
  // Runs after the nested loop, input handlers and dialog planes are gone.
  virtual void finished(int) {}
  bool invokeCommand(const Command & command) {
    return root_.invokeCommand(command) || screen_.uiContext()->invokeCommand(command);
  }


 private:
  void connect();

  Widget & root_;
  Plane & screen_;
  EventLoop & loop_;
  Scrim scrim_;
  int result_ = kClosed;
  std::unique_ptr<Widget> node_;  // its place in the widget tree while it is up (DialogNode)
  std::vector<Connection> connections_;
};

}  // namespace cellui
