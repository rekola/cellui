# Terminals

The terminal backend works in any terminal with xterm-style escape sequences.
Terminals with the Kitty keyboard protocol (kitty, foot, WezTerm, Ghostty)
report key releases; the others do not. Terminals with Kitty graphics or Sixels
show pictures, and the rest get glyph versions of them.

Known to work are kitty, xterm, GNOME Terminal and foot; the rest are untested
here. On the untested terminals, the feature availability comes from testing another program
(nanoclj) in these terminals.

| Terminal | Status | Graphics | Mouse | Notes |
| - | - | - | - | - |
| kitty | Works | OK | OK | True color images |
| foot | Works | OK | OK | Wayland only, Sixel images only |
| xterm | Works | True color where built with it and `directColor` is on (found by asking the terminal); else the 256-color palette | OK | Sixel support must be enabled in `.Xresources` (see [xterm setup](#xterm-setup)), and images have maximum size 1000x1000 |
| GNOME Terminal | Works | None | OK | Sixel support is not enabled by default |
| wezterm | Untested | OK | OK | Buggy (as of 20230712) |
| mlterm | Untested | OK | ? | |
| Konsole | Untested | OK | ? | True color images, but on HiDPI system images are upscaled |
| contour | Untested | Inline image layout doesn't work | ? | |
| Black Box | Untested | Inline image layout doesn't work | ? | On HiDPI system the images are upscaled, and the terminal and the flatpak system use too much CPU time when idling. |
| Alacritty | Untested | None | ? | |
| mintty | Untested | ? | ? | Not tested yet. |

## Large text

Headings of the first level are drawn twice as large in a terminal with kitty's text sizing protocol. It is asked for
at start-up; `CELLUI_TEXT_SIZING=0` turns it off. Levels 2 and 3 stay at the normal size, told apart by style: a
terminal rounds a font's size and advance to whole pixels, so text at 1.5 or 1.2 times its size is unevenly spaced.

| Terminal | Large text |
| - | - |
| kitty 0.45 | Works: detection, drawing, and text over and around a heading |
| kitty 0.40 to 0.44 | Expected to work; untested |
| foot | No: it has the protocol's widths but not its scales |
| others, and under tmux | Normal size |

A heading that a menu or the edge of the screen covers in part is blank where it is not covered: released kitty cannot
draw part of a block.

## Terminal multiplexers

Terminal multiplexers such as `screen` and `tmux` are not tested yet, but it is expected that Sixel images would work under new versions of `tmux`. However, this raises the question of how feature discovery should be handled under a terminal multiplexer. If `tmux` is initially started in a terminal without Sixel image support, but then it is attached to another that has the support, how does cellui and the apps know it is time to do feature rediscovery?

## xterm setup

xterm's defaults are poor for cellui: 16 colors, no Sixels, a small image
limit, a tiny bitmap font. Put this in `~/.Xresources`:

```
XTerm*termName: xterm-256color
XTerm*decTerminalID: vt340
XTerm*numColorRegisters: 256
XTerm*maxGraphicSize: 2048x2048
XTerm*renderFont: true
XTerm*faceName: monospace
XTerm*faceSize: 12
```

- `termName` sets `TERM`; xterm's default `xterm` has only 8/16 colors, which
  is why the UI looked 16-color everywhere but the Sixel images.
- `decTerminalID: vt340` makes xterm identify as Sixel-capable, and
  `numColorRegisters` sets the image palette size.
- `maxGraphicSize` raises the Sixel image size limit (default 1000x1000).
- `renderFont` with `faceName` selects an antialiased Xft font through
  fontconfig. `monospace` is fontconfig's alias for the system's default
  monospace font, so it is the same on every machine; name a font such as
  `DejaVu Sans Mono` to pick one. `faceSize` is in points.

xterm shows 24-bit color only when it is built with direct-color support and
`XTerm*directColor: true` (the default in some builds). The UI asks the
terminal at start-up by setting a color and reading it back; where xterm
reports it kept, the UI uses true color, otherwise it is limited to the
256-color palette. In that case xterm snaps the colors of text to its palette
while Sixel pictures keep their own, so a picture's flat background can differ
slightly in shade from the cells beside it.

Reload with `xrdb -merge ~/.Xresources` and start a new xterm; running ones
keep their old settings. If `TERM` is still `xterm` inside it, check with
`echo $TERM`; a shell profile that exports `TERM` overrides the resource.
