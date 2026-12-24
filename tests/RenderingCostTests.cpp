#include "TestFramework.h"

#include <cellui/LinkStatus.h>
#include <cellui/RenderingBudget.h>

using namespace cellui;
using namespace std::chrono;

namespace {
using Time = LinkMonitor::TimePoint;
const Time start = Time{} + seconds(100);

// A fake clock and continuous demanded work; neither the monitor's vblank
// clock nor the time between presentations is a resource measurement.
void samples(LinkMonitor & monitor, int from_ms, int until_ms, double ui_ms, std::optional<double> gpu_ms = {}, int step_ms = 50) {
  for (int t = from_ms; t <= until_ms; t += step_ms)
    monitor.observeRenderingCost(start + milliseconds(t), {ui_ms, gpu_ms});
}

QualityClassifierConfig quick() {
  return {milliseconds(400), milliseconds(1700), 1.5};
}
}

TEST(automatic_cadence_uses_resource_cost_without_reducing_quality) {
  for (double hz : {25., 30., 50., 59.997, 119.88, 120., 240.}) {
    LinkMonitor monitor(quick(), graphicalCadence(hz, RefreshSource::MODE));
    samples(monitor, 0, 1000, 5, 4);
    const auto & status = monitor.status();
    const auto interval = static_cast<unsigned>(std::ceil(hz * (5.0 / 0.70 / 1000.0)));
    CHECK(status.cadence.physical_swap_interval == interval);
    CHECK(status.cadence.resource_limited == (interval > 1));
    CHECK(!status.cadence.requested_divisor);
    CHECK(status.quality_level == QualityLevel::FULL);
    CHECK(status.quality_available);
    CHECK(status.costs && status.costs->ui_p90_ms == 5 && status.costs->gpu_p90_ms == 4);
  }
}

TEST(automatic_quality_is_independent_of_refresh_and_user_cadence) {
  for (double hz : {25., 30., 50., 59.997, 120., 240.}) {
    for (unsigned divisor : {1u, 3u, 4u, 7u}) {
      LinkMonitor monitor(quick(), graphicalCadence(hz, RefreshSource::MODE, divisor));
      samples(monitor, 0, 1000, 4);
      CHECK(monitor.status().quality_level == QualityLevel::FULL);
      CHECK(monitor.status().cadence.requested_divisor == divisor);
      // A slow frame is costly even on a slow monitor. The user pin remains.
      samples(monitor, 1050, 1800, 30);
      CHECK(monitor.status().quality_level != QualityLevel::FULL);
      CHECK(monitor.status().cadence.requested_divisor == divisor);
      const auto quality = monitor.status().quality_level;
      monitor.setGraphicalRefresh(240, RefreshSource::MODE);
      monitor.pinCadence(4);
      CHECK(monitor.status().quality_level == quality);
      CHECK(monitor.status().cadence.physical_swap_interval == 4);
    }
  }
}

TEST(auto_cadence_goes_slower_before_quality_and_recovers_on_real_work) {
  LinkMonitor monitor(quick(), graphicalCadence(240, RefreshSource::MODE));
  samples(monitor, 0, 650, 28);
  CHECK(monitor.status().cadence.physical_swap_interval == 10);
  CHECK(monitor.status().quality_level == QualityLevel::FULL);
  samples(monitor, 700, 1350, 28);
  CHECK(monitor.status().quality_level == QualityLevel::ECONOMY);
  // The cheap profile lets cadence recover first, then quality is tried.
  samples(monitor, 1400, 8500, 2);
  CHECK(monitor.status().cadence.physical_swap_interval == 2);
  CHECK(monitor.status().quality_level == QualityLevel::FULL);
  // A user pin is independent from measured cadence limits and is retained.
  monitor.pinCadence(7);
  CHECK(monitor.status().cadence.physical_swap_interval == 7);
  CHECK(!monitor.status().cadence.resource_limited);
  monitor.pinCadence(std::nullopt);
  CHECK(monitor.status().cadence.physical_swap_interval == 2);
}

