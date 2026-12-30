#pragma once

#include <cellui/OptionalFeature.h>

#include <array>
#include <chrono>
#include <atomic>
#include <cstdint>
#include <ctime>


namespace cellui {

// Where the application's thread, and the one that makes its frames where that is another, spend their CPU on pictures and frames, by stage, for a log that says what a slow
// machine pays for each. Stages nest (an image encode holds its deflate and its palette), so a stage's
// figure is its own total, never to be summed with the ones inside it.
enum class Stage {
  PICTURE_RENDER,  // a widget's picture drawn with canvas (dial, line, heatmap, sparkline, waveform)
  BACKDROP,        // the terminal's blur: a backdrop drawn, blurred and stretched in tiles
  CELL_ENCODE,     // the frame's cells as escape sequences
  IMAGE_ENCODE,    // every picture of a frame as bytes for the terminal (all of the stages below)
  DEFLATE,         // zlib compression of picture bytes
  BASE64,          // base64 of a payload
  PNG,             // the PNG of a picture (its filtering, palette and quantising; the deflate is counted apart)
  SIXEL_PALETTE,   // the colours of a Sixel picture: its exact colours or the median cut
  SIXEL_MAP,       // each pixel to a register, with the dither
  SIXEL_ENCODE,    // a Sixel picture's bytes (holds the map)
  WRITER_RENDER,   // a picture drawn on a writer thread (ImageSlot.h): another thread's CPU, never part of the UI frame's
  OPTIONAL_BACKDROP, DECORATIVE_ANIMATION, OPTIONAL_CHART_UPDATE, SCROLL_EASING, OPTIONAL_PREVIEW,
  COUNT
};

constexpr const char * stageName(Stage s) {
  switch (s) {
    case Stage::PICTURE_RENDER: return "picture_render";
    case Stage::BACKDROP: return "backdrop";
    case Stage::CELL_ENCODE: return "cell_encode";
    case Stage::IMAGE_ENCODE: return "image_encode";
    case Stage::DEFLATE: return "deflate";
    case Stage::BASE64: return "base64";
    case Stage::PNG: return "png";
    case Stage::SIXEL_PALETTE: return "sixel_palette";
    case Stage::SIXEL_MAP: return "sixel_map";
    case Stage::SIXEL_ENCODE: return "sixel_encode";
    case Stage::WRITER_RENDER: return "writer_render";
    case Stage::OPTIONAL_BACKDROP: return "optional_backdrop";
    case Stage::DECORATIVE_ANIMATION: return "decorative_animation";
    case Stage::OPTIONAL_CHART_UPDATE: return "optional_chart_update";
    case Stage::SCROLL_EASING: return "scroll_easing";
    case Stage::OPTIONAL_PREVIEW: return "optional_preview";
    case Stage::COUNT: break;
  }
  return "";
}

constexpr size_t kStageCount = static_cast<size_t>(Stage::COUNT);

// Totals in nanoseconds of the calling thread's CPU time (wall time where the platform gives none), kept
// only while switched on, so a build that never asks costs one load a stage.
class StageStats {
 public:
  static bool enabled() { return on().load(std::memory_order_relaxed); }
  static void enable(bool on_now = true) { on().store(on_now, std::memory_order_relaxed); }
  static void add(Stage s, int64_t ns) { total(s, renderFlag()).fetch_add(ns, std::memory_order_relaxed); }
  static std::array<int64_t, kStageCount> totals() {
    std::array<int64_t, kStageCount> out = renderTotals();
    for (size_t i = 0; i < kStageCount; i++) out[i] += total(static_cast<Stage>(i), false).load(std::memory_order_relaxed);
    return out;
  }
  // The part of them that a thread which only makes frames took.
  static std::array<int64_t, kStageCount> renderTotals() {
    std::array<int64_t, kStageCount> out{};
    for (size_t i = 0; i < kStageCount; i++) out[i] = total(static_cast<Stage>(i), true).load(std::memory_order_relaxed);
    return out;
  }
  // The calling thread makes frames and nothing else.
  static void markRenderThread() { renderFlag() = true; }
  // The calling thread draws pictures for a slot of its own (a writer, ImageSlot.h), not for the UI's frame:
  // what the painters count as PICTURE_RENDER goes to WRITER_RENDER, so the UI thread's figures stay its own.
  static void markWriterThread(bool writer = true) { writerFlag() = writer; }
  static bool onWriterThread() { return writerFlag(); }
  // CPU time of this thread so far.
  static int64_t cpuNs() {
#ifdef _WIN32
    return std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
#else
    timespec ts;
    clock_gettime(CLOCK_THREAD_CPUTIME_ID, &ts);
    return static_cast<int64_t>(ts.tv_sec) * 1000000000 + ts.tv_nsec;
#endif
  }

