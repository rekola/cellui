#pragma once

#include <cellui/Backend.h>
#include <cellui/PlatformEventLoop.h>
#include <cellui/Wakeup.h>

#include <memory>
#include <string>

namespace cellui {

// The Backend of a program with no screen: a display of no rows and no columns
// that shows nothing. It is what the plain line prompt and the headless platform run on, so
// they share one code path and an Application opens the same way for every
// platform.
//
// It reports the end of the program as a CLOSE event: SIGTERM, SIGINT and
// SIGHUP (on Windows Ctrl-C, Ctrl-Break and the console closing), so the
// program ends cleanly, with status 0, from a kill or Ctrl-C, and, with a
// command channel, the end of the input. With a command channel (the line
// platform) every line read from stdin is a LINE event; the terminal is left in
// its own cooked mode, so the line is whatever the system handed over after its
// erase and kill handling. Without one (headless) nothing reads stdin, and the
// end of input is nothing.
//
// At most one that takes the shutdown signals is alive at a time.
class NoScreenBackend : public Backend {
 public:
  // `input_fd` is the descriptor the lines are read from (POSIX; Windows reads
  // standard input).
  // With `signals` false the program's signal handling is left alone (an Application whose start failed).
  explicit NoScreenBackend(bool command_channel, int input_fd = 0, bool signals = true);
  ~NoScreenBackend() override;

  const DisplayInfo & display() const override { return display_; }
  int rows() const override { return 0; }
  int cols() const override { return 0; }
  EventLoop & eventLoop() override { return loop_; }
#ifdef _WIN32
  int inputFd() const override { return -1; }
  int wakeFd() const override { return -1; }
  std::vector<void *> inputHandles() const override { return {wake_.handle()}; }
#else
  int inputFd() const override { return command_channel_ ? fd_ : -1; }
  int wakeFd() const override { return wake_.fd(); }
#endif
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

 protected:
#ifndef _WIN32
  // What the bytes read from the input become: by default lines (the terminal's cooked mode hands one at a time,
  // a pipe whatever it holds). A platform that does its own editing (LineBackend) reads keys instead.
  virtual void consume(const char * data, size_t size, std::vector<BackendEvent> & events);
  // The input ended; whatever was pending is settled.
  virtual void inputEnded(std::vector<BackendEvent> & events);
  // Called at the end of every poll(), whether or not anything was read: for what waits on time.
  virtual void settle(std::vector<BackendEvent> &) { }
  bool closed() const { return closed_; }
  int inputDescriptor() const { return fd_; }
#endif

 private:
  bool signals_ = true;
  struct Channel;

  DisplayInfo display_;
  PlatformEventLoop loop_;
  Wakeup wake_;
  bool command_channel_;
  bool input_is_tty_ = false;
  int fd_;
  bool closed_ = false;
#ifdef _WIN32
  // Lines are read on a thread of their own (a console cannot be waited on) and handed over here.
  std::shared_ptr<Channel> channel_;
#else
  std::string pending_;  // the start of a line not yet complete
  int idle_write_fd_ = -1;
  // After the end of input the descriptor is made one that is never ready, so the loop's source for it does not spin.
  void quiesceInput();
#endif
};

}  // namespace cellui
