#include <cellui/Reader.h>
#include "TestFramework.h"

#include <cellui/SurfacePlane.h>
#include <cellui/TestBackend.h>

using namespace cellui;
using cellui::test::TestBackend;

namespace {

// What an application does with a terminal: draw on a root plane, present.
void draw(TestBackend & t, SurfacePlane & root, CellBuffer & screen, const std::string & focus = "") {
  root.refresh();
  FrameInfo info;
  info.planes = root.describe();
  info.focus = focus;
  t.present(screen, {}, root.images(), &info);
}

}  // namespace

TEST(testbackend_reports_its_size_and_wants_frame_info) {
  TestBackend t(5, 20);
  CHECK(t.rows() == 5);
  CHECK(t.cols() == 20);
  CHECK(t.wantsFrameInfo());
  CHECK(!t.nextDeadline());
}

TEST(testbackend_fullscreen_is_kept_and_a_default_backend_has_none) {
  TestBackend t(5, 20);
  CHECK(!t.fullscreen());
  CHECK(t.setFullscreen(true));
  CHECK(t.fullscreen());
  CHECK(t.setFullscreen(false));
  CHECK(!t.fullscreen());
}

TEST(testbackend_hands_its_input_to_the_handler_in_the_loops_next_turn) {
  TestBackend t;
  std::vector<int> got;
  t.pushKey('a');  // from before there was a handler
  CHECK(!t.eventLoop().iterate(false));
  t.setEventHandler([&](const BackendEvent & e) { got.push_back(e.input.getId()); });
  t.pushKey(Key::Up, kModCtrl);
  CHECK(t.eventLoop().iterate(true));
  CHECK((got == std::vector<int>{ 'a', Key::Up }));
  CHECK(!t.eventLoop().iterate(false));
  t.setEventHandler(nullptr);
  t.pushKey('b');
  CHECK(!t.eventLoop().iterate(false));
  CHECK(t.poll().size() == 1);
}

TEST(testbackend_events_behind_the_one_that_opened_a_dialog_reach_the_dialog_and_those_behind_its_end_do_not) {
  TestBackend t;
  EventLoop & loop = t.eventLoop();
  std::string log;
  t.setEventHandler([&](const BackendEvent & e) {
    log += std::to_string(loop.depth()) + static_cast<char>(e.input.getId()) + " ";
    if (e.input.getId() == 'o') loop.run();
    if (e.input.getId() == 'c') loop.quit();
  });
  t.pushText("aobcd");
  CHECK(loop.iterate(false));  // depth 0: the dialog's is the only run
  CHECK(log == "0a 0o 1b 1c 0d ");
}

TEST(testbackend_text_mouse_paste_resize_and_end) {
  TestBackend t(10, 10);
  t.pushText("a\xC3\xA4");
  t.pushMouse(3, 4, Key::Button1);
  t.pushPaste("hello");
  t.resize(20, 30);
  t.pushEnd();
  auto e = t.poll();
  CHECK(e.size() == 6);
  CHECK(e[0].input.getId() == 'a');
  CHECK(e[1].input.getId() == 0xE4);
  CHECK(e[2].type == BackendEvent::Type::INPUT);
  CHECK(e[2].input.getY() == 3 && e[2].input.getX() == 4 && e[2].input.getId() == Key::Button1);
  CHECK(e[3].type == BackendEvent::Type::PASTE && e[3].text == "hello");
  CHECK(e[4].type == BackendEvent::Type::RESIZE && e[4].rows == 20 && e[4].cols == 30);
  CHECK(e[5].type == BackendEvent::Type::CLOSE);
  CHECK(t.rows() == 20 && t.cols() == 30);
}

TEST(testbackend_keeps_the_presented_frame) {
  TestBackend t(3, 10);
  StyleProvider styles;
  CellBuffer screen(3, 10);
  SurfacePlane root(screen, styles);
  root.putstr(0, 1, "hi");
  CHECK(t.frameCount() == 0);
  draw(t, root, screen);
  CHECK(t.frameCount() == 1);
  CHECK(t.text() == " hi\n");
  t.redraw();
  CHECK(t.redrawCount() == 1);
}

