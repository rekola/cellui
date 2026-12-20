#pragma once

#include <algorithm>
#include <chrono>
#include <cmath>
#include <limits>
#include <optional>

namespace cellui {

using CadenceDivisor = unsigned;

// The largest power of two representable by CadenceDivisor. Every valid
// request can be rounded up to a multiple of any representable harmonic
// normalization factor without overflow or exceeding the requested rate.
inline constexpr CadenceDivisor kMaxCadenceDivisor = std::numeric_limits<CadenceDivisor>::max() / 2 + 1;
constexpr bool validCadenceDivisor(CadenceDivisor divisor) {
  return divisor > 0 && divisor <= kMaxCadenceDivisor;
}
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
  // Number of actual refresh periods between autonomous presentations;
  // never fractional, including on harmonically normalized low modes.
  std::optional<CadenceDivisor> physical_swap_interval;
  std::optional<double> autonomous_hz;
  // Automatic cadence is constrained by measured rendering cost, not quality.
  bool resource_limited = false;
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
// A request of 1 on a 30 Hz display becomes 2; a request of 3 becomes 4.
// Round up to a multiple of the harmonic factor so the swap interval is
// always an integer number of physical vblanks. Invalid or unrepresentable
// refresh information is unknown, not a fictional 60 Hz mode.
inline CadenceBudget graphicalCadence(double refresh_hz = 0, RefreshSource source = RefreshSource::UNKNOWN,
                                      std::optional<CadenceDivisor> requested = {},
                                      CadenceBudget::Duration fallback = CadenceBudget::kDefaultFallback,
                                      double automatic_min_ms = 0.0) {
  CadenceBudget budget;
  budget.kind = PresentationKind::GRAPHICAL;
  if (requested && validCadenceDivisor(*requested)) budget.requested_divisor = requested;
  if (fallback > CadenceBudget::Duration{}) budget.fallback_interval = fallback;
  if (source == RefreshSource::UNKNOWN || !std::isfinite(refresh_hz) || refresh_hz <= 0) return budget;
  double reference = refresh_hz;
  CadenceDivisor minimum = 1;
  while (reference < 45.0) {
    if (minimum >= kMaxCadenceDivisor) return budget;
    reference *= 2;
    minimum *= 2;
  }
  // ceil(requested / minimum), avoiding overflow in the addition.
  auto physical = (budget.requested_divisor.value_or(1) - 1) / minimum + 1;
  if (!budget.requested_divisor && std::isfinite(automatic_min_ms) && automatic_min_ms > 0) {
    // Select whole physical opportunities, never alternate two intervals.
    const double periods = refresh_hz * (automatic_min_ms / 1000.0);
    const double limit = static_cast<double>(kMaxCadenceDivisor / minimum);
    physical = static_cast<CadenceDivisor>(std::clamp(std::ceil(periods), 1.0, limit));
    budget.resource_limited = physical > 1;
  }
  const auto effective = minimum * physical;
  budget.refresh_source = source;
  budget.refresh_hz = refresh_hz;
  budget.reference_hz = reference;
  budget.effective_divisor = effective;
  budget.physical_swap_interval = physical;
  budget.autonomous_hz = refresh_hz / physical;
  return budget;
}

inline CadenceBudget transportCadence() {
  CadenceBudget budget;
  budget.kind = PresentationKind::TRANSPORT;
  return budget;
}

}  // namespace cellui
