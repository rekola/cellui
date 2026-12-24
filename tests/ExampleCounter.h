#pragma once

#include "ExampleCheck.h"

inline int ExampleCounter(cellui::testing::Driver & driver) {
  using cellui::Role;
  driver.settle();
  const auto button = driver.find(Role::Button, "Count");
  const auto texts = driver.findAll(Role::Text);
  EXAMPLE_CHECK(button.valid() && texts.size() == 1);
  EXAMPLE_CHECK(valueOf(driver, texts[0]) == "0");

  EXAMPLE_CHECK(driver.press(button) == cellui::ActionResult::Applied);
  EXAMPLE_CHECK(valueOf(driver, texts[0]) == "1");

  // From the keyboard, far enough for the label to need two cells.
  driver.key(cellui::Key::Tab);
  for (int i = 0; i < 9; i++) driver.key(cellui::Key::Space);
  driver.settle();
  EXAMPLE_CHECK(valueOf(driver, texts[0]) == "10");
  EXAMPLE_CHECK(driver.frameText().find("10       Count") != std::string::npos);
  return 0;
}
