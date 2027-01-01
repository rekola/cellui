#include "TestFramework.h"

#include <cellui/WheelAcceleration.h>

using namespace cellui;
using std::chrono::milliseconds;

TEST(wheel_acceleration_grows_with_quick_notches_and_resets_after_a_pause) {
  WheelAcceleration wheel;
  auto t = WheelAcceleration::Clock::now();
  CHECK(wheel.step(3, t) == 3);
  CHECK(wheel.step(3, t += milliseconds(30)) == 3);
  CHECK(wheel.step(3, t += milliseconds(30)) == 6);
  for (int i = 0; i < 20; i++) wheel.step(3, t += milliseconds(30));
  CHECK(wheel.step(3, t += milliseconds(30)) == 12);  // capped
  CHECK(wheel.step(3, t += milliseconds(300)) == 3);  // a pause starts over
}

TEST(wheel_acceleration_goes_by_when_a_notch_was_turned_not_by_when_it_was_taken) {
  WheelAcceleration wheel;
  const auto now = WheelAcceleration::Clock::now();
  Wheel notch;
  // Slow ones that waited, all taken at once.
  for (int i = 10; i > 0; i--) {
    notch.timestamp = now - i * milliseconds(300);
    CHECK(wheel.step(3, notch, now) == 3);
  }
  // One that does not say when.
  CHECK(wheel.step(3, Wheel{}, now + milliseconds(300)) == 3);
}
