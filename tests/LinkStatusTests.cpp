#include "TestFramework.h"

#include <cellui/LinkStatus.h>
#include <cellui/RenderingBudget.h>
#ifndef _WIN32
#include <cellui/TestBackend.h>
#endif

using namespace cellui;

namespace {

using Ms = std::chrono::milliseconds;
const QualityClassifier::TimePoint t0 = QualityClassifier::TimePoint{} + std::chrono::seconds(100);
QualityClassifier::TimePoint at(int ms) { return t0 + Ms(ms); }

}  // namespace

TEST(graphical_quality_budget_is_temporal_and_independent_of_cadence) {
  struct Expected {
    QualityLevel level;
    bool reduced_motion, previews;
    BackdropMode backdrop;
    Ms decorative, charts;
    PreviewMode optional;
  };
  const Expected expected[] = {
    {QualityLevel::FULL, false, true, BackdropMode::LIVE, Ms(0), Ms(0), PreviewMode::CONTINUOUS},
    {QualityLevel::ECONOMY, false, true, BackdropMode::STATIC, Ms(33), Ms(0), PreviewMode::CONTINUOUS},
    {QualityLevel::REDUCED, false, true, BackdropMode::STATIC, Ms(50), Ms(40), PreviewMode::CONTINUOUS},
    {QualityLevel::LOW, true, true, BackdropMode::STATIC, Ms(100), Ms(80), PreviewMode::HOVER_ONLY},
    {QualityLevel::MINIMAL, true, false, BackdropMode::STATIC, Ms(100), Ms(80), PreviewMode::PAUSED}
  };
  for (const auto & e : expected) {
    for (bool pictures : {false, true}) {
      for (double hz : {25., 30., 50., 59.997, 119.88, 120., 144., 240.}) {
        for (unsigned divisor : {1u, 2u, 3u, 4u, 7u, 13u, 60u}) {
          const RenderingBudget budget{graphicalCadence(hz, RefreshSource::MODE, divisor), qualityBudgetFor(e.level, pictures)};
          CHECK(budget.quality.level == e.level);
          CHECK(budget.quality.reduced_motion == e.reduced_motion);
          CHECK(budget.quality.hover_previews == e.previews);
          CHECK(budget.quality.pointer_shapes);
          CHECK(budget.quality.picture_quality == PictureQuality::FULL);
          CHECK(budget.quality.backdrop_mode == e.backdrop);
          CHECK(budget.quality.decorative_update_interval == e.decorative);
          CHECK(budget.quality.chart_update_interval == e.charts);
          CHECK(budget.quality.optional_previews == e.optional);
        }
      }
    }
  }
}

TEST(transport_quality_keeps_interactive_recommendations_without_exporting_encoding_policy) {
  for (auto level : {QualityLevel::FULL, QualityLevel::ECONOMY, QualityLevel::REDUCED, QualityLevel::LOW, QualityLevel::MINIMAL}) {
    const auto budget = qualityBudgetFor(level, PresentationKind::TRANSPORT);
    CHECK(budget.level == level);
    CHECK(budget.reduced_motion == (level >= QualityLevel::REDUCED));
    CHECK(budget.hover_previews == (level < QualityLevel::REDUCED));
    CHECK(budget.pointer_shapes == (level < QualityLevel::LOW));
    CHECK(budget.picture_quality == PictureQuality::FULL);
    CHECK(budget.backdrop_mode == (level == QualityLevel::FULL ? BackdropMode::LIVE : BackdropMode::STATIC));
  }
}

