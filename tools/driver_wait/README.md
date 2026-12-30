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

A run opens windows for about two minutes and needs nobody. Leave the machine alone while it goes on, on a workspace of its
own, with other work saved. `GPU` picks one by a part of its name, and where it fits none the names are listed.

```sh
GPU=Intel SDL_VIDEO_DRIVER=wayland ./dw/driver-wait
GPU=Intel SDL_VIDEO_DRIVER=wayland MAILBOX=1 ./dw/driver-wait
GPU=Intel SDL_VIDEO_DRIVER=x11 ./dw/driver-wait
GPU=NVIDIA SDL_VIDEO_DRIVER=wayland ./dw/driver-wait
GPU=NVIDIA SDL_VIDEO_DRIVER=wayland MAILBOX=1 ./dw/driver-wait
GPU=NVIDIA SDL_VIDEO_DRIVER=x11 ./dw/driver-wait
```

`driver-wait MODE SECONDS` does one run, and `driver-wait help` lists them. `SHARED=1` puts the X11 surface on SDL's own connection, for
comparison.

## Reading it

- **HELD UP**: the 99th percentile of either time is above 20 ms. Compare each run with `idle`.
- *Longest in the driver* says whether the driver waited at all. A run in which it did not has shown nothing: in `hidden`,
  `minimised` and `covered` that means that the compositor went on asking for frames.
- *Worker did not end* and *STUCK*: a program that closes like this leaves its render thread behind.
- `resize` can also be dragged by hand meanwhile. The gap is the longest time between two presents.
- Weston 13 can crash in `resize` with libdecor's decorations and a software driver. `SDL_VIDEO_WAYLAND_ALLOW_LIBDECOR=0`
  avoids it.
