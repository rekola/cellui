#include <cellui/LinkStatus.h>

#include <algorithm>
#include <charconv>
#include <cmath>
#include <format>
#include <string_view>
#include <vector>

namespace cellui {

const char * qualityLevelName(QualityLevel cls) {
  switch (cls) {
    case QualityLevel::FULL: return "full";
    case QualityLevel::ECONOMY: return "economy";
    case QualityLevel::REDUCED: return "reduced";
    case QualityLevel::LOW: return "low";
    case QualityLevel::MINIMAL: return "minimal";
  }
  return "full";
}

std::string qualityLevelLabel(QualityLevel cls) {
  switch (cls) {
    case QualityLevel::FULL: return "Full";
    case QualityLevel::ECONOMY: return "Economy";
    case QualityLevel::REDUCED: return "Reduced";
    case QualityLevel::LOW: return "Low";
    case QualityLevel::MINIMAL: return "Minimal";
  }
  return "";
}

std::string linkStatusText(const LinkStatus & status) {
  std::string text = "Link: ";
  if (!status.quality_available && !status.quality_pinned && status.cadence.kind == PresentationKind::NONE && status.description.empty())
    return text + "n/a";
  // Full quality that nobody pinned is the normal case and says nothing.
  std::vector<std::string> parts;
  if (status.quality_pinned) parts.push_back(qualityLevelLabel(status.quality_level) + " (pinned)");
  else if (status.quality_level != QualityLevel::FULL)
    parts.push_back(qualityLevelLabel(status.quality_level) + (status.quality_available ? "" : " (unmeasured)"));
  if (!status.description.empty()) parts.push_back(status.description);
  // Presenting at every refresh is the normal case: only skipped refreshes are worth a word, as the
  // share of the refresh rate the description gives.
  const auto & swap = status.cadence.physical_swap_interval;
  if (status.cadence.kind == PresentationKind::GRAPHICAL && swap && *swap > 1) parts.push_back("1/" + std::to_string(*swap));
  if (parts.empty()) return text + qualityLevelLabel(status.quality_level);
  for (size_t i = 0; i < parts.size(); i++) text += (i ? ", " : "") + parts[i];
  return text;
}

std::string refreshRateText(double hz, bool estimated, std::optional<double> fps) {
  std::string rate;
  if (std::isfinite(hz) && hz > 0)
    rate = (estimated ? "~" : "") + (hz == std::round(hz) ? std::format("{}", std::lround(hz)) : std::format("{:.3f}", hz));
  if (!fps) return rate.empty() ? "refresh unknown" : rate + " Hz";
  std::string drawn = std::format("{}", std::lround(*fps));
  return (rate.empty() ? drawn : drawn + " / " + rate) + " fps";
}

bool parseCadenceDivisor(const std::string & name, std::optional<CadenceDivisor> & pin) {
  if (name == "auto") {
    pin.reset();
    return true;
  }
  std::string_view value(name);
  if (value.starts_with("1/")) value.remove_prefix(2);
  if (value.empty()) return false;
  CadenceDivisor divisor = 0;
  auto result = std::from_chars(value.data(), value.data() + value.size(), divisor);
  if (result.ec != std::errc{} || result.ptr != value.data() + value.size() || !validCadenceDivisor(divisor)) return false;
  pin = divisor;
  return true;
}

bool parseQualityLevel(const std::string & name, std::optional<QualityLevel> & pin) {
  if (name == "auto") {
    pin.reset();
    return true;
  }
  for (QualityLevel cls : {QualityLevel::FULL, QualityLevel::ECONOMY, QualityLevel::REDUCED, QualityLevel::LOW, QualityLevel::MINIMAL}) {
    if (name == qualityLevelName(cls)) {
      pin = cls;
      return true;
    }
  }
  return false;
}

QualityLevel qualityLevelForBandwidth(const QualityThresholds & t, double bytes_per_sec, double margin) {
  double b = bytes_per_sec / std::max(margin, 1e-9);
  if (b >= t.full) return QualityLevel::FULL;
  if (b >= t.economy) return QualityLevel::ECONOMY;
  if (b >= t.reduced) return QualityLevel::REDUCED;
  if (b >= t.low) return QualityLevel::LOW;
  return QualityLevel::MINIMAL;
}

void FrameRateMeter::tick(int64_t time_us, bool drew) {
  int64_t length = time_us - last_us_;
  // After a pause, or a clock that stopped while it ticked (the window hidden), the clock starts again.
  bool fresh = paused_ || length <= 0 || length > kLongestFrameUs;
  if (!fresh) {
    running_us_ += length;
    if (last_drew_ && last_measured_) frames_.push_back({running_us_, length});
  }
  last_us_ = time_us;
  last_drew_ = drew;
  last_measured_ = !fresh;
  paused_ = false;
  while (!frames_.empty() && frames_.front().end_us < running_us_ - kSpanUs) frames_.pop_front();
}

std::optional<double> FrameRateMeter::rate() const {
  // The frames that ended in the last second, or the last two when fewer did (a slow display).
  size_t count = 0;
  int64_t total = 0;
  for (auto it = frames_.rbegin(); it != frames_.rend(); ++it) {
    if (it->end_us < running_us_ - kSpanUs) break;
    if (it->end_us < running_us_ - kRecentUs && count >= 2) break;
    count++;
    total += it->length_us;
  }
  if (count < 2 || total <= 0) return std::nullopt;
  return static_cast<double>(count) * 1e6 / static_cast<double>(total);
}

QualityLevel QualityClassifier::update(TimePoint now, QualityLevel indicated, QualityLevel indicated_with_margin) {
  if (pin_) return current_ = *pin_;
  // Down: every reading for a while said worse; take the best of what they said.
  if (indicated > current_) {
    if (!below_since_) {
      below_since_ = now;
      below_best_ = indicated;
    } else {
      below_best_ = std::min(below_best_, indicated);
    }
    if (now - *below_since_ >= config_.down_after) {
      current_ = below_best_;
      below_since_.reset();
      above_since_.reset();
    }
  } else {
    below_since_.reset();
  }
  // Up: every reading for a long while said better even with the margin; one class at a time.
  if (indicated_with_margin < current_) {
    if (!above_since_) above_since_ = now;
    if (now - *above_since_ >= config_.up_after) {
      current_ = static_cast<QualityLevel>(static_cast<int>(current_) - 1);
      above_since_ = now;
    }
  } else {
    above_since_.reset();
  }
  return current_;
}

void LinkMonitor::notifyIfChanged(const LinkStatus & before) {
  if ((before.quality_level != status_.quality_level || before.quality_pinned != status_.quality_pinned || before.quality_available != status_.quality_available || before.cadence != status_.cadence) && handler_) handler_(status_);
}

void LinkMonitor::pinQuality(std::optional<QualityLevel> pin) {
  LinkStatus before = status_;
  // Uninstrumented graphical hosts have no resource evidence to retain a
  // degraded quality once a user removes their pin.
  if (!pin && status_.cadence.kind == PresentationKind::GRAPHICAL && !status_.quality_available)
    classifier_ = QualityClassifier(classifier_.config());
  classifier_.pin(pin);
  status_.quality_level = classifier_.current();
  status_.quality_pinned = pin.has_value();
  notifyIfChanged(before);
}

void LinkMonitor::setDescription(std::string description, bool tell) {
  if (description == status_.description) return;
  status_.description = std::move(description);
  if (tell && handler_) handler_(status_);
}

void LinkMonitor::updateQuality(TimePoint now, QualityLevel indicated, QualityLevel indicated_with_margin) {
  LinkStatus before = status_;
  status_.quality_level = classifier_.update(now, indicated, indicated_with_margin);
  status_.quality_pinned = classifier_.pinned();
  status_.quality_available = true;
  notifyIfChanged(before);
}

void LinkMonitor::setQualityAvailable(bool available) {
  LinkStatus before = status_;
  status_.quality_available = available;
  notifyIfChanged(before);
}

void LinkMonitor::pinCadence(std::optional<CadenceDivisor> divisor) {
  const auto & cadence = status_.cadence;
  if (cadence.kind != PresentationKind::GRAPHICAL || (divisor && !validCadenceDivisor(*divisor))) return;
  LinkStatus before = status_;
  status_.cadence = graphicalCadence(cadence.refresh_hz.value_or(0), cadence.refresh_source, divisor, cadence.fallback_interval);
  notifyIfChanged(before);
}

void LinkMonitor::setGraphicalRefresh(double hz, RefreshSource source) {
  if (status_.cadence.kind != PresentationKind::GRAPHICAL) return;
  const auto & current = status_.cadence;
  auto next = graphicalCadence(hz, source, current.requested_divisor, current.fallback_interval);
  if (next == current) return;
  LinkStatus before = status_;
  status_.cadence = next;
  notifyIfChanged(before);
}

void LinkMonitor::set(const LinkStatus & status) {
  LinkStatus before = status_;
  status_ = status;
  notifyIfChanged(before);
}

}  // namespace cellui
