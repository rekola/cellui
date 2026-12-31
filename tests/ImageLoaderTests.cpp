#include "TestFramework.h"

#include <cellui/ImageLoader.h>

#include <array>
#include <cstring>
#include <fstream>
#include <future>

using namespace cellui;

namespace {
constexpr unsigned char grey[] = {
    137, 80, 78, 71, 13, 10, 26, 10, 0, 0, 0, 13, 73, 72, 68, 82, 0, 0, 0, 1,
    0, 0, 0, 1, 8, 0, 0, 0, 0, 58, 126, 155, 85, 0, 0, 0, 10, 73, 68, 65,
    84, 120, 218, 99, 80, 5, 0, 0, 39, 0, 38, 134, 5, 219, 125, 0, 0, 0, 0, 73,
    69, 78, 68, 174, 66, 96, 130,
};
constexpr unsigned char alpha[] = {
    137, 80, 78, 71, 13, 10, 26, 10, 0, 0, 0, 13, 73, 72, 68, 82, 0, 0, 0, 1,
    0, 0, 0, 1, 8, 4, 0, 0, 0, 181, 28, 12, 2, 0, 0, 0, 11, 73, 68, 65,
    84, 120, 218, 99, 80, 13, 0, 0, 0, 157, 0, 118, 125, 73, 66, 185, 0, 0, 0, 0,
    73, 69, 78, 68, 174, 66, 96, 130,
};
constexpr unsigned char rgb[] = {
    137, 80, 78, 71, 13, 10, 26, 10, 0, 0, 0, 13, 73, 72, 68, 82, 0, 0, 0, 1,
    0, 0, 0, 1, 8, 2, 0, 0, 0, 144, 119, 83, 222, 0, 0, 0, 12, 73, 68, 65,
    84, 120, 218, 99, 96, 102, 143, 2, 0, 0, 117, 0, 101, 169, 73, 50, 173, 0, 0, 0,
    0, 73, 69, 78, 68, 174, 66, 96, 130,
};
constexpr unsigned char rgba[] = {
    137, 80, 78, 71, 13, 10, 26, 10, 0, 0, 0, 13, 73, 72, 68, 82, 0, 0, 0, 1,
    0, 0, 0, 2, 8, 6, 0, 0, 0, 153, 129, 182, 39, 0, 0, 0, 18, 73, 68, 65,
    84, 120, 218, 99, 96, 102, 143, 98, 96, 56, 161, 193, 84, 15, 0, 6, 238, 1, 214, 12,
    175, 174, 168, 0, 0, 0, 0, 73, 69, 78, 68, 174, 66, 96, 130,
};
constexpr unsigned char jpeg[] = {
    255, 216, 255, 224, 0, 16, 74, 70, 73, 70, 0, 1, 1, 0, 0, 1, 0, 1, 0, 0,
    255, 219, 0, 67, 0, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1,
    1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1,
    1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1,
    1, 1, 1, 1, 1, 1, 1, 1, 1, 255, 219, 0, 67, 1, 1, 1, 1, 1, 1, 1,
    1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1,
    1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1,
    1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 255, 192,
    0, 17, 8, 0, 1, 0, 1, 3, 1, 34, 0, 2, 17, 1, 3, 17, 1, 255, 196, 0,
    21, 0, 1, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 9,
    255, 196, 0, 20, 16, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
    0, 0, 255, 196, 0, 21, 1, 1, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
    0, 0, 0, 9, 10, 255, 196, 0, 20, 17, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0,
    0, 0, 0, 0, 0, 0, 0, 255, 218, 0, 12, 3, 1, 0, 2, 17, 3, 17, 0, 63,
    0, 147, 224, 8, 245, 76, 63, 255, 217,
};

bool matches(const Picture & p, const char * expected, std::size_t n) {
  return !p.isHdr() && p.pixels.size() * 4 == n && std::memcmp(p.pixels.data(), expected, n) == 0;
}
}  // namespace

TEST(image_loader_preserves_straight_rgba_and_top_row_first) {
  CHECK(matches(decodeImage(grey), "\x25\x25\x25\xff", 4));
  CHECK(matches(decodeImage(alpha), "\x25\x25\x25\x50", 4));
  CHECK(matches(decodeImage(rgb), "\x03\x07\x5a\xff", 4));
  auto p = decodeImage(rgba);
  CHECK(p.width == 1 && p.height == 2);
  CHECK(matches(p, "\x03\x07\x5a\x00\xc8\x28\x02\x7f", 8));
  auto j = decodeImage(jpeg);
  CHECK(j.width == 1 && j.height == 1 && j.pixels.size() == 1);
  if (!j.pixels.empty()) {
    const auto * bytes = reinterpret_cast<const unsigned char *>(j.pixels.data());
    CHECK_NEAR(bytes[0], 200, 3);
    CHECK_NEAR(bytes[1], 40, 3);
    CHECK_NEAR(bytes[2], 2, 3);
    CHECK(bytes[3] == 255);
  }
}

TEST(image_loader_file_and_memory_agree) {
  const auto path = std::filesystem::temp_directory_path() / "cellui-test-loader.png";
  std::ofstream(path, std::ios::binary).write(reinterpret_cast<const char *>(rgba), sizeof rgba);
  CHECK(loadImage(path).pixels == decodeImage(rgba).pixels);
  CHECK(loadImage(path, {.max_bytes = 7}).pixels.empty());
  std::filesystem::remove(path);
  CHECK(loadImage(path).pixels.empty());
}

TEST(image_loader_checks_header_and_output_limits) {
  CHECK(decodeImage({}).pixels.empty());
  constexpr unsigned char junk[] = {1, 2, 3};
  CHECK(decodeImage(junk).pixels.empty());
  CHECK(decodeImage(std::span(rgba).first(sizeof rgba - 1)).pixels.empty());
  CHECK(decodeImage(std::span(jpeg).first(sizeof jpeg - 2)).pixels.empty());
  auto huge = std::to_array(rgba);
  huge[16] = 127;
  CHECK(decodeImage(huge).pixels.empty());
  CHECK(decodeImage(rgba, {.max_width = 0}).pixels.empty());
  CHECK(decodeImage(rgba, {.max_height = 1}).pixels.empty());
  CHECK(decodeImage(rgba, {.max_bytes = 7}).pixels.empty());
  CHECK(decodeImage(rgba, {1, 2, 8}).pixels.size() == 2);
}

TEST(image_loader_parallel_requests) {
  std::vector<std::future<bool>> jobs;
  for (int i = 0; i < 4; ++i) {
    jobs.push_back(std::async(std::launch::async, [] {
      for (int n = 0; n < 100; ++n)
        if (decodeImage(rgba).pixels.size() != 2 || decodeImage(jpeg).pixels.size() != 1) return false;
      return true;
    }));
  }
  for (auto & job : jobs) CHECK(job.get());
}
