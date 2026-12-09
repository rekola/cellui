#include "TestFramework.h"

#include <cellui/SystemInfo.h>

#include <thread>

using namespace cellui;

TEST(the_core_count_is_at_least_one_and_no_more_than_the_hardware_has) {
  const int n = availableCoreCount();
  CHECK(n >= 1);
  const unsigned hardware = std::thread::hardware_concurrency();
  if (hardware > 0) CHECK(n <= static_cast<int>(hardware));
}
