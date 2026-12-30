#pragma once

#include <cellui/Input.h>
#include <cellui/InputEvents.h>
#include <cellui/KeymapProfile.h>

#include <algorithm>
#include <optional>
#include <utility>
#include <string>
#include <vector>

namespace cellui {

// One line of editable text with Emacs editing keys: a sequence of grapheme
// clusters with a cursor between them, inserting what is typed. It draws
// nothing; a field asks it for the visible part at its width, scrolled to
// keep the cursor in view.
//
//   C-b/Left C-f/Right  a cluster      M-b M-f      a word
//   C-a/Home C-e/End    the line ends  Backspace    delete before
//   C-d/Delete          delete after   C-k C-u      kill to end, to start
//   C-w M-Backspace     kill word before, M-d kill word after
//   C-y                 yank (the kill text is shared by every field)
//   C-t                 transpose the clusters around the cursor
//
// With KeymapProfile::DESKTOP the keys are a desktop's instead: Ctrl+A selects all, Shift extends a selection by
// the arrows, Home and End, Ctrl+Left/Right move by a word, Ctrl+Backspace/Delete delete one, and the Emacs
// Ctrl letters are not editing keys. A selection (from those keys or the pointer) is replaced by what is typed or
// pasted and deleted by Backspace and Delete.
//
// Enter, C-g, Escape, Up, Down and Tab are left to the field's owner.
class LineEditor {
 public:
  void setText(const std::string & text);
  std::string text() const;
  // The cursor, in clusters from the start.
  size_t cursor() const { return cursor_; }
  bool atEnd() const { return cursor_ == clusters_.size(); }
  // The cursor as a byte offset into text(), what LineSyntax's analyzeLine() takes.
  size_t cursorByte() const;
  void setCursor(size_t cursor) {
    cursor_ = std::min(cursor, clusters_.size());
    anchor_.reset();
  }

  // The selection, in clusters: [first, second), empty when there is none.
  std::pair<size_t, size_t> selection() const;
  bool hasSelection() const { return selection().first != selection().second; }
  std::string selectedText() const;
  void selectAll();
  // Removes the selected text; false when there was none.
  bool deleteSelection();
  // Puts the cursor at `column` of the field as last drawn (0 is its first column), extending the selection from where
  // the cursor was when `extend`.
  // A column left of the field (negative) puts the cursor one cluster before the first one shown, so a drag past the
  // edge scrolls as it repeats.
  void placeCursor(int column, bool extend);
  // Selects the word under `column` (as placeCursor() reads it), or the run of non-word characters there.
  void selectWordAt(int column);
  // Moves the cursor by `delta` clusters, extending the selection (a drag held past the field's edge).
  void extendBy(int delta);

  void insert(const std::string & text);
  // Text an input method is composing (see Composition), shown at the cursor, or over the selection, and no part of
  // text(); empty ends it. `start` and `length` are in code points, a negative `start` the end.
  void compose(const std::string & text, int start, int length);
  bool composing() const { return !composed_.empty(); }
  // Returns whether the key was an editing key.
  bool key(const KeyDown & e, KeymapProfile profile = KeymapProfile::TERMINAL);

  // What a field `width` columns wide shows: the text from the scroll
  // position, never splitting a wide cluster (a space stands in), and where
  // the cursor is in it.
  struct View {
    std::string text;
    int cursor_column = 0;
    // The byte offset in text() of the first cluster shown.
    size_t first_byte = 0;
    // The selected columns of `text`, [begin, end); equal when nothing is selected.
    int selection_begin = 0, selection_end = 0;
    // The columns of `text` that are composed text, [begin, end); the cursor and the selection are then inside it.
    int composed_begin = 0, composed_end = 0;
    bool composedAt(int column) const { return column >= composed_begin && column < composed_end; }
  };
  View view(int width);

  // The text the kill commands last took, shared by every editor.
  static std::string & killed();

 private:
  bool isWordCluster(size_t i) const;
  size_t wordBackward(size_t from) const;
  size_t wordForward(size_t from) const;
  void kill(size_t from, size_t to);
  void moveTo(size_t to, bool extend);
  size_t clusterAt(int column) const;
  bool desktopKey(const KeyDown & e);
  static int width(const std::vector<std::string> & clusters, size_t from, size_t to);

  std::vector<std::string> clusters_;
  std::vector<std::string> composed_;
  size_t composed_from_ = 0, composed_to_ = 0;  // the cursor and the end of the selection, in composed_
  size_t cursor_ = 0;
  size_t scroll_ = 0;  // the first cluster shown
  std::optional<size_t> anchor_;  // where a selection started; the cursor is its other end
};

}  // namespace cellui
