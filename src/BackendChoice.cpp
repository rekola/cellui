#include <cellui/BackendChoice.h>

#include <cellui/Terminfo.h>
#ifdef CELLUI_HAS_VULKAN
#include <cellui/vulkan/Context.h>
#endif

#include <cstdlib>
#ifdef _WIN32
#include <io.h>
#else
#include <unistd.h>
#endif

namespace cellui {

const char * backendName(BackendKind kind) {
  switch (kind) {
    case BackendKind::AUTO: return "auto";
    case BackendKind::TERMINAL: return "terminal";
    case BackendKind::WINDOW: return "window";
    case BackendKind::VULKAN: return "vulkan";
    case BackendKind::DUMB: return "dumb";
    case BackendKind::LINE: return "line";
    case BackendKind::HEADLESS: return "headless";
  }
  return "";
}

bool parseBackendKind(std::string_view name, BackendKind & kind) {
  for (BackendKind k : {BackendKind::AUTO, BackendKind::TERMINAL, BackendKind::WINDOW, BackendKind::VULKAN, BackendKind::DUMB, BackendKind::LINE, BackendKind::HEADLESS}) {
    if (name == backendName(k)) {
      kind = k;
      return true;
    }
  }
  return false;
}

// Whether `auto` may pick the Vulkan renderer: off until it is good enough to be the default.
[[maybe_unused]] constexpr bool kAutoVulkan = false;

BackendEnvironment probeBackendEnvironment(BackendKind requested) {
  BackendEnvironment environment;
#ifdef CELLUI_HAS_VULKAN
  environment.vulkan_built = true;
  environment.auto_vulkan = kAutoVulkan;
  // The loader and the devices are looked at only where `auto` may pick the GPU renderer. A named `vulkan` checks
  // them when it opens, once.
  if (kAutoVulkan && requested == BackendKind::AUTO) {
    vulkan::Capabilities caps = vulkan::query();
    // The best usable device that is not a CPU rasteriser, and not one of a driver known to misbehave.
    environment.vulkan_device = caps.best(false) != nullptr && !vulkan::knownBadDriver(*caps.best(false));
  }
#else
  (void)requested;
#endif
#if defined(CELLUI_HAS_GTK) || defined(CELLUI_HAS_WIN32)
  environment.window_built = true;
#endif
#if defined(_WIN32)
  environment.display = true;
#else
  auto set = [](const char * name) {
    const char * value = std::getenv(name);
    return value && *value;
  };
  environment.display = set("WAYLAND_DISPLAY") || set("DISPLAY");
#endif
#ifdef _WIN32
  environment.stdin_tty = _isatty(0) != 0;
  environment.stdout_tty = _isatty(1) != 0;
#else
  environment.stdin_tty = isatty(0) != 0;
  environment.stdout_tty = isatty(1) != 0;
#endif
  const char * term = std::getenv("TERM");
  environment.term_set = term && *term;
  environment.term = term ? term : "";
  if (environment.term_set && environment.term != "dumb") {
    TerminfoEntry entry = lookupTerminfo(environment.term);
    environment.term_known = entry.found;
    environment.term_has_cup = entry.has_cup;
    environment.term_hardcopy = entry.hardcopy;
  }
  return environment;
}

std::string dumbRule(const BackendEnvironment & environment) {
  if (!environment.term_set) return "TERM is unset or empty";
  if (environment.term == "dumb") return "TERM is dumb";
  if (environment.term_known && !environment.term_has_cup) return "terminfo for TERM has no cursor addressing (cup)";
  if (environment.term_known && environment.term_hardcopy) return "terminfo for TERM is hardcopy (hc)";
  if (!environment.stdin_tty) return "stdin is not a tty";
  if (!environment.stdout_tty) return "stdout is not a tty";
  return "";
}

PlatformSelection selectPlatform(BackendKind requested, const BackendEnvironment & environment) {
  // The terminal is whatever terminal there is: where it cannot be addressed, it is the line prompt.
  if (requested == BackendKind::TERMINAL) {
    if (std::string rule = dumbRule(environment); !rule.empty()) return {BackendKind::DUMB, "the terminal cannot be addressed (" + rule + "), so a line prompt"};
    return {BackendKind::TERMINAL, "requested"};
  }
  if (requested == BackendKind::LINE) {
    if (std::string rule = dumbRule(environment); !rule.empty()) return {BackendKind::DUMB, "the terminal cannot be addressed (" + rule + "), so the plain line prompt"};
    return {BackendKind::LINE, "requested"};
  }
  if (requested != BackendKind::AUTO) return {requested, "requested"};
  if (environment.auto_vulkan && environment.vulkan_built && environment.vulkan_device && environment.display) {
    return {BackendKind::VULKAN, "a display and a hardware Vulkan device are there"};
  }
  if (environment.window_built && environment.display) return {BackendKind::WINDOW, "window built and a display is there"};
  if (std::string rule = dumbRule(environment); !rule.empty()) return {BackendKind::DUMB, rule};
  return {BackendKind::TERMINAL, "a terminal that can be addressed"};
}

BackendKind platformFromEnvironment(bool * understood) {
  if (understood) *understood = true;
  const char * value = std::getenv("CELLUI_PLATFORM");
  if (!value || !*value) return BackendKind::AUTO;
  BackendKind kind = BackendKind::AUTO;
  if (parseBackendKind(value, kind)) return kind;
  if (understood) *understood = false;
  return BackendKind::AUTO;
}

std::vector<BackendKind> backendCandidates(BackendKind requested, const BackendEnvironment & environment) {
  if (requested == BackendKind::TERMINAL) return {dumbRule(environment).empty() ? BackendKind::TERMINAL : BackendKind::DUMB};
  if (requested == BackendKind::LINE) return {dumbRule(environment).empty() ? BackendKind::LINE : BackendKind::DUMB};
  if (requested != BackendKind::AUTO) return {requested};
  std::vector<BackendKind> candidates;
  if (environment.auto_vulkan && environment.vulkan_built && environment.vulkan_device && environment.display) candidates.push_back(BackendKind::VULKAN);
  if (environment.window_built && environment.display) candidates.push_back(BackendKind::WINDOW);
  // Where the terminal cannot be addressed there is nothing to fall back to but the line prompt.
  candidates.push_back(dumbRule(environment).empty() ? BackendKind::TERMINAL : BackendKind::DUMB);
  return candidates;
}

}  // namespace cellui
