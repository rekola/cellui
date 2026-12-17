#include "TestFramework.h"

#include <cellui/Application.h>
#include <cellui/BackendChoice.h>

#include <cstdlib>
#include <initializer_list>
#include <optional>
#include <string>
#include <utility>
#include <vector>

using namespace cellui;

TEST(backend_names_parse_and_nothing_else_does) {
  BackendKind kind = BackendKind::TERMINAL;
  CHECK(parseBackendKind("auto", kind) && kind == BackendKind::AUTO);
  CHECK(parseBackendKind("terminal", kind) && kind == BackendKind::TERMINAL);
  CHECK(parseBackendKind("window", kind) && kind == BackendKind::WINDOW);
  CHECK(parseBackendKind("dumb", kind) && kind == BackendKind::DUMB);
  CHECK(parseBackendKind("headless", kind) && kind == BackendKind::HEADLESS);
  CHECK(parseBackendKind("line", kind) && kind == BackendKind::LINE);
  kind = BackendKind::WINDOW;
  CHECK(!parseBackendKind("raster", kind) && kind == BackendKind::WINDOW);
  CHECK(!parseBackendKind("gtk", kind) && kind == BackendKind::WINDOW);
  CHECK(!parseBackendKind("", kind));
  CHECK(!parseBackendKind("Terminal", kind));
  CHECK(std::string(backendName(BackendKind::WINDOW)) == "window");
}

TEST(backend_auto_prefers_the_window_when_it_is_built_and_a_display_is_there) {
  CHECK((backendCandidates(BackendKind::AUTO, {true, true}) == std::vector{BackendKind::WINDOW, BackendKind::TERMINAL}));
  // No display (a remote login, a container): the terminal.
  CHECK((backendCandidates(BackendKind::AUTO, {true, false}) == std::vector{BackendKind::TERMINAL}));
  // A build without the window.
  CHECK((backendCandidates(BackendKind::AUTO, {false, true}) == std::vector{BackendKind::TERMINAL}));
  CHECK((backendCandidates(BackendKind::AUTO, {false, false}) == std::vector{BackendKind::TERMINAL}));
}

TEST(backend_a_named_choice_is_the_only_candidate_even_when_unavailable) {
  CHECK((backendCandidates(BackendKind::TERMINAL, {true, true}) == std::vector{BackendKind::TERMINAL}));
  CHECK((backendCandidates(BackendKind::WINDOW, {true, true}) == std::vector{BackendKind::WINDOW}));
  // It is for the caller to say why it could not start; nothing falls through.
  CHECK((backendCandidates(BackendKind::WINDOW, {false, false}) == std::vector{BackendKind::WINDOW}));
}

#ifndef _WIN32
TEST(backend_probe_sees_a_display_from_the_environment) {
  const char * wayland = std::getenv("WAYLAND_DISPLAY");
  const char * x11 = std::getenv("DISPLAY");
  std::string saved_wayland = wayland ? wayland : "", saved_x11 = x11 ? x11 : "";
  unsetenv("WAYLAND_DISPLAY");
  unsetenv("DISPLAY");
  CHECK(!probeBackendEnvironment().display);
  setenv("DISPLAY", ":0", 1);
  CHECK(probeBackendEnvironment().display);
  unsetenv("DISPLAY");
  setenv("WAYLAND_DISPLAY", "wayland-0", 1);
  CHECK(probeBackendEnvironment().display);
  setenv("WAYLAND_DISPLAY", "", 1);
  CHECK(!probeBackendEnvironment().display);  // set but empty is not a display
  if (wayland) setenv("WAYLAND_DISPLAY", saved_wayland.c_str(), 1);
  else unsetenv("WAYLAND_DISPLAY");
  if (x11) setenv("DISPLAY", saved_x11.c_str(), 1);
  else unsetenv("DISPLAY");
}
#endif

namespace {

BackendEnvironment terminalEnvironment() { return BackendEnvironment{}; }

}  // namespace

TEST(dumb_rules_say_when_the_terminal_cannot_be_addressed) {
  CHECK(dumbRule(terminalEnvironment()).empty());
  BackendEnvironment e = terminalEnvironment();
  e.term_set = false;
  e.term = "";
  CHECK(dumbRule(e) == "TERM is unset or empty");
  e = terminalEnvironment();
  e.term = "dumb";
  CHECK(dumbRule(e) == "TERM is dumb");
  e = terminalEnvironment();
  e.term_known = true;
  e.term_has_cup = false;
  CHECK(dumbRule(e) == "terminfo for TERM has no cursor addressing (cup)");
  e = terminalEnvironment();
  e.term_known = true;
  e.term_hardcopy = true;
  CHECK(dumbRule(e) == "terminfo for TERM is hardcopy (hc)");
  e = terminalEnvironment();
  e.stdin_tty = false;
  CHECK(dumbRule(e) == "stdin is not a tty");
  e = terminalEnvironment();
  e.stdout_tty = false;
  CHECK(dumbRule(e) == "stdout is not a tty");
  // A terminal whose entry is not found is taken at its word: nothing is known against it.
  e = terminalEnvironment();
  e.term = "some-unknown-term";
  CHECK(dumbRule(e).empty());
}

