// 7GUIs, task 3: a one-way or return flight, with dates that must make sense before it can be booked.
#include <cellui/Application.h>
#include <cellui/Button.h>
#include <cellui/DateInput.h>
#include <cellui/DropDown.h>
#include <chrono>
#include <format>
#include <string>

int main(int argc, char **argv) {
  using namespace std::chrono_literals;
  cellui::Application app(argc, argv);

  cellui::DropDown flight(app.screen(), "Flight", {"one-way flight", "return flight"});
  flight.place(1, 2);
  cellui::DateInput start(app.screen(), "Start date", 18);
  start.place(3, 2);
  cellui::DateInput back(app.screen(), "Return date", 18);
  back.place(5, 2);
  cellui::Button book(app.screen(), "Book");
  book.place(7, 2);

  start.setValue(2027y / 3 / 27);
  back.setValue(2027y / 3 / 27);

  // Every rule, from what the controls hold now.
  auto constrain = [&] {
    const bool returning = flight.selected() == 1;
    back.setEnabled(returning);
    const auto out = start.value(), home = back.value();
    book.setEnabled(out && (!returning || (home && *home >= *out)));
  };
  constrain();
  auto flight_changed = flight.changed.connect(constrain);
  auto start_changed = start.changed.connect(constrain);
  auto back_changed = back.changed.connect(constrain);

  auto booking = book.clicked.connect([&] {
    app.showMessage("Booked", flight.selected() == 1
        ? std::format("You have booked a return flight on {}, returning on {}.", start.text(), back.text())
        : std::format("You have booked a one-way flight on {}.", start.text()));
  });

  return app.run();
}