TEST(rendering_cost_recovers_quality_and_backs_off_failed_trials) {
  LinkMonitor monitor(quick(), graphicalCadence(60, RefreshSource::MODE, 3));
  int t = 0;
  auto untilQuality = [&](QualityLevel level, double cost) {
    const int deadline = t + 7000;
    while (t < deadline && monitor.status().quality_level != level) {
      samples(monitor, t, t, cost);
      t += 50;
    }
    CHECK(monitor.status().quality_level == level);
  };
  untilQuality(QualityLevel::ECONOMY, 30);
  untilQuality(QualityLevel::FULL, 3);
  // An idle period does not certify that the full-quality trial worked.
  t += 30000;
  // Full costs too much. Roll back, then do not repeat the expensive trial
  // as soon as the ordinary recovery window has elapsed.
  untilQuality(QualityLevel::ECONOMY, 30);
  samples(monitor, t, t + 3000, 3);
  CHECK(monitor.status().quality_level == QualityLevel::ECONOMY);
  t += 3050;
  untilQuality(QualityLevel::FULL, 3);
}

TEST(idle_and_missing_measurements_do_not_degrade_or_recover_quality) {
  LinkMonitor monitor(quick(), graphicalCadence(240, RefreshSource::MODE, 4));
  // Two brief bursts separated by idle are not sustained pressure.
  samples(monitor, 0, 200, 30);
  samples(monitor, 10000, 10200, 30);
  CHECK(monitor.status().quality_level == QualityLevel::FULL);
  samples(monitor, 10250, 10800, 30);
  CHECK(monitor.status().quality_level == QualityLevel::ECONOMY);
  samples(monitor, 12000, 12200, 2);
  samples(monitor, 40000, 40200, 2);
  CHECK(monitor.status().quality_level == QualityLevel::ECONOMY);
  CHECK(monitor.status().cadence.requested_divisor == 4);
}

TEST(rendering_cost_pins_and_missing_gpu_evidence_remain_independent) {
  LinkMonitor monitor(quick(), graphicalCadence(240, RefreshSource::MODE));
  monitor.pinQuality(QualityLevel::FULL);
  samples(monitor, 0, 3000, 35, 40);
  CHECK(monitor.status().quality_level == QualityLevel::FULL && monitor.status().quality_pinned);
  CHECK(monitor.status().cadence.resource_limited);
  monitor.pinCadence(4);
  CHECK(monitor.status().cadence.physical_swap_interval == 4);
  monitor.pinQuality(std::nullopt);
  samples(monitor, 3050, 3800, 1, 35);
  CHECK(monitor.status().quality_level == QualityLevel::ECONOMY);
  CHECK(monitor.status().cadence.physical_swap_interval == 4);
  for (auto kind : {CadenceBudget{}, transportCadence()}) {
    LinkMonitor non_graphical(quick(), kind);
    samples(non_graphical, 0, 3000, 50, 50);
    CHECK(non_graphical.status().cadence == kind);
    CHECK(!non_graphical.status().quality_available && !non_graphical.status().costs);
  }
  LinkMonitor unknown(quick(), graphicalCadence());
  samples(unknown, 0, 1000, 2, std::numeric_limits<double>::quiet_NaN());
  CHECK(!unknown.status().cadence.refresh_hz && !unknown.status().cadence.effective_divisor);
  CHECK(unknown.status().costs && !unknown.status().costs->gpu_p90_ms);
  CHECK(unknown.status().quality_level == QualityLevel::FULL);
}

TEST(moderate_resource_pressure_never_disables_visible_scopes_or_scroll_easing) {
  for (double hz : {25., 30., 50., 59.997, 120., 240.}) {
    for (auto divisor : {std::optional<CadenceDivisor>{}, std::optional<CadenceDivisor>{1}, std::optional<CadenceDivisor>{4}, std::optional<CadenceDivisor>{13}}) {
      for (double cost : {20., 25., 30., 1000.0 / 30.0}) {
        LinkMonitor monitor(quick(), graphicalCadence(hz, RefreshSource::MODE, divisor));
        samples(monitor, 0, 30000, cost);
        auto quality = monitor.status().quality_level;
        CHECK(quality == (cost <= 20.0 ? QualityLevel::FULL : cost <= 30.0 ? QualityLevel::ECONOMY : QualityLevel::REDUCED));
        const auto budget = qualityBudgetFor(quality);
        CHECK(budget.optional_previews == PreviewMode::CONTINUOUS);
        CHECK(!budget.reduced_motion);
        CHECK(monitor.status().cadence.requested_divisor == divisor);
        CHECK(budget.picture_quality == PictureQuality::FULL);
      }
    }
  }
}

