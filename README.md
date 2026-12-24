# cellui

[![Linux x86-64](https://github.com/rekola/cellui/actions/workflows/ci-linux-x86_64.yml/badge.svg)](https://github.com/rekola/cellui/actions/workflows/ci-linux-x86_64.yml)
[![Linux ARM64](https://github.com/rekola/cellui/actions/workflows/ci-linux-arm64.yml/badge.svg)](https://github.com/rekola/cellui/actions/workflows/ci-linux-arm64.yml)
[![Windows x86-64](https://github.com/rekola/cellui/actions/workflows/ci-windows-x86_64.yml/badge.svg)](https://github.com/rekola/cellui/actions/workflows/ci-windows-x86_64.yml)
[![macOS ARM64](https://github.com/rekola/cellui/actions/workflows/ci-macos-arm64.yml/badge.svg)](https://github.com/rekola/cellui/actions/workflows/ci-macos-arm64.yml)

**One user interface, from dumb terminals and line printers to modern Vulkan GUIs.**

cellui is a C++ UI toolkit with cell-based layout, pixel graphics and a concurrent scene tree. Its shared interface model spans text terminals and graphical backends, including GTK, Win32, macOS (partial) and Vulkan.

## Why cellui?

**One interface, many displays.** Shared widgets and commands work across text terminals and graphical windows, with presentation adapted to display capabilities.

**Commands are independent of presentation.** Named application commands can be invoked from a plain command prompt, keyboard shortcuts or graphical menus. With `TERM=dumb`, the command prompt provides an interface even on line-oriented terminals.

**Concurrency is part of the scene model.** Worker threads can submit ordered scene transactions and publish immutable content without directly mutating the compositor's tree. Node handles survive destruction safely, the compositor rejects invalid relationships such as cycles, and readers use immutable snapshots. This is stronger than asking every application to put the right lock around a mutable UI tree. The scene API is thread-safe; ordinary widget methods and signals still belong to the UI thread. See [Concurrent scene tree](docs/scene.md).

**Adapt to the connection, not just the screen.** A terminal backend measures its link; windows can measure delivered frame rates. cellui classifies available update capacity and exposes it to the application, so an application can reduce demanding effects or redraws as conditions deteriorate. See [Adaptive displays](docs/adaptation.md).

**Keep the presentation testable.** A headless test backend accepts input and exposes the resulting frames, including cells, styles and images. Applications can test behaviour without opening a terminal or a window.

**Use richer rendering when available.** Graphical backends can render pixel images, smooth scrolling, proportional text and visual effects. Colours are represented internally in linear Rec.2020, allowing HDR colours on capable backends. See [Backends and rendering](docs/backends.md).

## Build and try it

```sh
cmake -S . -B build
cmake --build build -j
ctest --test-dir build --output-on-failure
./build/cellui_gallery --live
```

Where `ccache` is installed, the standalone build compiles through it (`-DCMAKE_CXX_COMPILER_LAUNCHER=` turns that off).

The standalone build needs utf8proc (installed, else fetched by CMake); the drawing dependency is fetched by CMake. GTK, Vulkan and SDL3 integrations depend on the platform and installed development packages. To inspect the gallery without a full-screen terminal, use `./build/cellui_gallery --plain`; use `--gtk` if GTK support was built.

### A small application

```cpp
#include <cellui/Application.h>
#include <cellui/Button.h>
#include <random>
#include <string>

int main(int argc, char **argv) {
  cellui::Application app(argc, argv);

  std::random_device random;
  cellui::Button button(app.screen(), "Roll");
  button.place(2, 2);

  auto roll = app.command("roll", "Roll a die",
                          {.terminal = "C-x r", .desktop = "Ctrl+R"}, [&] {
    std::string text = "Rolled " + std::to_string(1 + random() % 6);
    button.setFace(text);
    app.print(text);
  });
  button.bind(roll);

  return app.run();
}
```

Run `./build/cellui_die`. Click the button, press `C-x r` (`Ctrl+R` in a window), or run `roll` from the command palette (`M-x` or `Ctrl+Shift+P`). All three invoke the same command. `quit` is built in (`C-x C-c`, `Ctrl+Q`).

The same binary in line mode, on a line-oriented terminal (`TERM=dumb ./build/cellui_die`):

```text
cellui: help lists the commands
> roll
Rolled 3
> help roll
roll - Roll a die
> quit
```

There is no screen there: the button exists and is never seen.

## Documentation

- [Getting started and common concepts](docs/getting-started.md)
- [Backends, terminal capabilities and Vulkan](docs/backends.md)
- [Concurrent scene tree and thread boundaries](docs/scene.md)
- [Adaptive displays and slow links](docs/adaptation.md)
- [Input, events and signals](docs/events.md)
- [Terminal compatibility and xterm setup](docs/terminals.md)

## Applications and examples

[`examples/`](examples/) has the first three [7GUIs](https://eugenkiss.github.io/7guis/) tasks, a counter, a temperature converter and a flight booker, each a short program of its own.

The included `cellui_gallery` is a compact way to inspect rendering, controls and styles. Real applications include [synth](https://github.com/rekola/synth), a music application, and [stocks](https://github.com/rekola/stocks), a portfolio application. They demonstrate more complicated interfaces, but are not prerequisites for understanding the toolkit.

MIT licensed. Headers are in `include/cellui/` under `namespace cellui`.
