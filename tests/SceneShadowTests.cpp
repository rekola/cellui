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
  root.enableSceneShadow(true);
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
  first->resize(6, 12);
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

TEST(sceneshadow_composes_the_same_frame_as_the_planes) {
  Failures failures;
  StyleProvider styles;
  CellBuffer b(12, 40);
  BufferPlane root(b, styles);
  root.enableSceneShadow(true);
  root.setSmoothScroll(false);
  root.putstr(0, 0, "background");
  // A raised, bordered plane with rounded corners and a backdrop over it.
  auto dialog = root.createChild();
  dialog->resize(6, 20);
  dialog->move(3, 5);
  dialog->setElevation(2);
  dialog->setBorder(Color(255, 0, 0), 1.0);
  dialog->setCornerRadius(8);
  dialog->setBgColor(Color(10, 20, 30));
  dialog->putstr(1, 1, "dialog text");
  dialog->setLift(0.5f, false, true);
  dialog->putstr(2, 1, "lifted");
  auto scrim = root.createChild();
  scrim->resize(12, 40);
  scrim->setElevation(1);
  scrim->setScrim(true);
  Backdrop blur;
  blur.blur = 2;
  blur.dim = 0.3f;
  scrim->setBackdrop(blur);
  scrim->putstr(0, 0, " ");
  // A plane with a band, a blend and a translucent cell.
  auto strip = root.createChild();
  strip->resize(2, 10);
  strip->move(9, 20);
  Band band;
  band.row = 0;
  band.rows = 1;
  band.cols = 10;
  band.color = Color(255, 255, 0);
  band.alpha = 0.5f;
  strip->setBand(band);
  strip->setBgBlend(true);
  strip->setBgColor(Color(0, 80, 0));
  strip->putstr(0, 0, "strip");
  // A plane shifted by a part of a cell, and a hidden one.
  root.setSmoothScroll(true);
  auto scrolled = root.createChild();
  scrolled->resize(3, 8);
  scrolled->move(7, 1);
  scrolled->setScrollOffset(0.5, 0.25);
  scrolled->putstr(0, 0, "scrolled");
  auto hidden = root.createChild();
  hidden->resize(2, 2);
  hidden->setVisible(false);
  hidden->putstr(0, 0, "xx");
  root.refresh();
  dialog->setElevation(3);
  strip->moveToTop();
  root.refresh();
  CHECK(root.sceneShadowFrames() == 2);
  CHECK(root.sceneShadowMismatches() == 0);
  CHECK(failures.messages.empty());
}

#include <cellui/ImageSlot.h>

namespace {
Picture solidPicture(int width, int height, uint32_t value) {
  Picture p;
  p.width = width;
  p.height = height;
  p.pixels.assign(static_cast<size_t>(width) * static_cast<size_t>(height), value);
  return p;
}
}  // namespace

TEST(sceneshadow_composes_pictures_and_slots_like_the_planes) {
  Failures failures;
  StyleProvider styles;
  CellBuffer b(14, 40);
  BufferPlane root(b, styles);
  root.enableSceneShadow(true);
  root.setCellPixelSize(16, 8);
  // A plane's own picture, and a shared one fitted into a box.
  auto own = root.createChild();
  own->resize(4, 10);
  own->move(1, 1);
  own->putstr(0, 0, "text");
  own->drawImageAt(1, 2, std::vector<uint32_t>(16 * 32, 0xff00ff00u), 16, 32, 7);
  own->drawSharedImageFitted(0, 5, 3, 4, ImageKey{"icon", 3}, 8, 8, [] { return std::vector<uint32_t>(64, 0xff0000ffu); });
  // Slots: one with a picture, one with none yet, one on a plane that is shifted by part of a cell.
  auto host = root.createChild();
  host->resize(4, 12);
  host->move(6, 20);
  ImageSlot with_picture(*host, 0, 0, 2, 6);
  ImageSlot empty(*host, 2, 0, 1, 3);
  with_picture.setAllowed(true);
  ImageSlotWriter writer = with_picture.writer();
  CHECK(writer.publish(solidPicture(48, 32, 0xff112233u)));
  root.setSmoothScroll(true);
  auto scrolled = root.createChild();
  scrolled->resize(3, 10);
  scrolled->move(9, 2);
  scrolled->setScrollOffset(0.5, 0);
  ImageSlot in_scrolled(*scrolled, 0, 0, 2, 5);
  in_scrolled.setAllowed(true);
  ImageSlotWriter scrolled_writer = in_scrolled.writer();
  CHECK(scrolled_writer.publish(solidPicture(40, 32, 0xff445566u)));
  root.refresh();
  // The slot is cleared, another picture comes, and a blurred scrim goes over the first slot.
  with_picture.clear();
  CHECK(writer.publish(solidPicture(24, 16, 0xff778899u)));
  with_picture.setPauseUnderBackdrop(true);
  auto scrim = root.createChild();
  scrim->resize(14, 40);
  scrim->setElevation(2);
  Backdrop blur;
  blur.blur = 2;
  blur.dim = 0.2f;
  scrim->setBackdrop(blur);
  scrim->putstr(0, 0, " ");
  root.refresh();
  own->erase();
  empty.close();
  root.refresh();
  CHECK(root.sceneShadowFrames() == 3);
  CHECK(root.sceneShadowMismatches() == 0);
  CHECK(failures.messages.empty());
}
