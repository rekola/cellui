#include <cellui/StyledText.h>

#include <cellui/StyleProvider.h>
#include <cellui/Utf8.h>

#include <algorithm>

namespace cellui {

std::string StyledLine::plain() const {
  std::string out;
  for (const StyledSpan & s : spans) out += s.text;
  return out;
}

int StyledLine::width() const {
  int w = 0;
  for (const StyledSpan & s : spans) w += utf8::displayWidth(s.text);
  return w;
}

StyledLine truncateLine(const StyledLine & line, int columns, const std::string & ellipsis) {
  if (line.width() <= columns) return line;
  const int room = std::max(0, columns - utf8::displayWidth(ellipsis));
  StyledLine out;
  int used = 0;
  for (const StyledSpan & s : line.spans) {
    const int w = utf8::displayWidth(s.text);
    if (used + w <= room) {
      out.spans.push_back(s);
      used += w;
      continue;
    }
    std::string part = utf8::truncateToWidth(s.text, room - used);
    if (!part.empty()) out.spans.push_back({part, s.role, s.color});
    used += utf8::displayWidth(part);
    break;
  }
  // The ellipsis takes the look of what it cuts.
  const StyledSpan * last = out.spans.empty() ? nullptr : &out.spans.back();
  out.spans.push_back({utf8::truncateToWidth(ellipsis, columns), last ? last->role : TextRole::PLAIN, last ? last->color : std::nullopt});
  return out;
}

std::vector<StyledLine> flowColumns(const std::vector<StyledLine> & cells, int width, int columns, int gap, const std::string & ellipsis) {
  std::vector<StyledLine> lines;
  if (cells.empty()) return lines;
  width = std::max(1, width);
  gap = std::max(1, gap);
  constexpr int kMinColumn = 16;  // narrower than this a column is no use: fewer columns instead
  const int count = static_cast<int>(cells.size());
  for (int n = std::max(1, std::min(columns, count)); n >= 1; n--) {
    // Every column gets an equal share of the line at most; a cell wider than it is cut.
    const int share = (width - gap * (n - 1)) / n;
    if (n > 1 && share < kMinColumn) continue;
    const int rows = (count + n - 1) / n;
    std::vector<StyledLine> shown;
    shown.reserve(cells.size());
    std::vector<int> widths(static_cast<size_t>(n), 0);
    for (int i = 0; i < count; i++) {
      shown.push_back(truncateLine(cells[static_cast<size_t>(i)], share, ellipsis));
      widths[static_cast<size_t>(i / rows)] = std::max(widths[static_cast<size_t>(i / rows)], shown.back().width());
    }
    for (int row = 0; row < rows; row++) {
      StyledLine line;
      for (int col = 0; col < n; col++) {
        const int i = col * rows + row;
        if (i >= count) break;
        const int cell_width = shown[static_cast<size_t>(i)].width();
        for (StyledSpan & s : shown[static_cast<size_t>(i)].spans) line.spans.push_back(std::move(s));
        // Padding up to the next column, none after the last cell of the line.
        if (col + 1 < n && i + rows < count) line.spans.push_back({std::string(static_cast<size_t>(widths[static_cast<size_t>(col)] - cell_width + gap), ' '), TextRole::PLAIN, std::nullopt});
      }
      lines.push_back(std::move(line));
    }
    return lines;
  }
  return lines;
}

LineLook roleLook(TextRole role, const StyleProvider & styles) {
  LineLook look;
  switch (role) {
    case TextRole::PLAIN: break;
    case TextRole::STRONG:
      look.has_fg = true;
      look.fg = styles.window_accent_fg_color;
      look.bold = true;
      break;
    case TextRole::QUIET:
      look.has_fg = true;
      look.fg = styles.theme.text_secondary;
      break;
    case TextRole::EMPHASIS:
      look.has_fg = true;
      look.fg = styles.emphasis_color;
      break;
  }
  return look;
}

}  // namespace cellui
