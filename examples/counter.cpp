// 7GUIs, task 1: a value and a button that adds one to it.
#include <cellui/Application.h>
#include <cellui/Button.h>
#include <cellui/Label.h>
#include <string>

int main(int argc, char **argv) {
  cellui::Application app(argc, argv);

  cellui::Label value(app.screen(), "0");
  value.place(1, 2);

  cellui::Button button(app.screen(), "Count");
  button.place(1, 10);

  int count = 0;
  auto counting = button.clicked.connect([&] { value.setText(std::to_string(++count)); });

  return app.run();
}
