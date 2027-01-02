#include "TestFramework.h"

#include <cellui/ScrollBody.h>
#include <cellui/StyleProvider.h>
#include <cellui/SurfacePlane.h>
#include <cellui/TextMeasure.h>
#include <cellui/Utf8.h>
#include <cellui/term/FrameEncoder.h>

#include <algorithm>
#include <cstdlib>
#include <random>
#include <string>
#include <vector>

using namespace cellui;
using namespace cellui::term;

namespace {

// A terminal that follows the text sizing protocol's rules for what is written over a block: enough of one for what
// the encoder sends. A wide character is a block one row high, which the same rules cover.
class Screen {
 public:
  struct Cell {
    std::string text = " ", style, bg;
    int block = 0;  // 0: none; else the same number in every cell of one
    int dr = 0, dc = 0, rows = 1, cols = 1;
  };

  Screen(int rows, int cols) : rows_(rows), cols_(cols), cells_(static_cast<size_t>(rows * cols)) {}

  // Times ordinary text met a block: it would have moved the text past it, or taken the whole of it.
  int met = 0;

  void feed(const std::string & bytes) {
    for (size_t i = 0; i < bytes.size();) {
      if (bytes.compare(i, 2, "\x1b[") == 0) {
        size_t end = i + 2;
        while (end < bytes.size() && (bytes[end] < '@' || bytes[end] > '~')) end++;
        csi(bytes.substr(i + 2, end - i - 2), bytes[end]);
        i = end + 1;
      } else if (bytes.compare(i, 2, "\x1b]") == 0) {
        const size_t end = bytes.find("\x1b\\", i);
        const std::string body = bytes.substr(i + 2, end - i - 2);  // 66;s=2:w=1;text
        const size_t a = body.find(';'), b = body.find(';', a + 1);
        scaled(body.substr(a + 1, b - a - 1), body.substr(b + 1));
        i = end + 2;
      } else {
        size_t next = i + 1;
        while (next < bytes.size() && (static_cast<unsigned char>(bytes[next]) & 0xC0) == 0x80) next++;
        const std::string ch = bytes.substr(i, next - i);
        text(ch);
        i = next;
      }
    }
  }

  // What a person sees in each cell.
  std::vector<std::string> shown() const {
    std::vector<std::string> out;
    for (const Cell & c : cells_) {
      // A space with no underline looks the same in any colour of text.
      const bool plain_space = c.text == " " && c.rows == 1 && c.cols == 1 && c.style.find('4') == std::string::npos;
      out.push_back(c.text + "|" + (plain_space ? "" : c.style) + "|" + c.bg + "|" + std::to_string(c.dr) + "," + std::to_string(c.dc) +
                    "," + std::to_string(c.rows) + "," + std::to_string(c.cols));
    }
    return out;
  }
  const Cell & at(int r, int c) const { return cells_[static_cast<size_t>(r * cols_ + c)]; }

 private:
  Cell & cell(int r, int c) { return cells_[static_cast<size_t>(r * cols_ + c)]; }

  void erase(int r, int c) {
    const int id = at(r, c).block;
    if (!id) return;
    for (Cell & other : cells_) {
      if (other.block != id) continue;
      other = Cell{};
      other.bg = "erased";  // not to be relied on
    }
  }

  void csi(const std::string & params, char final) {
    if (!params.empty() && params[0] == '?') return;
    std::vector<int> p;
    for (size_t at = 0; at <= params.size();) {
      const size_t end = std::min(params.find(';', at), params.size());
      p.push_back(std::atoi(params.substr(at, end - at).c_str()));
      at = end + 1;
    }
    if (final == 'H') {
      y_ = std::max(p[0], 1) - 1;
      x_ = p.size() > 1 ? std::max(p[1], 1) - 1 : 0;
    } else if (final == 'G') {
      x_ = std::max(p[0], 1) - 1;
    } else if (final == 'J') {
      for (Cell & c : cells_) c = Cell{}, c.bg = bg_;
    } else if (final == 'X') {
      for (int c = x_; c < std::min(cols_, x_ + p[0]); c++) {
        erase(y_, c);
        cell(y_, c) = Cell{};
        cell(y_, c).bg = bg_;
      }
    } else if (final == 'm') {
      for (size_t i = 0; i < p.size(); i++) {
        const int n = p[i];
        if (n == 38 || n == 48) {
          const std::string rgb = std::to_string(p[i + 2]) + "," + std::to_string(p[i + 3]) + "," + std::to_string(p[i + 4]);
          (n == 38 ? fg_ : bg_) = rgb;
          i += 4;
        } else if (n == 0) attributes_.clear(), fg_.clear(), bg_.clear();
        else if (n == 39) fg_.clear();
        else if (n == 49) bg_.clear();
        else if (n < 10) attributes_ += static_cast<char>('0' + n);
        else {
          const char off = static_cast<char>('0' + n - 20);
          std::erase(attributes_, off);
          if (n == 22) std::erase(attributes_, '1');
        }
      }
    }
  }

