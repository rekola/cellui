#pragma once

#include <string>
#include <string_view>
#include <vector>

namespace cellui {

// What the program runs on. One switch names it (`--ui`), by how it shows
// things and not by the window it sits in: the terminal's escape sequences, the
// platform's own 2D window (the GTK one on Linux), the GPU renderer, or no screen at all.
enum class BackendKind {
  AUTO,      // the best the machine can run
  TERMINAL,
  WINDOW,
  VULKAN,    // the GPU renderer (float framebuffer, HDR output where the display has it); only where built
  LINE,      // no screen: a line prompt on stdin and stdout, edited in place (readline-style) where the terminal can be
             // addressed, else plain text (a teleprinter, TERM=dumb, a pipe)
  HEADLESS,  // no screen and no input from the terminal: runs until SIGTERM or SIGINT; messages go to stderr
};

const char * backendName(BackendKind kind);

// "auto", "terminal", "window", "vulkan", "line" or "headless"; false for anything else.
bool parseBackendKind(std::string_view name, BackendKind & kind);

// What the machine offers, known before anything is shown.
struct BackendEnvironment {
  bool window_built = false;  // this build has the platform's 2D window
  bool display = false;       // a display server can be reached
  // What a terminal needs, which the defaults take to be there: they say nothing against a terminal.
  bool stdin_tty = true;
  bool stdout_tty = true;
  bool term_set = true;       // TERM is set and not empty
  std::string term = "xterm"; // its value
  bool term_known = false;    // a terminfo entry for it was read
  bool term_has_cup = true;   // that entry has cursor_address
  bool term_hardcopy = false; // that entry says hardcopy
  // This build has the GPU renderer. Whether the machine has a device for it is found by opening it: looking wakes
  // every GPU, which can take seconds.
  bool vulkan_built = false;
};

BackendEnvironment probeBackendEnvironment();

// Why the terminal cannot be used as a screen, "" when it can: TERM is unset,
// empty or "dumb", its terminfo entry has no cursor addressing or says
// hardcopy, or stdin or stdout is not a tty.
std::string dumbRule(const BackendEnvironment & environment);

// The platform a request names, as the program is to run on it. An explicit
// request stands, except that `terminal` means the terminal there is: where
// dumbRule() says it cannot be addressed (TERM=dumb, a teleprinter, an Emacs
// shell) it is the line prompt. `line` is one prompt with two faces, by the same rule: on a terminal that can be
// addressed (and not on Windows) it has editing, history and completion, elsewhere it is plain text in the
// terminal's cooked mode. `auto` is the GPU renderer, then the 2D window, where
// the build has them and a display is there (a program started from a desktop launcher has no tty and is still a
// window), else the line prompt when dumbRule() says so, else the
// terminal. `rule` says why: "requested", "window and display", the dumbRule()
// or "terminal".
struct PlatformSelection {
  BackendKind kind = BackendKind::AUTO;
  std::string rule;
};
PlatformSelection selectPlatform(BackendKind requested, const BackendEnvironment & environment);

// CELLUI_PLATFORM, the same names as `--ui`; AUTO when unset, empty or not
// understood (a program that reads the variable reports the latter itself).
BackendKind platformFromEnvironment(bool * understood = nullptr);

// The backends to try, best first. A named backend is the only candidate, so
// one that cannot start is an error and not a quiet change of look; `auto`
// lists the GPU renderer and the window when the build has them and a display
// is there, then the terminal; the terminal is the line prompt where dumbRule() says it cannot be
// addressed, whether it was asked for or not. The choice is made once, at start: nothing switches while the
// program runs.
std::vector<BackendKind> backendCandidates(BackendKind requested, const BackendEnvironment & environment);

}  // namespace cellui
