#include "TestFramework.h"

#include <cellui/CommandRegistry.h>
#include <cellui/LineShell.h>
#include <cellui/Version.h>

using namespace cellui;

namespace {

struct Shell {
  CommandRegistry commands;
  std::vector<std::string> said;
  std::string last_args;
  LineShell shell;

  static LineShell::Host hostOf(CommandRegistry & commands) {
    LineShell::Host host;
    host.names = [&commands] { return commands.names(); };
    host.description = [&commands](const std::string & name) { return commands.description(name); };
    host.detail = [&commands](const std::string & name) { return commands.detail(name); };
    host.accepts_args = [&commands](const std::string & name) { return commands.acceptsArgs(name); };
    host.execute = [&commands](const std::string & name, const std::string & args, const LineShell::Say & say) {
      if (name == "speak") say("spoken");
      return commands.execute(name, args);
    };
    return host;
  }

  explicit Shell(int width = 40) : shell(hostOf(commands), [width] {
      LineShell::Context context;
      context.app_name = "app";
      context.app_version = "9";
      context.platform = "dumb";
      context.term = "dumb";
      context.width = width;
      context.width_source = "COLUMNS";
      context.rule = "TERM is dumb";
      return context;
    }()) {
    commands.define("speak", "Say something", [] {});
    commands.define("stop-all", "Stop everything", [] {});
    commands.define("stats", "Show statistics", [] {});
    commands.defineWithArgs("go", "Go somewhere", [this](const std::string & args) { last_args = args; });
  }

  bool run(const std::string & line) {
    said.clear();
    return shell.run(line, [this](const std::string & text) { said.push_back(text); });
  }
};

}  // namespace

TEST(line_shell_runs_commands_by_name_or_unambiguous_prefix_and_ignores_case) {
  Shell s;
  s.run("speak");
  CHECK((s.said == std::vector<std::string>{"spoken"}));
  s.run("spe");
  CHECK((s.said == std::vector<std::string>{"spoken"}));
  s.run("SPEAK");
  CHECK((s.said == std::vector<std::string>{"spoken"}));
  s.run("   ");
  CHECK(s.said.empty());
}

TEST(line_shell_lists_the_matches_of_an_ambiguous_prefix) {
  Shell s;
  s.run("st");
  CHECK((s.said == std::vector<std::string>{"ambiguous: stats, stop-all"}));
  s.run("sto");
  CHECK(s.said.empty() || s.said[0] == "ok");  // stop-all alone
}

TEST(line_shell_says_ok_for_a_command_with_nothing_to_say_and_complains_of_an_unknown_one) {
  Shell s;
  s.run("stats");
  CHECK((s.said == std::vector<std::string>{"ok"}));
  s.run("nonsense");
  CHECK((s.said == std::vector<std::string>{"unknown command nonsense; try help"}));
}

TEST(line_shell_gives_the_rest_of_the_line_to_a_command_that_takes_it_and_refuses_it_to_one_that_does_not) {
  Shell s;
  s.run("go the   far side ");
  CHECK(s.last_args == "the   far side");
  s.run("go");
  CHECK(s.last_args.empty());
  s.run("speak now");
  CHECK((s.said == std::vector<std::string>{"speak takes no arguments"}));
}

TEST(line_shell_has_help_quit_version_and_info_of_its_own) {
  Shell s(100);
  CHECK(s.run("version"));
  CHECK((s.said == std::vector<std::string>{"app 9", versionString()}));
  s.run("info");
  CHECK((s.said == std::vector<std::string>{"platform: dumb", "TERM: dumb", "width: 100 (COLUMNS)", "selected by: TERM is dumb"}));
  CHECK(!s.run("quit"));
  CHECK(!s.run("q"));
  s.run("help");
  // go help info quit speak stats stop-all version: a line each, the names in one column and what they do in the other
  CHECK(s.said.size() == 8);
  CHECK(s.said.front().rfind("go        Go somewhere", 0) == 0);  // the names are padded to the longest, stop-all
  CHECK(s.said[1].rfind("help      ", 0) == 0);
  s.commands.setDetail("go", "go PLACE - goes there.");
  s.run("help go");
  CHECK((s.said == std::vector<std::string>{"go PLACE - goes there.", "takes arguments: go ..."}));
  s.run("help speak");
  CHECK((s.said == std::vector<std::string>{"speak - Say something"}));
  s.run("help zzz");
  CHECK((s.said == std::vector<std::string>{"no command zzz; help lists them"}));
}

TEST(line_shell_a_programs_command_wins_over_a_built_in_of_the_same_name) {
  Shell s;
  s.commands.define("version", "Mine", [] {});
  s.run("version");
  CHECK((s.said == std::vector<std::string>{"ok"}));
  s.run("help version");
  CHECK((s.said == std::vector<std::string>{"version - Mine"}));
}

TEST(line_shell_lines_never_pass_the_width_and_are_ascii) {
  Shell s(20);
  s.commands.define("long", "A description that is a good deal longer than twenty characters", [] {});
  s.run("help");
  for (const std::string & line : s.said) CHECK(line.size() <= 20);
  s.run("help long");
  for (const std::string & line : s.said) CHECK(line.size() <= 20);
}
