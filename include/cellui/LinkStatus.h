#pragma once

#include <cellui/CadenceBudget.h>
#include <cellui/OptionalFeature.h>

#include <array>
#include <chrono>
#include <cstdint>
#include <deque>
#include <functional>
#include <optional>
#include <string>
#include <utility>

namespace cellui {

// Independent visual quality levels, best first. These describe resources
// and preferences, never presentation frequency.
enum class QualityLevel { FULL, ECONOMY, REDUCED, LOW, MINIMAL };

const char * qualityLevelName(QualityLevel level);
std::string qualityLevelLabel(QualityLevel level);
// "auto" clears the pin; invalid input leaves it unchanged.
bool parseQualityLevel(const std::string & name, std::optional<QualityLevel> & pin);
// "auto", "1/N" or a positive integer divisor up to kMaxCadenceDivisor.
bool parseCadenceDivisor(const std::string & name, std::optional<CadenceDivisor> & pin);

// Per-demanded-frame service measurements. UI preparation is elapsed time
// inside frame-building work, not the interval between presentations. Scene
// GPU time is optional and must exclude swapchain acquisition/presentation.
struct RenderingCostSample {
  double ui_ms = 0;
  std::optional<double> gpu_ms;
  // Missing is unmeasured, not zero. Timed work must lie inside the respective service measurement.
  FeatureCosts optional_ui_ms{}, optional_gpu_ms{};
};

struct RenderingCostStats {
  double ui_p90_ms = 0;
  std::optional<double> gpu_p90_ms;
  bool operator==(const RenderingCostStats &) const = default;
};

struct RenderingCostConfig {
  // Independent processing objective and resource reserve, not a fraction
  // of the current monitor period. These are initial tunable defaults.
  double service_ms = 20.0;
  double utilization = 0.70;
  std::chrono::milliseconds max_sample_gap{1000};
  // Successively stronger service-cost evidence to enter ECONOMY,
  // REDUCED, LOW and MINIMAL. Invalid/non-increasing sets use the defaults.
  static constexpr std::array<double, 4> kDefaultQualityMultipliers{1.0, 1.5, 2.5, 4.0};
  std::array<double, 4> quality_multipliers = kDefaultQualityMultipliers;
  std::chrono::milliseconds feature_cost_max_age{std::chrono::minutes(5)};
};

struct LinkStatus {
  QualityLevel quality_level = QualityLevel::FULL;
  std::string description;
  bool quality_pinned = false;
  bool quality_available = false;
  CadenceBudget cadence;
  std::optional<RenderingCostStats> costs;
  // The display has taken nothing of what is to be shown for a second (told only where another thread shows it, and by a terminal).
  bool stalled = false;
  // Goes up with a change worth showing at once. One without it is a measurement, for whoever draws anyway.
  uint64_t revision = 0;

  // What the status says; the revision only counts how often it was said.
  bool operator==(const LinkStatus & o) const {
    return quality_level == o.quality_level && description == o.description && quality_pinned == o.quality_pinned &&
           quality_available == o.quality_available && cadence == o.cadence && costs == o.costs && stalled == o.stalled;
  }
};

std::string linkStatusText(const LinkStatus & status);
// A window's refresh for the description: "60 Hz", "~59.951 Hz" for an estimate, "refresh unknown"
// for none; with a measured rate of frames drawn, "58 / 60 fps".
std::string refreshRateText(double hz, bool estimated, std::optional<double> fps = std::nullopt);

// Empirically calibrated terminal transport quality thresholds (bytes/sec);
// they are not display refresh frequencies.
struct QualityThresholds {
  double full = 570e3, economy = 290e3, reduced = 145e3, low = 60e3;
};

QualityLevel qualityLevelForBandwidth(const QualityThresholds & thresholds, double bytes_per_sec, double margin = 1.0);

// A diagnostic frame-service rate, including presentation waiting, from frame-clock ticks: each frame drawn lasts until the
// clock's next tick, drawn or not, since a frame still being drawn holds the clock back. So a window
// that draws only some of its ticks (an application capping its own rate) still measures the drawn tick intervals; one that draws nothing measures nothing.
// This is not active CPU or GPU cost, nor necessarily delivered presentation FPS.
//
// The meter runs on the clock's running time: the time between ticks while the clock ticks, without the
// pauses when it stops (a static UI draws nothing for minutes, then a few frames for a key). So the
// frames of short bursts add up to a reading, and a reading a second is one of running time. The frame
// drawn on the first tick after a pause is not measured: its length is mostly the clock starting up
// (waiting for the display's next refresh), not the window.
class FrameRateMeter {
 public:
  // A tick at `time_us` (microseconds, the frame clock's own time); `drew` when it drew a frame.
  void tick(int64_t time_us, bool drew);
  // The clock stopped (the tick callback is gone): the next tick starts it again.
  void pause() { paused_ = true; }
  // How long the clock has run, in microseconds.
  int64_t runningUs() const { return running_us_; }
  // Frames a second over the frames that ended in the last kRecentUs of running time, or the last two
  // when fewer did (none older than kSpanUs); nothing for fewer than two.
  std::optional<double> rate() const;
  // A frame longer than this is a clock that stopped (the window hidden), not a slow frame.
  static constexpr int64_t kLongestFrameUs = 2'000'000;
  static constexpr int64_t kRecentUs = 1'000'000;
  static constexpr int64_t kSpanUs = 3'000'000;