TEST(stronger_pressure_requires_fresh_evidence_after_each_graphical_quality_change) {
  LinkMonitor monitor(quick(), graphicalCadence(60, RefreshSource::MODE, 4));
  int t = 0;
  auto reach = [&](QualityLevel expected, double cost) {
    int deadline = t + 4000;
    while (t < deadline && monitor.status().quality_level != expected) {
      samples(monitor, t, t, 1, cost);
      t += 50;
    }
    CHECK(monitor.status().quality_level == expected);
  };
  reach(QualityLevel::ECONOMY, 90);
  CHECK(monitor.status().quality_level == QualityLevel::ECONOMY);
  samples(monitor, t, t + 200, 1, 90);
  CHECK(monitor.status().quality_level == QualityLevel::ECONOMY);
  t += 250;
  reach(QualityLevel::REDUCED, 90);
  reach(QualityLevel::LOW, 90);
  reach(QualityLevel::MINIMAL, 90);
  CHECK(qualityBudgetFor(monitor.status().quality_level).optional_previews == PreviewMode::PAUSED);
  CHECK(monitor.status().cadence.requested_divisor == 4);

  // Moderate work recovers across severe boundaries, without requiring the
  // full-quality service objective to be met first.
  reach(QualityLevel::LOW, 32);
  reach(QualityLevel::REDUCED, 32);
  samples(monitor, t, t + 8000, 32);
  CHECK(monitor.status().quality_level == QualityLevel::REDUCED);
  t += 8050;
  reach(QualityLevel::ECONOMY, 5);
  reach(QualityLevel::FULL, 5);
}

TEST(quality_recovery_trial_uses_the_boundary_it_is_trying_to_cross) {
  LinkMonitor monitor(quick(), graphicalCadence(60, RefreshSource::MODE, 2));
  samples(monitor, 0, 6000, 55);
  CHECK(monitor.status().quality_level == QualityLevel::LOW);
  // A 25 ms profile can recover across the LOW boundary, but not across
  // the REDUCED boundary. 35 ms in REDUCED is not a failed trial.
  samples(monitor, 6050, 10500, 25);
  CHECK(monitor.status().quality_level == QualityLevel::REDUCED);
  samples(monitor, 10550, 15000, 35);
  CHECK(monitor.status().quality_level == QualityLevel::REDUCED);
  // A genuine new overload drops one step; the earlier successful trial
  // must not impose a failed-trial backoff.
  int t = 15050;
  while (t < 19000 && monitor.status().quality_level != QualityLevel::LOW) {
    samples(monitor, t, t, 55);
    t += 50;
  }
  CHECK(monitor.status().quality_level == QualityLevel::LOW);
  samples(monitor, t, t + 4300, 25);
  CHECK(monitor.status().quality_level == QualityLevel::REDUCED);
}

TEST(configurable_quality_thresholds_cannot_reintroduce_the_single_threshold_cascade) {
  RenderingCostConfig custom;
  custom.service_ms = 10;
  custom.quality_multipliers = {1, 2, 4, 8};
  LinkMonitor configured(quick(), graphicalCadence(60, RefreshSource::MODE, 4), custom);
  samples(configured, 0, 10000, 25);
  CHECK(configured.status().quality_level == QualityLevel::REDUCED);
  custom.quality_multipliers = {1, 1, 1, 1};
  LinkMonitor invalid(quick(), graphicalCadence(60, RefreshSource::MODE, 4), custom);
  samples(invalid, 0, 10000, 12);
  CHECK(invalid.status().quality_level == QualityLevel::ECONOMY);
}
