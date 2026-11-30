// A program on cellui with a few commands, for tools/dumb/run_assertions.py to drive through pipes, a pty
// and signals on the dumb and headless platforms.

#include <cellui/Application.h>

#include <chrono>
#include <cstdio>
#include <cstdlib>

int main(int argc, char ** argv) {
  std::string error;
  cellui::ApplicationOptions options;
  options.title = "probe";
  options.version = "1.2";
  auto app = cellui::Application::open(argc, argv, std::move(options), &error);
  if (!app) {
    std::fprintf(stderr, "probe: %s\n", error.c_str());
    return 1;
  }
  cellui::Application & a = *app;
  a.commands().define("hello", "Say hello", [&a] { a.print("hello, world"); });
  a.commands().define("long", "Say a long sentence", [&a] {
    a.print("the quick brown fox jumps over the lazy dog and then the quick brown fox jumps over the lazy dog again, "
            "and a verylongwordwithoutanyspacesatalltoseehowthewrappingbreaksitupwhenitdoesnotfit");
  });
  a.commands().define("unicode", "Say text that is not ASCII", [&a] {
    a.print("caf\xc3\xa9 \xe2\x94\x80\xe2\x94\x80 \xe2\x82\xac" "5 \xe2\x80\x9cquoted\xe2\x80\x9d \x1b[31mred\x1b[0m\r");
  });
  a.commands().define("silent", "Do something and say nothing", [] {});
  a.commands().defineWithArgs("echo", "Say the arguments", [&a](const std::string & args) { a.print(args.empty() ? "(nothing)" : args); });
  a.commands().setDetail("echo", "echo TEXT - says TEXT back, which is all this command is for.");
  a.commands().define("status", "Quit with status 3", [&a] { a.quit(3); });
  if (std::getenv("PROBE_OVERRIDE_VERSION")) a.commands().define("version", "The program's own version", [&a] { a.print("probe's own version"); });
  if (std::getenv("PROBE_STAY")) {
    // Goes on running after the end of the input, for 1.5 seconds, to show that waiting for nothing costs nothing.
    a.setQuitOnClose(false);
    auto start = std::chrono::steady_clock::now();
    a.setBeforeTurn([] { return 100; });
    a.setAfterTurn([&a, start](bool) {
      if (std::chrono::steady_clock::now() - start > std::chrono::milliseconds(1500)) a.quit(0);
    });
  }
  // Headless has nothing else to show it is up: its diagnostics go to stderr.
  if (a.kind() == cellui::BackendKind::HEADLESS) a.print("started caf\xc3\xa9 \xe2\x82\xac" "5");
  return a.run();
}
