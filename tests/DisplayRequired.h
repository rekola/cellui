#pragma once

// A window test that cannot open its window skips, unless CELLUI_REQUIRE_DISPLAY is set: a job that provides a
// display says so, and a window that fails to open there is a failure, not a quiet pass.

#include "TestFramework.h"

#include <cstdio>
#include <cstdlib>

inline bool displayRequired() {
  const char * value = std::getenv("CELLUI_REQUIRE_DISPLAY");
  return value && *value && *value != '0';
}

// The line ctest's SKIP_REGULAR_EXPRESSION looks for.
inline void displayUnavailable(const char * why) {
  if (displayRequired()) {
    std::printf("FAIL: no display (%s), and CELLUI_REQUIRE_DISPLAY says there must be one\n", why);
    CHECK(false);
  } else {
    std::printf("SKIP: no display (%s)\n", why);
  }
}
