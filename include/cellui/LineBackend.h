#pragma once

#include <cellui/KeyReader.h>
#include <cellui/LinePrompt.h>
#include <cellui/NoScreenBackend.h>
#include <cellui/PlainConsole.h>
#include <cellui/term/InputParser.h>

#include <cstdio>
#include <optional>
#include <string>

#ifndef _WIN32
#include <termios.h>
#endif

namespace cellui {

// The platform of a terminal that can be addressed but whose program has no screen to lay out: a command line
// that is edited where it stands, in the terminal's own scrollback, with no alternate screen and no frames
// (`--ui line`). It is the dumb platform's program (LineShell, the same commands, the same plain output) with
// the terminal in raw mode and the editing done here: keys through the terminal's InputParser and KeyReader,
// so Meta, arrows and paste read as in the full-screen UI, into a LinePrompt. A line the person enters reaches
// the program as a LINE event, as on the dumb platform.
//
// Only a terminal: the line is drawn with cursor movement, so where dumbRule() says the terminal cannot be
// addressed the dumb platform is the one to use. No Windows version yet.
class LineBackend : public NoScreenBackend, public LiveLine {
 public:
  // `out` is where the line is drawn and what the program writes to (stdout).
  explicit LineBackend(std::FILE * out = stdout, int input_fd = 0);
  ~LineBackend() override;

  // False when the terminal could not be put in raw mode (not a terminal).
  bool ok() const { return raw_; }
  LinePrompt & prompt() { return prompt_; }
  // The terminal's width in columns, 0 when it does not say.
  int columns() const;

  // LiveLine
  void suspend() override;
  void resume() override;
  void show() override;

  std::optional<TimePoint> nextDeadline() const override;

 protected:
  void consume(const char * data, size_t size, std::vector<BackendEvent> & events) override;
  void inputEnded(std::vector<BackendEvent> & events) override;
  void settle(std::vector<BackendEvent> & events) override;

 private:
  void drain(std::vector<BackendEvent> & events);
  void handle(const term::TermEvent & e, std::vector<BackendEvent> & events);
  void draw();
  void put(const std::string & bytes);
  int width() const { return columns() > 0 ? columns() : 80; }

  std::FILE * out_;
  bool raw_ = false;
  struct termios saved_ {};
  term::InputParser parser_;
  KeyReader keys_;
  LinePrompt prompt_;
  // A line is being edited on the screen (the prompt is up); suspended: it is off the screen for a moment.
  bool active_ = false;
  bool suspended_ = false;
};

}  // namespace cellui