 private:
  static bool & writerFlag() {
    static thread_local bool writer = false;
    return writer;
  }
  static std::atomic<bool> & on() {
    static std::atomic<bool> value{false};
    return value;
  }
  static bool & renderFlag() {
    static thread_local bool render = false;
    return render;
  }
  static std::atomic<int64_t> & total(Stage s, bool render) {
    static std::array<std::atomic<int64_t>, 2 * kStageCount> totals{};
    return totals[static_cast<size_t>(s) + (render ? kStageCount : 0)];
  }
};

// Active preparation time for one demanded frame, independent of diagnostic
// logging. Attribute overlapping optional stages exclusively on the current
// thread. An absent stage is unknown (not a zero-cost measurement).
class FeatureStageCapture {
 public:
  FeatureStageCapture() : previous_(current()) { current() = this; }
  ~FeatureStageCapture() { current() = previous_; }
  FeatureStageCapture(const FeatureStageCapture &) = delete;
  FeatureStageCapture & operator=(const FeatureStageCapture &) = delete;
  const FeatureCosts & costs() const { return costs_; }
  bool valid() const { return valid_; }
  // An old-view frame in progress must not enter the new view's history.
  static void discardActive() { if (auto capture = active()) capture->valid_ = false; }
  static FeatureStageCapture * active() { return current(); }
  static std::optional<OptionalFeature> feature(Stage stage) {
    switch (stage) {
      case Stage::OPTIONAL_BACKDROP: return OptionalFeature::BACKDROP;
      case Stage::DECORATIVE_ANIMATION: return OptionalFeature::DECORATION;
      case Stage::OPTIONAL_CHART_UPDATE: return OptionalFeature::CHARTS;
      case Stage::SCROLL_EASING: return OptionalFeature::SCROLL_EASING;
      case Stage::OPTIONAL_PREVIEW: return OptionalFeature::PREVIEWS;
      default: return std::nullopt;
    }
  }
  static Stage stage(OptionalFeature feature) {
    switch (feature) {
      case OptionalFeature::BACKDROP: return Stage::OPTIONAL_BACKDROP;
      case OptionalFeature::DECORATION: return Stage::DECORATIVE_ANIMATION;
      case OptionalFeature::CHARTS: return Stage::OPTIONAL_CHART_UPDATE;
      case OptionalFeature::SCROLL_EASING: return Stage::SCROLL_EASING;
      case OptionalFeature::PREVIEWS: return Stage::OPTIONAL_PREVIEW;
      case OptionalFeature::COUNT: return Stage::COUNT;
    }
    return Stage::COUNT;
  }
  std::optional<OptionalFeature> enter(std::optional<OptionalFeature> next) {
    auto before = active_;
    auto now = Clock::now();
    if (active_) {
      auto & cost = costs_[static_cast<size_t>(*active_)];
      cost = cost.value_or(0) + std::chrono::duration<double, std::milli>(now - start_).count();
    }
    active_ = next;
    start_ = now;
    return before;
  }

 private:
  using Clock = std::chrono::steady_clock;
  static FeatureStageCapture * & current() {
    static thread_local FeatureStageCapture * value = nullptr;
    return value;
  }
  FeatureStageCapture * previous_;
  FeatureCosts costs_{};
  bool valid_ = true;
  std::optional<OptionalFeature> active_;
  Clock::time_point start_{};
};

// Counts CPU diagnostics and, for optional stages, exclusive active frame time.
class StageTimer {
 public:
  explicit StageTimer(Stage stage, bool measure = true)
      : stage_(stage == Stage::PICTURE_RENDER && StageStats::onWriterThread() ? Stage::WRITER_RENDER : stage),
        start_(measure && stage != Stage::COUNT && StageStats::enabled() ? StageStats::cpuNs() : -1) {
    if (measure && !StageStats::onWriterThread()) {
      if (auto feature = FeatureStageCapture::feature(stage); feature && FeatureStageCapture::active()) {
        capture_ = FeatureStageCapture::active();
        previous_ = capture_->enter(feature);
      }
    }
  }
  explicit StageTimer(std::optional<OptionalFeature> feature)
      : StageTimer(feature ? FeatureStageCapture::stage(*feature) : Stage::COUNT, feature.has_value()) { }
  ~StageTimer() {
    if (capture_) capture_->enter(previous_);
    if (start_ >= 0) StageStats::add(stage_, StageStats::cpuNs() - start_);
  }
  StageTimer(const StageTimer &) = delete;
  StageTimer & operator=(const StageTimer &) = delete;

 private:
  Stage stage_;
  int64_t start_;
  FeatureStageCapture * capture_ = nullptr;
  std::optional<OptionalFeature> previous_;
};

}  // namespace cellui