  std::string style() const {
    std::string s = attributes_;
    std::sort(s.begin(), s.end());
    return s + " " + fg_;
  }

  void put(int r, int c, const std::string & text, int rows, int cols) {
    for (int dr = 0; dr < rows; dr++) {
      for (int dc = 0; dc < cols; dc++) {
        erase(r + dr, c + dc);
      }
    }
    const int id = rows > 1 || cols > 1 ? ++blocks_ : 0;
    for (int dr = 0; dr < rows; dr++) {
      for (int dc = 0; dc < cols; dc++) cell(r + dr, c + dc) = {text, style(), bg_, id, dr, dc, rows, cols};
    }
  }

  void text(const std::string & ch) {
    const int width = std::max(1, utf8::displayWidth(ch));
    for (int c = x_; c < std::min(cols_, x_ + width); c++) {
      if (at(y_, c).block && at(y_, c).rows > 1) met++;
    }
    if (x_ + width <= cols_) put(y_, x_, ch, 1, width);
    x_ = std::min(cols_ - 1, x_ + width);
  }

  void scaled(const std::string & meta, const std::string & text) {
    const int s = std::atoi(meta.c_str() + 2);
    const size_t w = meta.find("w=");
    auto block = [&](const std::string & ch, int width) {
      if (y_ + s > rows_ || x_ + s * width > cols_) met++;  // a block that does not fit would wrap
      else put(y_, x_, ch, s, s * width);
      x_ = std::min(cols_ - 1, x_ + s * width);
    };
    if (w != std::string::npos) block(text, std::atoi(meta.c_str() + w + 2));
    else for (const std::string & ch : utf8::clusters(text)) block(ch, utf8::displayWidth(ch));
  }

  int rows_, cols_, x_ = 0, y_ = 0, blocks_ = 0;
  std::string attributes_, fg_, bg_;
  std::vector<Cell> cells_;
};

EncoderProfile sizing() {
  EncoderProfile p;
  p.text_sizing = true;
  return p;
}

TextRun heading(const std::string & text, int row, int col, int cols, int scale = 2, int rows = 2) {
  TextRun run;
  run.text = text;
  run.fg = Color(200, 200, 200);
  run.box_row = row;
  run.box_col = col;
  run.box_cols = cols;
  run.box_rows = rows;
  run.font_scale = scale;
  run.weight = 700;
  return run;
}

// Blanks what is left of a wide character that something was put over half of, as composing planes does.
void repair(CellBuffer & frame) {
  for (int r = 0; r < frame.rows(); r++) {
    for (int c = 0; c < frame.cols(); c++) {
      CellBuffer::Cell cell = frame.at(r, c);
      const bool wide = utf8::displayWidth(cell.text) == 2;
      const bool half = cell.continuation ? c == 0 || utf8::displayWidth(frame.at(r, c - 1).text) != 2
                                          : wide && (c + 1 >= frame.cols() || !frame.at(r, c + 1).continuation);
      if (!half) continue;
      cell.text = " ";
      cell.continuation = false;
      frame.put(r, c, cell);
    }
  }
}

// Blank cells marked with the run, as a plane leaves them.
void mark(CellBuffer & frame, const std::vector<TextRun> & runs, size_t i, std::optional<Color> bg = {}) {
  const TextRun & run = runs[i];
  for (int r = std::max(0, run.box_row); r < std::min(frame.rows(), run.box_row + run.box_rows); r++) {
    for (int c = std::max(0, run.box_col); c < std::min(frame.cols(), run.box_col + run.box_cols); c++) {
      CellBuffer::Cell cell;
      cell.text = " ";
      cell.fg = run.fg;
      cell.bg = bg;
      cell.text_run = static_cast<int>(i) + 1;
      frame.put(r, c, cell);
    }
  }
}

void popup(CellBuffer & frame, int row, int col, int rows, int cols) {
  CellBuffer::Style style;
  style.bg = Color(40, 40, 90);
  for (int r = row; r < std::min(frame.rows(), row + rows); r++) frame.write(r, col, std::string(static_cast<size_t>(cols), '.'), style);
}

bool has(const std::string & out, const std::string & what) { return out.find(what) != std::string::npos; }

// The screen an encoder's output leaves is the one a full redraw of the last frame leaves.
bool sameAsRedrawn(const Screen & screen, const CellBuffer & frame, const std::vector<TextRun> & runs) {
  FrameEncoder fresh(sizing());
  Screen redrawn(frame.rows(), frame.cols());
  redrawn.feed(fresh.encode(frame, {}, "", runs));
  return screen.shown() == redrawn.shown();
}

}  // namespace

