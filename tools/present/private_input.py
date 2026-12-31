"""Private Mutter lifecycle smoke test. Launched only by private-input.sh."""
import os
from pathlib import Path
import re
import subprocess
import time

NAME = "org.gnome.Mutter.RemoteDesktop"
ROOT = "/org/gnome/Mutter/RemoteDesktop"
DISPLAY = "b1-private"


def require_private():
    if (os.getenv("XDG_RUNTIME_DIR") != "/run/b1" or not os.getenv("DBUS_SESSION_BUS_ADDRESS")
            or any(os.getenv(k) for k in ("DISPLAY", "WAYLAND_DISPLAY", "WAYLAND_SOCKET"))
            or any(Path(p).exists() for p in ("/dev/input", "/dev/uinput", "/run/user"))):
        raise RuntimeError("Refusing non-private environment")


def bind_owner(bus, compositor):
    # Pin all calls to the unique owner we started. Never auto-activate a
    # service or follow a replaced well-known name.
    from gi.repository import Gio, GLib

    def call(owner, path, interface, method, args=None):
        return bus.call_sync(owner, path, interface, method, args, None,
                             Gio.DBusCallFlags.NO_AUTO_START, 3000, None).unpack()

    def daemon(method, value):
        return call("org.freedesktop.DBus", "/org/freedesktop/DBus",
                    "org.freedesktop.DBus", method, GLib.Variant("(s)", (value,)))[0]

    limit = time.monotonic() + 15
    while not (Path("/run/b1", DISPLAY).is_socket() and daemon("NameHasOwner", NAME)):
        if compositor.poll() is not None or time.monotonic() > limit:
            raise RuntimeError("Private Mutter or its virtual input service unavailable")
        time.sleep(.05)
    owner = daemon("GetNameOwner", NAME)
    if compositor.poll() is not None or daemon("GetConnectionUnixProcessID", owner) != compositor.pid:
        raise RuntimeError("Refusing unexpected compositor owner")
    path, = call(owner, ROOT, NAME, "CreateSession")

    def send(method, signature=None, *args):
        params = GLib.Variant(signature, args) if signature else None
        call(owner, path, NAME + ".Session", method, params)

    return send


def exercise(client, log, send):
    def wait_for(marker):
        deadline = time.monotonic() + 8
        while True:
            line = log.readline()
            if line and marker in line:
                return
            if client.poll() is not None or time.monotonic() > deadline:
                raise RuntimeError(f"Trial did not report {marker!r}")
            if not line:
                time.sleep(.01)

    try:
        wait_for("frame=1 ")
        if send:
            # One private 1280x720 monitor, one 900x576 client. Move from
            # the top left into the content and then out to force focus loss.
            send("NotifyPointerMotionRelative", "(dd)", -2000., -2000.)
            send("NotifyPointerMotionRelative", "(dd)", 640., 360.)
            wait_for("focus 1")
            send("NotifyKeyboardKeycode", "(ub)", 30, True)
            send("NotifyKeyboardKeycode", "(ub)", 30, False)
            wait_for(" 768 4")
            wait_for(" 769 4")
            send("NotifyPointerMotionRelative", "(dd)", 2000., 2000.)
            wait_for("focus 0")
    finally:
        client.stdin.close()
        if client.wait(timeout=10) != 0:
            raise RuntimeError("Trial failed during shutdown")
    tail = log.read()
    if "input driver disconnected" not in tail or "frames=" not in tail:
        raise RuntimeError("Missing cooperative shutdown record")


def withdrawal(protocol):
    # Match the trial's own surface, not a cursor or a decoration subsurface.
    role = re.search(r"(xdg_surface[@#]\d+)\.get_toplevel\(new id (xdg_toplevel[@#]\d+)", protocol)
    if not role or "window withdrawal failed" in protocol:
        raise RuntimeError("Missing or failed toplevel")
    xdg, top = role.groups()
    surface = re.search(r"get_xdg_surface\(new id " + xdg + r", (wl_surface[@#]\d+)", protocol)
    if not surface:
        raise RuntimeError("No matching Wayland surface")
    window = surface[1]
    frame = protocol.rfind(window + ".attach(wl_buffer")
    detach = protocol.rfind(window + ".attach(nil")
    destroy = protocol.rfind(window + ".destroy()")
    if not (0 <= frame < detach < protocol.rfind(top + ".destroy()")
            < protocol.rfind(xdg + ".destroy()") < destroy):
        raise RuntimeError("Missing or out-of-order window teardown")
    exports = re.findall(r"new id (zxdg_exported_v[12][@#]\d+), " + window + r"\)", protocol)
    for handle in exports:
        if not (0 <= protocol.rfind(handle + ".destroy()") < destroy):
            raise RuntimeError("Export still live at surface destruction")
    return len(exports)


def main():
    require_private()
    from gi.repository import Gio
    bus = Gio.bus_get_sync(Gio.BusType.SESSION, None)
    compositor = subprocess.Popen(["mutter", "--headless", "--wayland", "--no-x11",
                                   "--virtual-monitor=1280x720", "--wayland-display="+DISPLAY])
    try:
        send = bind_owner(bus, compositor)
        send("Start")
        try:
            for mode in ("cancel", "baseline", "active"):
                env = dict(os.environ, SDL_VIDEO_DRIVER="wayland", WAYLAND_DISPLAY=DISPLAY,
                           INPUT_GUARD="1", TRACE="1", WAYLAND_DEBUG="client")
                if mode != "active":
                    env["BASELINE"] = "1"
                with open("events", "w") as out, open("events") as log, open("protocol", "w") as trace:
                    child = subprocess.Popen(["/trial", "1"], env=env, stdin=subprocess.PIPE,
                                             stdout=out, stderr=trace)
                    exercise(child, log, None if mode == "cancel" else send)
                protocol = Path("protocol").read_text(errors="replace")
                exports = withdrawal(protocol)
                # A round trip after client exit also checks for compositor death.
                send("NotifyPointerMotionRelative", "(dd)", -1., -1.)
                print(mode, "cooperative exit, private compositor responsive, exports withdrawn", exports, flush=True)
                if not exports:
                    print("No exported surface observed. Export cleanup remains untested.")
        finally:
            send("Stop")
    finally:
        if compositor.poll() is None:
            compositor.terminate()
        compositor.wait(timeout=10)


if __name__ == "__main__":
    main()
