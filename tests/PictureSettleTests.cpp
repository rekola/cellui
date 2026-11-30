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

TEST(moving_pictures_are_hidden_until_they_settle) {
  PictureSettle settle;
  const auto t0 = PictureSettle::TimePoint{} + std::chrono::seconds(10);
  CHECK(!settle.update({placed(1, 0, 0)}, t0));
  CHECK(!settle.update({placed(1, 0, 0)}, t0 + std::chrono::milliseconds(50)));
  // It moves: hidden, and it stays hidden while the delay has not passed.
  CHECK(settle.update({placed(1, 1, 0)}, t0 + std::chrono::milliseconds(100)));
  CHECK(settle.update({placed(1, 1, 0)}, t0 + std::chrono::milliseconds(300)));
  CHECK(settle.deadline().has_value());
  CHECK(!settle.due(t0 + std::chrono::milliseconds(300)));
  // A further move starts the delay again.
  CHECK(settle.update({placed(1, 2, 0)}, t0 + std::chrono::milliseconds(350)));
  CHECK(settle.update({placed(1, 2, 0)}, t0 + std::chrono::milliseconds(550)));
  CHECK(settle.due(t0 + std::chrono::milliseconds(600)));
  CHECK(!settle.update({placed(1, 2, 0)}, t0 + std::chrono::milliseconds(600)));
  CHECK(!settle.deadline().has_value());
}

TEST(a_new_picture_is_not_a_move_and_hiding_clears_its_cells) {
  PictureSettle settle;
  const auto t0 = PictureSettle::TimePoint{} + std::chrono::seconds(10);
  CHECK(!settle.update({placed(1, 0, 0)}, t0));
  CHECK(!settle.update({placed(1, 0, 0), placed(2, 3, 3)}, t0 + std::chrono::milliseconds(10)));
  CellBuffer frame(4, 4);
  CellBuffer::Cell cell = frame.at(0, 0);
  cell.image = 1;
  frame.put(0, 0, cell);
  std::vector<ImagePlacement> images{placed(1, 0, 0)};
  PictureSettle::hide(frame, images);
  CHECK(frame.at(0, 0).image == 0);
  CHECK(!images[0].image);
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