TEST(textblocks_give_every_text_back_at_its_measured_width) {
  std::mt19937 random(7);
  const char * const pieces[] = {"a", "B", " ", "世", "é", "e\u0301", "\t", "\x1b", "-"};
  TextMeasure measure;
  for (int round = 0; round < 500; round++) {
    std::string text, kept;
    for (int n = static_cast<int>(random() % 12); n > 0; n--) {
      const std::string piece = pieces[random() % std::size(pieces)];
      text += piece;
      if (piece != "\t" && piece != "\x1b") kept += piece;
    }
    const int scale = 1 + static_cast<int>(random() % 4);
    TextRun run = heading(text, 3, 5, 200, scale, scale);
    if (text.size() > 2) run.emphasis = {{1, 2}};
    std::string back;
    int col = 5, cells = 0;
    for (const TextBlock & block : textBlocks(run, scale)) {
      CHECK(block.col == col && block.row == 3 && block.cells == block.width * scale);
      col += block.cells;
      cells += block.cells;
      back += block.text;
    }
    CHECK(back == kept);
    CHECK(cells == measure.width(kept, TextStyle{}, TextEmphasis{}, scale));
  }
}

TEST(textblocks_are_cut_and_aligned_in_their_box) {
  TextRun run = heading("abcdef", 0, 2, 9);
  run.overflow = TextOverflow::ELLIPSIS;
  auto blocks = textBlocks(run, 2);
  CHECK(blocks.size() == 4 && blocks.back().text == "…" && blocks.front().col == 2);
  run = heading("ab", 0, 2, 10);
  run.align = TextAlign::RIGHT;
  CHECK(textBlocks(run, 2).front().col == 8);
  CHECK(blockScale(heading("x", 0, 0, 4, 2)) == 2);
  TextRun half = heading("x", 0, 0, 4);
  half.font_scale = 1.5;
  CHECK(blockScale(half) == 0);
  CHECK(blockScale(heading("x", 0, 0, 4, 8, 8)) == 0);
}

TEST(encoder_sends_a_heading_once_and_without_text_sizing_never) {
  std::vector<TextRun> runs = {heading("Hi 世", 1, 2, 12)};
  CellBuffer frame(6, 20);
  mark(frame, runs, 0);
  FrameEncoder encoder(sizing());
  const std::string out = encoder.encode(frame, {}, "", runs);
  CHECK(has(out, "\x1b]66;s=2;Hi \x1b\\"));
  CHECK(has(out, "\x1b]66;s=2:w=2;世\x1b\\"));
  CHECK(encoder.encode(frame, {}, "", runs).empty());
  FrameEncoder plain{EncoderProfile{}};
  CHECK(!has(plain.encode(frame, {}, "", runs), "\x1b]66"));
}

TEST(encoder_leaves_a_covered_block_blank_and_the_rest_whole) {
  std::vector<TextRun> runs = {heading("ABCD", 0, 0, 8)};
  CellBuffer frame(4, 10);
  mark(frame, runs, 0);
  FrameEncoder encoder(sizing());
  Screen screen(4, 10);
  screen.feed(encoder.encode(frame, {}, "", runs));
  // Over the second row alone.
  CellBuffer covered = frame;
  popup(covered, 1, 2, 2, 2);
  screen.feed(encoder.encode(covered, {}, "", runs));
  CHECK(screen.at(0, 0).text == "A" && screen.at(1, 1).text == "A");
  CHECK(screen.at(0, 2).text == " " && screen.at(0, 3).text == " ");
  CHECK(screen.at(1, 2).text == ".");
  CHECK(screen.at(0, 4).text == "C" && screen.at(0, 6).text == "D");
  CHECK(screen.met == 0);
  screen.feed(encoder.encode(frame, {}, "", runs));
  CHECK(screen.at(0, 2).text == "B" && screen.at(1, 3).text == "B");
  CHECK(screen.met == 0);
  CHECK(sameAsRedrawn(screen, frame, runs));
}

TEST(encoder_erases_a_heading_that_goes_although_its_cells_look_unchanged) {
  std::vector<TextRun> runs = {heading("Gone", 0, 0, 8)};
  CellBuffer frame(4, 10);
  mark(frame, runs, 0);
  FrameEncoder encoder(sizing());
  Screen screen(4, 10);
  screen.feed(encoder.encode(frame, {}, "", runs));
  CellBuffer blank(4, 10);
  screen.feed(encoder.encode(blank));
  for (int r = 0; r < 4; r++)
    for (int c = 0; c < 10; c++) CHECK(screen.at(r, c).text == " " && screen.at(r, c).rows == 1);
}

