#pragma once

#include "ExampleCheck.h"

inline int ExampleTemperature(cellui::testing::Driver & driver) {
  using cellui::Role;
  driver.settle();
  const auto celsius = driver.find(Role::TextInput, "Celsius");
  const auto fahrenheit = driver.find(Role::TextInput, "Fahrenheit");
  EXAMPLE_CHECK(celsius.valid() && fahrenheit.valid());
  EXAMPLE_CHECK(valueOf(driver, celsius).empty() && valueOf(driver, fahrenheit).empty());

  // Typed, key by key: each field follows the other, and the one typed into stays as typed.
  driver.key(cellui::Key::Tab);
  driver.type("100.0");
  driver.settle();
  EXAMPLE_CHECK(valueOf(driver, celsius) == "100.0");
  EXAMPLE_CHECK(valueOf(driver, fahrenheit) == "212");

  driver.type("x");
  driver.settle();
  EXAMPLE_CHECK(valueOf(driver, celsius) == "100.0x");
  EXAMPLE_CHECK(valueOf(driver, fahrenheit) == "212");

  driver.key(cellui::Key::Tab);
  for (int i = 0; i < 3; i++) driver.key(cellui::Key::Backspace);
  driver.type("32");
  driver.settle();
  EXAMPLE_CHECK(valueOf(driver, fahrenheit) == "32");
  EXAMPLE_CHECK(valueOf(driver, celsius) == "0");
  EXAMPLE_CHECK(driver.frameText().find("Celsius =") != std::string::npos);
  return 0;
}
