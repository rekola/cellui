#!/usr/bin/env python3
"""Exercise the README's counter application on a line-oriented terminal."""

import os
import pty
import re
import select
import subprocess
import sys
import time

counter = sys.argv[1]
env = {"PATH": os.environ.get("PATH", "/usr/bin:/bin"), "TERM": "dumb"}
commands = b"help\nincrement\nincrement\nquit\nincrement\n"


def check_output(output):
    assert re.search(rb"^increment +Increase the counter", output, re.M), output
    assert re.search(rb"^quit +Quit", output, re.M), output
    assert re.findall(rb"^Count: (\d+)", output, re.M) == [b"1", b"2"], output
    assert b"\x1b" not in output, output


# With and without an explicit request for the terminal, through a pipe.
for args in (["--ui", "terminal"], []):
    result = subprocess.run([counter, *args], input=commands, capture_output=True,
                            env=env, timeout=5)
    assert result.returncode == 0, (result.stdout, result.stderr)
    assert b"> " not in result.stdout, result.stdout
    check_output(result.stdout)

# Both input and output attached to a tty: the prompt must work as well.
master, slave = pty.openpty()
try:
    with subprocess.Popen([counter, "--ui", "terminal"], stdin=slave, stdout=slave,
                          stderr=slave, env=env) as proc:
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
