#include <cellui/LinkStatus.h>
#include <cellui/RenderingBudget.h>

#include <algorithm>
#include <array>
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
  if (status.stalled) return text + "no frame taken";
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
  if (status.cadence.kind == PresentationKind::GRAPHICAL && swap && *swap > 1)
    parts.push_back("1/" + std::to_string(*swap) + (status.cadence.resource_limited ? " (cost limited)" : ""));
  if (status.costs) {
    auto msText = [](double ms) {
      if (!std::isfinite(ms)) return std::string("unknown");
      const auto tenths = static_cast<unsigned>(std::round(std::clamp(ms, 0.0, 100000.0) * 10));
      return std::to_string(tenths / 10) + "." + std::to_string(tenths % 10) + " ms";
    };
    std::string costs = "prep p90 " + msText(status.costs->ui_p90_ms);
    if (status.costs->gpu_p90_ms) costs += ", scene GPU p90 " + msText(*status.costs->gpu_p90_ms);
    parts.push_back(costs);
  }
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

void LinkMonitor::notify() {
  status_.revision++;
  if (handler_) handler_(status_);
}

void LinkMonitor::notifyIfChanged(const LinkStatus & before) {
  if ((before.quality_level != status_.quality_level || before.quality_pinned != status_.quality_pinned || before.quality_available != status_.quality_available || before.cadence != status_.cadence)) notify();
}

void LinkMonitor::pinQuality(std::optional<QualityLevel> pin) {
  LinkStatus before = status_;
  // Uninstrumented graphical hosts have no resource evidence to retain a
  // degraded quality once a user removes their pin.
  if (!pin && status_.cadence.kind == PresentationKind::GRAPHICAL && !status_.quality_available)
    classifier_ = QualityClassifier(classifier_.config());
  classifier_.pin(pin);
  resetCostEvidence();
  trial_from_.reset();
  trial_since_.reset();
  recovery_boundaries_ = {};
  status_.quality_level = classifier_.current();
  status_.quality_pinned = pin.has_value();
  notifyIfChanged(before);
}

