#pragma once

#include <cstdio>
#include <string>

namespace cellui {

// Where a line prompt writes: complete lines, each ended by a newline and
// nothing else (the terminal driver turns it into carriage return and line
// feed where paper needs both), and a prompt that never has text written on
// its line. A line that arrives while the prompt is showing (a notification) starts on a
// line of its own, and the prompt comes back after it.
class PlainConsole {
 public:
  PlainConsole(std::FILE * out, std::string prompt) : out_(out), prompt_(std::move(prompt)) {}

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
};

}  // namespace cellui
