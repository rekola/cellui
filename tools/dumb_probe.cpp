// A program on cellui with a few commands, for tools/dumb/run_assertions.py to drive through pipes, a pty
// and signals on the plain line prompt and the headless platform.

#include <cellui/Application.h>

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <optional>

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
  // Says something 40 ms after it was run, as a status line from another part of a program does.
  auto later_at = std::make_shared<std::optional<std::chrono::steady_clock::time_point>>();
  a.commands().define("later", "Say something a moment later", [later_at] { *later_at = std::chrono::steady_clock::now() + std::chrono::milliseconds(40); });
  a.setBeforeTurn([later_at] { return later_at->has_value() ? 10 : -1; });
  a.setAfterTurn([&a, later_at](bool) {
    if (later_at->has_value() && std::chrono::steady_clock::now() >= **later_at) {
      later_at->reset();
      a.print("later: done");
    }
  });
  // A command of a CommandSource that takes the rest of the line, as synth's do.
  cellui::Application::CommandSource source;
  source.names = [] { return std::vector<std::string>{"sourced"}; };
  source.description = [](const std::string & name) { return name == "sourced" ? std::string("Say the arguments, from a command source") : std::string(); };
  source.accepts_args = [](const std::string & name) { return name == "sourced"; };
  source.execute_with_args = [&a](const std::string & name, const std::string & args) {
    if (name != "sourced") return false;
    a.print("sourced: " + args);
    return true;
  };
  a.setCommandSource(std::move(source));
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
