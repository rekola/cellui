#include <cellui/InfoDialog.h>

#include <cellui/DialogPanel.h>
#include <cellui/Markdown.h>

#include <algorithm>

using namespace std;

namespace cellui {

namespace {

// A line is one text whatever its faces, so the display spaces its parts.
string textOf(const markdown::Line & line, TextEmphasis & emphasis) {
  string text;
  for (auto & run : line) {
    const int from = static_cast<int>(text.size());
    text += run.text;
    if (run.bold) emphasis.ranges.emplace_back(from, static_cast<int>(text.size()));
    if (run.italic) emphasis.italic.emplace_back(from, static_cast<int>(text.size()));
  }
  return text;
}

}  // namespace

void
InfoDialog::show(Plane & parent, const string & title, const string & source, int width, int max_rows) {
  // Wrapped as wide as the display makes the text (Plane::textWidth()).
  auto lines = markdown::layout(markdown::parse(source), width - 4, [&](const markdown::Line & line) {
    TextEmphasis emphasis;
    const string text = textOf(line, emphasis);
    return parent.textWidth(text, TextStyle{}, emphasis);
  });
  // A padding row, the title, a gap, the text and a padding row.
  constexpr int kTopRows = 3, kChrome = 4;
  auto rows = std::min(static_cast<int>(lines.size()) + kChrome, std::max(kChrome + 1, max_rows));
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

  plane_->setFgColor(fg);
  for (int i = 0; i < rows - kChrome; i++) {
    TextEmphasis emphasis;
    emphasis.fg = fg;
    const string text = textOf(lines[static_cast<size_t>(i)], emphasis);
    // The padding column at the right is the box's too, for the margin of the text.
    if (!text.empty()) plane_->putEmphasisedText(kTopRows + i, 2, width - 3, text, TextStyle{}, emphasis);
  }
}

void
InfoDialog::move(int y, int x) {
  if (!plane_) return;
  plane_->move(y, x);
  plane_->moveToTop();
}

}  // namespace cellui
