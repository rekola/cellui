#include <cstdlib>
#include "TestFramework.h"

#include <cellui/BufferPlane.h>

int g_test_failures = 0;
int g_test_checks = 0;

// `cellui_tests [substring]` runs the tests whose name contains it.
int main(int argc, char ** argv) {
  // Every plane tree the tests make is mirrored into a scene and checked at each refresh.
  // The planes' own compositor is run beside the scene's and the frames compared, unless CELLUI_TEST_NO_REFERENCE is set.
  if (!std::getenv("CELLUI_TEST_NO_REFERENCE")) cellui::BufferPlane::setSceneShadowDefault(true);
  int failed_tests = 0;
  const std::string filter = argc > 1 ? argv[1] : "";
  size_t run = 0;

  for (auto & tc : testRegistry()) {
    if (!filter.empty() && tc.name.find(filter) == std::string::npos) continue;
    run++;
    int before = g_test_failures;
    std::printf("--- %s ---\n", tc.name.c_str());
    tc.fn();
    bool ok = g_test_failures == before;
    std::printf("[%s] %s\n", ok ? "PASS" : "FAIL", tc.name.c_str());
    if (!ok) failed_tests++;
  }

  std::printf("\nscene shadow: %zu frames compared\n", cellui::BufferPlane::sceneShadowTotal());
  std::printf("\n%d checks, %d/%zu tests failed\n", g_test_checks, failed_tests, run);
  return failed_tests == 0 ? 0 : 1;
}
