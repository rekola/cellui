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

The standalone build needs utf8proc (installed, else fetched by CMake); the drawing dependency is fetched by CMake. GTK, Vulkan and SDL3 integrations depend on the platform and installed development packages. To inspect the gallery without a full-screen terminal, use `./build/cellui_gallery --plain`; use `--gtk` if GTK support was built.

### A small application

```cpp
#include <cellui/Application.h>
#include <cellui/Button.h>
#include <memory>
#include <string>

int main(int argc, char **argv) {
  auto app = cellui::Application::open(argc, argv);
  if (!app) return 1;

  int count = 0;
  std::unique_ptr<cellui::Button> button;

  app->command(cellui::Command{"increment"}, "Increase the counter",
               cellui::Shortcut{.terminal = "C-x i", .desktop = "Ctrl+I"}, [&] {
    std::string text = "Count: " + std::to_string(++count);
    if (button) button->setFace(text);
    app->print(text);
  });
  app->command(cellui::Command{"quit"}, "Quit",
               cellui::Shortcut{.terminal = "C-x C-c", .desktop = "Ctrl+Q"}, [&] { app->quit(); });

  if (app->hasScreen()) {
    button = std::make_unique<cellui::Button>(app->screen(), "Count: 0", cellui::Command{"increment"});
    button->resize(1, 24);
    button->move(2, 2);
  }

  return app->run();
}
```

Run `./build/cellui_counter`. Click the button, press `C-x i`, or run `increment` from the command palette (`M-x` or `Ctrl+Shift+P`). All three invoke the same command.

To run it on a line-oriented terminal:

```sh
TERM=dumb ./build/cellui_counter --ui terminal
```

Type `increment` and press Enter to increase the counter and print its new value. Type `help` to list commands or `quit` to exit. No widgets are needed in this mode.

## Documentation

- [Getting started and common concepts](docs/getting-started.md)
- [Backends, terminal capabilities and Vulkan](docs/backends.md)
- [Concurrent scene tree and thread boundaries](docs/scene.md)
- [Adaptive displays and slow links](docs/adaptation.md)
- [Input, events and signals](docs/events.md)
- [Terminal compatibility and xterm setup](docs/terminals.md)

## Applications and examples

The included `cellui_gallery` is a compact way to inspect rendering, controls and styles. Real applications include [synth](https://github.com/rekola/synth), a music application, and [stocks](https://github.com/rekola/stocks), a portfolio application. They demonstrate more complicated interfaces, but are not prerequisites for understanding the toolkit.

MIT licensed. Headers are in `include/cellui/` under `namespace cellui`.
