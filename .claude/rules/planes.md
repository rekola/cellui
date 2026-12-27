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
- Where `DisplayInfo::smooth_scroll`, it animates the shown position, and a widget on a plane of its own draws one row more and
  calls `setScrollOffset()` with the fraction. The plane is then a `BackdropLayer::scroll` layer that the window translates,
  keeping its pictures, proportional text and shadows.
- With reduced motion (a LOW link's too) nothing eases, but a drag still follows the pointer by parts of a cell
  (`setSmooth(smooth, eased)`).
- Every window shifts a scrolled plane's pictures; GTK and Win32 by whole pixels (`shiftByPixels()`), so that pictures side by
  side show no seam.

## Bands and blending

- `Plane::setBand()` puts a translucent strip at a fractional row over a plane, unshifted (a playhead, a cursor row), with an
  optional inside border and `BlendMode`. `Band::lift` raises it above shadows. A display that cannot scroll by parts of a cell
  gets it over the whole cells it reaches, so it is one primitive everywhere.
- `setBlend(mode, alpha)` blends a whole plane the same way; `blendColors()` works on encoded sRGB.

## Growing out of the opener

- Growing out of the opener (`Grow.h`, `ModalDialog::setOrigin()`): a dialog or menu that is a `ModalDialog` grows from a rectangle of screen cells
  (the cell that opened it) to its box in `kGrowDuration` (160 ms) and shrinks back into it when `done()` is called, so a person learns where it
  lives; `showModal()` returns once it is gone, and a closing dialog takes its input and ignores it. With no `setOrigin()` it takes
  `Widget::recentActivation()`, the cell `Application` noted at the pointer's last left press or release (within a second; a dialog
  opened from the keyboard long after just appears; `PopupMenu::setAnchor()` is an origin). `growFrame()` mixes the edges and says
  how far the box is moved so that the point of it named by `growAnchor()` (the middle; a menu holds the edge nearest its anchor) stays at
  the same point of the window. The dialog needs to know none of this: `ModalDialog` takes the planes the dialog made on the screen
  plane (not the scrim, nor those before it) after every `layout()`, moves them together by whole cells and cuts them to the window with
  `Plane::setClipRect()` (an effect of the scene node: the compositor cuts the node and its children to it, so areas, shadows,
  backdrops and hit areas follow), and puts them back before the next layout. `animating()` is true while it grows (a program's loop asks
  for frames by it; `movesItself()` is a dialog's own, a list that scrolls); `reduced_motion` shows and removes it at once. The
  window is whole cells on every display, a window included: a part of a cell would need a clip rectangle and a shift for the whole
  subtree in the compositor and both window renderers, which is not done. `MenuBar` grows a section out of its name the same way (downward,
  the top edge held) with `tick()` and `animating()`, which its owner calls each frame (`UIMenu::tick()`); a move from one open section to
  another does not animate.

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
