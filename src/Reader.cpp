#include <cellui/Reader.h>

#include <algorithm>
#include <cmath>

namespace cellui {
namespace {
constexpr int kIndicatorCols = 20;
}

void Reader::showReader(const std::string & prompt, int y, int x, int rows, int cols, const std::string & initial_text,
                             std::optional<Color> text_color) {
  if (!canOpen()) return;
  prompt_ = prompt;
  // Whatever was on the row (a longer earlier message) goes, from the
  // field's column on.
  int erase_x = x == -1 ? 0 : x;
  host_.clearCells(y, erase_x, 1, std::max(host_.getDim().second - erase_x, 1));
  // The prompt is set in the display's proportional face (cells where the display has none); the field starts after it.
  int prompt_cols = 0;
  if (!prompt.empty()) {
    const TextStyle style{TextFont::PROPORTIONAL, TextOverflow::CLIP, kPlainFace, TextAlign::LEFT};
    prompt_cols = std::max(1, static_cast<int>(std::ceil(host_.textWidth(prompt, style.face))));
    prompt_cols = std::min(prompt_cols, std::max(host_.getDim().second - 1, 1));
    host_.putText(y, 0, prompt_cols, prompt, style);
  }
  reader_x_ = x == -1 ? prompt_cols : x;
  auto [plane_rows, plane_cols] = host_.getDim();
  int reader_rows = rows == -1 ? plane_rows : rows;
  int reader_cols = cols == -1 ? std::max(1, plane_cols - reader_x_) : std::max(1, cols);
  reader_color_ = text_color.value_or(host_.getStyles().reader_text_color);
  reader_plane_ = host_.createChild();
  reader_plane_->makeTransparent();
  reader_plane_->setMouseCursor(MouseCursor::TEXT);
  reader_plane_->move(y, reader_x_);
  reader_plane_->resize(std::max(1, reader_rows), reader_cols);
  editor_ = std::make_unique<TextField>();
  editor_->setText(initial_text);
  context_->reader_hosts_.insert(&host_);
  host_.setReaderOpen(true);
  if (auto * previous = context_->active_reader_; previous && previous != this) {
    previous->composeReader("", 0, 0);
    previous->reader_plane_->setCaret(std::nullopt);
  }
  context_->active_reader_ = this;
  drawReader();
}

void Reader::drawReader() {
  if (!editor_ || !reader_plane_) return;
  Plane & p = *reader_plane_;
  p.erase();
  p.setBgDefault();
  p.setFgColor(reader_color_);
  if (reader_backdrop_) {
    p.setBgColor(*reader_backdrop_);
    p.putstr(0, 0, std::string(static_cast<size_t>(p.getDim().second), ' '));
  }
  const int column = editor_->draw(p, 0, 0, p.getDim().second).cursor_column;
  if (context_->active_reader_ == this) p.setCaret(scene::Caret{0, std::min(column, p.getDim().second - 1)});
}

void Reader::setReaderBackdrop(const Color & c) {
  reader_backdrop_ = c;
  drawReader();
}

std::string Reader::closeReader() {
  std::string text = editor_ ? editor_->text() : "";
  discard();
  return text;
}

void Reader::discard() {
  if (!editor_) return;
  if (context_->active_reader_ == this) context_->active_reader_ = nullptr;
  context_->reader_hosts_.erase(&host_);
  host_.setReaderOpen(false);
  editor_.reset();
  reader_backdrop_.reset();
  reader_plane_.reset();
  indicator_.reset();
}

void Reader::setReaderContents(const std::string & text) {
  if (!editor_) return;
  editor_->setText(text);
  drawReader();
}

void Reader::replaceReaderText(const std::string & text) {
  if (!editor_) return;
  editor_->editor().selectAll();
  insertReaderText(text);
}

void Reader::insertReaderText(const std::string & text) {
  if (!editor_) return;
  editor_->paste(text);
  drawReader();
}

void Reader::composeReader(const std::string & text, int start, int length) {
  if (!editor_) return;
  editor_->editor().compose(text, start, length);
  drawReader();
}

bool UiContext::composeInReader(const std::string & text, int start, int length) {
  Reader * reader = active_reader_;
  if (!reader) return false;
  reader->composeReader(text, start, length);
  return true;
}

bool UiContext::readerComposing() const { return active_reader_ && active_reader_->composing(); }

bool UiContext::insertIntoReader(const std::string & text) {
  Reader * reader = active_reader_;
  if (!reader) return false;
  reader->insertReaderText(text);
  return true;
}

void Reader::showReaderIndicator(int x, const std::string & s) {
  if (!editor_) return;
  if (!indicator_) {
    indicator_ = host_.createChild();
    indicator_->makeTransparent();
    indicator_->setElevation(host_.getStyles().theme.elevation.overlay);
    indicator_->resize(1, kIndicatorCols);
    indicator_->setFgColor(Color(0xff, 0xff, 0xff));
  }
  indicator_->move(0, reader_x_ + x);
  indicator_->erase();
  indicator_->putstr(0, 0, s);
  indicator_->moveToTop();
}

bool Reader::offerKey(const KeyDown & e) {
  if (editor_) {
    editor_->key(e);
    drawReader();
    return true;
  }
  return false;
}

}  // namespace cellui
