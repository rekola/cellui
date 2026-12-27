---
paths:
  - ".github/workflows/ci-macos-arm64.yml"
  - "CMakeLists.txt"
  - "src/{CanvasRasterizer,NativeContext,Charset}.*"
---

# macOS

- Built natively in CI (`macos-26`, Apple clang, Homebrew's utf8proc, canvas on Quartz 2D), and ctest runs there. 26.0 is the
  oldest supported: libc++ has the floating-point `std::from_chars` from there.
- There is no Cocoa window: only the terminal backend, the no-screen platforms and `TestBackend`.
- iconv is a library of its own there. The checks tied to Cairo's pixels or to fontconfig in `CanvasRasterizerTests` and
  `DeflateTests` are `#ifdef`'d out.
- `cellui_ptyscreen` needs `pyte`, which the job installs in a venv; `CELLUI_REQUIRE_PYTE` makes a missing one a failure.
- Not run: kitty or Sixel pictures in a real terminal, and a utf8proc fetched rather than installed.
