#pragma once

#include <cellui/StyledText.h>

#include <cstdio>
#include <functional>
#include <string>

namespace cellui {

// Where a line prompt writes: complete lines, each ended by a newline and
// nothing else (the terminal driver turns it into carriage return and line
// feed where paper needs both), and a prompt that never has text written on
// its line. A line that arrives while the prompt is showing (a notification) starts on a
// line of its own, and the prompt comes back after it.
//
// A line prompt that edits its line on the terminal (the `line` platform) is a LiveLine: what is written is
// put between taking the edit line off the screen and drawing it again, so it needs no tricks of the console's.
class LiveLine {
 public:
  virtual ~LiveLine() = default;
  // The edit line (and what hangs under it) comes off the screen; the cursor is where it began.
  virtual void suspend() = 0;
  // It is drawn again below whatever was written, if a line is being edited.
  virtual void resume() = 0;
  // The prompt comes up for a new line.
  virtual void show() = 0;
};

class PlainConsole {
 public:
  PlainConsole(std::FILE * out, std::string prompt) : out_(out), prompt_(std::move(prompt)) {}

  void setLive(LiveLine * live) { live_ = live; }
  // What a line goes through on its way to the terminal, for one that is not UTF-8 (the line platform).
  void setEncoder(std::function<std::string(const std::string &)> encoder) { encoder_ = std::move(encoder); }
  // What a styled line becomes where the display has colour (SGR codes); unset, its plain text.
  void setStyler(std::function<std::string(const StyledLine &)> styler) { styler_ = std::move(styler); }
  void writeStyled(const StyledLine & line) { writeLine(styler_ ? styler_(line) : line.plain()); }
  // One finished line.
  void writeLine(const std::string & line);
  // The prompt, for the person to type after; shown by whoever has no more to say.
  void showPrompt();
  // Whether the prompt is up, waiting for a line.
  bool atPrompt() const { return at_prompt_; }
  // The person's line has been read: whatever is written now is the command's.
  void lineTaken() { at_prompt_ = false; }

 private:
  std::FILE * out_;
  std::string prompt_;
  bool at_prompt_ = false;
  LiveLine * live_ = nullptr;
  std::function<std::string(const std::string &)> encoder_;
  std::function<std::string(const StyledLine &)> styler_;
};

}  // namespace cellui
