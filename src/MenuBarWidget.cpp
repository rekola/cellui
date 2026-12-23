#include <cellui/MenuBarWidget.h>

namespace cellui {

void MenuBarWidget::init() {
  // Ahead of the focused widget, so the bar needs no focus of its own.
  key_ = root().on<KeyDown>([this](const KeyDown & e, EventContext &) { return took(bar_.keyDown(e)); }, Phase::capture);
  mouse_ = root().on<MouseUp>(
      [this](const MouseUp & e, EventContext &) { return e.button == 1 ? took(bar_.mouseUp(e.row, e.col)) : Handled::no; }, Phase::capture);
  wheel_ = root().on<Wheel>([this](const Wheel & e, EventContext &) { return e.dy != 0 ? took(bar_.wheel(e.dy > 0)) : Handled::no; },
                            Phase::capture);
  handle<StylesChanged>([this](const StylesChanged &, EventContext &) {
    redraw();
    return Handled::no;
  });
  handle<Resize>([this](const Resize &, EventContext &) {
    redraw();
    return Handled::no;
  });
}

}  // namespace cellui