void LinkMonitor::setDescription(std::string description, bool tell) {
  if (description == status_.description) return;
  status_.description = std::move(description);
  if (tell) notify();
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

void LinkMonitor::setStalled(bool stalled) {
  if (stalled == status_.stalled) return;
  status_.stalled = stalled;
  notify();
}

void LinkMonitor::pinCadence(std::optional<CadenceDivisor> divisor) {
  const auto & cadence = status_.cadence;
  if (cadence.kind != PresentationKind::GRAPHICAL || (divisor && !validCadenceDivisor(*divisor))) return;
  LinkStatus before = status_;
  auto next = cadenceWithCost(cadence.refresh_hz.value_or(0), cadence.refresh_source, divisor);
  if (next == cadence) return;
  status_.cadence = next;
  resetCostEvidence();
  notifyIfChanged(before);
}

void LinkMonitor::setGraphicalRefresh(double hz, RefreshSource source) {
  if (status_.cadence.kind != PresentationKind::GRAPHICAL) return;
  const auto & current = status_.cadence;
  auto next = cadenceWithCost(hz, source, current.requested_divisor);
  if (next == current) return;
  LinkStatus before = status_;
  status_.cadence = next;
  invalidateRenderingCostHistory();
  notifyIfChanged(before);
}

void LinkMonitor::invalidateRenderingCostHistory() {
  feature_history_ = {};
  recovery_boundaries_ = {};
  trial_from_.reset();
  resetCostEvidence();
}

CadenceBudget LinkMonitor::cadenceWithCost(double hz, RefreshSource source, std::optional<CadenceDivisor> pin) const {
  return graphicalCadence(hz, source, pin, status_.cadence.fallback_interval, automatic_min_ms_);
}

void LinkMonitor::resetCostEvidence() {
  cost_samples_.clear();
  status_.costs.reset();
  last_diagnostic_.reset();
  last_cost_.reset();
  classifier_.resetEvidence();
  cadence_since_.reset();
  cadence_direction_ = 0;
  // Any gap or profile/cadence change requires fresh evidence for a trial.
  trial_since_.reset();
}

bool LinkMonitor::adaptCadence(TimePoint now, double cost_ms) {
  const auto & cadence = status_.cadence;
  if (cadence.requested_divisor || !cadence.refresh_hz || !cadence.physical_swap_interval) return false;
  const double utilization = cost_config_.utilization > 0 && cost_config_.utilization <= 1 ? cost_config_.utilization : 0.70;
  const double limit = cost_ms / utilization;
  const double margin = std::max(1.0, classifier_.config().up_margin);
  auto forLimit = [&](double ms) {
    return graphicalCadence(*cadence.refresh_hz, cadence.refresh_source, {}, cadence.fallback_interval, ms);
  };
  const auto current = *cadence.physical_swap_interval;
  const auto slower = *forLimit(limit).physical_swap_interval;
  const auto faster = *forLimit(limit * margin).physical_swap_interval;
  const int direction = slower > current ? 1 : (faster < current ? -1 : 0);
  if (direction == 0) {
    cadence_since_.reset();
    cadence_direction_ = 0;
    return false;
  }
  const double target = direction > 0 ? limit : limit * margin;
  if (!cadence_since_ || direction != cadence_direction_) {
    cadence_since_ = now;
    cadence_direction_ = direction;
    pending_min_ms_ = target;
  } else {
    // Require consistently worse (or better) evidence throughout the window.
    pending_min_ms_ = direction > 0 ? std::min(pending_min_ms_, target) : std::max(pending_min_ms_, target);
  }
  const auto hold = direction > 0 ? classifier_.config().down_after : classifier_.config().up_after;
  if (now - *cadence_since_ < hold) return direction > 0;
  automatic_min_ms_ = pending_min_ms_;
  status_.cadence = cadenceWithCost(*cadence.refresh_hz, cadence.refresh_source, {});
  // Let the new cadence collect fresh samples before evaluating quality.
  resetCostEvidence();
  return true;
}

void LinkMonitor::observeRenderingCost(TimePoint now, RenderingCostSample sample) {
  if (status_.cadence.kind != PresentationKind::GRAPHICAL || !std::isfinite(sample.ui_ms) || sample.ui_ms < 0) return;
  if (sample.gpu_ms && (!std::isfinite(*sample.gpu_ms) || *sample.gpu_ms < 0)) sample.gpu_ms.reset();
  if (last_cost_ && (now < *last_cost_ || now - *last_cost_ > cost_config_.max_sample_gap)) {
    resetCostEvidence();
  }
  last_cost_ = now;
  constexpr size_t kSamples = 64;
  cost_samples_.emplace_back(now, sample);
  while (cost_samples_.size() > kSamples || now - cost_samples_.front().first > std::chrono::seconds(2)) cost_samples_.pop_front();
  auto p90 = [](auto & values, size_t count) {
    const size_t index = count - 1 - count / 10;
    std::nth_element(values.data(), values.data() + index, values.data() + count);
    return values[index];
  };
  const auto current = classifier_.current();
  auto & history = feature_history_[static_cast<size_t>(current)];
  // Only refresh a measurement when this frame actually measured the feature.
  // A p90 of observed updates (rather than skipped frames) is deliberately
  // conservative for intermittent producers.
  auto remember = [&](FeatureHistory & out, FeatureCosts RenderingCostSample::*member, bool gpu_resource) {
    auto valid = [&](const RenderingCostSample & costs, size_t i) {
      auto value = (costs.*member)[i];
      auto total = gpu_resource ? costs.gpu_ms : std::optional<double>(costs.ui_ms);
      return value && total && std::isfinite(*value) && *value >= 0 && *value <= *total;
    };
    for (size_t i = 0; i < out.size(); ++i) {
      if (!valid(sample, i)) continue;
      std::array<double, kSamples> values{};
      size_t count = 0;
      for (const auto & [when, costs] : cost_samples_) {
        (void)when;
        if (valid(costs, i)) values[count++] = *(costs.*member)[i];
      }
      out[i] = FeatureMeasurement{p90(values, count), now};
    }
  };
  remember(history.ui, &RenderingCostSample::optional_ui_ms, false);
  remember(history.gpu, &RenderingCostSample::optional_gpu_ms, true);
  if (cost_samples_.size() < 4) return;
  std::array<double, kSamples> ui{}, gpu{};
  size_t n = 0, g = 0;
  for (const auto & [when, costs] : cost_samples_) {
    (void)when;
    ui[n++] = costs.ui_ms;
    if (costs.gpu_ms) gpu[g++] = *costs.gpu_ms;
  }
  const RenderingCostStats stats{p90(ui, n), g >= 4 ? std::optional<double>(p90(gpu, g)) : std::nullopt};
  LinkStatus before = status_;
  // Separate resources, rather than adding overlapping execution stages.
  const double cost = std::max(stats.ui_p90_ms, stats.gpu_p90_ms.value_or(0));
  if (!last_diagnostic_ || now - *last_diagnostic_ >= std::chrono::seconds(1)) {
    status_.costs = stats;
    last_diagnostic_ = now;
  }
  status_.quality_available = true;
  if (adaptCadence(now, cost)) {
    classifier_.resetEvidence();
    trial_since_.reset();
    notifyIfChanged(before);
    return;
  }
  // The service objective is the first downgrade boundary, not a
  // mandate to keep reducing quality for the same moderate overrun.
  const double objective = std::isfinite(cost_config_.service_ms) && cost_config_.service_ms > 0 ? cost_config_.service_ms : 20.0;
  const auto & configured = cost_config_.quality_multipliers;
  bool valid = std::isfinite(configured.front()) && configured.front() >= 1.0;
  for (size_t i = 1; i < configured.size(); ++i)
    valid = valid && std::isfinite(configured[i]) && configured[i] > configured[i - 1];
  const auto & multipliers = valid ? configured : RenderingCostConfig::kDefaultQualityMultipliers;
  auto threshold = [&](QualityLevel lower) {
    return objective * multipliers[static_cast<size_t>(lower) - 1];
  };
  auto indicated = current, recovery = current;
  if (current != QualityLevel::MINIMAL) {
    const auto next = static_cast<QualityLevel>(static_cast<int>(current) + 1);
    if (cost > threshold(next)) indicated = next;
  }
  // Evaluate the tier we would restore, never just the cheaper tier's
  // observed total. Derive which producers change from the quality policy.
  if (current != QualityLevel::FULL) {
    const auto better = static_cast<QualityLevel>(static_cast<int>(current) - 1);
    const auto a = qualityBudgetFor(better), b = qualityBudgetFor(current);
    // Optional scope previews are limited by both the chart interval and
    // the preview mode. Tag their update cost once, as PREVIEWS.
    const std::array<bool, kOptionalFeatureCount> restored{
      a.backdrop_mode != b.backdrop_mode,
      a.decorative_update_interval != b.decorative_update_interval,
      a.chart_update_interval != b.chart_update_interval,
      a.reduced_motion != b.reduced_motion,
      a.optional_previews != b.optional_previews || a.chart_update_interval != b.chart_update_interval
    };
    const auto & saved = feature_history_[static_cast<size_t>(better)];
    const auto & boundary = recovery_boundaries_[static_cast<size_t>(better)];
    const double limit = threshold(current) / std::max(1.0, classifier_.config().up_margin);
    auto projected = [&](double total, const FeatureHistory & upper) {
      for (size_t i = 0; i < restored.size(); ++i) {
        if (!restored[i]) continue;
        const auto & measurement = upper[i];
        if (!measurement || now < measurement->observed || now - measurement->observed > cost_config_.feature_cost_max_age) {
          continue;
        }
        // Charge the full measured update: a throttled producer can cost
        // just as much per update at the lower tier, but update less often.
        // Subtracting its conditional p90 would mistake that saving for zero.
        total += measurement->ms;
      }
      return total;
    };
    const double ui_projected = projected(stats.ui_p90_ms, saved.ui);
    const double gpu_projected = stats.gpu_p90_ms ? projected(*stats.gpu_p90_ms, saved.gpu) : 0;
    // A known unaffordable restoration vetoes even a trial with missing costs.
    // Incomplete or stale evidence is the only reason to try without a
    // complete prediction. A failed restoration always imposes a cooldown.
    if (std::max(ui_projected, gpu_projected) < limit &&
        (!boundary.retry_after || now >= *boundary.retry_after)) {
      recovery = better;
    }
  }
  if (trial_from_) {
    if (cost > threshold(*trial_from_)) trial_since_.reset();
    else if (!trial_since_) trial_since_ = now;
    else if (now - *trial_since_ >= classifier_.config().up_after) {
      recovery_boundaries_[static_cast<size_t>(*trial_from_) - 1] = {};
      trial_since_.reset();
      trial_from_.reset();
    }
  }
  const auto chosen = classifier_.update(now, indicated, recovery);
  status_.quality_level = chosen;
  if (chosen != current) {
    if (chosen < current) {
      trial_from_ = current;
    } else if (trial_from_ && chosen >= *trial_from_) {
      // Higher fidelity was trialed on real work and failed. Back off.
      auto & boundary = recovery_boundaries_[static_cast<size_t>(*trial_from_) - 1];
      // Default 30, 60, 120, 240, 480, then 600 seconds. The usual
      // recovery hold starts after the cooldown; cap the delay at ten minutes.
      const auto base = 2 * classifier_.config().up_after;
      const auto cap = std::max(base, std::chrono::milliseconds(std::chrono::minutes(10)));
      const auto delay = std::min(cap, base * (1 << std::min(boundary.failures, 10u)));
      boundary.retry_after = now + delay;
      boundary.failures = std::min(boundary.failures + 1, 10u);
      trial_from_.reset();
      trial_since_.reset();
    }
    resetCostEvidence();
  }
  notifyIfChanged(before);
}

void LinkMonitor::set(const LinkStatus & status) {
  LinkStatus before = status_;
  invalidateRenderingCostHistory();
  status_ = status;
  status_.revision = before.revision;
  notifyIfChanged(before);
}

}  // namespace cellui
