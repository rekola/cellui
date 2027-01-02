#include <cellui/InfoDialog.h>

#include <cellui/DialogPanel.h>
#include <cellui/Markdown.h>

#include "MarkdownLayout.h"

#include <algorithm>

using namespace std;

namespace cellui {

void
InfoDialog::show(Plane & parent, const string & title, const string & source, int width, int max_rows, ScrollBody * body) {
  // Wrapped as wide as the display makes the text, its headings large where there is room for them: a text that
  // scrolls has room for any.
  lines_ = markdown::layout(markdown::parse(source), width - 4, parent, body ? markdown::kNoLimit : max_rows - kChromeRows);
  const int text_rows = markdown::screenRows(lines_);
  auto rows = std::min(text_rows + kChromeRows, std::max(kChromeRows + 1, max_rows));
  body_ = body && text_rows > rows - kChromeRows ? body : nullptr;
  if (body && !body_) body->close();
  if (body_) {
    std::vector<int> heights;
    for (const markdown::Line & line : lines_) heights.push_back(line.rows);
    body_->setHeights(heights);
  }
  if (!plane_) {
    plane_ = dialog::create(parent, elevation_.value_or(parent.getStyles().theme.elevation.overlay));
  }
  auto & styles = plane_->getStyles();
  rows_ = rows;
  width_ = width;
  plane_->resize(rows, width);

  // The text is the box's content, so it has the strong ink; the title stands apart by its weight.
  const auto fg = styles.window_accent_fg_color;
  dialog::style(*plane_);
  dialog::ink(*plane_, fg);
  for (int row = 0; row < rows; row++) plane_->putstr(row, 0, string(static_cast<size_t>(width), ' '));
  plane_->setFgColor(fg);
  plane_->putText(1, 2, width - 4, title, TextStyle{ TextFont::PROPORTIONAL, TextOverflow::ELLIPSIS, kBoldFace });

  if (body_) return;
  const markdown::Inks inks{fg, styles.theme.accent, styles.theme.text_secondary};
  int y = kTextRow;
  for (const markdown::Line & line : lines_) {
    if (y + line.rows > rows - 1) break;
    // The padding column at the right is the box's too, for the margin of the text.
    markdown::drawLine(*plane_, line, y, 2, width - 3, inks);
    y += line.rows;
  }
}

void
InfoDialog::drawText(Plane & screen) {
  if (!scrolls()) return;
  auto & styles = plane_->getStyles();
  const auto fg = styles.window_accent_fg_color;
  body_->layout(screen, *plane_, y_, x_, kTextRow, rows_ - kChromeRows, width_ - 1, styles.picker_bg_color, fg,
                styles.theme.text_secondary, styles.window_accent_fg_color);
  const markdown::Inks inks{fg, styles.theme.accent, styles.theme.text_secondary};
  for (int i = body_->firstLine(); i < body_->firstLine() + body_->lineCount(); i++) {
    markdown::drawLine(body_->plane(), lines_[static_cast<size_t>(i)], body_->rowOf(i), 2, width_ - 3, inks);
  }
}

void
InfoDialog::move(int y, int x) {
  if (!plane_) return;
  y_ = y;
  x_ = x;
  plane_->move(y, x);
  plane_->moveToTop();
}

}  // namespace cellui
