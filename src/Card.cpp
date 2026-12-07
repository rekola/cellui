#include <cellui/Card.h>

#include <cellui/TraceImage.h>

#include <algorithm>
#include <cmath>

namespace cellui {

namespace {

constexpr int kPad = 1;  // blank cells at each side of the text

// The bar's tint over the panel where the cursor is on the card, so it reads as selected and not as another colour.
constexpr float kSelectedShare = 0.45f;

}  // namespace

Color cardBackground(const StyleProvider & styles, const CardState & state) {
  const Color panel = styles.window_accent_bg_color;
  if (state.pressed) return styles.row_pressed_bg_color;
  if (state.selected) return panel.blend(kSelectedShare, state.focused && styles.window_focused ? styles.highlight_bg_color : styles.highlight_unfocused_bg_color);
  return panel;
}

void drawCard(Plane & plane, const Charts & charts, const StyleProvider & styles, int row, int col, int cols, const CardContent & content,
              const CardState & state, int rows, uint64_t id) {
  if (cols <= 0) return;
  const Color bg = cardBackground(styles, state);
  const bool lit = state.selected || state.pressed;
  // Ink on the selection's tint is the highlight's; on the panel the heading colour for what matters and the quiet one for the rest.
  const Color strong = lit && state.focused ? styles.highlight_fg_color : styles.window_accent_fg_color;
  const Color quiet = lit && state.focused ? styles.highlight_fg_color : styles.window_fg_color;
  auto onPlane = [&](int r) { return r >= 0 && r < rows; };

  plane.setBgColor(bg);
  plane.setFgColor(strong);
  const std::string blank(static_cast<size_t>(cols), ' ');
  for (int r = 0; r < kCardRows; r++)
    if (onPlane(row + r)) plane.putstr(row + r, col, blank);

  const int inner = std::max(0, cols - 2 * kPad);
  const int x = col + kPad;
  if (inner <= 0) return;

  if (onPlane(row)) {
    plane.setFgColor(strong);
    plane.putText(row, x, inner, content.title, TextStyle{TextFont::PROPORTIONAL, TextOverflow::ELLIPSIS, TextFace{600}});
  }
  if (onPlane(row + 1)) {
    plane.setFgColor(quiet);
    plane.putText(row + 1, x, inner, content.subtitle, TextStyle{TextFont::PROPORTIONAL, TextOverflow::ELLIPSIS, kPlainFace});
  }

  // The line over the two rows between, as much of the width as the series covers, at the right end.
  if (!content.trace.empty() && (onPlane(row + 2) || onPlane(row + 3))) {
    const Color line = content.accent.value_or(quiet);
    TraceLook look{bg, line, line, 4.0f, content.light};
    const double span = std::clamp(content.trace_span, 0.0, 1.0);
    const int shown = span >= 1.0 ? inner : std::clamp(static_cast<int>(std::lround(span * inner)), 1, inner);
    charts.drawTrace(plane, row + 2, x + (inner - shown), 2, shown, content.trace, look, 0, rows, id);
  }

  if (onPlane(row + 4)) {
    // The change keeps its width; the price has what is left and is cut before it is.
    const int change_cols = std::min(inner, static_cast<int>(std::ceil(plane.textWidth(content.change, TextFace{600}))));
    const int value_cols = std::max(0, inner - change_cols - 1);
    plane.setFgColor(strong);
    if (value_cols > 0) plane.putText(row + 4, x, value_cols, content.value, TextStyle{TextFont::PROPORTIONAL, TextOverflow::ELLIPSIS, kPlainFace});
    if (change_cols > 0) {
      plane.setFgColor(content.accent.value_or(quiet));
      plane.putText(row + 4, x + inner - change_cols, change_cols, content.change,
                    TextStyle{TextFont::PROPORTIONAL, TextOverflow::CLIP, TextFace{600}, TextAlign::RIGHT});
    }
  }
}

}  // namespace cellui