TEST(cadence_reference_preserves_fractional_modes_and_physical_ceiling) {
  struct Expected { double hz, reference; unsigned minimum; };
  const Expected expected[] = {
    {59.997, 59.997, 1}, {50, 50, 1}, {119.88, 119.88, 1},
    {120, 120, 1}, {144, 144, 1}, {240, 240, 1},
    {30, 60, 2}, {25, 50, 2}, {29.97, 59.94, 2}, {12.5, 50, 4},
    {45, 45, 1}, {8, 64, 8}
  };
  for (const auto & e : expected) {
    auto fastest = graphicalCadence(e.hz, RefreshSource::MODE);
    CHECK(fastest.refresh_hz == e.hz);
    CHECK(fastest.reference_hz == e.reference);
    CHECK(fastest.effective_divisor == e.minimum);
    CHECK(fastest.physical_swap_interval == 1);
    CHECK(fastest.autonomous_hz == e.hz);
    CHECK(!fastest.requested_divisor);
    for (unsigned divisor : {1u, 2u, 3u, 4u, 5u, 7u, 8u, 13u, 60u, kMaxCadenceDivisor - 1, kMaxCadenceDivisor}) {
      auto budget = graphicalCadence(e.hz, RefreshSource::MODE, divisor);
      const unsigned physical = (divisor - 1) / e.minimum + 1;
      const unsigned effective = e.minimum * physical;
      CHECK(budget.requested_divisor == divisor);
      CHECK(budget.effective_divisor == effective);
      CHECK(budget.physical_swap_interval == physical);
      CHECK(effective % e.minimum == 0);
      CHECK(effective >= divisor);
      CHECK(effective - divisor < e.minimum);
      CHECK(effective <= kMaxCadenceDivisor);
      CHECK_NEAR(*budget.autonomous_hz, e.reference / effective, 1e-10);
      CHECK(*budget.autonomous_hz <= e.hz);
    }
  }
  CHECK(graphicalCadence(240, RefreshSource::MODE, 4).autonomous_hz == 60);
  CHECK(graphicalCadence(120, RefreshSource::MODE, 2).autonomous_hz == 60);
  CHECK(graphicalCadence(144, RefreshSource::MODE, 3).autonomous_hz == 48);
  const auto thirty = graphicalCadence(30, RefreshSource::MODE, 3);
  CHECK(thirty.requested_divisor == 3);
  CHECK(thirty.effective_divisor == 4);
  CHECK(thirty.physical_swap_interval == 2);
  CHECK(thirty.autonomous_hz == 15);
  const auto twenty_five = graphicalCadence(25, RefreshSource::MODE, 5);
  CHECK(twenty_five.effective_divisor == 6);
  CHECK(twenty_five.physical_swap_interval == 3);
  CHECK_NEAR(*twenty_five.autonomous_hz, 25.0 / 3, 1e-10);
  const auto twelve = graphicalCadence(12.5, RefreshSource::MODE, 5);
  CHECK(twelve.effective_divisor == 8);
  CHECK(twelve.physical_swap_interval == 2);
  CHECK(twelve.autonomous_hz == 6.25);
}

TEST(cadence_unknown_and_transport_do_not_invent_refresh) {
  using namespace std::chrono;
  for (double hz : {0.0, -30.0, std::numeric_limits<double>::quiet_NaN(), std::numeric_limits<double>::infinity(), 1e-50}) {
    auto budget = graphicalCadence(hz, RefreshSource::MODE, 3, milliseconds(20));
    CHECK(budget.kind == PresentationKind::GRAPHICAL);
    CHECK(budget.refresh_source == RefreshSource::UNKNOWN);
    CHECK(!budget.refresh_hz && !budget.reference_hz && !budget.effective_divisor && !budget.physical_swap_interval && !budget.autonomous_hz);
    CHECK(budget.requested_divisor == 3);
    CHECK(budget.autonomousInterval() == milliseconds(20));
  }
  CHECK(graphicalCadence(60, RefreshSource::UNKNOWN).refresh_hz == std::nullopt);
  CHECK(graphicalCadence().autonomousInterval() == CadenceBudget::kDefaultFallback);
  auto transport = transportCadence();
  CHECK(transport.kind == PresentationKind::TRANSPORT);
  CHECK(!transport.refresh_hz && !transport.reference_hz && !transport.effective_divisor && !transport.physical_swap_interval && !transport.autonomous_hz && !transport.autonomousInterval());
  CHECK(transport.autonomousFrameDue(milliseconds(20)));
  CHECK(!transport.autonomousFrameDue(milliseconds(20), milliseconds(50)));
  CHECK(!CadenceBudget{}.autonomousFrameDue(milliseconds(20)));
}

TEST(cadence_producer_interval_preserves_fractional_rate_and_idle_throttle) {
  using namespace std::chrono;
  auto budget = graphicalCadence(59.997, RefreshSource::MODE, 3);
  auto interval = ceil<CadenceBudget::Duration>(duration<double>(3 / 59.997));
  CHECK(budget.autonomousInterval() == interval);
  CHECK(!budget.autonomousFrameDue(interval - CadenceBudget::Duration(1)));
  CHECK(budget.autonomousFrameDue(interval));
  CHECK(!budget.autonomousFrameDue(interval, seconds(2)));
  CHECK(budget.autonomousFrameDue(seconds(2), seconds(2)));
}

