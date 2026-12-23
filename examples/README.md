# Examples

The first two tasks of [7GUIs](https://eugenkiss.github.io/7guis/). Build cellui on its own, then run
`./build/examples/cellui_counter` or `./build/examples/cellui_temperature`. `C-x C-c` (`Ctrl+Q` in a window) quits.

- `counter.cpp`: a `Label` and a `Button`. Click the button, or press Tab to it and then Space or Enter.
- `temperature.cpp`: two `NumberInput`s. Click one or Tab to it and type; the other follows while what you typed is a
  number.

Both need a screen: in line mode (`--ui dumb`) they have nothing to show.
