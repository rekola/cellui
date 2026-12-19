#pragma once

#include <algorithm>
#include <chrono>
#include <cmath>
#include <limits>
#include <optional>

namespace cellui {

using CadenceDivisor = unsigned;
enum class PresentationKind { NONE, GRAPHICAL, TRANSPORT };
enum class RefreshSource { UNKNOWN, MODE, ESTIMATED };

// Graphical autonomous updates are relative to the reference refresh. Neither
// a terminal's transport deadlines nor the no-screen path have a divisor.
struct CadenceBudget {
  using Duration = std::chrono::steady_clock::duration;
  static constexpr Duration kDefaultFallback = std::chrono::ceil<Duration>(std::chrono::duration<double>(1.0 / 60.0));

  PresentationKind kind = PresentationKind::NONE;
  RefreshSource refresh_source = RefreshSource::UNKNOWN;
  std::optional<double> refresh_hz;
  std::optional<double> reference_hz;
  std::optional<CadenceDivisor> requested_divisor;
  std::optional<CadenceDivisor> effective_divisor;
  std::optional<double> autonomous_hz;
  // Only for unknown graphical refresh; it does not invent a reference rate.
  Duration fallback_interval = kDefaultFallback;

  std::optional<Duration> autonomousInterval() const {
    if (kind != PresentationKind::GRAPHICAL) return std::nullopt;
    if (!autonomous_hz) return fallback_interval;
    return std::chrono::ceil<Duration>(std::chrono::duration<double>(1.0 / *autonomous_hz));
  }

  // Optional producer throttle only. Transport readiness is decided by the
  // backend pacer, not by an artificial nominal frequency.
  bool autonomousFrameDue(Duration elapsed, Duration minimum_interval = {}) const {
    if (kind == PresentationKind::NONE) return false;
    return elapsed >= std::max(autonomousInterval().value_or(Duration{}), minimum_interval);
  }

  bool operator==(const CadenceBudget &) const = default;
};

// Low refresh modes are normalized by powers of two to at least 45 Hz.
// A divisor of 1 on a 30 Hz display is therefore clamped to 2. Invalid or
// unrepresentable refresh information is unknown, not a fictional 60 Hz mode.
inline CadenceBudget graphicalCadence(double refresh_hz = 0, RefreshSource source = RefreshSource::UNKNOWN,
                                      std::optional<CadenceDivisor> requested = {},
                                      CadenceBudget::Duration fallback = CadenceBudget::kDefaultFallback) {
  CadenceBudget budget;
  budget.kind = PresentationKind::GRAPHICAL;
  if (requested && *requested != 0) budget.requested_divisor = requested;
  if (fallback > CadenceBudget::Duration{}) budget.fallback_interval = fallback;
  if (source == RefreshSource::UNKNOWN || !std::isfinite(refresh_hz) || refresh_hz <= 0) return budget;
  double reference = refresh_hz;
  CadenceDivisor minimum = 1;
  while (reference < 45.0) {
    if (minimum > std::numeric_limits<CadenceDivisor>::max() / 2) return budget;
    reference *= 2;
    minimum *= 2;
  }
  const auto effective = std::max(minimum, budget.requested_divisor.value_or(1));
  budget.refresh_source = source;
  budget.refresh_hz = refresh_hz;
  budget.reference_hz = reference;
  budget.effective_divisor = effective;
  budget.autonomous_hz = std::min(refresh_hz, reference / effective);
  return budget;
}

inline CadenceBudget transportCadence() {
  CadenceBudget budget;
  budget.kind = PresentationKind::TRANSPORT;
  return budget;
}

}  // namespace cellui