TEST(cadence_pins_parse_positive_divisors_without_named_tiers) {
  std::optional<CadenceDivisor> pin;
  CHECK(parseCadenceDivisor("1/7", pin) && pin == 7);
  CHECK(parseCadenceDivisor("13", pin) && pin == 13);
  for (const char * invalid : {"0", "1/0", "-2", "1/-2", "1/", "2/3", "1/2Hz", "half", "full", "99999999999999999999", "", " 2", "+2"})
    CHECK(!parseCadenceDivisor(invalid, pin) && pin == 13);
  CHECK(parseCadenceDivisor(std::to_string(kMaxCadenceDivisor), pin) && pin == kMaxCadenceDivisor);
  CHECK(!parseCadenceDivisor(std::to_string(kMaxCadenceDivisor + 1), pin) && pin == kMaxCadenceDivisor);
  CHECK(parseCadenceDivisor("auto", pin) && !pin);
}

TEST(link_status_text_reads_as_the_info_line_shows_it) {
  LinkStatus status;
  CHECK(linkStatusText(status) == "Link: n/a");
  status.quality_available = true;
  CHECK(linkStatusText(status) == "Link: Full");
  status.description = "1.2 MB/s, RTT 3 ms";
  CHECK(linkStatusText(status) == "Link: 1.2 MB/s, RTT 3 ms");
  status.quality_level = QualityLevel::REDUCED;
  CHECK(linkStatusText(status) == "Link: Reduced, 1.2 MB/s, RTT 3 ms");
  status.quality_pinned = true;
  status.description.clear();
  status.quality_level = QualityLevel::LOW;
  CHECK(linkStatusText(status) == "Link: Low (pinned)");
}

TEST(link_status_text_names_a_cadence_only_when_it_skips_refreshes) {
  LinkStatus status;
  status.cadence = graphicalCadence(60, RefreshSource::MODE);
  status.description = "58 / 60 fps";
  CHECK(linkStatusText(status) == "Link: 58 / 60 fps");
  status.cadence = graphicalCadence(60, RefreshSource::MODE, 2);
  CHECK(linkStatusText(status) == "Link: 58 / 60 fps, 1/2");
  status.cadence = graphicalCadence(60, RefreshSource::MODE, 3);
  CHECK(linkStatusText(status) == "Link: 58 / 60 fps, 1/3");
  status.description = "30 / 30 fps";
  status.cadence = graphicalCadence(30, RefreshSource::MODE);  // a low mode's reference is doubled, not its rate halved
  CHECK(linkStatusText(status) == "Link: 30 / 30 fps");
  status.cadence = graphicalCadence(30, RefreshSource::MODE, 3);
  CHECK(linkStatusText(status) == "Link: 30 / 30 fps, 1/2");
}

TEST(link_status_text_says_when_cost_limits_the_cadence_and_what_frames_cost) {
  LinkStatus status;
  status.description = "60 Hz";
  status.cadence = graphicalCadence(60, RefreshSource::MODE, std::nullopt, CadenceBudget::kDefaultFallback, 25.0);
  CHECK(linkStatusText(status) == "Link: 60 Hz, 1/2 (cost limited)");
  status.costs = RenderingCostStats{4.26, 1.0};
  CHECK(linkStatusText(status) == "Link: 60 Hz, 1/2 (cost limited), prep p90 4.3 ms, scene GPU p90 1.0 ms");
}

TEST(refresh_rate_text_puts_frames_drawn_over_the_refresh) {
  CHECK(refreshRateText(60, false) == "60 Hz");
  CHECK(refreshRateText(59.951, true) == "~59.951 Hz");
  CHECK(refreshRateText(0, false) == "refresh unknown");
  CHECK(refreshRateText(60.001, true, 27.4) == "27 / ~60.001 fps");
  CHECK(refreshRateText(0, false, 58.6) == "59 fps");
}

TEST(quality_level_names_parse_and_auto_clears_the_pin) {
  std::optional<QualityLevel> pin = QualityLevel::LOW;
  CHECK(parseQualityLevel("auto", pin) && !pin);
  for (QualityLevel cls : {QualityLevel::FULL, QualityLevel::ECONOMY, QualityLevel::REDUCED, QualityLevel::LOW, QualityLevel::MINIMAL}) {
    CHECK(parseQualityLevel(qualityLevelName(cls), pin) && pin == cls);
    CHECK(!qualityLevelLabel(cls).empty());
  }
  CHECK(!parseQualityLevel("fast", pin) && pin == QualityLevel::MINIMAL);  // unchanged
}

