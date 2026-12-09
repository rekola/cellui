#include "TestFramework.h"

#include <cellui/CpuCount.h>

#include <thread>

using namespace cellui;

TEST(the_cpu_count_is_at_least_one_and_no_more_than_the_hardware_has) {
  const int n = availableCpuCount();
  CHECK(n >= 1);
  const unsigned hardware = std::thread::hardware_concurrency();
  if (hardware > 0) CHECK(n <= static_cast<int>(hardware));
}
