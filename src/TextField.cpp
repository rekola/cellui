#include <cellui/TextField.h>

#include <cellui/Plane.h>
#include <cellui/StyleProvider.h>
#include <cellui/Utf8.h>

#include <algorithm>

namespace cellui {

void TextField::paste(const std::string & text) {
  std::string line;
  line.reserve(text.size());
  for (size_t i = 0; i < text.size(); i++) {
    const unsigned char c = static_cast<unsigned char>(text[i]);
    if (c == '\r' && i + 1 < text.size() && text[i + 1] == '\n') continue;  // CR LF is one break
    line += (c < 0x20 || c == 0x7f) ? ' ' : static_cast<char>(c);
  }
  editor_.insert(line);
}

TextField::Drawn TextField::draw(Plane & plane, int row, int col, int width, const Ink * base) {
  LineEditor::View v = editor_.view(width);
  plane.putstr(row, col, v.text);
  if (highlighter_ && base && !editor_.composing()) {
    // The spans are over the whole text; the part shown starts at v.first_byte. A span is written again over
    // the plain text, at the column its first shown byte has.
    const std::string full = editor_.text();
    const size_t shown_begin = v.first_byte, shown_end = v.first_byte + v.text.size();
    const StyleProvider & styles = plane.getStyles();
    for (const LineSpan & span : highlighter_(full, editor_.cursorByte())) {
      const size_t begin = std::max(span.begin, shown_begin), end = std::min(span.end, shown_end);
      if (begin >= end || span.role == LineRole::PLAIN) continue;
      const LineLook look = lineLook(span.role, styles);
      plane.setFgColor(look.has_fg ? look.fg : base->fg);
      if (look.has_bg) plane.setBgColor(look.bg);
      else if (base->bg) plane.setBgColor(*base->bg);
      else plane.setBgDefault();
      plane.setUnderline(look.underline);
      const int at = utf8::displayWidth(v.text.substr(0, begin - shown_begin));
      plane.putstr(row, col + at, v.text.substr(begin - shown_begin, end - begin), look.bold ? kBoldFace : TextFace{});
    }
    plane.setFgColor(base->fg);
    if (base->bg) plane.setBgColor(*base->bg);
    else plane.setBgDefault();
    plane.setUnderline(false);
  }
  if (v.composed_begin < v.composed_end) {
    std::string composed;
    int at = 0;
    for (const std::string & cluster : utf8::clusters(v.text)) {
      if (v.composedAt(at)) composed += cluster;
      at += utf8::displayWidth(cluster);
    }
    plane.setUnderline(true);
    plane.putstr(row, col + v.composed_begin, composed);
    plane.setUnderline(false);
  }
  return Drawn{std::move(v.text), v.cursor_column, v.selection_begin, v.selection_end, v.composed_begin, v.composed_end};
}

std::string TextField::cellUnder(const Drawn & drawn) {
  int at = 0;
  for (const std::string & cluster : utf8::clusters(drawn.text)) {
    if (at == drawn.cursor_column) return cluster;
    at += utf8::displayWidth(cluster);
  }
  return " ";
}

}  // namespace cellui
