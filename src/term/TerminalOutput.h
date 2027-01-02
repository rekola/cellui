#pragma once

#include <cellui/Backend.h>
#include <cellui/HdrBloom.h>
#include <cellui/StageStats.h>
#include <cellui/term/BackdropEmulation.h>
#include <cellui/term/Capabilities.h>
#include <cellui/term/FrameEncoder.h>
#include <cellui/term/FramePacer.h>
#include <cellui/term/ImageEncoder.h>
#include <cellui/term/InputParser.h>
#include <cellui/term/KittyImages.h>
#include <cellui/term/OutputQueue.h>
#include <cellui/term/PictureSettle.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdio>
#include <deque>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

namespace cellui::term {

struct SessionOptions;

// What the application wants of the pointer.
struct PointerModes {
  bool reported = true;  // not left to the terminal's own selection
  bool hover = true;     // with no button held too
  bool shapes = true;
  bool operator==(const PointerModes &) const = default;
};

// What is for the output from elsewhere: the last of each kind, and the replies in the order they came.
struct OutputNews {
  std::vector<TermEvent> replies;  // and RESIZE
  std::optional<std::pair<int, int>> pointer;
  std::optional<PointerModes> modes;
  std::optional<std::string> clipboard;
  bool resumed = false;
};

// Everything that is written to a terminal: frames, paced to the link, and what goes between them. One thread has it, after
// start-up. Nothing is appended while the queue holds bytes, so a terminal that stops reading makes nothing pile up.
inline constexpr char kPixelsOn[] = "\x1b[?1016h";
inline constexpr char kMouseOff[] = "\x1b[?1016l\x1b[?1003;1002;1006l";

// Mouse positions can be asked for in pixels (mode 1016): the terminal has it and the cell size is known.
inline bool pixelMouse(const Capabilities & caps) { return caps.pixel_mouse && caps.display.cell_px_height > 0 && caps.display.cell_px_width > 0; }
// Takes the cell size that a reply says; false when it says none.
bool setCellSize(DisplayInfo & display, const TermEvent & reply);

class TerminalOutput {
 public:
  using TimePoint = std::chrono::steady_clock::time_point;
  // `caps` are start-up's. `parser` is told of each cursor report a fence asks for.
  TerminalOutput(int fd, const SessionOptions & options, const Capabilities & caps, InputParser & parser, std::shared_ptr<KittyImageRegistry> kitty_ids);
  ~TerminalOutput();

  // What sets the modes, as they are wanted now.
  std::string setup() const;
  void take(OutputNews && news);

  // One turn: writes what it can and starts a frame when the pacer allows one.
  void pump();
  void flush();
  bool empty() const { return out_.empty(); }
  // When pump() has something to do though nothing came.
  std::optional<TimePoint> deadline() const;
  // Writes for `limit` at most and gives up the rest. Whether that may have cut a sequence in two.
  bool drain(std::chrono::milliseconds limit);

  void requestFrame() { pacer_.requestFrame(); }
  void setFrameHandler(Backend::FrameHandler handler);
  void present(const CellBuffer & frame, const CursorRequest & cursor, const std::vector<ImagePlacement> & images, const FrameInfo * info);
  void redraw() { encoder_.invalidate(); }
  void write(const std::string & bytes);
  // The least time between two frames like the one that is being made: what the link needs for it, or what making it took.
  std::chrono::steady_clock::duration framePace() const { return std::max(pacer_.gap(), std::chrono::steady_clock::now() - frame_started_); }

  LinkMonitor & link() { return link_; }
  const LinkMonitor & link() const { return link_; }
  PacerStats pacerStats() const;
  double estimatedBytesPerSec() const { return pacer_.estimatedBytesPerSec(); }
  MouseCursor mouseCursor() const { return shown_cursor_; }

 private:
  // The latest frame presented outside the pacer's turn, sent when it allows.
  struct Held {
    CellBuffer frame{0, 0};
    CursorRequest cursor;
    std::vector<ImagePlacement> images;
    std::vector<BackdropLayer> layers;
    std::vector<CellBorder> borders;
    std::vector<TextRun> runs;
  };
  struct Mark {
    uint64_t end;  // the queue position after the frame (or the fence in front of it)
    FrameBytes size;
    bool lead;     // the fence in front of a frame, not the frame
    size_t lead_bytes = 0;
  };
  // Float pictures flattened (flattenHdr(): 8-bit pixels, or encoded floats for Sixel), by the placement's key, with what each was made from so a
  // changed picture is recomputed only where it changed. Kept while a frame shows the picture.
  struct Flattened {
    HdrFlattenState state;
    std::shared_ptr<const Image> flat;
    uint64_t version = ~0ull;
    bool used = false;
  };