TEST(quality_level_for_bandwidth_is_the_best_level_it_is_enough_for) {
  QualityThresholds t;
  CHECK(qualityLevelForBandwidth(t, 20e6) == QualityLevel::FULL);
  CHECK(qualityLevelForBandwidth(t, t.full) == QualityLevel::FULL);
  CHECK(qualityLevelForBandwidth(t, t.full - 1) == QualityLevel::ECONOMY);
  CHECK(qualityLevelForBandwidth(t, 200e3) == QualityLevel::REDUCED);
  CHECK(qualityLevelForBandwidth(t, 80e3) == QualityLevel::LOW);
  CHECK(qualityLevelForBandwidth(t, 30e3) == QualityLevel::MINIMAL);
  // A margin asks for more than the threshold.
  CHECK(qualityLevelForBandwidth(t, t.full * 1.2, 1.5) == QualityLevel::ECONOMY);
  CHECK(qualityLevelForBandwidth(t, t.full * 1.5, 1.5) == QualityLevel::FULL);
}

TEST(classifier_goes_down_after_a_while_to_the_best_the_readings_said) {
  QualityClassifier c;
  CHECK(c.current() == QualityLevel::FULL);
  c.update(at(0), QualityLevel::REDUCED, QualityLevel::REDUCED);
  c.update(at(1000), QualityLevel::LOW, QualityLevel::LOW);
  CHECK(c.current() == QualityLevel::FULL);  // not yet
  c.update(at(2000), QualityLevel::REDUCED, QualityLevel::REDUCED);
  CHECK(c.current() == QualityLevel::REDUCED);  // the best of 15, 5, 15: not the worst, and not one step
}

TEST(classifier_does_not_flap_on_a_noisy_estimate) {
  // 524 and 589 kB/s for a true 520: readings that cross a threshold now and then.
  QualityClassifier c;
  for (int i = 0; i < 120; i++) {
    QualityLevel indicated = (i % 3 == 0) ? QualityLevel::ECONOMY : QualityLevel::FULL;  // a bad reading in three
    QualityLevel margin = (i % 2 == 0) ? QualityLevel::FULL : QualityLevel::ECONOMY;
    c.update(at(i * 1000), indicated, margin);
    CHECK(c.current() == QualityLevel::FULL);
  }
  // And from below: readings just under the up margin never raise it.
  QualityClassifier d;
  d.update(at(0), QualityLevel::ECONOMY, QualityLevel::ECONOMY);
  d.update(at(2000), QualityLevel::ECONOMY, QualityLevel::ECONOMY);
  CHECK(d.current() == QualityLevel::ECONOMY);
  for (int i = 0; i < 100; i++) {
    d.update(at(3000 + i * 1000), QualityLevel::FULL, QualityLevel::ECONOMY);  // enough, but not with the margin
    CHECK(d.current() == QualityLevel::ECONOMY);
  }
}

TEST(classifier_goes_up_slowly_and_one_class_at_a_time) {
  QualityClassifier c;
  c.update(at(0), QualityLevel::LOW, QualityLevel::LOW);
  c.update(at(2000), QualityLevel::LOW, QualityLevel::LOW);
  CHECK(c.current() == QualityLevel::LOW);
  for (int s = 3; s < 18; s++) c.update(at(s * 1000), QualityLevel::FULL, QualityLevel::FULL);
  CHECK(c.current() == QualityLevel::LOW);  // 14 seconds of better readings is not enough
  c.update(at(18000), QualityLevel::FULL, QualityLevel::FULL);
  CHECK(c.current() == QualityLevel::REDUCED);  // one class
  for (int s = 19; s < 33; s++) c.update(at(s * 1000), QualityLevel::FULL, QualityLevel::FULL);
  CHECK(c.current() == QualityLevel::REDUCED);
  c.update(at(33000), QualityLevel::FULL, QualityLevel::FULL);
  CHECK(c.current() == QualityLevel::ECONOMY);
}