TEST(dumb_is_chosen_where_the_terminal_cannot_be_addressed_and_never_over_an_explicit_request) {
  BackendEnvironment piped;
  piped.stdin_tty = false;
  piped.window_built = false;
  CHECK((backendCandidates(BackendKind::AUTO, piped) == std::vector{BackendKind::DUMB}));
  PlatformSelection chosen = selectPlatform(BackendKind::AUTO, piped);
  CHECK(chosen.kind == BackendKind::DUMB && chosen.rule == "stdin is not a tty");
  // Explicit requests stand, whatever the machine looks like.
  CHECK(selectPlatform(BackendKind::WINDOW, piped).kind == BackendKind::WINDOW);
  CHECK(selectPlatform(BackendKind::HEADLESS, terminalEnvironment()).kind == BackendKind::HEADLESS);
  CHECK(selectPlatform(BackendKind::DUMB, terminalEnvironment()).kind == BackendKind::DUMB);
  CHECK((backendCandidates(BackendKind::HEADLESS, piped) == std::vector{BackendKind::HEADLESS}));
  // A window with a display stays a window although the program has no tty (a desktop launcher).
  piped.window_built = true;
  piped.display = true;
  CHECK(selectPlatform(BackendKind::AUTO, piped).kind == BackendKind::WINDOW);
  CHECK((backendCandidates(BackendKind::AUTO, piped) == std::vector{BackendKind::WINDOW, BackendKind::DUMB}));
  // An ordinary terminal is a terminal.
  CHECK(selectPlatform(BackendKind::AUTO, terminalEnvironment()).kind == BackendKind::TERMINAL);
}

#ifndef _WIN32
TEST(dumb_platform_comes_from_the_environment_variable) {
  const char * saved = std::getenv("CELLUI_PLATFORM");
  std::string was = saved ? saved : "";
  bool understood = false;
  unsetenv("CELLUI_PLATFORM");
  CHECK(platformFromEnvironment(&understood) == BackendKind::AUTO && understood);
  setenv("CELLUI_PLATFORM", "dumb", 1);
  CHECK(platformFromEnvironment(&understood) == BackendKind::DUMB && understood);
  setenv("CELLUI_PLATFORM", "headless", 1);
  CHECK(platformFromEnvironment(&understood) == BackendKind::HEADLESS && understood);
  setenv("CELLUI_PLATFORM", "teletype", 1);
  CHECK(platformFromEnvironment(&understood) == BackendKind::AUTO && !understood);
  if (saved) setenv("CELLUI_PLATFORM", was.c_str(), 1);
  else unsetenv("CELLUI_PLATFORM");
}
#endif

TEST(the_terminal_request_means_the_terminal_there_is_and_that_may_be_a_dumb_one) {
  BackendEnvironment dumb_term;
  dumb_term.term = "dumb";
  CHECK((backendCandidates(BackendKind::TERMINAL, dumb_term) == std::vector{BackendKind::DUMB}));
  PlatformSelection chosen = selectPlatform(BackendKind::TERMINAL, dumb_term);
  CHECK(chosen.kind == BackendKind::DUMB);
  CHECK(chosen.rule == "the terminal cannot be addressed (TERM is dumb), so a line prompt");
  BackendEnvironment hardcopy;
  hardcopy.term_known = true;
  hardcopy.term_hardcopy = true;
  CHECK(selectPlatform(BackendKind::TERMINAL, hardcopy).kind == BackendKind::DUMB);
  // A terminal that can be addressed stays the terminal, and `dumb` still asks for the line prompt on it.
  CHECK(selectPlatform(BackendKind::TERMINAL, BackendEnvironment{}).kind == BackendKind::TERMINAL);
  CHECK((backendCandidates(BackendKind::TERMINAL, BackendEnvironment{}) == std::vector{BackendKind::TERMINAL}));
  CHECK(selectPlatform(BackendKind::DUMB, BackendEnvironment{}).kind == BackendKind::DUMB);
}

TEST(line_is_only_ever_asked_for_and_is_dumb_where_the_terminal_cannot_be_addressed) {
  BackendEnvironment tty;
  CHECK(selectPlatform(BackendKind::LINE, tty).kind == BackendKind::LINE);
  CHECK(selectPlatform(BackendKind::AUTO, tty).kind == BackendKind::TERMINAL);
  CHECK((backendCandidates(BackendKind::LINE, tty) == std::vector{BackendKind::LINE}));
  BackendEnvironment pipe;
  pipe.stdin_tty = false;
  CHECK(selectPlatform(BackendKind::LINE, pipe).kind == BackendKind::DUMB);
  CHECK((backendCandidates(BackendKind::LINE, pipe) == std::vector{BackendKind::DUMB}));
}

