#include "TestFramework.h"

#include <cellui/StageStats.h>

#include <string>

using namespace cellui;

// A stage's time is counted only while the stats are switched on, and to the stage that was named.
TEST(stage_timers_count_cpu_time_only_while_switched_on) {
  auto burn = [] {
    volatile double x = 0;
    for (int i = 0; i < 2000000; i++) x = x + i * 0.5;
  };
  StageStats::enable(false);
  auto before = StageStats::totals();
  {
    StageTimer t(Stage::DEFLATE);
    burn();
  }
  CHECK(StageStats::totals() == before);
  StageStats::enable(true);
  {
    StageTimer t(Stage::DEFLATE);
    burn();
  }
  auto after = StageStats::totals();
  CHECK(after[static_cast<size_t>(Stage::DEFLATE)] > before[static_cast<size_t>(Stage::DEFLATE)]);
  CHECK(after[static_cast<size_t>(Stage::BASE64)] == before[static_cast<size_t>(Stage::BASE64)]);
  StageStats::enable(false);
  CHECK(std::string(stageName(Stage::SIXEL_MAP)) == "sixel_map");
}

TEST(optional_stage_capture_is_exclusive_and_independent_of_logging) {
  StageStats::enable(false);
  FeatureStageCapture frame;
  CHECK(frame.valid());
  auto start = std::chrono::steady_clock::now();
  {
    StageTimer backdrop(Stage::OPTIONAL_BACKDROP);
    {
      StageTimer chart(Stage::OPTIONAL_CHART_UPDATE);
      volatile double x = 0;
      for (int i = 0; i < 200000; ++i) x = x + i * 0.5;
    }
  }
  auto total = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
  auto & costs = frame.costs();
  auto backdrop = costs[static_cast<size_t>(OptionalFeature::BACKDROP)];
  auto chart = costs[static_cast<size_t>(OptionalFeature::CHARTS)];
  CHECK(backdrop && chart && *chart > 0);
  CHECK(backdrop && chart && *backdrop + *chart <= total);
  CHECK(!costs[static_cast<size_t>(OptionalFeature::PREVIEWS)]);
  {
    StageTimer unmeasured(Stage::SCROLL_EASING, false);
    StageStats::markWriterThread();
    { StageTimer worker(Stage::OPTIONAL_PREVIEW); }
    StageStats::markWriterThread(false);
  }
  CHECK(!costs[static_cast<size_t>(OptionalFeature::SCROLL_EASING)]);
  CHECK(!costs[static_cast<size_t>(OptionalFeature::PREVIEWS)]);
  FeatureStageCapture::discardActive();
  CHECK(!frame.valid());
}
