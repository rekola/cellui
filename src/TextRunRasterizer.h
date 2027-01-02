#pragma once

// Sets and draws text in a font of the system's: in the proportional family at a size that fits a row of cells, or in the
// monospace one at the size the cells use. Proportional text is set by the text provider where it is built (text/), the
// rest through canvas. Measuring and drawing are the same code, so they agree. An object is used by one thread at a time;
// two threads have one each.

#include <cellui/PlaneInfo.h>
#include <cellui/TextMeasure.h>

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace cellui {

// SYSTEM is the text provider where it is built and the environment does not say CELLUI_TEXT=canvas.
enum class TextEngine { SYSTEM, CANVAS };

class TextRunRasterizer {
 public:
  // Null without a canvas backend to draw with. `scale` is the display's, pixels to a logical one.
  static std::unique_ptr<TextRunRasterizer> create(int cell_w, int cell_h, const std::string & proportional_family, const std::string & monospace_family,
                                                   double scale = 1.0, TextEngine engine = TextEngine::SYSTEM);
  ~TextRunRasterizer();

  int cellWidth() const { return cell_w_; }
  int cellHeight() const { return cell_h_; }
  // What proportional text keeps between itself and the edge it is set against, in pixels.
  int margin() const;

  // How wide `text` is set, in pixels.
  double width(const std::string & text, int weight, bool italic, TextFont font);
  // The same for a run, its emphasised and italic parts as they are drawn.
  double width(const TextRun & run);

  // The coverage of the run in a box of `rows` x `cols` cells, a byte a pixel: of its own text, and of its emphasised
  // parts. False when nothing can be drawn.
  bool draw(const TextRun & run, int rows, int cols, std::vector<uint8_t> & text, std::vector<uint8_t> & emphasis);

  // The same for a part of that box: `part.rows` x `part.cols` cells from (part.row, part.col) of it. The text is laid out
  // once for the whole box, so the parts of a box fit together.
  struct Part {
    int row, col, rows, cols;
  };
  bool draw(const TextRun & run, int rows, int cols, const Part & part, std::vector<uint8_t> & text, std::vector<uint8_t> & emphasis);
  // Whether the text of the run, in a box of `rows` x `cols`, may have ink in `part`.
  bool inked(const TextRun & run, int rows, int cols, const Part & part);

 private:
  struct Faces;
  explicit TextRunRasterizer(std::unique_ptr<Faces> faces, int cell_w, int cell_h);

  std::unique_ptr<Faces> faces_;
  int cell_w_, cell_h_;
};

// Measures as a TextRunRasterizer of these cells and families draws, with one of its own; the cells' own width without a
// canvas backend.
std::unique_ptr<TextMeasure> canvasTextMeasure(int cell_w, int cell_h, const std::string & proportional_family, const std::string & monospace_family,
                                               double scale = 1.0);

}  // namespace cellui
