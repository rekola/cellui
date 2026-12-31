#include "TestFramework.h"

#include <cellui/Dial.h>
#include <cellui/Picture.h>
#include <cellui/SparklineImage.h>
#include <cellui/TraceImage.h>

#include "scene/GraphicsRasterizer.h"

#include <atomic>
#include <thread>
#include <vector>

using namespace cellui;

// What a drawing thread (a scope's writer) does: its own canvas contexts, text and lines, float and 8-bit. Each
// thread must get the pictures a single thread gets; run under ThreadSanitizer (CELLUI_ENABLE_TSAN) it also sees
// every unsynchronised access in canvas and cellui (the system's Cairo, Quartz or GDI+ it cannot see into).
namespace {

struct Pictures {
  std::vector<Picture> all;
  bool operator==(const Pictures & o) const {
    if (all.size() != o.all.size()) return false;
    for (size_t i = 0; i < all.size(); i++) {
      const Picture &a = all[i], &b = o.all[i];
      if (a.width != b.width || a.height != b.height || a.pixels != b.pixels || a.hdr != b.hdr || a.hdr_scale != b.hdr_scale || a.hdr_peak != b.hdr_peak) {
        return false;
      }
    }
    return true;
  }
};

Pictures drawEverything(const StyleProvider & styles) {
  Pictures out;
  std::vector<std::optional<SparklineReading>> bars;
  for (int i = 0; i < 16; i++) bars.push_back(SparklineReading{ static_cast<float>(i) / 15.0f, i == 9 ? 0.8f : 0.0f });
  SparklineLook look{ Color(10, 20, 30), std::nullopt, "dB" };
  out.all.push_back(sparkline_image::renderPicture(bars, look, 96, 48, styles, 1.0f, false, 16.0f));
  out.all.push_back(sparkline_image::renderPicture(bars, look, 96, 48, styles, 2.0f, true, 16.0f));
  DialReading reading{ "V", 0.4f, "40", false, {} };
  DialLook dial{ Color(10, 20, 30), Color(200, 200, 200) };
  out.all.push_back(rasterizeGraphics(*dial_image::record(reading, dial, 48, 48, 1.0f), false));
  std::vector<float> values;
  for (int i = 0; i < 64; i++) values.push_back(static_cast<float>(i % 17));
  TraceLook trace{ Color(10, 20, 30), Color(200, 100, 50) };
  out.all.push_back(trace_image::renderPicture(values, trace, 120, 40, 1.0f, false));
  out.all.push_back(trace_image::renderPicture(values, trace, 120, 40, 1.0f, true));
  const std::vector<TraceMark> marks{{0.5f, 0.5f, 5, Color(60, 80, 200), "3", Color(255, 255, 255)}};
  trace.marks = marks;
  trace.cursor = 0.2f;
  out.all.push_back(trace_image::renderPicture(values, trace, 120, 40, 1.5f, false));
  return out;
}

}  // namespace

TEST(drawing_on_other_threads_gives_the_pictures_one_thread_does) {
  StyleProvider styles;
  Pictures expected = drawEverything(styles);
  CHECK(expected.all.size() == 6);
  CHECK(!expected.all[0].pixels.empty());
  constexpr int kThreads = 4, kRounds = 20;
  std::atomic<int> different{ 0 };
  std::vector<std::thread> threads;
  for (int t = 0; t < kThreads; t++) {
    threads.emplace_back([&] {
      for (int i = 0; i < kRounds; i++) {
        if (!(drawEverything(styles) == expected)) different++;
      }
    });
  }
  for (std::thread & t : threads) t.join();
  CHECK(different.load() == 0);
}

TEST(drawing_on_a_thread_that_is_not_the_first_to_draw_starts_its_own_context) {
  // The first context ever made is on a thread other than the one that draws later: nothing in the
  // painters may hold on to a thread (a cache, a context).
  StyleProvider styles;
  Pictures first, again;
  std::thread a([&] { first = drawEverything(styles); });
  a.join();
  std::thread b([&] { again = drawEverything(styles); });
  b.join();
  CHECK(first == again);
  CHECK(first == drawEverything(styles));
}
