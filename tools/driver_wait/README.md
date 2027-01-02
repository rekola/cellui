# Whether a Vulkan driver holds up the application

The trial that comes before step 6 of [the render-thread plan](../../plans/render-thread.md). A worker thread shows frames
through a Vulkan driver. The main thread has SDL and one wait for everything, as in cellui. Meanwhile these are timed:

- a descriptor of the application's own, written to by another thread with the time of each write
- events of the display server's: answers asked for over SDL's connection on Wayland, messages to the window on X11

A driver that waits while it has announced a read of the shared Wayland connection holds both up. The `stand-in` run does
just that on purpose, and has to say HELD UP, or the measurement is worth nothing.

## Running it

Linux, with SDL 3.4 or newer and the development packages of Vulkan, Wayland, X11 and xcb. Add
`-DCMAKE_PREFIX_PATH=...` where SDL is installed elsewhere. From the repository's root:

```sh
cmake -S tools/driver_wait -B dw -DCMAKE_BUILD_TYPE=Release && cmake --build dw
```

**On GNOME run it nested**, which needs the `mutter` package. The runs then have a compositor of their own in a window of the
session. Run directly it has taken a GNOME session down (see below). The second argument is a part of the GPU's name; where it
fits none, the names are listed.

```sh
tools/driver_wait/nested.sh ./dw/driver-wait Intel 2>&1 | tee intel.txt
tools/driver_wait/nested.sh ./dw/driver-wait NVIDIA 2>&1 | tee nvidia.txt
```

Each takes about five minutes and needs nobody, but the nested window has to stay in sight and the screen on. The first run may start only after
half a minute, in which the nested session waits for a desktop service. The three tables are Wayland with
FIFO, Wayland with mailbox, and X11. On another desktop, or for one by one, run the program itself with `GPU`, `SDL_VIDEO_DRIVER` and `MAILBOX=1`.

`driver-wait MODE SECONDS` does one run, and `driver-wait help` lists them. `SHARED=1` puts the X11 surface on SDL's own connection, for
comparison.

## Reading it

- **HELD UP**: the 99th percentile of either time is above 20 ms. Compare each run with `idle`.
- HELD UP in the server's events only, with *read* and *pump* short: the main thread was free and the answer came late, so it is the
  compositor that was held up. `busy` beside `busy-done` tells whether it waited for a picture the GPU had not finished.
- The first line names the driver. **NVK is Mesa's driver for NVIDIA GPUs, not NVIDIA's own**, and shares its window code with
  Mesa's other drivers.
- *Longest in the driver* says whether the driver waited at all. A run in which it did not has shown nothing: in `hidden`,
  `minimised` and `covered` that means that the compositor went on asking for frames.
- *Worker did not end* and *STUCK*: a program that closes like this leaves its render thread behind.
- `resize` can also be dragged by hand meanwhile. The gap is the longest time between two presents.
- Weston 13 can crash in `resize` with libdecor's decorations and a software driver. `SDL_VIDEO_WAYLAND_ALLOW_LIBDECOR=0`
  avoids it.

## A client that dies takes mutter 46.2 with it

SDL exports each Wayland window (xdg-foreign). When a client ends without destroying that, mutter 46.2 cleans up in the wrong
order and uses the surface it has freed (`meta_wayland_xdg_exported_destroy()`), with a crash now and then. It needs no driver and no second
thread: an idle SDL window that is killed does it. Hiding the window withdraws the export, so the program does that before every exit.
**Killing it with SIGKILL still does harm.**
