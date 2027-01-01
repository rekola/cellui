#include "TestFramework.h"

#include <cellui/CellSlot.h>
#include <cellui/Graphics.h>
#include <cellui/SurfacePlane.h>
#include <cellui/term/CellCharts.h>
#include <cellui/term/CellGraphics.h>
#include <cellui/term/SubcellGlyphs.h>
#include <cellui/Utf8.h>

#include "Presenter.h"
#include "scene/SceneCompositor.h"

#include <cmath>

using namespace cellui;

namespace {

Picture picture(int w, int h, std::vector<uint32_t> pixels) {
  Picture p;
  p.width = w;
  p.height = h;
  p.pixels = std::move(pixels);
  return p;
}

bool nearColor(const std::optional<Color> & actual, const Color & expected) {
  if (!actual) return false;
  const auto a = actual->toSrgb8(), b = expected.toSrgb8();
  for (size_t i = 0; i < a.size(); ++i)
    if (std::abs(int(a[i]) - int(b[i])) > 1) return false;
  return true;
}

constexpr int cw = graphics::kReferenceCellWidth, ch = graphics::kReferenceCellHeight;

}  // namespace

TEST(terminal_graphics_draw_image_selects_the_block_glyph_at_the_backend) {
  const uint32_t red = Image::pack(255, 0, 0), blue = Image::pack(0, 0, 255);
  graphics::Context ctx(cw, ch);
  ctx.imageSmoothingEnabled = false;
  ctx.drawImage(picture(2, 3, {red, blue, blue, blue, blue, blue}), 0, 0, cw, ch);
  const auto list = std::move(ctx).finish();
  const auto sextant = term::cellGraphicsRenderer(true)(*list, cw, ch, Color());
  const auto quadrant = term::cellGraphicsRenderer(false)(*list, cw, ch, Color());
  CHECK(sextant && quadrant);
  if (!sextant || !quadrant) return;
  CHECK(sextant->at(0, 0).text == utf8::encodeCodepoint(term::sextantCodepoint(1)));
  CHECK(nearColor(sextant->at(0, 0).fg, Color(255, 0, 0)));
  CHECK(nearColor(sextant->at(0, 0).bg, Color(0, 0, 255)));
  CHECK(quadrant->at(0, 0).text == utf8::encodeCodepoint(term::kQuadrantCodepoints[1]));
}

TEST(terminal_graphics_labels_use_the_mean_of_each_cell_not_a_block_color) {
  const uint32_t w = Image::pack(255, 255, 255), k = Image::pack(0, 0, 0), b = Image::pack(0, 0, 255);
  graphics::Context ctx(2 * cw, ch);
  ctx.drawImage(picture(4, 3, {w,k,b,b, w,k,b,b, w,k,b,b}), 0, 0, 2 * cw, ch);
  ctx.textBaseline = graphics::TextBaseline::MIDDLE;
  ctx.fillStyle = graphics::Ink{Color(255, 255, 255), 0.5f};
  ctx.fillTextClamped("AB", 0, ch / 2.0, 0);
  const auto drawing = std::move(ctx).finish();
  for (bool sextants : {false, true}) {
    const auto cells = term::cellGraphicsRenderer(sextants)(*drawing, cw, ch, Color());
    CHECK(cells && cells->at(0, 0).text == "A" && cells->at(0, 1).text == "B");
    if (!cells) continue;
    const Color mean = Color::linear(0.5f, 0.5f, 0.5f);
    CHECK(nearColor(cells->at(0, 0).bg, mean));
    CHECK(nearColor(cells->at(0, 1).bg, Color(0, 0, 255)));
    CHECK(nearColor(cells->at(0, 0).fg, mean.mix(Color(255, 255, 255), 0.5f)));
    CHECK(nearColor(cells->at(0, 1).fg, Color(0, 0, 255).mix(Color(255, 255, 255), 0.5f)));
  }
}

