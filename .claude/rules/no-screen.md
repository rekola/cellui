---
paths:
  - "include/cellui/{NoScreenBackend,LineBackend,LinePrompt,LineShell,LineSyntax,Completion,Charset,Daemon,PlainConsole,PlainText,StyledText,Terminfo,BackendChoice}.h"
  - "include/cellui/term/Sgr.h"
  - "src/{NoScreenBackend,LineBackend,LinePrompt,LineShell,LineSyntax,Completion,Charset,Daemon,PlainConsole,PlainText,StyledText,Terminfo,BackendChoice}.cpp"
  - "src/term/Sgr.cpp"
  - "tests/{Line*,PlainText,StyledText,Terminfo,Charset,Completion,BackendChoice}Tests.cpp"
  - "tools/dumb/**"
  - "tools/dumb_probe.cpp"
---

# Platforms with no screen: line, headless, daemon

One `Application::open()` serves every platform. On these the root plane is 0 by 0, widgets work as objects with nothing to
lay out on, no frame is asked for, and the program is its commands. `Application::platform()` says which platform and why.

## Selection (`selectPlatform()`, `dumbRule()`)

- An explicit request always wins: `--ui` (or `ApplicationOptions::ui`), then `CELLUI_PLATFORM`. `--daemon` asks for headless.
- `dumbRule()` says the terminal cannot be addressed when TERM is unset, empty or `dumb`, its terminfo entry lacks `cup` or
  says `hc`, or stdin or stdout is not a tty. A missing entry says nothing against the terminal. `Terminfo.h` reads the entry;
  there is no curses.
- Where it says so, `terminal`, and `auto` with no window, mean the plain prompt. `line` is the edited prompt elsewhere, and
  `auto` never picks that one. `TERM=dumb` forces the plain one; it has no name of its own.
- A program started from a desktop launcher has no tty and stays a window.

## Plain line prompt (a dumb terminal, a pipe, Windows)

- stdin stays in cooked mode with no editing of ours, so erase and kill work on any teleprinter. Each line is a
  `BackendEvent::LINE` for `LineShell`, which is pure: a line in, plain text out.
- A line is a command name (any unambiguous prefix, case ignored) and its arguments, which only
  `CommandRegistry::defineWithArgs()` commands take, or a `CommandSource`'s through `accepts_args`. The shell has `help`,
  `quit`, `version` and `info`; a program's own of the same name wins.
- EOF and Ctrl-C end it. The prompt and greeting show only when stdin is a tty (`hasPrompt()`).
- After a command the prompt waits for `kPromptQuiet` with nothing printed, so what the command set going comes before it. A
  command that said nothing says `ok`.
- Output is ASCII whatever the locale: `toAscii()`, then `wrapPlain()` to `outputWidth()` (`COLUMNS`, terminfo, 72), complete
  lines ended by a bare newline.

## Edited line prompt (`LineBackend.h`, POSIX only)

- Raw mode, no alternate screen, no frames, bracketed paste. Keys go through `term::InputParser` and `KeyReader` into a
  `LinePrompt` (pure: keys in, a `Screen` out). A submitted line is the same `LINE` event.
- `PlainConsole` has a `LiveLine` that takes the edit line off the screen around whatever is written, so a message from
  another thread never lands in what is being typed.
- UTF-8 where the locale says so (`environmentIsUtf8()`). Any other set the locale names goes through iconv (`Charset.h`)
  both ways, what it lacks as its nearest or `?`. A locale that names none is ASCII.

## Headless and daemon

- headless has no input channel and nothing on stdout; `print()` writes timestamped lines to stderr. stdin at its end changes
  nothing. SIGTERM, SIGINT and SIGHUP end the program cleanly (`run()` returns 0).
- `--daemon` (`--log-file`, `--pid-file`, `Daemon.h`) forks before anything else exists, so call `open()` first thing. The
  launcher exits 0 once `run()` is about to wait, 1 if startup failed. Not on Windows.
- On Windows Ctrl-C and Ctrl-Break are the signals. The plain prompt's reader thread is compiled there but no cellui test starts
  it.

## Output

- `Application::print()` is how a command says something on every platform (with a screen: the echo line, `message`).
- `printLines()` takes `StyledLine`s of `StyledSpan`s with a `TextRole`. The edited prompt renders SGR (`renderSgr()`, depth
  from `colorDepthFromEnvironment()`); the plain prompt, pipes and headless get plain text, so a program never asks which.
- `flowColumns()` sets cells in columns as `ls` does, `alignColumns()` as a table, `wrapStyled()` in rows of a width;
  `putStyledLine()` and `StatusLine::setMessage(StyledLine)` show one on a screen.
- `Completion.h` (the Tab rule) and `LineSyntax.h` (`analyzeLine()`, a command line read into roles) are shared by the palette,
  the status line and the prompt. `TextField::setHighlighter()` is there and nothing sets it yet.

Tests: ctest `cellui_dumb_platform` (`tools/dumb/run_assertions.py`: pipes, a pty, signals, a daemon) and the unit tests.