TEST(classifier_pin_holds_whatever_is_read_and_unpinning_measures_again) {
  QualityClassifier c;
  c.pin(QualityLevel::REDUCED);
  CHECK(c.current() == QualityLevel::REDUCED && c.pinned());
  for (int i = 0; i < 40; i++) c.update(at(i * 1000), QualityLevel::FULL, QualityLevel::FULL);
  CHECK(c.current() == QualityLevel::REDUCED);
  c.pin(std::nullopt);
  CHECK(!c.pinned() && c.current() == QualityLevel::REDUCED);  // measured from where it is
  for (int i = 0; i < 20; i++) c.update(at(50000 + i * 1000), QualityLevel::FULL, QualityLevel::FULL);
  CHECK(c.current() == QualityLevel::ECONOMY);
}

TEST(link_monitor_tells_the_handler_of_a_class_change_and_a_new_description_when_asked) {
  LinkMonitor m;
  int calls = 0;
  LinkStatus last;
  m.setHandler([&](const LinkStatus & s) {
    calls++;
    last = s;
  });
  m.setDescription("480 kB/s");
  m.updateQuality(at(0), QualityLevel::FULL, QualityLevel::FULL);
  CHECK(calls == 1);  // the first reading makes the status available
  calls = 0;
  m.setDescription("470 kB/s");
  CHECK(calls == 0 && m.status().description == "470 kB/s");
  m.setDescription("60 Hz vsync, 58 fps", true);
  CHECK(calls == 1 && last.description == "60 Hz vsync, 58 fps");
  m.setDescription("60 Hz vsync, 58 fps", true);
  CHECK(calls == 1);  // the same figure
  calls = 0;
  m.updateQuality(at(0), QualityLevel::LOW, QualityLevel::LOW);
  m.updateQuality(at(2000), QualityLevel::LOW, QualityLevel::LOW);
  CHECK(calls == 1 && last.quality_level == QualityLevel::LOW && !last.quality_pinned);
  m.pinQuality(QualityLevel::ECONOMY);
  CHECK(calls == 2 && last.quality_level == QualityLevel::ECONOMY && last.quality_pinned);
  m.pinQuality(QualityLevel::ECONOMY);
  CHECK(calls == 2);  // nothing changed
  m.pinQuality(std::nullopt);
  CHECK(calls == 3 && !last.quality_pinned);
}

TEST(graphical_mode_and_divisor_changes_notify_without_changing_quality) {
  LinkMonitor monitor({}, graphicalCadence());
  int calls = 0;
  monitor.setHandler([&](const LinkStatus &) { ++calls; });
  monitor.setGraphicalRefresh(59.997, RefreshSource::MODE);
  CHECK(calls == 1 && monitor.status().cadence.effective_divisor == 1);
  monitor.setGraphicalRefresh(240, RefreshSource::MODE);
  CHECK(calls == 2 && monitor.status().cadence.effective_divisor == 1);
  monitor.pinCadence(4);
  CHECK(calls == 3 && monitor.status().cadence.autonomous_hz == 60);
  CHECK(monitor.status().quality_level == QualityLevel::FULL);
  monitor.pinQuality(QualityLevel::LOW);
  CHECK(calls == 4 && monitor.status().quality_level == QualityLevel::LOW);
  CHECK(monitor.status().cadence.autonomous_hz == 60);
  monitor.pinCadence(1);
  monitor.setGraphicalRefresh(30, RefreshSource::MODE);
  CHECK(calls == 6 && monitor.status().cadence.effective_divisor == 2);
  CHECK(monitor.status().quality_level == QualityLevel::LOW && monitor.status().quality_pinned);
  monitor.setGraphicalRefresh(30, RefreshSource::MODE);
  monitor.pinCadence(0);
  CHECK(calls == 6 && monitor.status().cadence.requested_divisor == 1);
  monitor.pinQuality(std::nullopt);
  CHECK(calls == 7 && monitor.status().quality_level == QualityLevel::FULL);
  CHECK(monitor.status().cadence.effective_divisor == 2);
  monitor.setGraphicalRefresh(0, RefreshSource::UNKNOWN);
  CHECK(calls == 8 && !monitor.status().cadence.effective_divisor);
  CHECK(monitor.status().cadence.requested_divisor == 1);
}