TEST(encoder_writes_a_run_over_two_backgrounds_as_cells) {
  std::vector<TextRun> runs = {heading("Two", 0, 0, 8)};
  CellBuffer frame(4, 10);
  mark(frame, runs, 0, Color(0, 0, 0));
  for (int c = 0; c < 8; c++) {
    CellBuffer::Cell cell = frame.at(1, c);
    cell.bg = Color(80, 0, 0);
    frame.put(1, c, cell);
  }
  FrameEncoder encoder(sizing());
  Screen screen(4, 10);
  const std::string out = encoder.encode(frame, {}, "", runs);
  CHECK(!has(out, "\x1b]66"));
  screen.feed(out);
  CHECK(screen.at(1, 0).text == "T" && screen.at(1, 1).text == "w" && screen.at(1, 2).text == "o");
}

TEST(encoder_screen_after_any_frames_is_that_of_a_full_redraw) {
  constexpr int kRows = 8, kCols = 24;
  std::mt19937 random(11);
  auto below = [&](int n) { return static_cast<int>(random() % static_cast<unsigned>(n)); };
  const char * const words[] = {"Title", "a 世 b", "é!", "Longer heading text", ""};
  FrameEncoder encoder(sizing());
  Screen screen(kRows, kCols);
  std::vector<TextRun> runs;
  struct Popup { int row, col, rows, cols; };
  std::vector<Popup> popups;
  int failed = 0;
  for (int frame_number = 0; frame_number < 1500; frame_number++) {
    // One thing changes: a popup opens, moves or closes, or a heading does.
    const int what = below(6);
    if (what == 0 && popups.size() < 3) popups.push_back({below(kRows), below(kCols - 6), 1 + below(3), 1 + below(6)});
    else if (what == 1 && !popups.empty()) popups.erase(popups.begin() + below(static_cast<int>(popups.size())));
    else if (what == 2 && !popups.empty()) popups.front() = {below(kRows), below(kCols - 6), 1 + below(3), 1 + below(6)};
    else if (what == 3 && runs.size() < 2) runs.push_back(heading(words[below(5)], below(kRows) - 1, below(10), 4 + below(14), 2 + below(2), 3));
    else if (what == 4 && !runs.empty()) runs.erase(runs.begin());
    else if (what == 5 && !runs.empty()) runs.back().box_row += below(3) - 1;
    CellBuffer frame(kRows, kCols);
    CellBuffer::Style base;
    base.fg = Color(120, 120, 120);
    for (int r = 0; r < kRows; r++) frame.write(r, 0, r % 2 ? "x 世 yz 世世 w ...... q世" : "abc", base);
    for (size_t i = 0; i < runs.size(); i++) mark(frame, runs, i);
    for (const Popup & p : popups) popup(frame, p.row, p.col, p.rows, p.cols);
    repair(frame);
    screen.feed(encoder.encode(frame, {}, "", runs));
    if (!sameAsRedrawn(screen, frame, runs) || screen.met) {
      if (!failed) {
        FrameEncoder fresh(sizing());
        Screen redrawn(kRows, kCols);
        redrawn.feed(fresh.encode(frame, {}, "", runs));
        const auto a = screen.shown(), b = redrawn.shown();
        std::fprintf(stderr, "frame %d what %d met %d\n", frame_number, what, screen.met);
        for (size_t i = 0; i < a.size(); i++)
          if (a[i] != b[i]) std::fprintf(stderr, " %zu,%zu got %s want %s\n", i / kCols, i % kCols, a[i].c_str(), b[i].c_str());
      }
      failed++;
    }
  }
  CHECK(failed == 0);
}

TEST(encoder_a_heading_scrolled_by_rows_leaves_no_block_behind) {
  StyleProvider styles;
  CellBuffer cells(8, 30);
  SurfacePlane root(cells, styles);
  root.setMaxFontScale(7);
  root.setWholeFontScales(true);
  auto box = root.createChild();
  box->resize(8, 30);
  ScrollBody body;
  body.setHeights({1, 2, 1, 1, 2, 1, 1, 2, 1});
  FrameEncoder encoder(sizing());
  Screen screen(8, 30);
  const Color c = Color::srgb(0.5f, 0.5f, 0.5f);
  for (int offset = 0; offset < 10; offset++) {
    body.layout(root, *box, 0, 0, 1, 4, 20, c, c, c, c);
    for (int i = body.firstLine(); i < body.firstLine() + body.lineCount(); i++) {
      const bool large = i % 3 == 1;
      if (large) body.plane().putText(body.rowOf(i), 0, TextBox{2, 20, 2.0}, "Head " + std::to_string(i), TextStyle{});
      else body.plane().putstr(body.rowOf(i), 0, "line " + std::to_string(i));
    }
    root.refresh();
    const auto runs = root.takeTextRuns();
    screen.feed(encoder.encode(cells, {}, "", runs));
    CHECK(screen.met == 0);
    CHECK(sameAsRedrawn(screen, cells, runs));
    body.scrollBy(1);
  }
}
