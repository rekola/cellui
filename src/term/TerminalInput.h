#pragma once

#include <cellui/term/Capabilities.h>
#include <cellui/term/InputParser.h>
#include <cellui/term/TermEvent.h>

#include <atomic>
#include <functional>
#include <optional>
#include <termios.h>
#include <thread>
#include <utility>
#include <vector>

namespace cellui::term {

struct InputRead {
  std::vector<TermEvent> events;
  bool resumed = false;  // the process was suspended, and the terminal's modes may be others now
};

// Everything that is read from a terminal: its bytes, its size and what the signal handlers noted. One thread has it: the
// caller's, which waits for it and calls collect(), or from start() to stop() one of its own.
class TerminalInput {
 public:
  using TimePoint = InputParser::TimePoint;

  // Keeps the descriptor and makes the pipe that ends its waits. errno says why it could not.
  bool open(int fd, bool line_signals);
  void close();
  ~TerminalInput() { close(); }

  // The line discipline as a session needs it. False when the terminal refuses.
  bool setRaw() const;
  // The size in cells, and in `display` the cell's in pixels where that was unknown; no value where the terminal says none.
  std::optional<std::pair<int, int>> readSize(DisplayInfo & display) const;
  // The cell size the parser turns positions in pixels into cells with.
  void setDisplay(const Capabilities & caps, bool mouse);

  // All there is now, without blocking.
  InputRead collect();
  std::optional<TimePoint> deadline() const { return parser_.nextDeadline(); }
  bool ended() const { return ended_; }
  int wakeHandle() const { return wake_read_; }
  int wakeWriteHandle() const { return wake_write_; }
  // Ends the wait of whoever waits for it. Any thread.
  void wake();

  // `deliver` gets what came, on the thread.
  void start(std::function<void(InputRead &&)> deliver);
  void stop();

  InputParser & parser() { return parser_; }

 private:
  void run(const std::function<void(InputRead &&)> & deliver);

  int fd_ = -1;
  int wake_read_ = -1, wake_write_ = -1;
  bool line_signals_ = false;
  bool ended_ = false;
  bool pixel_mouse_ = false;
  InputParser parser_;
  std::thread thread_;
  std::atomic<bool> stopping_{false};
};

}  // namespace cellui::term