TEST(cadence_pin_rounds_up_on_low_mode_and_restores_on_high_mode) {
  LinkMonitor monitor({}, graphicalCadence(120, RefreshSource::MODE));
  monitor.pinCadence(3);
  CHECK(monitor.status().cadence.effective_divisor == 3);
  CHECK(monitor.status().cadence.physical_swap_interval == 3);
  monitor.setGraphicalRefresh(30, RefreshSource::MODE);
  CHECK(monitor.status().cadence.requested_divisor == 3);
  CHECK(monitor.status().cadence.effective_divisor == 4);
  CHECK(monitor.status().cadence.physical_swap_interval == 2);
  CHECK(monitor.status().cadence.autonomous_hz == 15);
  const auto before = monitor.status();
  monitor.pinCadence(0);
  monitor.pinCadence(kMaxCadenceDivisor + 1);
  CHECK(monitor.status() == before);
  monitor.setGraphicalRefresh(120, RefreshSource::MODE);
  CHECK(monitor.status().cadence.effective_divisor == 3);
  CHECK(monitor.status().cadence.autonomous_hz == 40);
  CHECK(monitor.status().quality_level == QualityLevel::FULL);
}

TEST(transport_quality_does_not_create_graphical_cadence) {
  LinkMonitor monitor({}, transportCadence());
  monitor.pinCadence(3);
  monitor.setGraphicalRefresh(240, RefreshSource::MODE);
  monitor.updateQuality(at(0), QualityLevel::LOW, QualityLevel::LOW);
  monitor.updateQuality(at(2000), QualityLevel::LOW, QualityLevel::LOW);
  CHECK(monitor.status().quality_level == QualityLevel::LOW);
  CHECK(monitor.status().cadence == transportCadence());
}

TEST(frame_clock_readings_are_only_diagnostics) {
  FrameRateMeter meter;
  LinkMonitor monitor({}, graphicalCadence(30, RefreshSource::MODE));
  for (int64_t tick = 0; tick < 100; ++tick) meter.tick(tick * 33'333, true);
  CHECK(meter.rate() && *meter.rate() > 29);
  for (int64_t tick = 0; tick < 100; ++tick) meter.tick(100 * 33'333 + tick * 100'000, true);
  CHECK(meter.rate() && *meter.rate() < 11);
  CHECK(monitor.status().quality_level == QualityLevel::FULL);
  CHECK(!monitor.status().quality_available);
  CHECK(monitor.status().cadence.autonomous_hz == 30);
}

TEST(window_link_a_stopped_clock_is_not_a_slow_frame) {
  FrameRateMeter meter;
  meter.tick(0, true);
  meter.tick(10'000'000, true);  // the window was hidden for ten seconds
  meter.tick(10'016'667, true);  // the first frame after it is the clock starting: not measured
  meter.tick(10'033'333, true);
  CHECK(!meter.rate());  // one frame is too few to tell
  meter.tick(10'050'000, true);
  CHECK(meter.rate() && *meter.rate() > 55);
  // A pause is the same: the frame on the tick after it is not measured.
  meter.pause();
  meter.tick(10'500'000, true);
  meter.tick(10'600'000, false);  // a slow start-up
  CHECK(meter.rate() && *meter.rate() > 55);
  CHECK(meter.runningUs() == 50'000 + 100'000);
}

// The test backend is not built on Windows.
#ifndef _WIN32
TEST(test_backend_link_status_is_what_the_test_sets) {
  test::TestBackend backend;
  CHECK(backend.linkStatus().quality_level == QualityLevel::FULL);
  int calls = 0;
  backend.setLinkHandler([&](const LinkStatus &) { calls++; });
  LinkStatus slow;
  slow.quality_level = QualityLevel::REDUCED;
  slow.description = "300 kB/s";
  backend.setLinkStatus(slow);
  CHECK(calls == 1 && backend.linkStatus() == slow);
  backend.setQualityPin(QualityLevel::LOW);
  CHECK(calls == 2 && backend.linkStatus().quality_pinned && backend.linkStatus().quality_level == QualityLevel::LOW);
}
#endif

TEST(a_monitor_is_available_after_an_update_or_when_told_so) {
  LinkMonitor m;
  int calls = 0;
  m.setHandler([&](const LinkStatus &) { calls++; });
  CHECK(!m.status().quality_available);
  m.setQualityAvailable(true);
  CHECK(m.status().quality_available && calls == 1);
  m.setQualityAvailable(true);
  CHECK(calls == 1);  // nothing changed
  LinkMonitor n;
  n.updateQuality(std::chrono::steady_clock::now(), QualityLevel::FULL, QualityLevel::FULL);
  CHECK(n.status().quality_available);
}
