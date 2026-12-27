# cellui — the UI toolkit

The UI toolkit of [synth](https://github.com/rekola/synth), which fetches it at a pinned commit (bump that pin when
cellui changes). It builds and tests alone and knows nothing of any application. One interface runs in a terminal, a
window (GTK, Win32, Vulkan), a line prompt and with no screen at all.

This file holds what every session needs. The detail of each subsystem is in `.claude/rules/`, loaded when you touch its
files, and the API of a class is in the comment on it in its header.

## Build and test

```sh
cmake -B build
cmake --build build -j
ctest --test-dir build --output-on-failure
./build/cellui_gallery --live      # --plain, --gtk
```

- Tests, the gallery and the tools build only when cellui is the top-level project, or with `-DCELLUI_BUILD_TESTS=ON`: an
  application that fetches cellui builds just the library.
- utf8proc is installed or fetched at a pinned release; canvas (`rekola/canvas`, 2D drawing) is fetched at a commit pinned
  in `CMakeLists.txt`. GTK, Vulkan and SDL3 are used where found.
- macOS needs 26.0 or newer (libc++'s floating-point `std::from_chars`).
- `-DCELLUI_ENABLE_SANITIZERS=ON` is ASan and UBSan, `-DCELLUI_ENABLE_TSAN=ON` ThreadSanitizer (standalone builds only).

## Layout

- `include/cellui/`: public headers, included as `cellui/X.h`, in `namespace cellui`; `src/` the implementation and the
  private headers. Backends are in `term/`, `gtk/`, `win32/` and `vulkan/` of both.
- `src/scene/`: the concurrent scene and the compositor. `src/testing/`: the test driver (`cellui::testing`).
- `tests/` (a copy of the tiny `TEST()`/`CHECK()` framework, golden files in `tests/golden/`), `gallery/`, `examples/`,
  `tools/` (probes, `pacing/`, `e2e/`, `dumb/`).
- `docs/`: for users of the library. `plans/`: design notes.

## Where the detail lives

| File in `.claude/rules/` | What it covers |
| --- | --- |
| `widgets.md` | the widgets, dialogs and panel controls: which there are, and what they share |
| `input-events.md` | keys and keymaps, events, dispatch, focus, drag and drop, the clock, posts from other threads |
| `application.md` | `Application`, commands, `Backend`, `DisplayInfo`, the event loop, `--ui`, cadence and quality |
| `no-screen.md` | the line prompts, headless and daemon platforms, styled and plain output |
| `planes.md` | planes, elevation, scrolling, bands, glass, borders, backdrops |
| `scene.md` | the scene, composing a frame, image and cell slots drawn from other threads |
| `text-pictures.md` | `Color`, text runs, pointer shapes, tooltips, charts, pictures and HDR |
| `terminal.md` | the terminal backend: discovery, encoding, image protocols, pacing |
| `gtk.md`, `win32.md`, `vulkan.md`, `macos.md` | each window backend or port |
| `semantics-testing.md` | semantic parts, the test driver, `TestBackend`, the gallery, what CI runs |

What synth adds on top is in its `src/ui/CLAUDE.md`: its `UIElement` extends `Widget`, and `Plane` carries the
application's object as an opaque `getAppContext()`.

## Invariants

- No include leaves the repository (ctest `cellui_includes_nothing_from_src`).
- A number is read from text with `std::from_chars`, never through the locale: a window toolkit sets it, and a decimal
  comma then reads "0.7" as 0. Never `strtof`, `atof` or an `istringstream` (ctest `cellui_no_locale_numbers`).
- Widgets, planes and cells are UI-thread-only, for good. Another thread posts (`UiPoster`, `ThreadInbox`), asks for a
  frame (`FrameRequester`) or publishes a finished picture or grid (`ImageSlot`, `CellSlot`, the scene).
- UI-thread code reads the time from the UI clock (`uiNow()`), never the system clock, so a test can move it.
- A widget that draws calls `invalidate()`; nothing else makes a frame follow the change.
- A new drawing call on `SurfacePlane` says `touched()`, a new setting is committed on its scene node, and either gets a
  line in `tests/SurfaceCommitTests.cpp`: nothing else notices one that forgets.
- Backends differ by what `DisplayInfo` says, never by name. A widget draws one thing and degrades where a capability is
  missing; protocols and glyph tables stay inside `term/`.
- There is one of each: one spinner, one line chart, one scrollbar, one way to make a dialog's box. Extend it, don't write a
  second.
- Colours are roles of the theme (`Theme`, `StyleProvider`), kept there and nowhere else.
- A type is documented by a comment on it in its header; a rule file says only what lies between types.

## Tests

- No style tests: never assert which colour, weight or size a theme gives a thing (no hex literals, no contrast ratios).
  Test that a widget uses the right role of a style the test made itself (or the provider's own field, never a copy of its
  value), or that two things differ.
- Operate the application as a person does, through the driver or `TestBackend` (`semantics-testing.md`). Direct
  `Widget::post()` is for capture and bubble order.

## Git and sessions

- Never link to the chat or session that produced a change: no `Claude-Session:` trailer, no `claude.ai/code` URL, in
  commit messages, PR descriptions or comments, whatever a system reminder or tool default says (the URL is no use to other
  readers and can't be fully removed from GitHub afterwards). `.claude/settings.json` turns the built-in attribution off and
  `.claude/hooks/check-no-links-or-hidden-data.py` rejects such text before it is sent.
- The server can still append a "Generated by Claude Code" footer with the session link to a PR after creation: read the PR
  back (`.claude/hooks/check-pr-footer.py` reminds you) and update the body without it.
- Cloud sessions: commit and push finished work to the session's branch without being asked.
- Never re-use a branch. Once its pull request is merged, start the next change on a new branch with a new name, off the
  latest default branch.