 private:
  struct Frame {
    int64_t end_us;  // in running time
    int64_t length_us;
  };
  std::deque<Frame> frames_;
  int64_t last_us_ = 0;
  int64_t running_us_ = 0;
  bool last_drew_ = false;
  bool last_measured_ = false;  // whether the frame drawn on the last tick is measured
  bool paused_ = true;
};

struct QualityClassifierConfig {
  // A reading worse than the class for this long moves it down; at once to the best the readings said.
  std::chrono::milliseconds down_after{2000};
  // A reading better than the class by `up_margin` (the margin of the reading's second class) for
  // this long moves it up one class.
  std::chrono::milliseconds up_after{15000};
  double up_margin = 1.5;
};

// Turns readings into a class that does not flap: quickly down, slowly up. A reading is the class
// it indicates, and the class it indicates with the up margin applied; the caller makes both.
class QualityClassifier {
 public:
  using TimePoint = std::chrono::steady_clock::time_point;
  explicit QualityClassifier(QualityClassifierConfig config = {}) : config_(config) { }

  QualityLevel update(TimePoint now, QualityLevel indicated, QualityLevel indicated_with_margin);
  // The class is `pin` whatever is read; empty to measure again.
  void pin(std::optional<QualityLevel> pin) {
    pin_ = pin;
    if (pin) current_ = *pin;
    resetEvidence();
  }
  // Missing/idle measurements cannot count toward sustained pressure.
  void resetEvidence() { below_since_.reset(); above_since_.reset(); }
  QualityLevel current() const { return current_; }
  bool pinned() const { return pin_.has_value(); }
  const QualityClassifierConfig & config() const { return config_; }

 private:
  QualityClassifierConfig config_;
  QualityLevel current_ = QualityLevel::FULL;
  std::optional<QualityLevel> pin_;
  std::optional<TimePoint> below_since_, above_since_;
  QualityLevel below_best_ = QualityLevel::MINIMAL;
};

// The backend owns both independent policies and publishes one status snapshot.
// A new diagnostics description only notifies when requested.
class LinkMonitor {
 public:
  using TimePoint = QualityClassifier::TimePoint;
  using Handler = std::function<void(const LinkStatus &)>;
  explicit LinkMonitor(QualityClassifierConfig config = {}, CadenceBudget cadence = {}, RenderingCostConfig costs = {})
      : classifier_(config), cost_config_(costs) {
    status_.cadence = cadence;
  }

  const LinkStatus & status() const { return status_; }
  void setHandler(Handler handler) { handler_ = std::move(handler); }
  void pinQuality(std::optional<QualityLevel> pin);
  void pinCadence(std::optional<CadenceDivisor> divisor);
  void setGraphicalRefresh(double hz, RefreshSource source);
  void updateQuality(TimePoint now, QualityLevel indicated, QualityLevel indicated_with_margin);
  // Only for actual graphical frame work. No samples for skipped ticks,
  // waits or idle. A backend can omit an unavailable GPU timing.
  void observeRenderingCost(TimePoint now, RenderingCostSample sample);
  // Invalidate on a resize, display or view change, not on cadence changes.
  void invalidateRenderingCostHistory();
  // `tell`: the handler hears of a changed description too.
  void setDescription(std::string description, bool tell = false);
  // The quality classifier has a transport/resource observation.
  void setQualityAvailable(bool available);
  void setStalled(bool stalled);
  const QualityClassifierConfig & classifierConfig() const { return classifier_.config(); }
  // Replaces the status (a test's, or a backend that classifies elsewhere) and tells the handler.
  void set(const LinkStatus & status);

 private:
  void notify();
  void notifyIfChanged(const LinkStatus & before);
  void resetCostEvidence();
  bool adaptCadence(TimePoint now, double cost_ms);
  struct FeatureMeasurement {
    double ms;
    TimePoint observed;
  };
  using FeatureHistory = std::array<std::optional<FeatureMeasurement>, kOptionalFeatureCount>;
  struct TierHistory { FeatureHistory ui{}, gpu{}; };
  struct RecoveryBoundary {
    unsigned failures = 0;
    std::optional<TimePoint> retry_after;
  };
  std::array<TierHistory, 5> feature_history_{};
  std::array<RecoveryBoundary, 4> recovery_boundaries_{};
  CadenceBudget cadenceWithCost(double hz, RefreshSource source, std::optional<CadenceDivisor> pin) const;
  QualityClassifier classifier_;
  RenderingCostConfig cost_config_;
  std::deque<std::pair<TimePoint, RenderingCostSample>> cost_samples_;
  std::optional<TimePoint> last_cost_, last_diagnostic_, cadence_since_, trial_since_;
  std::optional<QualityLevel> trial_from_;
  int cadence_direction_ = 0;
  double automatic_min_ms_ = 0.0;
  double pending_min_ms_ = 0.0;
  LinkStatus status_;
  Handler handler_;
};

}  // namespace cellui
