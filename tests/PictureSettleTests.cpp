#include "TestFramework.h"

#include <cellui/term/ImageEncoder.h>
#include <cellui/term/PictureSettle.h>

using namespace cellui;
using namespace cellui::term;

namespace {

ImagePlacement placed(uint64_t key, int row, int col, std::shared_ptr<const Image> image = nullptr) {
  ImagePlacement p;
  if (!image) {
    auto img = std::make_shared<Image>();
    img->width = 2;
    img->height = 2;
    img->pixels.assign(4, Image::pack(1, 2, 3));
    image = img;
  }
  p.image = image;
  p.key = key;
  p.row = row;
  p.col = col;
  return p;
}

}  // namespace

namespace {
using ms = std::chrono::milliseconds;
const auto kT0 = PictureSettle::TimePoint{} + std::chrono::seconds(10);

bool hidden(const PictureSettle & settle, const std::vector<ImagePlacement> & images) {
  CellBuffer frame(10, 10);
  std::vector<ImagePlacement> copy = images;
  settle.hide(frame, copy);
  return !copy[0].image;
}
}  // namespace

TEST(a_single_move_hides_nothing) {
  PictureSettle settle;
  CHECK(!settle.update({placed(1, 0, 0)}, kT0));
  CHECK(!settle.update({placed(1, 1, 0)}, kT0 + ms(100)));
  CHECK(!settle.update({placed(1, 1, 0)}, kT0 + ms(400)));
  // A move long after the last is a single one again.
  CHECK(!settle.update({placed(1, 5, 0)}, kT0 + ms(900)));
  CHECK(!settle.deadline().has_value());
}

TEST(continuous_moves_hide_until_they_settle) {
  PictureSettle settle;
  CHECK(!settle.update({placed(1, 0, 0)}, kT0));
  CHECK(!settle.update({placed(1, 1, 0)}, kT0 + ms(50)));
  CHECK(settle.update({placed(1, 2, 0)}, kT0 + ms(100)));
  CHECK(hidden(settle, {placed(1, 2, 0)}));
  CHECK(settle.update({placed(1, 2, 0)}, kT0 + ms(300)));
  CHECK(!settle.due(kT0 + ms(300)));
  // A further move starts the delay again (the gap between the last two moves was 250 ms: 375 ms to settle).
  CHECK(settle.update({placed(1, 3, 0)}, kT0 + ms(350)));
  CHECK(settle.update({placed(1, 3, 0)}, kT0 + ms(650)));
  CHECK(settle.deadline().has_value());
  CHECK(!settle.due(kT0 + ms(700)));
  CHECK(settle.due(kT0 + ms(730)));
  CHECK(!settle.update({placed(1, 3, 0)}, kT0 + ms(730)));
  CHECK(!settle.deadline().has_value());
}

TEST(a_slow_terminal_scrolls_continuously_too) {
  // Frames 400 ms apart, as a terminal slow at Sixel gives: the second move hides, and the pictures do not come
  // back between two frames of the scroll but 1.5 gaps after the last.
  PictureSettle settle;
  CHECK(!settle.update({placed(1, 0, 0)}, kT0));
  CHECK(!settle.update({placed(1, 1, 0)}, kT0 + ms(100)));
  CHECK(settle.update({placed(1, 2, 0)}, kT0 + ms(500)));
  CHECK(hidden(settle, {placed(1, 2, 0)}));
  CHECK(!settle.due(kT0 + ms(900)));
  CHECK(settle.update({placed(1, 3, 0)}, kT0 + ms(900)));
  CHECK(!settle.due(kT0 + ms(1400)));
  CHECK(settle.due(kT0 + ms(1500)));
  // Moves further apart than kMaxMoveGap are single steps.
  PictureSettle slow;
  CHECK(!slow.update({placed(1, 0, 0)}, kT0));
  CHECK(!slow.update({placed(1, 1, 0)}, kT0 + ms(100)));
  CHECK(!slow.update({placed(1, 2, 0)}, kT0 + ms(800)));
}

TEST(a_picture_that_stays_put_stays_visible) {
  PictureSettle settle;
  std::vector<ImagePlacement> frame0{placed(1, 0, 0), placed(2, 5, 5)};
  CHECK(!settle.update(frame0, kT0));
  CHECK(!settle.update({placed(1, 1, 0), placed(2, 5, 5)}, kT0 + ms(50)));
  std::vector<ImagePlacement> moving{placed(1, 2, 0), placed(2, 5, 5)};
  CHECK(settle.update(moving, kT0 + ms(100)));
  CellBuffer frame(10, 10);
  CellBuffer::Cell a = frame.at(0, 0), b = frame.at(5, 5);
  a.image = 1;
  b.image = 2;
  frame.put(0, 0, a);
  frame.put(5, 5, b);
  settle.hide(frame, moving);
  CHECK(!moving[0].image);
  CHECK(moving[1].image);
  CHECK(frame.at(0, 0).image == 0);
  CHECK(frame.at(5, 5).image == 2);
  // One that appears during the run is hidden too.
  std::vector<ImagePlacement> more{placed(1, 3, 0), placed(2, 5, 5), placed(3, 7, 7)};
  CHECK(settle.update(more, kT0 + ms(150)));
  settle.hide(frame, more);
  CHECK(!more[2].image);
  CHECK(more[1].image);
}

TEST(an_icon_keeps_its_colours_on_a_slow_link) {
  ImageEncoder::Profile profile;
  profile.protocol = PixelProtocol::SIXEL;
  profile.cell_px_height = 6;
  profile.cell_px_width = 2;
  profile.sixel_registers = 16;
  profile.sixel_registers_total = 256;
  // 40 distinct colours in one picture.
  auto picture = std::make_shared<Image>();
  picture->width = 2;
  picture->height = 120;
  for (int i = 0; i < 240; i++) picture->pixels.push_back(Image::pack(static_cast<uint8_t>(i), static_cast<uint8_t>(255 - i), 40));
  auto registers = [&](const char * kind) {
    ImageEncoder enc(profile);
    enc.setPictureQuality(PictureQuality::LOW);
    ImagePlacement p = placed(1, 0, 0, picture);
    p.shared = ImageKey{kind, 1};
    CellBuffer frame(30, 4);
    for (int r = 0; r < 20; r++) {
      CellBuffer::Cell c = frame.at(r, 0);
      c.image = 1;
      frame.put(r, 0, c);
    }
    std::string out = enc.encode(frame, {p}, false);
    size_t n = 0;
    for (size_t i = out.find(";2;"); i != std::string::npos; i = out.find(";2;", i + 1)) n++;
    return n;
  };
  CHECK(registers("icon") > registers("dial"));
}