TEST(terminal_graphics_area_sampling_preserves_a_peak_between_sample_centres) {
  std::vector<uint32_t> values(12, Image::pack(0, 0, 0));
  values[0] = Image::pack(255, 255, 255);
  graphics::Context ctx(cw, ch);
  ctx.imageSmoothingEnabled = false;
  ctx.drawImage(picture(12, 1, std::move(values)), 0, 0, cw, ch);
  const auto list = std::move(ctx).finish();
  const auto cells = term::cellGraphicsRenderer(true)(*list, cw, ch, Color());
  CHECK(cells && cells->at(0, 0).text == utf8::encodeCodepoint(term::sextantCodepoint(21)));
  if (!cells) return;
  CHECK(nearColor(cells->at(0, 0).fg, Color::linear(1.0f / 6, 1.0f / 6, 1.0f / 6)));
  CHECK(nearColor(cells->at(0, 0).bg, Color()));
}

TEST(terminal_graphics_clamps_labels_and_keeps_wide_and_combining_glyphs_whole) {
  graphics::Context ctx(4 * cw, ch);
  ctx.drawImage(picture(1, 1, {Image::pack(20, 30, 40)}), 0, 0, 4 * cw, ch);
  ctx.textBaseline = graphics::TextBaseline::MIDDLE;
  ctx.fillTextClamped("界é", 4 * cw, ch / 2.0, 1);
  auto list = std::move(ctx).finish();
  const auto cells = term::cellGraphicsRenderer(true)(*list, cw, ch, Color());
  CHECK(cells);
  if (!cells) return;
  CHECK(cells->at(0, 1).text == "界" && cells->at(0, 2).continuation);
  CHECK(cells->at(0, 3).text == "é");
}

TEST(terminal_graphics_heatmap_widget_publishes_and_composes_without_picture_pixels) {
  StyleProvider style;
  SurfacePlane root(6, 10, style);
  auto chart = term::cellCharts(true)->heatmap(root, 2, 2);
  chart->resize(4, 8);
  chart->setGrid({0, 0, 1, 1}, {1, 1, 1, 1});
  chart->setLabels({{0.5f, 1, "TOP", 0.5f, 1}});
  chart->commit();
  root.flushScene();
  auto state = root.sceneOwner().state();
  size_t lists = 0;
  for (const auto & node : state.nodes) {
    if (const auto * content = std::get_if<scene::GraphicsContent>(&node.content)) {
      ++lists;
      CHECK(content->recording && content->recording->commands().size() == 2);
      CHECK(node.size.rows == 4 && node.size.cols == 8);
    }
  }
  CHECK(lists == 1 && state.display.cell_width == 0);
  scene::SceneCompositor compositor(term::cellGraphicsRenderer(true));
  auto frame = compositor.compose(state.nodes, state.display);
  CHECK(frame.placements.empty());
  CHECK(frame.cells.toPlainText().find("TOP") != std::string::npos);
  CHECK(frame.cells.at(0, 0).bg && frame.cells.at(3, 0).bg && frame.cells.at(0, 0).bg != frame.cells.at(3, 0).bg);
  CHECK(CellBuffer::isBlank(frame.cells.at(4, 0)));
}

