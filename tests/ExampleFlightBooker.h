#pragma once

#include "ExampleCheck.h"

#include <cellui/InputEvents.h>

inline int ExampleFlightBooker(cellui::testing::Driver & driver) {
  using cellui::Action;
  using cellui::Role;
  driver.settle();
  const auto flight = driver.find(Role::SpinButton, "Flight");
  const auto start = driver.find(Role::TextInput, "Start date");
  const auto back = driver.find(Role::TextInput, "Return date");
  const auto book = driver.find(Role::Button, "Book");
  EXAMPLE_CHECK(flight.valid() && start.valid() && back.valid() && book.valid());
  auto enabled = [&](const cellui::testing::Target & target) { return driver.read(target).state.enabled; };
  auto invalid = [&](const cellui::testing::Target & target) { return driver.read(target).state.invalid; };
  auto set = [&](const cellui::testing::Target & target, const char * text) {
    EXAMPLE_CHECK(driver.act(target, Action::SetValue, std::string(text)) == cellui::ActionResult::Applied);
    driver.settle();
  };

  EXAMPLE_CHECK(valueOf(driver, flight) == "one-way flight");
  EXAMPLE_CHECK(valueOf(driver, start) == valueOf(driver, back));
  EXAMPLE_CHECK(!enabled(back) && enabled(book));

  // A bad date marks its field and stops the booking.
  set(start, "2027-02-30");
  EXAMPLE_CHECK(invalid(start) && !enabled(book));
  set(start, "2027-04-10");
  EXAMPLE_CHECK(!invalid(start) && enabled(book));

  // The list, chosen from with the keyboard: the next option down.
  driver.nextTurn([&] {
    driver.key(cellui::Key::Down);
    driver.key(cellui::Key::Enter);
  });
  EXAMPLE_CHECK(driver.press(flight) == cellui::ActionResult::Applied);
  EXAMPLE_CHECK(valueOf(driver, flight) == "return flight");

  // Returning before leaving cannot be booked; the same day can.
  EXAMPLE_CHECK(enabled(back) && !enabled(book));
  set(back, "2027-04-10");
  EXAMPLE_CHECK(enabled(book));

  std::string said;
  driver.nextTurn([&] {
    driver.settle();
    said = driver.frameText();
    driver.key(cellui::Key::Enter);  // closes the box
  });
  EXAMPLE_CHECK(driver.press(book) == cellui::ActionResult::Applied);
  driver.settle();
  EXAMPLE_CHECK(said.find("You have booked a return flight") != std::string::npos);
  EXAMPLE_CHECK(driver.frameText().find("You have booked") == std::string::npos);
  return 0;
}
