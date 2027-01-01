---
paths:
  - "include/cellui/{Plane,SurfacePlane,CellBuffer,CellBorder,PlaneInfo,Viewport,Scrollbar,ScrollBody,Backdrop,BackdropLayer,BlendMode,Hatch,Scrim,DialogPanel,TextStyle,Theme,DragDrop}.h"
  - "src/Surface*"
  - "src/{CellBuffer,BlendMode,Scrim,ScrollBody,FrameState,PresentationHost}.*"
  - "src/scene/SceneCompositor.*"
  - "tests/{Surface*,PlanePosition,CellBuffer,Viewport,ScrollBody}Tests.cpp"
---

# Planes, scrolling, elevation and glass

## The tree

- A plane keeps its own cells; drawing, moving, raising and hiding work on it, and `refresh()` composes the tree into the frame
  (through the scene: `scene.md`).
- The tree is nested: a plane's position is in its parent's cells and a child is clipped to its parent. So a pop-up, dialog or
  drag ghost is made from a plane as large as what it may reach (`Application::root()`), never from the widget it belongs to.
  What must lie over a widget's planes is a plane of its own made after them.
- `Plane::placeChild()` is `move()` in the parent's cells. A pointer position is in screen cells: turn it into a widget's own
  with `Widget::localCell()` or `screenPosition()`, never `getPosition()`. `TreeView` and `CardView` take their area in the cells
  of the plane they were made on.

## Elevation

- `Plane::setElevation()` adds to the parent's. The tree is drawn lowest first, equal heights in tree order, so a raised plane
  floats over everything lower wherever it sits. `Theme::elevation` has the steps: panel, raised, card, overlay (menus,
  popups), modal.
- `setLift()` raises cells above their plane; it is a cell attribute, so a partial redraw keeps it.
- Every frame reports the raised areas (`FrameInfo::elevations`), for a window's shadows. One in a scrolled plane keeps its
  whole outline with the plane's view beside it (`ElevatedArea::scroll_clip`): cells and edges are drawn only in view, and the
  shadow is cast from the part in view (`visibleOutline()`).
- `setCornerRadius()` (96-dpi pixels, scaled by the window) rounds an area; the cut corners show what lay under
  (`ElevatedArea::corner_bg`).

## Scrolling

- `Viewport.h` holds the offset, `reveal()` margins and the wheel's detached state for every scrolling widget
  (`setUnbounded()`, `dragBy()` for a canvas with no ends).
- `drawScrollbar()` (`Scrollbar.h`) places the thumb between cells: a picture where there are pictures, else the right half of a
  cell in sextants or quadrants (`DisplayInfo::cell_blocks`), and keeps one picture id. A `Table`'s dragged thumb leaves a smooth view between two rows (`jumpTo()`).
- Where `DisplayInfo::smooth_scroll`, it animates the shown position, and a widget on a plane of its own draws one row more and
  calls `setScrollOffset()` with the fraction. The plane is then a `BackdropLayer::scroll` layer that the window translates,
  keeping its pictures, proportional text and shadows.
- **Where the render worker makes the frames (`Plane::glides()`) it moves the view too.** What is committed is a `ScrollGlide`:
  from, to and start, from which the compositor and the widget both work out the position for a time (`Glide`). `PlaneScroll` does
  it for a list, in place of `setScrollOffset()`, `firstShown()` and `indexAt()`: it says which rows to draw (those a movement
  passes, for a view's height ahead) and, given a `Viewport`, which columns, and the widget goes on stepping only for its
  scrollbar and the cells after those. A band that eases has `Band::row_glide`. `Graph` commits its own, which reaches only as
  far as its tiles are drawn. A widget that draws only when something changed draws also when a movement began: nothing it shows
  has moved yet, but the display has to be told.
- **A pointer on such a list is matched by the time of its event** (`FrameFeedback::at()`), with every frame that may have been on
  the screen then. `PlaneScroll::indexAt()` is unset where they name different rows, and nothing may be activated; a press then
  stops the movement (`pressAt()`). `rowsChanged()`, or a key for each row, says that the numbers mean other rows.
  `Graph::nodeAtPoint()` goes the same way.
- With reduced motion (a LOW link's too) nothing eases, but a drag still follows the pointer by parts of a cell
  (`setSmooth(smooth, eased)`).
- A scrolled plane's pictures are placed in the plane's cells (`ScrollContent::cells`), not the screen's. Only a Sixel terminal may
  hide pictures while they scroll.
- Every window shifts a scrolled plane's pictures; GTK and Win32 by whole pixels (`shiftByPixels()`), so that pictures side by
  side show no seam.

## Bands and blending

- `Plane::setBand()` puts a translucent strip at a fractional row over a plane, unshifted (a playhead, a cursor row), with an
  optional inside border and `BlendMode`. `Band::lift` raises it above shadows. A display that cannot scroll by parts of a cell
  gets it over the whole cells it reaches, so it is one primitive everywhere.
- `setBlend(mode, alpha)` blends a whole plane the same way; `blendColors()` works on encoded sRGB.

## Borders and hatching

- `setBorder()` is a border inside any plane's rectangle, `setPanelBorder()` a popup's. A window draws it over what is
  composed, except where a later plane shows content (`ElevatedArea::covers`).
- A display with pictures that draws by whole cells gets the rim cells as `CellBorder`s (`FrameInfo::borders`), which a later
  plane takes away cell by cell. kitty draws them as 1-pixel pictures; Sixel and iTerm2 show none. Alpha is not used.
- A raised plane hides the border of one under it unless it says `setCoversBorders(false)`, as `ScrollBody`'s does.
- `setHatch()` fills the cells nothing was written to with diagonal lines, as ordinary pictures the compositor makes. A
  written cell, spaces included, is left alone.

## Glass and backdrops

- Where `DisplayInfo::frosted_popups` (the windows) menus, popups and dialogs are frosted, with a thin border in place of the
  light and dark edge. A terminal's blur cannot keep text readable, so there they are opaque.
- `setFrosted(tint)` and `setInkOnGlass()` give what is written next a backdrop and no background (`Cell::see_through`). A
  plane over the glass uses `setInkOverGlass()`, and `drawScrollbar(..., glass)` no background. `clearFrosted()` comes before an
  opaque row (the selected one). Each says no where the display does not, and the caller paints its opaque colour.
- `refresh()` sets what is composed below each backdrop aside as a `BackdropLayer` (`FrameInfo::backdrops`, bottom first); the
  blur and dim are the backend's to apply. A layer holds a whole frame of cells, so it is moved, never copied
  (`Backend::presentTaking()`).
- A backdrop hides borders and edges only for the areas whose cells it overlaps (`areaCovered()`); a border is clipped to the
  pieces left uncovered (`areaUncoveredPieces()`), its shadow the same way, while edges are left out whole (`areaEdgeCovered()`).
- A window draws the stack under an elevated area again before the area's cells: text over glass has no background to cover
  what it is drawn on.
