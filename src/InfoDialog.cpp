#include <cellui/InfoDialog.h>

#include <cellui/DialogPanel.h>
#include <cellui/Markdown.h>

#include "MarkdownLayout.h"

#include <algorithm>

using namespace std;

namespace cellui {

void
InfoDialog::show(Plane & parent, const string & title, const string & source, int width, int max_rows) {
  // A padding row, the title, a gap, the text and a padding row.
  constexpr int kTopRows = 3, kChrome = 4;
  // Wrapped as wide as the display makes the text, its headings large where there is room for them.
  auto lines = markdown::layout(markdown::parse(source), width - 4, parent, max_rows - kChrome);
  auto rows = std::min(markdown::screenRows(lines) + kChrome, std::max(kChrome + 1, max_rows));
  if (!plane_) {
    plane_ = dialog::create(parent, elevation_.value_or(parent.getStyles().theme.elevation.overlay));
  }
  auto & styles = plane_->getStyles();
  rows_ = rows;
  width_ = width;
  plane_->resize(rows, width);

  auto fg = styles.window_fg_color, strong = styles.window_accent_fg_color;
  dialog::style(*plane_);
  dialog::ink(*plane_, fg);
  for (int row = 0; row < rows; row++) plane_->putstr(row, 0, string(static_cast<size_t>(width), ' '));
  plane_->setFgColor(strong);
  plane_->putText(1, 2, width - 4, title, TextStyle{ TextFont::PROPORTIONAL, TextOverflow::ELLIPSIS, kBoldFace });

  const markdown::Inks inks{fg, styles.theme.accent, styles.theme.text_disabled};
  int y = kTopRows;
  for (const markdown::Line & line : lines) {
    if (y + line.rows > rows - 1) break;
    // The padding column at the right is the box's too, for the margin of the text.
    markdown::drawLine(*plane_, line, y, 2, width - 3, inks);
    y += line.rows;
  }
}

void
InfoDialog::move(int y, int x) {
  if (!plane_) return;
  plane_->move(y, x);
  plane_->moveToTop();
}

}  // namespace cellui
