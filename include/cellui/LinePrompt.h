#pragma once

#include <cellui/Input.h>
#include <cellui/InputEvents.h>
#include <cellui/LineEditor.h>

#include <functional>
#include <string>
#include <vector>

namespace cellui {

// One command line being typed, for a program with a terminal but no screen to lay out (the `line` platform):
// the same editing keys as every cellui field (LineEditor), Tab completion of the command name as the palette
// and the status line do it (Completion.h), a history of the lines entered, and what to draw under and after the
// text. It reads no terminal and writes none: keys in, a Screen out, so a line prompt on a socket or a test can
// drive it, and what a display adds (colour, spans) is the display's.
//
//   Enter           submit             C-g, C-c    clear the line (a second C-c on an empty one ends it)
//   C-d             delete, or end the input on an empty line
//   Up/C-p, Down/C-n  the history      Tab         complete the command name; a second Tab lists the choices
//
// Everything else is LineEditor's.
class LinePrompt {
 public:
  struct Host {
    // The command names Tab completes; unset or empty: Tab inserts nothing.
    std::function<std::vector<std::string>()> names;
  };

  enum class Result {
    NONE,    // nothing for the owner to do but draw again
    SUBMIT,  // a line was entered: submitted() has it
    END,     // the person ended the input (C-d on an empty line, C-c twice)
  };

  void setPrompt(std::string prompt) { prompt_ = std::move(prompt); }
  void setHost(Host host) { host_ = std::move(host); }

  Result key(const KeyDown & e);
  // Pasted text goes in as one line.
  void paste(const std::string & text);

  // The line just submitted (valid after SUBMIT, until the next key).
  const std::string & submitted() const { return submitted_; }

  // What to show: the prompt and the visible part of the line, where the cursor is in it, a note after the text
  // ("[No match]", "[Sole completion]") and, after a second Tab, the names to choose from on a row below.
  struct Screen {
    std::string prompt;
    std::string text;
    int cursor_column = 0;  // from the start of the prompt
    std::string note;
    std::string choices;    // "" when there is no row below
  };
  // For a line `width` columns wide: the prompt, the text, a space and the note have to fit.
  Screen screen(int width);

  const std::vector<std::string> & history() const { return history_; }
  bool empty() const { return editor_.text().empty(); }

 private:
  void edited();
  void complete();
  void recall(int direction);

  std::string prompt_ = "> ";
  Host host_;
  LineEditor editor_;
  std::vector<std::string> history_;
  // Where Up/Down is in the history: history_.size() is the line being typed, kept in draft_.
  size_t at_history_ = 0;
  std::string draft_;
  std::string submitted_;
  std::string note_;
  std::string choices_;
  bool tab_again_ = false;  // the last key was a Tab that had choices to show
  bool interrupted_ = false;  // the last key was a C-c on a line with text
};

}  // namespace cellui
