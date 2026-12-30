"""Run twice, first with BASELINE=1. Needs python-evdev and access to /dev/uinput."""
import os
import subprocess
import sys
import time
from evdev import UInput, ecodes as e

# Point at the centre of the content before the countdown ends.
with UInput({e.EV_KEY: [e.KEY_A, e.KEY_B, e.BTN_LEFT],
             e.EV_REL: [e.REL_X, e.REL_Y]}, name="trial input") as device:
    with open(sys.argv[1], "w+") as log:
        proc = subprocess.Popen(sys.argv[2:], stdout=log)
        expected = []
        time.sleep(5)
        for i in range(200):
            key = e.KEY_A if i % 2 else e.KEY_B
            for kind, code, value, event in [
                    (e.EV_KEY, key, 1, 768), (e.EV_KEY, key, 0, 769),
                    (e.EV_KEY, e.BTN_LEFT, 1, 1025), (e.EV_KEY, e.BTN_LEFT, 0, 1026),
                    (e.EV_REL, e.REL_X, 5 if i % 2 else -5, 1024)]:
                if proc.poll() is not None:
                    sys.exit("window closed early")
                expected.append((time.monotonic_ns(), event, (4 if i % 2 else 5) if event < 1000 else 0))
                device.write(kind, code, value)
                device.syn()
                time.sleep(.04)
        if proc.wait():
            sys.exit("trial failed")
        log.seek(0)
        got = [tuple(map(int, line.split()[1:])) for line in log if line.startswith("input ")]
        got = [row for row in got if expected[0][0] <= row[0] <= expected[-1][0]+1_000_000_000]
        if [x[1:] for x in got] != [x[1:] for x in expected]:
            sys.exit(f"event count/order mismatch ({len(got)}/1000), inspect {sys.argv[1]}")
        print("1000 in order, p99 ms", sorted((a[0]-b[0])/1e6 for a,b in zip(got, expected))[989])
