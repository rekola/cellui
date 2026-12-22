#!/usr/bin/env python3
"""Exercise the README's die on a line-oriented terminal, through pipes and on a tty."""

import os
import pty
import re
import select
import subprocess
import sys
import time

die, source = sys.argv[1], sys.argv[2]
env = {"PATH": os.environ.get("PATH", "/usr/bin:/bin"), "TERM": "dumb"}

# The program leaves by the toolkit's own quit.
with open(source, encoding="utf-8") as f:
    assert "quit" not in f.read()


def check_output(output):
    assert re.search(rb"^roll +Roll a die", output, re.M), output
    assert re.search(rb"^quit +Leave the program", output, re.M), output
    assert re.search(rb"^roll - Roll a die", output, re.M), output
    assert len(re.findall(rb"^Rolled [1-6]\r?$", output, re.M)) == 2, output
    assert b"\x1b" not in output, output


commands = b"help\nroll\nhelp roll\nroll\nquit\nroll\n"
for args in (["--ui", "dumb"], ["--ui", "terminal"], []):
    result = subprocess.run([die, *args], input=commands, capture_output=True, env=env, timeout=5)
    assert result.returncode == 0, (result.stdout, result.stderr)
    assert b"> " not in result.stdout, result.stdout
    check_output(result.stdout)

# Both input and output attached to a tty: the prompt must work as well.
master, slave = pty.openpty()
try:
    with subprocess.Popen([die, "--ui", "terminal"], stdin=slave, stdout=slave, stderr=slave, env=env) as proc:
        os.close(slave)
        slave = None
        output = b""
        sent = False
        deadline = time.monotonic() + 10
        try:
            while time.monotonic() < deadline:
                if not select.select([master], [], [], 0.1)[0]:
                    if proc.poll() is not None:
                        break
                    continue
                try:
                    data = os.read(master, 4096)
                except OSError:
                    break
                if not data:
                    break
                output += data
                if not sent and b"> " in output:
                    os.write(master, commands)
                    sent = True
            assert sent, output
            assert proc.wait(timeout=1) == 0, output
            check_output(output)
        finally:
            if proc.poll() is None:
                proc.kill()
finally:
    if slave is not None:
        os.close(slave)
    os.close(master)

# A start that fails says why and returns 1.
result = subprocess.run([die, "--ui", "nonsense"], capture_output=True, env=env, timeout=5)
assert result.returncode == 1 and b"unknown --ui" in result.stderr, (result.returncode, result.stderr)
