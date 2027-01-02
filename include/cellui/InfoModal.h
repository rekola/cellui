#pragma once

#include <cellui/InfoDialog.h>
#include <cellui/ModalDialog.h>
#include <cellui/WheelAcceleration.h>

#include <string>

namespace cellui {

// A modal text box (Markdown, see InfoDialog) that Escape, Enter, q or Ctrl+G
// close. A text longer than the screen scrolls under the title, by the arrows,
// the page keys, Home, End, the wheel and the scrollbar. The display's own text
// selection works over it. showModal() returns 0.
class InfoModal : public ModalDialog {
 public:
  InfoModal(Widget & root, Plane & screen, EventLoop & loop, std::string title, std::string markdown);

  bool wantsNativeSelection() const override { return true; }
  CellArea pointerControl() const override { return dialog_.scrollbarArea(); }
  bool animating() const override { return body_.animating(); }
  // Scrolling leaves the layout, which is slow to measure, as it is.
  void animate() override { dialog_.drawText(screen_plane_); }

  // A Dialog named by its title, its value the Markdown source, with a "close" button (Press is Escape).
  SemanticInfo semantics() const override;
  std::vector<SemanticPart> semanticParts() const override;
  ActionResult performPart(const std::string & id, const ActionRequest & request) override;

 protected:
  void layout(Plane & screen, int rows, int cols) override;
  void keyDown(const KeyDown & e) override;
  void mouseDown(const MouseDown & e) override;
  void mouseMove(const MouseMove & e) override;
  void mouseUp(const MouseUp & e) override;
  void wheel(const Wheel & e) override;
  void close() override {
    dialog_.close();
    body_.close();
    body_.home();
  }

 private:
  Plane & screen_plane_;
  InfoDialog dialog_;
  ScrollBody body_;
  WheelAcceleration wheel_acceleration_;
  std::string title_, markdown_;
};

}  // namespace cellui
