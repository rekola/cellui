#!/usr/bin/env python3
# The trial of the text sizing protocol in a running terminal (plans/large-text.md, "The trial in kitty"): writes the
# sequences by hand, one scene at a time, and prints what the terminal answers. What is drawn is judged by eye.
#
#   text_sizing_probe.py detect|spacing|overwrite|erase|background|flicker [--hold SECONDS]
import os
import re
import select
import sys
import termios
import time
import tty

CSI, OSC, ST = "\x1b[", "\x1b]", "\x1b\\"


def out(s):
    os.write(1, s.encode())


def at(row, col):
    out(f"{CSI}{row};{col}H")


def block(text, keys):
    out(f"{OSC}66;{keys};{text}{ST}")


def replies(want, timeout=2.0):
    got = b""
    end = time.time() + timeout
    while len(re.findall(rb"\x1b\[\?(\d+);(\d+)R", got)) < want and time.time() < end:
        if select.select([0], [], [], 0.1)[0]:
            got += os.read(0, 1024)
    return [(int(a), int(b)) for a, b in re.findall(rb"\x1b\[\?(\d+);(\d+)R", got)]


def level(n, text):
    """A heading of a level, in the smallest blocks that come out even."""
    if n == 1:
        block(text, "s=2")
        return
    chunk, extra = (4, "n=3:d=4") if n == 2 else (5, "n=3:d=5")
    for i in range(0, len(text), chunk):
        block(text[i:i + chunk], f"s=2:{extra}:w=3:v=2")


def detect():
    at(1, 1)
    q = f"{CSI}?6n"
    out("\r" + q + f"{OSC}66;w=2; {ST}" + q + f"{OSC}66;s=2; {ST}" + q + f"{OSC}66;w=2:c=1; {ST}" + q)
    return "cursor replies (row, col): " + str(replies(4))


def spacing():
    row = 1
    for n in (1, 2, 3):
        for text in ("llllllllllllllllllll", "MMMMMMMMMMMMMMMMMMMM", "Hill, Mill and Willow"[:20]):
            at(row, 1)
            level(n, text)
            row += 2
        row += 1
    at(row, 1)
    out("normal size, for comparison: Hill, Mill and Willow llll MMMM")
    return ""


def overwrite():
    for row, col in ((1, None), (5, 0), (9, 1)):
        at(row, 1)
        level(1, "OVERWRITE")
        if col is not None:
            at(row + col, 7)
            out("#")
    at(13, 1)
    out("top: untouched; middle: # on the first row; bottom: # on the lower row")
    return ""


def erase():
    for row, down, col, n in ((1, None, 1, 0), (5, 0, 1, 20), (9, 1, 1, 20), (13, 0, 7, 3)):
        at(row, 1)
        level(1, "ERASEME")
        at(row, 20)
        level(1, "KEEP")
        if down is not None:
            at(row + down, col)
            out(f"{CSI}{n}X")
        if row == 9:
            at(row, 1)
            out("new")
    at(17, 1)
    out("1: untouched; 2: ECH from the first row; 3: from the lower row; 4: over three columns only")
    return ""


def background():
    for row, own in ((1, ""), (5, f"{CSI}48;5;28m")):
        at(row, 1)
        out(f"{CSI}48;5;19m" + " " * 10 + f"{CSI}48;5;124m" + " " * 10 + f"{CSI}0m")
        at(row + 1, 1)
        out(f"{CSI}48;5;19m" + " " * 10 + f"{CSI}48;5;124m" + " " * 10 + f"{CSI}0m")
        at(row, 5)
        out(own)
        block("ab", "s=2:w=6")
        out(f"{CSI}0m")
    at(9, 1)
    out("two backgrounds under a block: top with the pen's default, bottom with a green pen")
    return ""


def flicker():
    for frame in range(180):
        for i in range(10):
            at(1 + (i * 2 + frame) % 20, 1)
            out(f"{CSI}40X")
        for i in range(10):
            at(1 + (i * 2 + frame + 1) % 20, 1)
            level(2, f"Heading {i}")
        time.sleep(1 / 60)
    return "replaced ten headings 180 times"


def main():
    scene = {f.__name__: f for f in (detect, spacing, overwrite, erase, background, flicker)}.get(sys.argv[1] if len(sys.argv) > 1 else "")
    if not scene:
        sys.exit("usage: text_sizing_probe.py detect|spacing|overwrite|erase|background|flicker [--hold SECONDS]")
    hold = float(sys.argv[sys.argv.index("--hold") + 1]) if "--hold" in sys.argv else None
    saved = termios.tcgetattr(0)
    try:
        tty.setraw(0)
        out(f"{CSI}?1049h{CSI}2J{CSI}?25l")
        said = scene()
        at(22, 1)
        out(said)
        if hold is None:
            out("  -- press a key")
            os.read(0, 1)
        else:
            time.sleep(hold)
    finally:
        out(f"{CSI}?25h{CSI}?1049l")
        termios.tcsetattr(0, termios.TCSADRAIN, saved)
    print(said)
    if os.environ.get("PROBE_LOG"):
        with open(os.environ["PROBE_LOG"], "a") as log:
            log.write(f"{scene.__name__}: {said}\n")


main()
