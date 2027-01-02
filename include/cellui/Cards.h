#pragma once

#include <cellui/CardView.h>
#include <cellui/InputEvents.h>
#include <cellui/Signal.h>
#include <cellui/Widget.h>

#include <string>
#include <vector>

namespace cellui {

// A page of cards in sections: a CardView as a focusable widget, as Tree is for TreeView. It takes the keys (arrows by card and
// row, Home/End, Page Up/Down, Enter), the wheel and the pointer itself (a press on a card is shown pressed while the button is
// held and the release over the same card says `activated`; the scrollbar is dragged), draws on its own size, eases with the
// frame (FrameStarted) and draws again when the focus or the styles change. The sections and the cursor are the CardView's,
// reached through the same names. An owner that holds the focus itself calls setFocusable(false) and passes the keys and the wheel
// to keyDown() and wheel(), with setFocused() saying whether it is drawn as focused; the pointer stays the widget's.
class Cards : public Widget {
 public:
  Cards(Plane & parent, const Charts & charts) : Widget(parent), view_(getPlane(), charts) { init(); }
  // In a container widget: drawn and heard through it (Widget(ChildOf)).
  Cards(ChildOf parent, const Charts & charts) : Widget(parent), view_(getPlane(), charts) { init(); }

  bool setSections(std::vector<CardSection> sections) {
    const bool changed = view_.setSections(std::move(sections));
    if (changed) render();
    return changed;
  }
  const std::vector<CardSection> & sections() const { return view_.sections(); }
  CardPos cursor() const { return view_.cursor(); }
  void setCursor(CardPos pos) {
    view_.setCursor(pos);
    render();
  }
  // The underlying view, for what the widget does not forward. Call render() after changing it.
  CardView & view() { return view_; }
  const CardView & view() const { return view_; }

  // Enter, or a click released over the card it went down on: the card's section and place in it.
  Signal<int, int> activated;

  // Semantics: a Group for each section (named by its heading, its value the note) of Card parts (named by the title, their value
  // the price; the cursor card is selected; Select puts the cursor there, Press says `activated`) each with the subtitle and the
  // change as Text parts. A card has no key of its own, so its id is its section and place in it.
  SemanticInfo semantics() const override { return semanticInfo(Role::List); }
  std::vector<SemanticPart> semanticParts() const override;
  ActionResult performPart(const std::string & id, const ActionRequest & request) override;

  bool keyDown(const KeyDown & e) {
    const bool used = view_.keyDown(e);
    if (used) drawLater();
    return used;
  }
  bool wheel(const Wheel & e) {
    const bool used = view_.wheel(e);
    if (used) drawLater();
    return used;
  }
  void setFocused(bool on) {
    if (focused_ == on) return;
    focused_ = on;
    render();
  }

  // Draws it now, if anything changed. The keys and the wheel wait for the next frame.
  void render() {
    draw_due_ = false;
    if (!hasPlane() || getDim().first <= 0 || getDim().second <= 0) return;
    // Only a draw asks for a frame: an owner may call this every frame.
    if (view_.render(getPlane().getStyles(), focused_)) invalidate();
  }

 protected:
  void onResize() override {
    view_.setArea(0, 0, getDim().first, getDim().second);
    render();
  }

 private:
  // Draws at the next frame, so that many steps taken at once are drawn once; at once in no widget tree, which hears of no frames.
  void drawLater() {
    if (!parent()) return render();
    draw_due_ = true;
    invalidate();
  }

  void init();

  CardView view_;
  Connection activated_;
  bool focused_ = false;
  bool draw_due_ = false;  // at the next frame
  bool on_bar_ = false;  // the left button went down on the scrollbar
};

}  // namespace cellui
