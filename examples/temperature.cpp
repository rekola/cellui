// 7GUIs, task 2: Celsius and Fahrenheit, each following what is typed into the other.
#include <cellui/Application.h>
#include <cellui/Label.h>
#include <cellui/NumberInput.h>

int main(int argc, char **argv) {
  cellui::Application app(argc, argv);

  cellui::NumberInput celsius(app.screen(), "Celsius", 14);
  celsius.place(1, 2);
  cellui::Label equals(app.screen(), "Celsius =");
  equals.place(1, 17);

  cellui::NumberInput fahrenheit(app.screen(), "Fahrenheit", 14);
  fahrenheit.place(1, 28);
  cellui::Label unit(app.screen(), "Fahrenheit");
  unit.place(1, 43);

  // `edited` is what the user typed, not what setValue() wrote, so the two do not feed each other.
  auto to_fahrenheit = celsius.edited.connect([&] {
    if (auto c = celsius.value()) fahrenheit.setValue(*c * (9.0 / 5) + 32);
  });
  auto to_celsius = fahrenheit.edited.connect([&] {
    if (auto f = fahrenheit.value()) celsius.setValue((*f - 32) * (5.0 / 9));
  });

  return app.run();
}
