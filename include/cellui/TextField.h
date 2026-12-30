#pragma once

#include <cellui/Input.h>
#include <cellui/InputEvents.h>
#include <cellui/Color.h>
#include <cellui/LineEditor.h>
#include <cellui/LineSyntax.h>

#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace cellui {

class Plane;

// The one-line text input every cellui field is: the status line's prompt, an
// InlineEditor over a widget's cells and each field of a FormModal. It owns
// the editing (a LineEditor: typing and the Emacs keys), turns what is
// pasted into one line, and draws the visible part. Where its keys and its
// pastes come from is the owner's: a reader on a plane gets them from the
// application's key and paste routing, a form's field from its dialog.
class TextField {
 public:
  void setText(const std::string & text) { editor_.setText(text); }
  std::string text() const { return editor_.text(); }

  // Typing and the editing keys; false for a key the field leaves to its owner.
  bool key(const KeyDown & e, KeymapProfile profile = KeymapProfile::TERMINAL) { return editor_.key(e, profile); }
  // The selection and pointer placement of the LineEditor under it.
  LineEditor & editor() { return editor_; }
  const LineEditor & editor() const { return editor_; }
  // Inserts pasted text at the cursor: a line break, tab or other control character becomes
  // a space (a field is one line), and a CR LF pair one space.
  void paste(const std::string & text);

  // Writes the visible part of the text at (row, col) in the plane's current style over `width`
  // columns, and says where the cursor is in it.
  struct Drawn {
    std::string text;
    int cursor_column = 0;
    // The selected columns, [begin, end); equal when nothing is.
    int selection_begin = 0, selection_end = 0;
    // The columns of composed text (LineEditor::View), which draw() underlines and a caller drawing over them does too.
    int composed_begin = 0, composed_end = 0;
    bool composedAt(int column) const { return column >= composed_begin && column < composed_end; }
  };
  // The colours the plain text is drawn in, which a highlighted span returns to when it is done (a plane
  // cannot be asked what it is writing with).
  struct Ink {
    Color fg;
    std::optional<Color> bg;  // none: the plane's default background
  };
  // With a highlighter set the text is drawn in the spans' looks (lineLook(), from the plane's styles) and
  // `base` is required; the caller's own cursor is drawn over it as before.
  Drawn draw(Plane & plane, int row, int col, int width, const Ink * base = nullptr);

  // Where the roles of the text come from: analyzeLine() for a command line, or nothing for a plain field.
  using Highlighter = std::function<std::vector<LineSpan>(std::string_view text, size_t cursor)>;
  void setHighlighter(Highlighter h) { highlighter_ = std::move(h); }
  const Highlighter & highlighter() const { return highlighter_; }
  // The character under the cursor in what draw() drew (a space past the end), for a field that paints its own cursor cell.
  static std::string cellUnder(const Drawn & drawn);

 private:
  LineEditor editor_;
  Highlighter highlighter_;
};

}  // namespace cellui
