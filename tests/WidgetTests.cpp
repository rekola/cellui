#include "TestFramework.h"

#include <cellui/Widget.h>

#include <string>

using namespace cellui;

namespace {

// Records what is drawn; every other plane operation does nothing.
class RecordingPlane : public Plane {
 public:
  explicit RecordingPlane(const StyleProvider & styles) : Plane(nullptr, styles) { }

  explicit RecordingPlane(Plane & parent) : Plane(parent) {}

  std::string drawn;
  int fg_red = -1;

  using Plane::setFgColor;
  using Plane::setBgColor;
  void setFgColor(const Color & color) override { fg_red = color.getRed(); }
  void setBgColor(const Color &) override { }
  void setUnderline(bool) override { }
  void erase() override { drawn.clear(); }
  void putstr(int, int, const std::string & s, const TextFace &) override { drawn += s; }
  std::unique_ptr<Plane> createChild() override { return std::make_unique<RecordingPlane>(static_cast<Plane &>(*this)); }
  void drawBorder() override { }
  void refresh() override { }
};

class Probe : public Widget {
 public:
  explicit Probe(Plane & parent) : Widget(parent) {
    commands_.define("hello", [this] { hello++; });
    commands_.define("prefixed", [this] { prefixed++; });
    keymap_.bind(KeyStroke::pack('h', false, false, false, false), Command{"hello"});
    auto ctrl_x = KeyStroke::pack('x', true, false, false, false);
    keymap_.bindPrefixed(ctrl_x, KeyStroke::pack('p', false, false, false, false), Command{"prefixed"});
    assertCommandBindingsValid();
  }
  bool press(int id, bool ctrl = false) {
    return dispatchCommand(Input(id, 0, 0, false, false, ctrl, false, Input::Kind::PRESS));
  }
  bool release(int id) {
    return dispatchCommand(Input(id, 0, 0, false, false, false, false, Input::Kind::RELEASE));
  }
  void onResize() override { resized++; }
  int hello = 0, prefixed = 0, resized = 0;
};

}  // namespace

TEST(element_draws_through_its_plane_and_chains) {
  StyleProvider styles;
  RecordingPlane root(styles);
  Probe p(root);
  p.setFgColor(Color("#102030")).putstr(0, 0, "ab").putstr(0, 2, 'c');
  CHECK(p.getDim() == std::pair(0, 0));
  p.resize(3, 4);
  CHECK(p.getDim() == std::pair(3, 4));
  CHECK(p.resized == 1);
}

TEST(element_dispatches_bound_shortcuts_but_not_releases) {
  StyleProvider styles;
  RecordingPlane root(styles);
  Probe p(root);
  CHECK(p.press('h'));
  CHECK(p.hello == 1);
  CHECK(!p.release('h'));
  CHECK(p.hello == 1);
  CHECK(!p.press('q'));
}

TEST(element_prefix_sequence_consumes_the_next_key) {
  StyleProvider styles;
  RecordingPlane root(styles);
  Probe p(root);
  CHECK(p.press('x', true));
  CHECK(p.press('p'));
  CHECK(p.prefixed == 1);
  // A prefix followed by an unbound key aborts the sequence and swallows the key.
  CHECK(p.press('x', true));
  CHECK(p.press('h'));
  CHECK(p.hello == 0);
  CHECK(p.press('h'));
  CHECK(p.hello == 1);
}

TEST(plane_knows_the_widget_that_owns_it) {
  StyleProvider styles;
  RecordingPlane root(styles);
  CHECK(root.ownerTag() == 0);

  struct Owned : Widget {
    explicit Owned(Plane & parent) : Widget(parent) { }
    Plane & plane() { return getPlane(); }
    void swap(std::unique_ptr<Plane> & other) { swapPlane(other); }
  };
  Owned a(root);
  Plane * first = &a.plane();
  const uint64_t tag = first->ownerTag();
  CHECK(tag != 0);

  // A plane swapped in takes the widget as its owner; the one swapped out
  // keeps it, since the widget still draws on both.
  auto spare = root.createChild();
  CHECK(spare->ownerTag() == 0);
  a.swap(spare);
  CHECK(a.plane().ownerTag() == tag);
  CHECK(spare.get() == first && first->ownerTag() == tag);
}

TEST(plane_less_widgets_use_ui_context_and_keep_own_properties) {
  auto context = std::make_shared<UiContext>(std::make_shared<int>(17));
  context->setKeymapProfile(KeymapProfile::DESKTOP);
  int invoked = 0;
  context->setCommandInvoker([&](const Command & command) {
    if (command.name != "test") return false;
    ++invoked;
    return true;
  });
  Widget root;
  Widget child(ChildOf{root});
  root.setUiContext(context);
  child.setName("editor").setTooltip("Help").setCapsLockKey(true);
  CHECK(child.name() == "editor");
  CHECK(child.tooltip() == "Help");
  CHECK(child.capsLockKey());
  CHECK(child.uiContext() == context);
  CHECK(child.uiContext()->keymapProfile() == KeymapProfile::DESKTOP);
  CHECK(*std::static_pointer_cast<int>(child.uiContext()->appContext()) == 17);
  CHECK(child.invokeCommand(Command{"test"}));
  CHECK(invoked == 1);
}