TEST(terminal_graphics_picture_placement_clips_and_caches_with_the_other_cells) {
  StyleProvider style;
  SurfacePlane root(4, 8, style);
  auto child = root.createChild();
  child->resize(3, 5);
  child->move(1, 2);
  graphics::Context ctx(4 * cw, 3 * ch);
  ctx.drawImage(picture(1, 1, {Image::pack(200, 30, 10)}), 0, 0, 4 * cw, 3 * ch);
  auto list = std::move(ctx).finish();
  child->drawGraphicsAt(0, 1, list, 1, 1, 2);
  root.flushScene();
  auto state = root.sceneOwner().state();
  int renders = 0;
  auto terminal = term::cellGraphicsRenderer(true);
  scene::SceneCompositor compositor([&](const Graphics & g, int w, int h, const Color & bg) {
    ++renders;
    return terminal(g, w, h, bg);
  });
  auto frame = compositor.compose(state.nodes, state.display);
  CHECK(renders == 1 && frame.placements.empty());
  CHECK(CellBuffer::isBlank(frame.cells.at(1, 3)));
  CHECK(nearColor(frame.cells.at(2, 3).bg, Color(200, 30, 10)));
  CHECK(nearColor(frame.cells.at(2, 6).bg, Color(200, 30, 10)));
  CHECK(CellBuffer::isBlank(frame.cells.at(2, 7)) && CellBuffer::isBlank(frame.cells.at(3, 3)));
  auto next = compositor.compose(state.nodes, state.display);
  CHECK(renders == 1 && next.cells.at(2, 3) == frame.cells.at(2, 3));
  // Scrolled by a row and a column, the picture and its clip move with the plane's cells.
  for (auto & node : state.nodes) {
    if (node.size.rows != 3 || node.size.cols != 5) continue;
    node.scroll.glide = ScrollGlide{{Glide::rest(1), 0, 0, 1}, {Glide::rest(1), 0, 0, 1}};
  }
  auto scrolled = compositor.compose(state.nodes, state.display);
  CHECK(nearColor(scrolled.cells.at(1, 2).bg, Color(200, 30, 10)));
  CHECK(nearColor(scrolled.cells.at(1, 5).bg, Color(200, 30, 10)));
  CHECK(CellBuffer::isBlank(scrolled.cells.at(1, 6)) && CellBuffer::isBlank(scrolled.cells.at(2, 2)));
}

TEST(terminal_graphics_cell_slot_is_rendered_and_consumed_by_the_presenter) {
  StyleProvider style;
  SurfacePlane root(4, 8, style);
  CellSlot slot(root, 1, 2, 2, 4);
  auto writer = slot.writer();
  slot.setAllowed(true);
  root.flushScene();
  graphics::Context ctx(4 * cw, 2 * ch);
  ctx.drawImage(picture(1, 1, {Image::pack(200, 30, 10)}), 0, 0, 4 * cw, 2 * ch);
  ctx.textBaseline = graphics::TextBaseline::MIDDLE;
  ctx.fillStyle = Color(255, 255, 255);
  ctx.fillText("label", 0, ch / 2);
  CHECK(writer.publish(std::move(ctx).finish()));
  CHECK(!writer.wanted());
  auto presenter = makePresenter(term::cellGraphicsRenderer(true));
  CellBuffer cells(4, 8);
  presenter->present(root.sceneOwner(), cells, {});
  CHECK(writer.wanted());
  CHECK(cells.at(1, 2).text == "l" && cells.at(1, 5).text == "e");
  CHECK(nearColor(cells.at(2, 2).bg, Color(200, 30, 10)));
  CHECK(CellBuffer::isBlank(cells.at(1, 6)));
}

TEST(terminal_graphics_samples_markers_and_alpha_before_quantization) {
  // A half-transparent white image over black, with a white marker in
  // the top-left sextant. The label sees the mean of all six samples.
  graphics::Context ctx(cw, ch);
  ctx.drawImage(picture(1, 1, {Image::pack(255, 255, 255, 128)}), 0, 0, cw, ch);
  ctx.fillStyle = Color(255, 255, 255);
  ctx.fillRect(-cw / 2.0, -ch / 3.0, cw, 2 * ch / 3.0);
  ctx.textBaseline = graphics::TextBaseline::MIDDLE;
  ctx.fillText("X", 0, ch / 2.0);
  auto list = std::move(ctx).finish();
  const auto cells = term::cellGraphicsRenderer(true)(*list, cw, ch, Color());
  CHECK(cells && cells->at(0, 0).text == "X");
  if (!cells) return;
  const float a = 128.0f / 255;
  const float mean = (1 + 5 * a) / 6;
  CHECK(nearColor(cells->at(0, 0).bg, Color::linear(mean, mean, mean)));
}
