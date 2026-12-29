#include <cellui/StyledText.h>

#include <cellui/StyleProvider.h>
#include <cellui/Utf8.h>
#include <cellui/Widget.h>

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

std::vector<StyledLine> wrapStyled(const StyledLine & line, int columns) {
  columns = std::max(1, columns);
  std::vector<StyledLine> rows(1);
  int used = 0;
  auto append = [&](const std::string & text, const StyledSpan & from) {
    if (text.empty()) return;
    // Spans of one look that follow one another are one span.
    auto & spans = rows.back().spans;
    if (!spans.empty() && spans.back().role == from.role && spans.back().color == from.color) spans.back().text += text;
    else spans.push_back({text, from.role, from.color});
  };
  for (const StyledSpan & span : line.spans) {
    std::string piece;
    for (const std::string & cluster : utf8::clusters(span.text)) {
      if (cluster == "\n") {
        append(piece, span);
        piece.clear();
        rows.emplace_back();
        used = 0;
        continue;
      }
      const int w = utf8::displayWidth(cluster);
      // A character wider than a whole row is let overflow it, so the loop always moves on.
      if (used > 0 && used + w > columns) {
        append(piece, span);
        piece.clear();
        rows.emplace_back();
        used = 0;
      }
      piece += cluster;
      used += w;
    }
    append(piece, span);
  }
  return rows;
}

int putStyledLine(Widget & into, int y, int x, const StyledLine & line, int columns, const StyleProvider & styles) {
  const StyledLine shown = truncateLine(line, columns);
  int col = x;
  for (const StyledSpan & span : shown.spans) {
    const LineLook look = roleLook(span.role, styles);
    if (span.color) into.setFgColor(*span.color);
    else if (look.has_fg) into.setFgColor(look.fg);
    else into.setFgColor(styles.window_fg_color);
    into.setUnderline(look.underline);
    into.putstr(y, col, span.text, look.bold ? kBoldFace : TextFace{});
    col += utf8::displayWidth(span.text);
  }
  // The pen is the caller's again: the next text drawn is not in the last span's colour.
  into.setFgDefault();
  into.setUnderline(false);
  return col - x;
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

std::vector<StyledLine> alignColumns(const std::vector<std::vector<StyledLine>> & rows, int width, int gap, const std::string & ellipsis, const std::vector<bool> & right) {
  std::vector<StyledLine> lines;
  size_t columns = 0;
  for (const auto & row : rows) columns = std::max(columns, row.size());
  if (columns == 0) return lines;
  width = std::max(1, width);
  gap = std::max(1, gap);
  std::vector<int> widths(columns, 0);
  for (const auto & row : rows)
    for (size_t c = 0; c < row.size(); c++) widths[c] = std::max(widths[c], row[c].width());
  // The last column gets what the others leave; when that is too little the widest of the others gives way.
  const int last_wanted = std::min(widths.back(), 16);
  auto others = [&] {
    int total = 0;
    for (size_t c = 0; c + 1 < columns; c++) total += widths[c] + gap;
    return total;
  };
  while (columns > 1 && width - others() < last_wanted) {
    size_t widest = 0;
    for (size_t c = 1; c + 1 < columns; c++)
      if (widths[c] > widths[widest]) widest = c;
    if (widths[widest] <= 4) break;
    widths[widest]--;
  }
  widths.back() = std::max(1, std::min(widths.back(), width - others()));
  for (const auto & row : rows) {
    StyledLine line;
    for (size_t c = 0; c < row.size(); c++) {
      const bool is_last = c + 1 == columns;
      const StyledLine cell = truncateLine(row[c], widths[c], ellipsis);
      const int pad = widths[c] - cell.width();
      const bool flush_right = c < right.size() && right[c];
      if (flush_right && pad > 0) line.spans.push_back({std::string(static_cast<size_t>(pad), ' '), TextRole::PLAIN, std::nullopt});
      for (const StyledSpan & s : cell.spans) line.spans.push_back(s);
      if (is_last || c + 1 == row.size()) break;  // no blanks after the last cell of a line
      if (!flush_right && pad > 0) line.spans.push_back({std::string(static_cast<size_t>(pad), ' '), TextRole::PLAIN, std::nullopt});
      line.spans.push_back({std::string(static_cast<size_t>(gap), ' '), TextRole::PLAIN, std::nullopt});
    }
    // An empty last cell leaves the padding before it trailing: that goes too.
    while (!line.spans.empty() && line.spans.back().text.find_first_not_of(' ') == std::string::npos) line.spans.pop_back();
    lines.push_back(std::move(line));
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

TextEmphasis emphasisOf(const StyledLine & line, const StyleProvider & styles) {
  TextEmphasis emphasis;
  int at = 0;
  for (const StyledSpan & span : line.spans) {
    const int from = at;
    at += static_cast<int>(span.text.size());
    if (from == at || (span.role == TextRole::PLAIN && !span.color)) continue;
    const LineLook look = roleLook(span.role, styles);
    emphasis.ranges.emplace_back(from, at);
    emphasis.colors.push_back(span.color ? *span.color : look.has_fg ? look.fg : styles.window_fg_color);
    emphasis.bold = emphasis.bold && span.role == TextRole::STRONG;
  }
  if (!emphasis.colors.empty()) emphasis.fg = emphasis.colors.front();
  return emphasis;
}

}  // namespace cellui