TEST(testbackend_frame_gives_text_styles_planes_and_focus) {
  TestBackend t(2, 8);
  StyleProvider styles;
  CellBuffer screen(2, 8);
  SurfacePlane root(screen, styles);
  root.setFgColor(255, 0, 0);
  root.putstr(0, 0, "ab", kBoldFace);
  root.setFgColor(0, 255, 0);
  root.putstr(0, 2, "c");
  auto child = root.createChild();
  child->setDebugLabel("box");
  child->resize(1, 3);
  child->move(1, 2);
  child->putstr(0, 0, "xyz");
  draw(t, root, screen, "editor");

  CHECK(t.text() == "abc\n  xyz\n");
  CHECK(t.frame().at(0, 0).bold() && t.frame().at(0, 0).fg && t.frame().at(0, 0).fg->getRed() == 255);
  CHECK(!t.frame().at(0, 2).bold() && t.frame().at(0, 2).fg && t.frame().at(0, 2).fg->getGreen() == 255);
  CHECK(t.info().focus == "editor");
  CHECK(t.info().planes.children.size() == 1);
  const auto & box = t.info().planes.children[0];
  CHECK(box.name == "box");
  CHECK(box.y == 1 && box.x == 2 && box.rows == 1 && box.cols == 3 && box.visible);
}

TEST(testbackend_frame_reports_the_cursor_and_images) {
  TestBackend t(2, 4);
  StyleProvider styles;
  CellBuffer screen(2, 4);
  SurfacePlane root(screen, styles);
  root.setCellPixelSize(10, 5);
  root.drawImageAt(0, 1, std::vector<uint32_t>(10 * 5 * 2, 0xFF0000FFu), 10, 10);
  Reader reader(root);
  reader.showReader("", 1, 0, 1, 4, "ab", std::nullopt);
  root.refresh();
  FrameInfo info;
  info.planes = root.describe();
  auto at = root.cursorPosition();
  CHECK(at.has_value());
  t.present(screen, { true, at->first, at->second }, root.images(), &info);

  CHECK(t.cursor().visible && t.cursor().y == 1 && t.cursor().x == 2);
  CHECK(t.images().size() == 1);
  CHECK(t.images()[0].row == 0 && t.images()[0].col == 1);
  CHECK(t.images()[0].image->width == 10 && t.images()[0].image->height == 10);
  // The cells the image covers are marked with its index + 1.
  CHECK(t.frame().at(0, 1).image == 1);
  CHECK(t.frame().at(0, 0).image == 0);
  // The reader is open on the plane showReader() was called on.
  CHECK(t.info().planes.reader);
}

TEST(testbackend_reports_no_hdr_until_told_and_says_when_it_changes) {
  TestBackend t(4, 10);
  CHECK(!t.display().hdr);
  HdrInfo hdr;
  hdr.available = true;
  hdr.peak = 4.0f;
  hdr.sdr_white_nits = 203.0f;
  hdr.gamut = Gamut::REC2020;
  t.setHdr(hdr);
  auto e = t.poll();
  CHECK(e.size() == 1 && e[0].type == BackendEvent::Type::DISPLAY);
  CHECK(t.display().hdr && *t.display().hdr == hdr);
  t.setHdr(std::nullopt);
  e = t.poll();
  CHECK(e.size() == 1 && e[0].type == BackendEvent::Type::DISPLAY);
  CHECK(!t.display().hdr);
}

TEST(testbackend_sdr_frame_is_the_frame_clipped_to_srgb) {
  TestBackend t(2, 6);
  CellBuffer f(2, 6);
  CellBuffer::Style led;
  led.fg = Color("color(rec2020 0 1 0)");
  led.bg = Color(200, 30, 30) * 6.0f;
  f.write(0, 0, "x", led);
  t.present(f);
  // The frame holds what was drawn; the clipped copy what a terminal shows.
  CHECK(*t.frame().at(0, 0).bg == *led.bg);
  CellBuffer sdr = t.sdrFrame();
  CHECK(sdr.at(0, 0).text == "x");
  auto bg = led.bg->toSrgb8();
  CHECK(*sdr.at(0, 0).bg == Color(bg[0], bg[1], bg[2]));
  auto fg = led.fg->toSrgb8();
  CHECK(*sdr.at(0, 0).fg == Color(fg[0], fg[1], fg[2]));
  CHECK(!sdr.at(1, 3).fg && !sdr.at(1, 3).bg);
}
