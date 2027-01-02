#include "TerminalOutput.h"

#include "PngPixels.h"

#include <cellui/term/Discovery.h>
#include <cellui/term/TerminalSession.h>

#include <algorithm>
#include <cstdlib>
#include <format>
#include <poll.h>
#include <tuple>
#include <utility>

namespace cellui::term {

namespace {

// How long the terminal may take nothing before the application is told.
constexpr std::chrono::seconds kStalledAfter{1};

std::string base64(const std::string & text) {
  static const char table[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
  std::string encoded;
  for (size_t i = 0; i < text.size(); i += 3) {
    const size_t n = std::min<size_t>(3, text.size() - i);
    uint32_t v = static_cast<uint32_t>(static_cast<unsigned char>(text[i])) << 16;
    if (n > 1) v |= static_cast<uint32_t>(static_cast<unsigned char>(text[i + 1])) << 8;
    if (n > 2) v |= static_cast<uint32_t>(static_cast<unsigned char>(text[i + 2]));
    encoded += table[(v >> 18) & 63];
    encoded += table[(v >> 12) & 63];
    encoded += n > 1 ? table[(v >> 6) & 63] : '=';
    encoded += n > 2 ? table[v & 63] : '=';
  }
  return encoded;
}

}  // namespace

bool setCellSize(DisplayInfo & display, const TermEvent & e) {
  if (e.reply != ReplyKind::WINDOW_REPORT || e.params.size() != 3 || e.params[0] != 6 || e.params[1] <= 0) return false;
  display.cell_px_height = e.params[1];
  display.cell_px_width = e.params[2];
  display.display_scale = estimateDisplayScale(display.cell_px_height);
  return true;
}

TerminalOutput::TerminalOutput(int fd, const SessionOptions & options, const Capabilities & caps, InputParser & parser, std::shared_ptr<KittyImageRegistry> kitty_ids)
  : fd_(fd), mouse_(options.mouse), dither_(options.dither), caps_(caps), rows_(caps.rows), parser_(parser),
    encoder_(EncoderProfile::from(caps)), kitty_ids_(std::move(kitty_ids)), images_(imageProfile(), kitty_ids_),
    pacer_config_(options.pacer), pacer_(caps.dec_cursor_report || caps.cursor_report, options.pacer),
    link_(options.link, transportCadence()), link_thresholds_(options.link_thresholds), link_opened_(std::chrono::steady_clock::now()) {
  if (const char * path = std::getenv("SYNTH_LINK_STATS")) {
    link_log_ = std::fopen(path, "a");
    if (link_log_) StageStats::enable();
  }
  if (const char * path = std::getenv("SYNTH_PACER_LOG")) pacer_log_ = std::fopen(path, "a");
}

TerminalOutput::~TerminalOutput() {
  if (link_log_) std::fclose(link_log_);
  if (pacer_log_) std::fclose(pacer_log_);
}

std::string TerminalOutput::setup() const {
  std::string s;
  // Without the kitty protocol, xterm's modifyOtherKeys reports modified
  // keys a legacy encoding cannot express.
  if (!caps_.kitty_keyboard) s += "\x1b[>4;2m\x1b[>2;1m";
  s += "\x1b[?7l";    // no autowrap: the last cell never scrolls the screen
  s += "\x1b[?25l";   // cursor hidden
  s += "\x1b[?2004h"; // bracketed paste
  s += "\x1b[?1004h"; // focus reports
  s += "\x1b=";       // application keypad: Ctrl+numpad / and * arrive as keys of their own
  if (mouse_ && modes_.reported) s += mouseOn();
  return s;
}

void TerminalOutput::take(OutputNews && news) {
  for (const TermEvent & e : news.replies) reply(e);
  if (news.pointer) std::tie(pointer_row_, pointer_col_) = *news.pointer;
  if (news.modes) wanted_modes_ = *news.modes;
  if (news.clipboard) clipboard_ = std::move(news.clipboard);
  resumed_ |= news.resumed;
  if (out_.empty()) writeNews();
}

void TerminalOutput::reply(const TermEvent & e) {
  if (e.type == TermEvent::Type::RESIZE) {
    rows_ = e.rows;
    encoder_.invalidate();
    resized_ = true;
  } else if (e.reply == ReplyKind::DEC_CURSOR_POSITION || e.reply == ReplyKind::CURSOR_POSITION) {
    // A fence's reply: the oldest frame in flight has been taken in.
    if (!pacing_) return;
    if (late_replies_ > 0) {
      late_replies_--;
      return;
    }
    const size_t before = pacer_log_ ? pacerStats().frame_acks : 0;
    pacer_.onAck(e.at);
    if (pacer_log_ && pacerStats().frame_acks != before) logPacerFrame(e.at);
  } else if (e.reply == ReplyKind::KITTY_GRAPHICS) {
    std::string error = images_.handleKittyReply(e.text);
    if (error.empty()) return;
    kitty_errors_++;
    last_kitty_error_ = std::move(error);
  } else {
    const bool pixels = pixelMouse(caps_);
    if (!setCellSize(caps_.display, e)) return;
    recreate_images_ = true;
    pixels_on_ |= !pixels && pixelMouse(caps_);
  }
}

// What goes between frames. Only into an empty queue, each once and as it is wanted by then.
void TerminalOutput::writeNews() {
  if (!out_.empty()) return;
  if (std::exchange(resumed_, false)) {
    // Back from a suspend: the modes may have been reset meanwhile.
    modes_ = wanted_modes_;
    out_.append("\x1b[?1049h" + std::string(caps_.kitty_keyboard ? "\x1b[>u\x1b[=27u" : "") + setup());
  }
  if (std::exchange(resized_, false)) out_.append("\x1b[16t");  // the cell size may have changed with the font
  if (std::exchange(recreate_images_, false)) {
    out_.append(images_.clear());
    images_ = ImageEncoder(imageProfile(), kitty_ids_);
  }
  if (std::exchange(pixels_on_, false) && mouse_ && modes_.reported) out_.append(kPixelsOn);
  if (wanted_modes_ != modes_) {
    const PointerModes was = std::exchange(modes_, wanted_modes_);
    if (mouse_ && modes_.reported != was.reported) {
      out_.append(modes_.reported ? mouseOn() : kMouseOff);
    } else if (mouse_ && modes_.reported && modes_.hover != was.hover) {
      // Drag motion only, or every motion; the encoding stays on.
      out_.append(modes_.hover ? "\x1b[?1002l\x1b[?1003h" : "\x1b[?1003l\x1b[?1002h");
    }
  }
  if (const auto text = std::exchange(clipboard_, std::nullopt)) out_.append("\x1b]52;c;" + base64(*text) + "\x07");
  // Back to the default, and no more updates, while shapes are off.
  const MouseCursor cursor = modes_.shapes ? mouseCursorAt(cursor_areas_, pointer_row_, pointer_col_) : MouseCursor::DEFAULT;
  if (cursor != shown_cursor_) {
    shown_cursor_ = cursor;
    out_.append(std::string("\x1b]22;") + mouseCursorName(cursor) + "\x1b\\");
  }
  if (!out_.empty()) flush();
}

void TerminalOutput::write(const std::string & bytes) {
  out_.append(bytes);
  flush();
}

std::optional<TerminalOutput::TimePoint> TerminalOutput::deadline() const {
  std::optional<TimePoint> deadline;
  auto consider = [&](std::optional<TimePoint> t) {
    if (t && (!deadline || *t < *deadline)) deadline = t;
  };
  if (blocked_since_ && !link_.status().stalled) consider(*blocked_since_ + kStalledAfter);
  if (!pacing_) return deadline;
  // While the queue holds bytes the write source wakes the loop for the next
  // frame; the clock is still wanted for a stall.
  consider(pacer_.deadline(out_.empty()));
  if (settle_held_) consider(settle_.deadline());
  return deadline;
}

ImageEncoder::Profile TerminalOutput::imageProfile() const {
  ImageEncoder::Profile profile = ImageEncoder::Profile::from(caps_);
  profile.dither = dither_;
  return profile;
}

void TerminalOutput::flush() {
  const uint64_t before = out_.accepted();
  const bool ok = out_.flush(fd_);
  const auto now = std::chrono::steady_clock::now();
  // A frame is sent when its last byte has been taken by the descriptor.
  while (!marks_.empty() && marks_.front().end <= out_.accepted()) {
    Mark mark = marks_.front();
    marks_.pop_front();
    if (mark.lead) pacer_.onLeadSent(now);
    else pacer_.onFrameSent(mark.size, now, mark.lead_bytes);
  }
  if (!ok) {
    // The terminal is gone; the read side reports the end.
    out_.discard();
    marks_.clear();
  }
  if (out_.empty()) blocked_since_.reset();
  else if (!blocked_since_ || out_.accepted() != before) blocked_since_ = now;
}

bool TerminalOutput::drain(std::chrono::milliseconds limit) {
  auto end = std::chrono::steady_clock::now() + limit;
  while (!out_.empty()) {
    auto now = std::chrono::steady_clock::now();
    if (now >= end) break;
    struct pollfd p = {fd_, POLLOUT, 0};
    ::poll(&p, 1, static_cast<int>(std::chrono::duration_cast<std::chrono::milliseconds>(end - now).count()) + 1);
    flush();
  }
  // What did not go is given up: the restoration matters more.
  const bool cut = !out_.empty();
  out_.discard();
  marks_.clear();
  return cut;
}

void TerminalOutput::setFrameHandler(Backend::FrameHandler handler) {
  frame_handler_ = std::move(handler);
  pacing_ = static_cast<bool>(frame_handler_);
}

PacerStats TerminalOutput::pacerStats() const {
  PacerStats stats = pacer_.stats(std::chrono::steady_clock::now());
  stats.kitty_errors = kitty_errors_;
  stats.last_kitty_error = last_kitty_error_;
  return stats;
}

std::string TerminalOutput::fenceBytes() {
  if (caps_.dec_cursor_report) {
    parser_.expectDecCursorReport();
    return "\x1b[?6n";
  }
  // The plain query's reply looks like F3 with modifiers when the cursor is on
  // row 1: park it lower first, and put it back (position and pen) so the
  // shown text cursor stays where the frame placed it.
  parser_.expectCursorReport();
  if (rows_ < 2) return "\x1b[6n";
  return "\x1b" "7\x1b[" + std::to_string(rows_) + ";1H\x1b[6n\x1b" "8";
}

// One line per acknowledged frame: when, its bytes, the terminal's response delay D, the estimate B, the
// class, the bytes in flight, what the frame was good for (0 none, 1 app-limited, 2 saturated, 3 probe) and
// its own sample.
void TerminalOutput::logPacerFrame(TimePoint at) {
  if (pacer_log_start_ == TimePoint{}) pacer_log_start_ = at;
  PacerStats s = pacerStats();
  const std::string line =
      std::format("t={:.3f} S={} D={:.1f}ms Dmin={:.1f}ms B={:.0f} class={} in_flight={} grade={} sample={:.0f}\n",
                  std::chrono::duration<double>(at - pacer_log_start_).count(), s.last_payload, s.delay_typ_us / 1000.0, s.rtt_min_us / 1000.0,
                  s.bandwidth, static_cast<int>(link_.status().quality_level), s.bytes_in_flight, s.last_grade, s.last_sample);
  std::fputs(line.c_str(), pacer_log_);
  std::fflush(pacer_log_);
}

// One line a second, key=value, for measuring what a link carries: the frames and bytes sent in the second
// (picture data, placement, the rest), the pacer's bandwidth and RTT, and each picture size uploaded as WxH:count/bytes.
void TerminalOutput::logLinkStats(TimePoint now) {
  if (!link_log_) return;
  if (link_log_last_ == TimePoint{}) link_log_last_ = now;
  double dt = std::chrono::duration<double>(now - link_log_last_).count();
  if (dt < 1.0) return;
  PacerStats s = pacerStats();
  const std::string head = std::format("t={:.1f} frames={} upload={} placement={} other={} bandwidth={:.0f} rtt_ms={:.1f} in_flight={} pics=", dt,
                                       s.frames - link_log_frames_, s.totals.upload - link_log_mark_.upload,
                                       s.totals.placement - link_log_mark_.placement, s.totals.other - link_log_mark_.other, s.bandwidth,
                                       s.rtt_min_us / 1000.0, s.bytes_in_flight);
  std::fputs(head.c_str(), link_log_);
  bool first = true;
  for (const auto & [label, stat] : link_log_pictures_) {
    std::fprintf(link_log_, "%s%s:%zu/%zu", first ? "" : ",", label.c_str(), stat.uploads, stat.bytes);
    first = false;
  }
  std::fprintf(link_log_, "%s", first ? "-" : "");
  // This thread's CPU this second, and each stage's share of it (nested stages are counted in the ones
  // that hold them), in microseconds. writer_render is other threads' CPU (ImageSlot writers), not part of cpu_us.
  auto stages = StageStats::totals();
  int64_t cpu = StageStats::cpuNs();
  std::fprintf(link_log_, " cpu_us=%lld stages=", static_cast<long long>((cpu - link_log_cpu_) / 1000));
  bool first_stage = true;
  for (size_t i = 0; i < kStageCount; i++) {
    int64_t us = (stages[i] - link_log_stages_[i]) / 1000;
    if (us == 0) continue;
    std::fprintf(link_log_, "%s%s:%lld", first_stage ? "" : ",", stageName(static_cast<Stage>(i)), static_cast<long long>(us));
    first_stage = false;
  }
  std::fprintf(link_log_, "%s\n", first_stage ? "-" : "");
  std::fflush(link_log_);
  link_log_stages_ = stages;
  link_log_cpu_ = cpu;
  link_log_last_ = now;
  link_log_frames_ = s.frames;
  link_log_mark_ = s.totals;
  link_log_pictures_.clear();
}

namespace {

std::string formatRate(double bytes_per_sec) {
  if (bytes_per_sec >= 1e6) return std::format("{:.1f} MB/s", bytes_per_sec / 1e6);
  if (bytes_per_sec >= 1e3) return std::format("{:.0f} kB/s", bytes_per_sec / 1e3);
  return std::format("{:.0f} B/s", bytes_per_sec);
}

}  // namespace

void TerminalOutput::updateLink(TimePoint now) {
  constexpr auto kInterval = std::chrono::seconds(1);
  constexpr auto kWarmUp = std::chrono::seconds(4);
  if (link_last_update_ == TimePoint{}) link_last_update_ = now;
  if (now - link_last_update_ < kInterval) return;
  double span = std::chrono::duration<double>(now - link_last_update_).count();
  double blocked = link_blocked_seconds_ / span;
  link_blocked_seconds_ = 0;
  link_last_update_ = now;
  PacerStats s = pacerStats();
  if (!s.fences) {
    // No answers to the cursor queries: the pacer sends at a fixed rate and measures nothing.
    link_.setDescription("no cursor reports, " + std::to_string(static_cast<int>(pacer_config_.fallback_fps)) + " updates/s");
    link_.updateQuality(now, QualityLevel::LOW, QualityLevel::LOW);
    return;
  }
  if (s.stalls != link_stalls_seen_) {
    link_stalls_seen_ = s.stalls;
    link_stalled_at_ = now;
  }
  bool settled = now - link_opened_ >= kWarmUp && s.acks >= 12 && now - link_stalled_at_ >= kWarmUp;
  if (!settled) return;
  std::string rtt;
  if (s.rtt_min_us >= 1000) rtt = "RTT " + std::to_string(static_cast<int>(s.rtt_min_us / 1000.0 + 0.5)) + " ms";
  else if (s.rtt_min_us > 0) rtt = "RTT <1 ms";
  if (s.bandwidth <= 0 || blocked < 0.4) {
    // The link did not hold frames back, so the estimate is rough (bursts the buffers took, and what
    // the application chose to send): shown with a tilde, and the class stays where it is.
    // An estimate near what frames of this size can come to by themselves is the application's own
    // rate, not the link's: no figure then.
    bool figure = s.bandwidth > pacer_config_.link_bound_margin * s.unheld_rate;
    std::string text = figure ? "~" + formatRate(s.bandwidth) : "not limiting";
    if (!rtt.empty()) text += ", " + rtt;
    link_.setDescription(std::move(text));
    link_.setQualityAvailable(true);
    return;
  }
  std::string text = formatRate(s.bandwidth);
  if (!rtt.empty()) text += ", " + rtt;
  link_.setDescription(std::move(text));
  link_.updateQuality(now, qualityLevelForBandwidth(link_thresholds_, s.bandwidth), qualityLevelForBandwidth(link_thresholds_, s.bandwidth, link_.classifierConfig().up_margin));
}

void TerminalOutput::pump() {
  if (!out_.empty()) flush();
  writeNews();
  auto now = std::chrono::steady_clock::now();
  link_.setStalled(blocked_since_ && now - *blocked_since_ >= kStalledAfter);
  if (!pacing_) return;
  logLinkStats(now);
  // The time since the last turn counts as link-bound if the link is what holds the next frame back.
  // The state the last turn left held for the time since: the loop sleeps through a stretch that the
  // link holds a frame back, and wakes when it ends.
  if (link_was_blocked_ && link_last_pump_ != TimePoint{}) {
    link_blocked_seconds_ += std::min(1.0, std::chrono::duration<double>(now - link_last_pump_).count());
  }
  link_was_blocked_ = pacer_.linkBound(now) || (!out_.empty() && pacer_.dirty());
  link_last_pump_ = now;
  updateLink(now);
  pacer_.tick(now);
  late_replies_ += pacer_.takeLateReplies();
  // The pictures hidden while they moved are due back: the frame they were hidden from is sent again.
  if (settle_held_ && settle_.due(now) && !held_) {
    held_ = std::move(settle_held_);
    settle_held_.reset();
    pacer_.requestFrame();
  }
  if (!out_.empty() || !pacer_.mayStart(now)) return;
  pacer_.onFrameStart(now);
  in_frame_ = true;
  frame_started_ = now;
  frame_presented_ = false;
  frame_handler_(std::chrono::duration_cast<std::chrono::microseconds>(now.time_since_epoch()).count());
  in_frame_ = false;
  // A frame presented outside the turn is sent now if the handler had none.
  if (!frame_presented_ && held_) {
    Held held = std::move(*held_);
    held_.reset();
    sendFrame(held.frame, held.cursor, held.images, held.layers, held.borders, held.runs);
  }
}

void TerminalOutput::present(const CellBuffer & frame, const CursorRequest & cursor, const std::vector<ImagePlacement> & images,
                              const FrameInfo * info) {
  if (info) {
    cursor_areas_ = info->mouse_cursors;
    writeNews();
  }
  static const std::vector<BackdropLayer> kNoLayers;
  static const std::vector<CellBorder> kNoBorders;
  const std::vector<BackdropLayer> & layers = info ? info->backdrops : kNoLayers;
  const std::vector<CellBorder> & borders = info ? info->borders : kNoBorders;
  static const std::vector<TextRun> kNoRuns;
  const std::vector<TextRun> & runs = info ? info->text_runs : kNoRuns;
  if (!pacing_ || in_frame_) {
    held_.reset();
    sendFrame(frame, cursor, images, layers, borders, runs);
    return;
  }
  // Presented outside a turn of the pacer's (a status message, say): the
  // latest one is kept and sent when a frame may start.
  held_ = Held{frame, cursor, images, layers, borders, runs};
  pacer_.requestFrame();
}

// A terminal has no float surface: a float picture is tone mapped and its light past white bloomed
// here, once per version, and the placements carry the result: dithered 8-bit pixels (Kitty, iTerm2), or for
// Sixel the encoded floats before any rounding.
std::vector<ImagePlacement> TerminalOutput::flattenPictures(const std::vector<ImagePlacement> & images, bool backdrop) {
  std::vector<ImagePlacement> out = images;
  for (auto & entry : flattened_) entry.second.used = false;
  for (ImagePlacement & placement : out) {
    if (!placement.image) continue;
    if (backdrop && placement.image->png) {
      // Backdrop filtering and colour sampling read pixels. Reuse the decoded
      // picture across frames for as long as it is needed.
      Flattened & decoded = flattened_[placement.key];
      if (!decoded.flat || decoded.version != placement.image->version) {
        auto image = std::make_shared<Image>(*placement.image);
        image->pixels = pngPixels(*image->png, image->width, image->height);
        image->png.reset();
        if (image->pixels.empty()) image->pixels.resize(static_cast<size_t>(image->width) * static_cast<size_t>(image->height));
        decoded.flat = std::move(image);
        decoded.version = placement.image->version;
      }
      decoded.used = true;
      placement.image = decoded.flat;
      continue;
    }
    if (!placement.image->isHdr()) continue;
    Flattened & entry = flattened_[placement.key];
    if (!entry.flat || entry.version != placement.image->version) {
      // Sixel is given the encoded floats of stage A, undithered: it snaps them to its own 101 levels. Kitty and
      // iTerm2 are given stage B's 8-bit pixels (as is a picture stretched over cells, which Sixel scales).
      const bool quantise = caps_.pixels != PixelProtocol::SIXEL || placement.image->stretched();
      entry.flat = std::make_shared<const Image>(flattenHdr(*placement.image, caps_.display.cell_px_height, &entry.state, quantise));
      entry.version = placement.image->version;
    }
    entry.used = true;
    placement.image = entry.flat;
  }
  for (auto it = flattened_.begin(); it != flattened_.end();) it = it->second.used ? std::next(it) : flattened_.erase(it);
  return out;
}

void TerminalOutput::sendFrame(const CellBuffer & frame, const CursorRequest & cursor, const std::vector<ImagePlacement> & raw_images,
                                const std::vector<BackdropLayer> & layers, const std::vector<CellBorder> & borders,
                                const std::vector<TextRun> & runs) {
  frame_presented_ = true;
  const bool backdrop = !layers.empty() || backdrops_.holdsState();
  const bool needs_pixels = std::any_of(raw_images.begin(), raw_images.end(), [backdrop](const ImagePlacement & p) {
    return p.image && (p.image->isHdr() || (backdrop && p.image->png));
  });
  std::vector<ImagePlacement> flat;
  if (needs_pixels) flat = flattenPictures(raw_images, backdrop);
  else flattened_.clear();
  const std::vector<ImagePlacement> & images = needs_pixels ? flat : raw_images;
  const auto quality = link_.status().quality_level;
  images_.setPictureQuality(pictureQualityFor(quality));
  // Sixel pictures that are moving are left out until they have settled.
  CellBuffer settled_frame{0, 0};
  std::vector<ImagePlacement> settled_images;
  // Sixel is redrawn whole on every move, which costs the terminal and our encoder as well as the link, so
  // pictures are hidden while they scroll whatever the link class says.
  const bool hide = pacing_ && caps_.pixels == PixelProtocol::SIXEL && settle_.update(images, std::chrono::steady_clock::now());
  if (hide) {
    settled_frame = frame;
    settled_images = images;
    settle_.hide(settled_frame, settled_images);
    settle_held_ = Held{frame, cursor, raw_images, layers, borders, runs};
  } else {
    settle_held_.reset();
  }
  const CellBuffer & base = hide ? settled_frame : frame;
  const std::vector<ImagePlacement> & drawn = hide ? settled_images : images;
  std::string body;
  // A backdrop is made of what the terminal can show; the frame and its
  // pictures are copied only then.
  if (backdrop) {
    CellBuffer shown = base;
    std::vector<ImagePlacement> placements = drawn;
    backdrops_.setMode(backdropModeFor(quality, caps_.display.pictures && caps_.display.cell_px_height > 0));
    backdrops_.apply(shown, placements, layers, caps_.display, runs);
    std::string pixels = images_.encode(shown, placements, encoder_.willClear(shown), borders);
    body = encoder_.encode(shown, cursor, pixels, runs);
  } else {
    std::string pixels = images_.encode(base, drawn, encoder_.willClear(base), borders);
    body = encoder_.encode(base, cursor, pixels, runs);
  }
  if (body.empty()) {  // nothing changed: no bytes, no frame
    pacer_.onFrameEmpty();
    return;
  }
  if (link_log_) {
    for (const auto & [label, stat] : images_.takePictureStats()) {
      link_log_pictures_[label].uploads += stat.uploads;
      link_log_pictures_[label].bytes += stat.bytes;
    }
  }
  FrameBytes size;
  size.upload = images_.lastSizes().upload;
  size.placement = images_.lastSizes().placement;
  size.other = body.size() - std::min(body.size(), size.upload + size.placement);
  if (!pacing_) {
    out_.append(body);
    flush();
    return;
  }
  size_t lead_bytes = 0;
  if (pacer_.fencesEnabled()) {
    // A fence in front of the frame as well as behind it: the time between their replies is the terminal
    // taking in this frame alone, and the first reply's own delay is how long it takes to answer at all.
    std::string lead = fenceBytes();
    lead_bytes = lead.size();
    size.other += lead_bytes;
    out_.append(lead);
    marks_.push_back({out_.queued(), {}, true});
    out_.append(body);
    std::string fence = fenceBytes();
    size.other += fence.size();
    out_.append(fence);
  } else {
    out_.append(body);
  }
  marks_.push_back({out_.queued(), size, false, lead_bytes});
  flush();
}

}  // namespace cellui::term