TEST(backend_vulkan_is_named_and_parsed) {
  BackendKind kind = BackendKind::TERMINAL;
  CHECK(parseBackendKind("vulkan", kind) && kind == BackendKind::VULKAN);
  CHECK(std::string(backendName(BackendKind::VULKAN)) == "vulkan");
}

TEST(backend_auto_does_not_pick_vulkan_until_the_policy_says_so) {
  BackendEnvironment environment;
  environment.window_built = true;
  environment.display = true;
  environment.vulkan_built = true;
  environment.vulkan_device = true;
  CHECK((backendCandidates(BackendKind::AUTO, environment) == std::vector{BackendKind::WINDOW, BackendKind::TERMINAL}));
  CHECK(selectPlatform(BackendKind::AUTO, environment).kind == BackendKind::WINDOW);
}

TEST(backend_auto_tries_vulkan_first_where_allowed_a_display_and_a_hardware_device_are_there) {
  BackendEnvironment environment;
  environment.window_built = true;
  environment.display = true;
  environment.vulkan_built = true;
  environment.vulkan_device = true;
  environment.auto_vulkan = true;
  CHECK((backendCandidates(BackendKind::AUTO, environment) == std::vector{BackendKind::VULKAN, BackendKind::WINDOW, BackendKind::TERMINAL}));
  CHECK(selectPlatform(BackendKind::AUTO, environment).kind == BackendKind::VULKAN);
  // No display: nothing to show it on.
  BackendEnvironment headless = environment;
  headless.display = false;
  CHECK((backendCandidates(BackendKind::AUTO, headless) == std::vector{BackendKind::TERMINAL}));
  // No hardware device (a CPU rasteriser, a driver on the known-bad list, none): the window as before.
  BackendEnvironment no_device = environment;
  no_device.vulkan_device = false;
  CHECK((backendCandidates(BackendKind::AUTO, no_device) == std::vector{BackendKind::WINDOW, BackendKind::TERMINAL}));
  // A build without it.
  BackendEnvironment not_built = environment;
  not_built.vulkan_built = false;
  CHECK((backendCandidates(BackendKind::AUTO, not_built) == std::vector{BackendKind::WINDOW, BackendKind::TERMINAL}));
}

TEST(backend_a_named_vulkan_is_the_only_candidate_even_without_a_device) {
  BackendEnvironment environment;
  CHECK((backendCandidates(BackendKind::VULKAN, environment) == std::vector{BackendKind::VULKAN}));
  CHECK(selectPlatform(BackendKind::VULKAN, environment).kind == BackendKind::VULKAN);
}

namespace {

// Sets variables for a scope and puts them back.
class ScopedEnv {
 public:
  ScopedEnv(std::initializer_list<std::pair<const char *, const char *>> values) {
    for (const auto & [name, value] : values) {
      const char * old = std::getenv(name);
      saved_.push_back({name, old ? std::optional<std::string>(old) : std::nullopt});
      set(name, value);
    }
  }
  ~ScopedEnv() {
    for (const auto & [name, old] : saved_) set(name.c_str(), old ? old->c_str() : nullptr);
  }

 private:
  static void set(const char * name, const char * value) {
#ifdef _WIN32
    _putenv_s(name, value ? value : "");
#else
    if (value) setenv(name, value, 1);
    else unsetenv(name);
#endif
  }
  std::vector<std::pair<std::string, std::optional<std::string>>> saved_;
};

}  // namespace

TEST(backend_asking_for_vulkan_where_it_cannot_start_is_an_error_that_says_why) {
  // A machine that could open Vulkan must not: no driver is found, and no CPU device is let in.
  ScopedEnv none({{"VK_DRIVER_FILES", "/nonexistent/cellui-no-driver.json"},
                  {"VK_ICD_FILENAMES", "/nonexistent/cellui-no-driver.json"},
                  {"CELLUI_VULKAN_ALLOW_CPU", nullptr}});
  ApplicationOptions options;
  options.ui = BackendKind::VULKAN;
  std::string error;
  auto app = Application::open(std::move(options), &error);
  // Never another backend in its place; the build with no Vulkan or no window host says so.
  CHECK(app == nullptr);
  CHECK(error.find("ulkan") != std::string::npos);
}

TEST(backend_the_environment_probe_leaves_vulkan_alone_while_auto_may_not_pick_it) {
  for (BackendKind kind : {BackendKind::AUTO, BackendKind::VULKAN, BackendKind::TERMINAL, BackendKind::WINDOW}) {
    BackendEnvironment environment = probeBackendEnvironment(kind);
    CHECK(!environment.auto_vulkan);
    // No loader was opened and no device looked at: a named vulkan checks them when it opens.
    CHECK(!environment.vulkan_device);
  }
}
