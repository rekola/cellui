#include "TestFramework.h"

#include "win32/TextFormats.h"

#include <string>
#include <thread>
#include <vector>

using namespace cellui;

namespace {

constexpr const char * kTexts[] = {"MMMM", "iiii", "Hill, Mill and Hall", "H\xC3\xA4m\xC3\xA4l\xC3\xA4inen", "ends in spaces   ", "\xF0\x9F\x8E\xB5 x"};

}  // namespace

TEST(win32_text_measure_is_in_cells_and_proportional) {
  const auto measure = win32::textFormatsMeasure("Consolas", 11, 96, 8);
  const double wide = measure->width("MMMM", kPlainFace), narrow = measure->width("iiii", kPlainFace);
  CHECK(narrow > 0.0 && wide > narrow);
  CHECK(measure->width("MMMM", kBoldFace) >= wide);
  CHECK(measure->width("", kPlainFace) == 0.0);
  CHECK(measure->width("ab  ", kPlainFace) > measure->width("ab", kPlainFace));
  // A cell twice as wide holds twice as much.
  CHECK_NEAR(win32::textFormatsMeasure("Consolas", 11, 96, 16)->width("MMMM", kPlainFace) * 2, wide, 1e-6);
}

TEST(win32_text_as_wide_as_it_is_measured_is_drawn_whole) {
  // Measured with other formats than it is drawn with, as by two threads, and at another scale than the first.
  win32::TextFormats drawing("Consolas", 11, 96);
  drawing.setDpi(144);
  const auto measure = win32::textFormatsMeasure("Consolas", 11, 144, 12);
  for (const TextFace face : {kPlainFace, kBoldFace, kItalicFace, TextFace{600}}) {
    for (const char * text : kTexts) {
      const double cells = measure->width(text, face);
      win32::Com<IDWriteTextLayout> layout;
      CHECK(drawing.layout(text, drawing.format(TextFont::PROPORTIONAL, face.weight, face.slant == TextSlant::ITALIC), 1000.0f, 20.0f, layout));
      // With the margin of 2 logical pixels.
      CHECK_NEAR(cells * 12, win32::TextFormats::width(*layout.get()) + 3, 0.01);
    }
  }
}

TEST(win32_text_is_measured_on_one_thread_while_another_sets_it) {
  const auto measure = win32::textFormatsMeasure("Consolas", 11, 96, 8);
  auto textOf = [](int i) { return "Row " + std::to_string(i) + " \xE2\x99\xAF \xE2\x86\x92"; };  // with characters a font may lack
  std::vector<double> alone;
  for (int i = 0; i < 40; i++) alone.push_back(measure->width(textOf(i), kPlainFace));
  std::thread other([&] {
    win32::TextFormats formats("Consolas", 11, 96);
    for (int i = 0; i < 40; i++) {
      win32::Com<IDWriteTextLayout> layout;
      if (formats.layout(textOf(i), formats.format(TextFont::PROPORTIONAL, kWeightNormal, false), 300.0f, 20.0f, layout)) win32::TextFormats::width(*layout.get());
    }
  });
  bool same = true;
  for (int i = 0; i < 40; i++) same = same && measure->width(textOf(i), kPlainFace) == alone[static_cast<size_t>(i)];
  other.join();
  CHECK(same);
}
