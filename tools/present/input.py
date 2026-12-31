"""Ordered input on a dedicated test seat. Needs python-evdev and /dev/uinput."""
import os
from pathlib import Path
import re
import subprocess
import sys
import tempfile
import time


def compare(expected, lines):
    got = [tuple(map(int, line.split()[1:])) for line in lines if line.startswith("input ")]
    got = [row for row in got if expected[0][0] <= row[0] <= expected[-1][0]+1_000_000_000]
    if [x[1:] for x in got] != [x[1:] for x in expected]:
        raise ValueError(f"event count/order mismatch ({len(got)}/{len(expected)})")
    latency = sorted((a[0]-b[0])/1e6 for a, b in zip(got, expected))
    if latency[0] < 0:
        raise ValueError("input timestamp precedes injection")
    return latency[(len(latency)*99-1)//100]


WAYLAND_HOLD = "Wayland input trial suspended after a GNOME session loss. Do not retry."


def run(path, cmd, env, save=False):
    if len(cmd) != 2 or cmd[1] != "5" or env.get("SDL_VIDEO_DRIVER") != "x11":
        raise RuntimeError(WAYLAND_HOLD)
    # SDL's X11 driver alone does not distinguish native X11 from Xwayland.
    if env.get("XDG_SESSION_TYPE") != "x11" or env.get("WAYLAND_DISPLAY") or env.get("WAYLAND_SOCKET"):
        raise RuntimeError("Input requires a dedicated native X11 session. " + WAYLAND_HOLD)
    from evdev import UInput, ecodes as e

    expected = []
    # Separate devices let the seat classify the keyboard and pointer independently.
    with UInput({e.EV_KEY: list(range(e.KEY_ESC, e.KEY_SPACE+1))}, name="trial keyboard") as keys, \
         UInput({e.EV_KEY: [e.BTN_LEFT], e.EV_REL: [e.REL_X, e.REL_Y]}, name="trial pointer") as mouse, \
         path.open("w") as log, path.open() as watch, \
         subprocess.Popen(cmd, stdin=subprocess.PIPE, stdout=log, start_new_session=True,
                          env=dict(env, INPUT_GUARD="1")) as proc:
        try:
            print("Focus the trial and centre the pointer within five seconds. Then leave it alone.", flush=True)
            time.sleep(5)
            focused = False
            for i in range(200):
                key = e.KEY_A if i % 2 else e.KEY_B
                for device, kind, code, value, event in [
                        (keys, e.EV_KEY, key, 1, 768), (keys, e.EV_KEY, key, 0, 769),
                        (mouse, e.EV_KEY, e.BTN_LEFT, 1, 1025), (mouse, e.EV_KEY, e.BTN_LEFT, 0, 1026),
                        (mouse, e.EV_REL, e.REL_X, 5 if i % 2 else -5, 1024)]:
                    for line in watch:
                        if line.startswith("focus "):
                            focused = line.strip() == "focus 1"
                            if expected and not focused:
                                raise RuntimeError("trial lost focus during input")
                    if not focused or proc.poll() is not None:
                        raise RuntimeError("trial needs both keyboard and mouse focus")
                    expected.append((time.monotonic_ns(), event, (4 if i % 2 else 5) if event < 1000 else 0))
                    device.write(kind, code, value)
                    device.syn()
                    time.sleep(.04)
            if proc.wait(timeout=420):
                raise RuntimeError("trial failed")
        finally:
            # Even a failed focus check must allow SDL to withdraw the window.
            # Closing the parent's pipe also handles unexpected parent exit.
            proc.stdin.close()
    lines = path.read_text().splitlines()
    # Keep expected timestamps available for independent replay.
    if save:
        path.with_suffix(".sent").write_text("".join(f"{t} {event} {key}\n" for t, event, key in expected))
    return compare(expected, lines)


def callbacks(lines):
    # Older Wayland versions use @ instead of # and omit queue names.
    # Work on a single-window trace. Exclude decoration surfaces and syncs.
    request = re.compile(r"wl_surface[@#](\d+)\.frame\(new id wl_callback[@#](\d+)")
    done = re.compile(r"wl_callback[@#](\d+)\.done\(")
    damage = re.compile(r"wl_surface[@#](\d+)\.damage_buffer\(")
    surfaces, pending, completed = {}, {}, {}
    for line in lines:
        if match := damage.search(line):
            surface = match[1]
            surfaces[surface] = surfaces.get(surface, 0) + 1
        elif match := request.search(line):
            pending[match[2]] = match[1]
        elif match := done.search(line):
            surface = pending.pop(match[1], None)
            if surface:
                completed[surface] = completed.get(surface, 0) + 1
    if not surfaces:
        raise ValueError("No Wayland damage trace. Inspect callbacks.log")
    return completed.get(max(surfaces, key=surfaces.get), 0)


def pair(binary):
    folder = Path(tempfile.mkdtemp(prefix="input-", dir="."))
    print(folder, flush=True)
    env = dict(os.environ, SDL_VIDEO_DRIVER="wayland")
    for key in ("BASELINE", "SMOKE", "SLOW", "SECONDS_LIMIT", "WAYLAND_DEBUG", "TRACE", "QUARTER"):
        env.pop(key, None)
    with (folder/"comparison.txt").open("w") as report:
        def log(message):
            print(message, flush=True)
            print(message, file=report, flush=True)

        timings = []
        for label in ("baseline", "active"):
            input(f"{label}: press Enter on the dedicated test seat to start ")
            path = folder/(label+".log")
            config = dict(env, BASELINE="1") if label == "baseline" else env
            p99 = run(path, [binary, "1"], config, save=True)
            lines = path.read_text().splitlines()
            windows = [dict(x.split("=") for x in line.split()) for line in lines if line.startswith("frames=")]
            if len(windows) != (1 if label == "baseline" else 100) or any(int(w["frames"]) < 1 for w in windows):
                raise ValueError(f"{label} incomplete window sequence")
            first = windows[0]
            log(f"{label} {lines[0]}, 1000 in order, p99 {p99:.4f} ms, windows {len(windows)}, "
                f"first frames {first['frames']}, ticks {first['ticks']}, "
                f"max close {max(float(w['close_ms']) for w in windows):.2f} ms")
            timings.append(p99)
        delta = timings[1]-timings[0]
        log(f"p99 increase {delta:+.4f} ms (limit 2 ms)")
        if delta > 2:
            raise ValueError("input latency limit exceeded")
        log("Input checks only. Verify first frame, ordering and borders on the capture.")
        log("Keep the last window visible for a separate ten-second callback trace.")
        trace = folder/"callbacks.log"
        with trace.open("w") as err:
            result = subprocess.run([binary, "1"], stderr=err, stdout=subprocess.PIPE,
                                    env=dict(env, SMOKE="1", SECONDS_LIMIT="10", WAYLAND_DEBUG="client"),
                                    check=True, text=True)
        frames = int(next(line.split()[0].split("=")[1] for line in result.stdout.splitlines()
                          if line.startswith("frames=")))
        with trace.open(errors="replace") as lines:
            replies = callbacks(lines)
        log(f"Main surface frame callbacks completed {replies} for {frames} worker submissions.")
        # The worker requests exactly one callback per submission.
        if replies <= frames:
            log("No independent callback stream confirmed. Inspect callbacks.log.")


if __name__ == "__main__":
    try:
        if len(sys.argv) == 3 and sys.argv[1] == "--pair":
            sys.exit(WAYLAND_HOLD)
        elif len(sys.argv) >= 4:
            print("1000 in order, p99 ms", run(Path(sys.argv[1]), sys.argv[2:], os.environ))
        else:
            sys.exit("input.py --pair BINARY  or  input.py LOG BINARY TRIAL")
    except (ImportError, OSError, ValueError, RuntimeError, subprocess.SubprocessError) as error:
        sys.exit(str(error))
