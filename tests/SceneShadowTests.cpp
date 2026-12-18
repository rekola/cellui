#include "TestFramework.h"

#include <cellui/BufferPlane.h>

using namespace cellui;

namespace {
struct Failures {
  std::vector<std::string> messages;
  Failures() { BufferPlane::setSceneShadowFailure([this](const std::string & m) { messages.push_back(m); }); }
  ~Failures() { BufferPlane::setSceneShadowFailure(nullptr); }
};
}  // namespace

TEST(sceneshadow_mirrors_a_changing_plane_tree) {
  Failures failures;
  StyleProvider styles;
  CellBuffer b(10, 30);
  BufferPlane root(b, styles);
  CHECK(root.sceneShadowEnabled());
  root.refresh();
  auto first = root.createChild();
  first->resize(4, 10);
  first->move(1, 2);
  first->putstr(0, 0, "hello");
  auto second = root.createChild();
  second->resize(3, 6);
  second->setElevation(2);
  second->setBorder(Color(255, 0, 0), 1.5);
  second->putText(0, 0, 6, "text");
  auto grandchild = first->createChild();
  grandchild->resize(1, 3);
  grandchild->putstr(0, 0, "g");
  root.refresh();
  first->moveToTop();
  first->setVisible(false);
  second->setScrollOffset(0.25, 0);
  root.refresh();
  grandchild.reset();
  first->setVisible(true);
  first->erase();
  second.reset();
  root.resize(12, 40);
  root.refresh();
  CHECK(root.sceneShadowChecks() == 4);
  CHECK(root.sceneShadowMismatches() == 0);
  CHECK(failures.messages.empty());
}

TEST(sceneshadow_can_be_turned_off_and_on) {
  StyleProvider styles;
  CellBuffer b(4, 10);
  BufferPlane root(b, styles);
  root.enableSceneShadow(false);
  root.refresh();
  CHECK(!root.sceneShadowEnabled());
  CHECK(root.sceneShadowChecks() == 0);
  auto child = root.createChild();
  child->resize(2, 2);
  root.enableSceneShadow(true);
  root.refresh();
  CHECK(root.sceneShadowChecks() == 1);
  CHECK(root.sceneShadowMismatches() == 0);
}