  void reply(const TermEvent & e);
  void writeNews();
  // Positions in pixels are another encoding of the reports, so they are asked for after the usual one.
  std::string mouseOn() const { return std::string(modes_.hover ? "\x1b[?1003;1006h" : "\x1b[?1002;1006h") + (pixelMouse(caps_) ? kPixelsOn : ""); }
  // The image encoder's profile for the capabilities, with the session's dithering.
  ImageEncoder::Profile imageProfile() const;
  std::vector<ImagePlacement> flattenPictures(const std::vector<ImagePlacement> & images, bool backdrop);
  void sendFrame(const CellBuffer & frame, const CursorRequest & cursor, const std::vector<ImagePlacement> & images,
                 const std::vector<BackdropLayer> & layers, const std::vector<CellBorder> & borders,
                 const std::vector<TextRun> & runs);
  std::string fenceBytes();
  void logPacerFrame(TimePoint at);
  void logLinkStats(TimePoint now);
  // Once a second: the class, from the bandwidth estimate, but only on a second the link held frames back
  // (otherwise the estimate says what the application sent, not what the link carries) and not in
  // the first seconds, while the estimate is still a lower bound.
  void updateLink(TimePoint now);

  int fd_;
  bool mouse_;
  Dither::Method dither_;
  Capabilities caps_;
  int rows_;
  InputParser & parser_;

  // A frame is followed by a fence (a cursor position query) whose reply acknowledges it.
  OutputQueue out_;
  std::deque<Mark> marks_;
  // Since when the terminal has taken nothing of what waits for it.
  std::optional<TimePoint> blocked_since_;

  // What is still to be written once the queue is empty.
  PointerModes modes_, wanted_modes_;
  std::optional<std::string> clipboard_;
  bool resumed_ = false, resized_ = false, recreate_images_ = false, pixels_on_ = false;
  // The areas of the last frame that asked for a pointer shape, the cell the
  // pointer is in, and the shape the terminal was told to show.
  std::vector<CursorArea> cursor_areas_;
  int pointer_row_ = -1, pointer_col_ = -1;
  MouseCursor shown_cursor_ = MouseCursor::DEFAULT;

  FrameEncoder encoder_;
  // Every kitty id the session transmits, from every image feature; deleted when the terminal is restored.
  std::shared_ptr<KittyImageRegistry> kitty_ids_;
  ImageEncoder images_;
  std::unordered_map<uint64_t, Flattened> flattened_;
  // What a terminal makes of a backdrop (it cannot blur one).
  BackdropEmulation backdrops_;
  // Sixel pictures are hidden while they move (see PictureSettle); the frame they were hidden from is kept
  // to be shown again when they are due back.
  PictureSettle settle_;
  std::optional<Held> settle_held_;
  std::optional<Held> held_;

  PacerConfig pacer_config_;
  FramePacer pacer_;
  Backend::FrameHandler frame_handler_;
  bool pacing_ = false;
  bool in_frame_ = false;
  TimePoint frame_started_{};
  bool frame_presented_ = false;
  size_t late_replies_ = 0;
  size_t kitty_errors_ = 0;
  std::string last_kitty_error_;

  LinkMonitor link_;
  QualityThresholds link_thresholds_;
  TimePoint link_opened_{}, link_last_pump_{}, link_last_update_{}, link_stalled_at_{};
  double link_blocked_seconds_ = 0;
  bool link_was_blocked_ = false;  // at the last turn: the link held the next frame back
  size_t link_stalls_seen_ = 0;

  std::FILE * pacer_log_ = nullptr;  // SYNTH_PACER_LOG: one line per acknowledged frame
  TimePoint pacer_log_start_{};
  // SYNTH_LINK_STATS=<file>: a line a second of what the link carried (see logLinkStats()).
  std::FILE * link_log_ = nullptr;
  TimePoint link_log_last_{};
  FrameBytes link_log_mark_;
  size_t link_log_frames_ = 0;
  std::map<std::string, ImageEncoder::PictureStat> link_log_pictures_;
  // The stage totals and the thread's CPU time at the last line, for the line's differences.
  std::array<int64_t, kStageCount> link_log_stages_{};
  int64_t link_log_cpu_ = 0;
};

}  // namespace cellui::term
