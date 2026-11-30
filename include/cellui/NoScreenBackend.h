#pragma once

#include <cellui/Backend.h>
#include <cellui/PlatformEventLoop.h>
#include <cellui/Wakeup.h>

#include <string>

namespace cellui {

// The Backend of a program with no screen: a display of no rows and no columns
// that shows nothing. It is what the dumb and the headless platforms run on, so
// they share one code path and an Application opens the same way for every
// platform.
//
// It reports the end of the program as a CLOSE event: SIGTERM, SIGINT and
// SIGHUP (so the program ends cleanly, with status 0, from a kill or Ctrl-C),
// and, with a command channel, the end of the input. With a command channel
// (the dumb platform) every line read from `input_fd` is a LINE event; the
// terminal is left in its own cooked mode, so the line is whatever the kernel
// handed over after its erase and kill handling. Without one (headless) nothing
// reads stdin, and the end of input is nothing.
//
// POSIX only. At most one is alive at a time: it owns the shutdown signals.
class NoScreenBackend : public Backend {
 public:
  explicit NoScreenBackend(bool command_channel, int input_fd = 0);
  ~NoScreenBackend() override;

  const DisplayInfo & display() const override { return display_; }
  int rows() const override { return 0; }
  int cols() const override { return 0; }
  EventLoop & eventLoop() override { return loop_; }
  int inputFd() const override { return command_channel_ ? fd_ : -1; }
  int wakeFd() const override { return wake_.fd(); }
  std::optional<TimePoint> nextDeadline() const override { return std::nullopt; }
  std::vector<BackendEvent> poll() override;
  void present(const CellBuffer &, const CursorRequest &, const std::vector<ImagePlacement> &, const FrameInfo *) override { }
  void redraw() override { }
  // There is nothing to draw, so no frame is ever due.
  void requestFrame() override { }
  void setFrameHandler(FrameHandler) override { }

  bool hasCommandChannel() const { return command_channel_; }
  // Whether stdin is a terminal (the prompt is shown only then).
  bool inputIsTerminal() const { return input_is_tty_; }
  // Ends the program as a signal does.
  void requestClose();

 private:
  DisplayInfo display_;
  PlatformEventLoop loop_;
  Wakeup wake_;
  bool command_channel_;
  bool input_is_tty_ = false;
  int fd_;
  std::string pending_;  // the start of a line not yet complete
  bool closed_ = false;
};

}  // namespace cellui
