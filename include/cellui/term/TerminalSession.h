#pragma once

#include <cellui/Backend.h>
#include <cellui/PollEventLoop.h>
#include <cellui/term/Capabilities.h>
#include <cellui/term/FramePacer.h>
#include <cellui/term/ImageEncoder.h>
#include <cellui/term/InputParser.h>
#include <cellui/term/KittyImages.h>

#include <chrono>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

namespace cellui::term {

class TerminalInput;
class TerminalOutput;
struct InputRead;
struct OutputNews;
struct PointerModes;

struct SessionOptions {
  // The terminal to use; -1 opens /dev/tty, leaving standard input and
  // output alone (and blocking, for anything else that writes to them).
  int fd = -1;
  // Keep the line discipline's signals: Ctrl-C, Ctrl-Z and Ctrl-\ then
  // never arrive as keys.
  bool line_signals = false;
  // Restore the terminal when the process dies of a signal. A termination
  // signal (INT, TERM, HUP, QUIT) the program handles itself is passed on
  // to its handler instead, which ends the session normally.
  bool install_signal_handlers = true;
  bool mouse = true;
  // How what has to meet a palette (Sixel images) is dithered.
  Dither::Method dither = Dither::Method::ORDERED;
  Environment env = Environment::fromProcess();
  std::chrono::milliseconds grace{25};
  // How frames are paced to the link (see FramePacer).
  PacerConfig pacer;
  // How the link is classified (LinkStatus.h).
  QualityClassifierConfig link;
  QualityThresholds link_thresholds;
  // The caller runs a render worker where framesOnWorker() says so, as Application does. CELLUI_TERMINAL_WORKER=0 keeps
  // everything on the caller's thread.
  bool may_use_worker = false;
  // For a test: called as a frame is presented, on the thread that makes it.
  std::function<void()> in_present;
};

// A full-screen session on a POSIX terminal: the terminal put into the
// mode the UI needs, start-up negotiation, frames written, input read, and
// everything put back on close, on exit, or when the process dies of a
// signal.
//
// Without a worker one thread calls everything except wake(), and the session is a
// source of its eventLoop(): what the terminal sends, a signal or wake(), output it has
// room for again, and the deadlines of the parser and the pacer. With one, the worker has
// all that is written (TerminalOutput) and a thread of the session's all that is read
// (TerminalInput): a key goes to the application while a picture is encoded, and a reply
// has the time it came however busy the application is.
class TerminalSession : public Backend {
 public:
  using TimePoint = InputParser::TimePoint;

  // Starts a session; nullptr (with *error set) when there is no usable
  // terminal. Waits for the start-up replies, at most Discovery::timeout().
  static std::unique_ptr<TerminalSession> open(SessionOptions options, std::string * error = nullptr);
  ~TerminalSession() override;
  TerminalSession(const TerminalSession &) = delete;
  TerminalSession & operator=(const TerminalSession &) = delete;

  // Puts the terminal back as it was. Idempotent.
  void close();

  // What start-up learned; display() is its part the application sees.
  const Capabilities & capabilities() const { return caps_; }
  const DisplayInfo & display() const override { return caps_.display; }
  std::unique_ptr<Charts> createCharts() const override;
  CellGraphicsRenderer createCellGraphicsRenderer() const override;
  int rows() const override { return rows_; }
  int cols() const override { return cols_; }

  EventLoop & eventLoop() override { return loop_; }

  // Frames are paced to the link: the handler is called when the pacer lets a
  // frame start, with the monotonic clock in microseconds. Without a handler
  // present() sends at once and nothing is paced.
  void requestFrame() override;
  void setFrameHandler(FrameHandler handler) override;

  // What the pacer has learned of the link, and the bandwidth it sends by (bytes
  // a second; 0 until known).
  double estimatedBytesPerSec() const;
  PacerStats pacerStats() const;

  // The link's class and description, from what the pacer has learned.
  LinkStatus linkStatus() const override;
  void setLinkHandler(LinkHandler handler) override;
  void setQualityPin(std::optional<QualityLevel> pin) override;
  std::chrono::steady_clock::duration framePace() const override;

  bool framesApart() const override { return on_worker_; }
  bool framesOnWorker() const override { return on_worker_; }
  void beginFrames(EventLoop & loop) override;
  void endFrames() override;
  void leaveBehind() override;

  // The same events as the terminal sent them, queries' replies aside.
  std::vector<TermEvent> pollTerm();

  // Draws a frame (see FrameEncoder) and its images (ImageEncoder).
  // A real terminal has no use for the frame info.
  void present(const CellBuffer & frame, const CursorRequest & cursor = {}, const std::vector<ImagePlacement> & images = {},
               const FrameInfo * info = nullptr) override;
  // The next present() redraws the whole screen (after the screen may have
  // been disturbed, Emacs's C-l).
  void redraw() override;
  // Only when the session was opened with the mouse (SessionOptions::mouse).
  void setNativeSelection(bool on) override;
  // OSC 52: the terminal puts the text on its clipboard if it lets programs.
  void setClipboardText(const std::string & text) override;
  void setPointerDetail(bool hover, bool shapes) override;
  // Queues raw bytes and writes what the terminal takes now; the rest goes
  // as it can (never blocks). The thread that makes the frames.
  void write(const std::string & bytes);

  // The pointer's shape the last frame asked for over the cell it is in.
  MouseCursor mouseCursor() const;

  // Has the session look at its terminal again; any thread may call it, and
  // so may a signal handler.
  void wake();

  // The bytes that undo the session's terminal modes, as close() sends
  // them.
  const std::string & restoreSequence() const { return restore_; }

  // The session's part in a wait, for a program that takes pollTerm()'s events with a source of its own.
  std::optional<TimePoint> prepareWait(std::vector<Wait> & waits) override;
  bool checkWait(std::span<const Wait> waits) override;

 protected:
  // Every event available now, as the application sees them. A resize is
  // reported with the new size, already read from the terminal.
  std::vector<BackendEvent> readEvents() override;

 private:
  class OutputSource;
  struct Read {
    TermEvent event;
    uint64_t generation;  // of the frame shown when it was read
  };
  TerminalSession();
  bool start(SessionOptions & options, std::string * error);
  void negotiate(const Environment & env);
  void makeRestoration();
  // Hands what was read to the two sides it is for.
  void deliver(InputRead && read);
  void tell(OutputNews && news);
  void tellModes();
  void takeNews();
  bool hasEvents() const;
  std::deque<Read> takeEvents();
  bool follow(const TermEvent & e);

  PollEventLoop loop_;
  int fd_ = -1;
  bool own_fd_ = false;
  bool open_ = false;
  bool on_worker_ = false;
  std::function<void()> in_present_;
  bool mouse_ = true;
  // The application's own: what it was told of the display, and what it asked of the pointer.
  int rows_ = 24, cols_ = 80;
  bool size_known_ = false;
  Capabilities caps_;
  std::unique_ptr<PointerModes> modes_;
  std::string restore_;

  std::shared_ptr<KittyImageRegistry> kitty_ids_ = std::make_shared<KittyImageRegistry>();
  std::unique_ptr<TerminalInput> input_;
  std::unique_ptr<TerminalOutput> output_;
  Connection frames_hook_, output_source_;

  mutable std::mutex mutex_;
  std::deque<Read> events_;            // for the application
  std::unique_ptr<OutputNews> news_;   // for the output
  EventLoop * frames_loop_ = nullptr;  // the worker's, while it makes frames
};

}  // namespace cellui::term
