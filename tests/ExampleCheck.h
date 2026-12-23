// What the checks of the examples share (examples/CMakeLists.txt).
#pragma once

#include <cellui/testing/Driver.h>

#include <cstdio>
#include <cstdlib>
#include <string>
#include <variant>

#define EXAMPLE_CHECK(cond)                                                \
  do {                                                                     \
    if (!(cond)) {                                                         \
      std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
      std::exit(1);                                                        \
    }                                                                      \
  } while (0)

inline std::string valueOf(cellui::testing::Driver & driver, const cellui::testing::Target & target) {
  const auto info = driver.read(target);
  const auto * text = std::get_if<std::string>(&info.value);
  return text ? *text : "<no value>";
}
