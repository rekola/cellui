// Runs the README's die on a TestBackend. CMakeLists.txt makes the copy that includes this: the one line that opens
// the display takes testedApplication() instead, and the run at its end is driveDie(); the rest is the README's.
#pragma once

#include <cellui/Application.h>
#include <cellui/Button.h>
#include <cellui/TestBackend.h>

#include <cstdio>
#include <cstdlib>
#include <memory>
#include <regex>
#include <string>
#include <vector>

inline cellui::test::TestBackend * die_backend = nullptr;

inline std::unique_ptr<cellui::Application> testedApplication() {
  auto backend = std::make_unique<cellui::test::TestBackend>(8, 30);
  die_backend = backend.get();
  return cellui::Application::adopt(std::move(backend));
}

#define DIE_CHECK(cond)                                                    \
  do {                                                                     \
    if (!(cond)) {                                                         \
      std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
      std::exit(1);                                                        \
    }                                                                      \
  } while (0)

// The frame's third row, where the button is.
inline std::string dieRow() {
  const std::string text = die_backend->text();
  size_t start = 0;
  for (int i = 0; i < 2; i++) start = text.find('\n', start) + 1;
  return text.substr(start, text.find('\n', start) - start);
}

inline int driveDie(cellui::Application & app, cellui::Button & button) {
  using namespace cellui;
  std::vector<std::string> said;
  auto connection = app.message.connect([&](const std::string & text) {
    if (text.rfind("Rolled ", 0) == 0) said.push_back(text);
  });
  const std::regex rolled("   Rolled [1-6] *");

  app.settle();
  DIE_CHECK(dieRow() == "   Roll");
  DIE_CHECK(button.getDim() == std::pair(1, 6));

  DIE_CHECK(app.execute("roll"));
  app.settle();
  DIE_CHECK(said.size() == 1 && std::regex_match(dieRow(), rolled));
  DIE_CHECK(button.getDim() == std::pair(1, 10));

  die_backend->pushMouse(2, 11, Key::Button1, 0, Input::Kind::PRESS);  // the last cell of the grown button
  die_backend->pushMouse(2, 11, Key::Button1, 0, Input::Kind::RELEASE);
  app.settle();
  DIE_CHECK(said.size() == 2);

  die_backend->pushKey('x', kModCtrl, Input::Kind::PRESS);
  die_backend->pushKey('r', 0, Input::Kind::PRESS);
  app.settle();
  DIE_CHECK(said.size() == 3);

  // Nothing here defined a way to leave: the built-in one ends the run.
  die_backend->pushKey('x', kModCtrl, Input::Kind::PRESS);
  die_backend->pushKey('c', kModCtrl, Input::Kind::PRESS);
  app.setAfterTurn([&](bool) {
    static int turns = 0;
    if (++turns > 200) app.quit(7);
  });
  app.setBeforeTurn([] { return 20; });
  return app.run();
}
