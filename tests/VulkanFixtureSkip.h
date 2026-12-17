#pragma once

// A Vulkan fixture that cannot be set up skips its test, unless CELLUI_REQUIRE_VULKAN is set: a job that provisions
// the display and a driver says so, and a fixture that fails there is a failure, not a quiet pass.

#include "TestFramework.h"

#include <cstdio>
#include <cstdlib>

inline bool vulkanRequired() {
  const char * value = std::getenv("CELLUI_REQUIRE_VULKAN");
  return value && *value && *value != '0';
}

inline void vulkanFixtureUnavailable(const char * what, const char * why) {
  if (vulkanRequired()) {
    std::printf("FAIL: %s (%s), and CELLUI_REQUIRE_VULKAN says it must be there\n", what, why);
    CHECK(false);
  } else {
    std::printf("SKIP: %s (%s)\n", what, why);
  }
}
