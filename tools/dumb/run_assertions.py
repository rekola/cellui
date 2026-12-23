#!/usr/bin/env python3
"""Drives cellui_dumb_probe on the plain line prompt and the headless platform: through pipes,
a pty and signals. Usage: run_assertions.py PROBE"""

import os
import re
import pty
import select
import signal
import subprocess
import sys
import tempfile
import time

PROBE = sys.argv[1]
failures = 0


def check(cond, what):
    global failures
    if not cond:
        failures += 1
        print("FAIL: " + what)


def env_with(**changes):
    env = {"PATH": os.environ.get("PATH", "/usr/bin:/bin")}
    for key, value in changes.items():
        if value is None:
            env.pop(key, None)
        else:
            env[key] = value
    return env


def run(input_text, args=(), env=None, timeout=10):
    proc = subprocess.run([PROBE, *args], input=input_text.encode(), capture_output=True, env=env if env is not None else env_with(), timeout=timeout)
    return proc.returncode, proc.stdout.decode(), proc.stderr.decode()


def plain(out, width, what):
    check("\x1b" not in out, what + ": no ESC in the output")
    check("\r" not in out, what + ": no carriage return in the output")
    check(all(ord(c) < 128 for c in out), what + ": ASCII only")
    check(all(len(line) <= width for line in out.split("\n")), what + ": no line longer than %d" % width)


# Every built-in, through a pipe: no prompt, no greeting, EOF ends it with status 0.
code, out, err = run("version\ninfo\nhelp\nhelp echo\nhelp hello\n")
check(code == 0, "end of input exits with status 0 (got %d)" % code)
lines = out.split("\n")
check(lines[0] == "probe 1.2", "version names the program and its version: %r" % lines[0])
check(lines[1].startswith("cellui "), "version names the toolkit: %r" % lines[1])
check("platform: line" in out, "info says the platform")
check("TERM: (unset)" in out, "info says TERM")
check("width: 72 (default)" in out, "info says the width: %r" % out)
check("selected by: TERM is unset or empty" in out, "info says the rule")
check(re.search(r"^help +List the commands", out, re.M) is not None, "help lists the built-ins, in columns")
check(re.search(r"^hello +Say hello", out, re.M) is not None, "help lists the program's commands")
check(re.search(r"^echo +Say the arguments", out, re.M) is not None, "help lists a command with arguments")
check("echo TEXT - says TEXT back" in out, "help COMMAND gives the longer description")
check("hello - Say hello" in out.split("takes arguments")[-1], "help COMMAND of a plain command gives the one-liner")
check(">" not in out, "no prompt when stdin is not a tty")
plain(out, 72, "built-ins")

# quit, status, prefixes, ambiguity, unknown, empty lines, case.
code, out, err = run("quit\nhello\n")
check(code == 0 and out == "", "quit exits with status 0 and stops reading: %r" % out)
code, out, err = run("q\nhello\n")
check(code == 0 and out == "", "a prefix of one name runs it (q = quit)")
code, out, err = run("ver\n")
check(out.split("\n")[0] == "probe 1.2", "ver = version")
code, out, err = run("HELLO\n")
check(out == "hello, world\n", "names are matched without regard to case: %r" % out)
code, out, err = run("h\n")
check(out == "ambiguous: hello, help\n", "an ambiguous prefix lists the matches: %r" % out)
code, out, err = run("frobnicate\n")
check(out == "unknown command frobnicate; try help\n", "an unknown command is a one-line error that mentions help: %r" % out)
code, out, err = run("\n   \n\nhello\n")
check(out == "hello, world\n", "an empty line does nothing: %r" % out)
code, out, err = run("silent\n")
check(out == "ok\n", "a command with nothing to say says ok: %r" % out)
code, out, err = run("echo some words\necho\nhello now\n")
check(out == "some words\n(nothing)\nhello takes no arguments\n", "arguments go to a command that takes them: %r" % out)
code, out, err = run("sourced a b\nsourced\nhelp sourced\nhello now\n")
check(out.split("\n")[:2] == ["sourced: a b", "sourced:"], "a command source's command takes the rest of the line: %r" % out)
check("takes arguments" in out and "hello takes no arguments" in out, "and says so in help, the others take none: %r" % out)
code, out, err = run("status\n")
check(code == 3, "a command's quit status is the exit status (got %d)" % code)
code, out, err = run("hello")
check(out == "hello, world\n" and code == 0, "a last line with no newline is still run: %r" % out)
code, out, err = run("version\n", env=env_with(TERM="dumb", PROBE_OVERRIDE_VERSION="1"))
check(out == "probe's own version\n", "the program's command wins over a built-in: %r" % out)

# The end of input, where the program stays: the loop waits and does not spin on a descriptor at its end.
import resource
before = resource.getrusage(resource.RUSAGE_CHILDREN)
code, out, err = run("hello\n", env=env_with(TERM="dumb", PROBE_STAY="1"))
after = resource.getrusage(resource.RUSAGE_CHILDREN)
cpu = (after.ru_utime + after.ru_stime) - (before.ru_utime + before.ru_stime)
check(code == 0 and out == "hello, world\n", "a program that stays after the end of input still runs to its own end: %r" % out)
check(cpu < 0.5, "and waits without spinning (%.2f s of cpu in 1.5 s)" % cpu)

# Output: ASCII, no escapes, no CR, wrapped.
for width in (72, 40, 20):
    code, out, err = run("long\nunicode\nhelp\ninfo\n", env=env_with(TERM="dumb", COLUMNS=str(width)))
    plain(out, width, "COLUMNS=%d" % width)
    check("width: %d (COLUMNS)" % width in out, "info says COLUMNS gave the width")
code, out, err = run("unicode\n")
check(out == "cafe -- EUR5 \"quoted\" [31mred[0m\n", "text is made ASCII, the ESC dropped: %r" % out)
code, out, err = run("long\n", env=env_with(TERM="dumb", COLUMNS="30"))
check(len(out.split("\n")) > 5, "a long sentence is wrapped")
check("verylongwordwithoutanyspaces" in out.replace("\n", ""), "a word longer than the line is broken, not lost")

# Selection rules, each choosing the line prompt.
def rule_of(env, args=()):
    code, out, err = run("info\n", args=args, env=env)
    return code, out


code, out = rule_of(env_with(TERM="dumb"))
check("platform: line" in out and "selected by: TERM is dumb" in out, "TERM=dumb")
code, out = rule_of(env_with())
check("platform: line" in out and "selected by: TERM is unset or empty" in out and "TERM: (unset)" in out, "TERM unset: %r" % out)
code, out = rule_of(env_with(TERM=""))
check("platform: line" in out and "selected by: TERM is unset or empty" in out, "TERM empty")
code, out = rule_of(env_with(TERM="xterm"))
check("platform: line" in out and "selected by: stdin is not a tty" in out, "piped stdin with TERM=xterm: %r" % out)

# Asking for the terminal is asking for the terminal there is: where it cannot be addressed, the line prompt.
code, out, err = run("info\nhello\n", args=("--ui", "terminal"), env=env_with(TERM="dumb", COLUMNS="200"))
check(code == 0 and "platform: line" in out and "selected by: requested by --ui: the terminal cannot be addressed (TERM is dumb)" in out, "--ui terminal on TERM=dumb is the line prompt: %r %r" % (out, err))
check("hello, world" in out, "and runs commands")
code, out, err = run("info\n", args=("--ui", "terminal"), env=env_with(TERM="xterm", COLUMNS="200"))
check("platform: line" in out and "the terminal cannot be addressed (stdin is not a tty)" in out, "--ui terminal with stdin on a pipe: %r" % out)

# On a pty (stdin and stdout both ttys), an explicit request wins over what auto would pick.
def on_pty(args, env, lines, timeout=5):
    master, slave = pty.openpty()
    proc = subprocess.Popen([PROBE, *args], stdin=slave, stdout=slave, stderr=subprocess.DEVNULL, env=env, close_fds=True)
    os.close(slave)
    out = b""
    sent = False
    deadline = time.time() + timeout
    while time.time() < deadline:
        ready, _, _ = select.select([master], [], [], 0.2)
        if ready:
            try:
                data = os.read(master, 4096)
            except OSError:
                break
            if not data:
                break
            out += data
            if not sent and b"> " in out:
                for line in lines:
                    os.write(master, (line + "\n").encode())
                sent = True
        if proc.poll() is not None and not ready:
            break
    if proc.poll() is None:
        proc.kill()
    proc.wait()
    os.close(master)
    return proc.returncode, out.decode(errors="replace")


code, out = on_pty(["--ui", "line"], env_with(TERM="dumb"), ["info", "quit"])
check(code == 0, "on a tty, quit exits 0 (got %r)" % code)
check("platform: line" in out and "selected by: requested by --ui" in out, "--ui line on a tty with TERM=dumb: %r" % out)
check("> " in out and "probe 1.2: help lists the commands" in out, "on a tty the prompt and a greeting are shown: %r" % out)
code, out = on_pty(["--ui", "terminal"], env_with(TERM="dumb"), ["info", "quit"])
check(code == 0 and "platform: line" in out and "> " in out, "--ui terminal on a tty with TERM=dumb: a prompt, then the line prompt: %r" % out)
code, out = on_pty([], env_with(TERM="dumb", CELLUI_PLATFORM="line"), ["info", "quit"])
check("selected by: requested by CELLUI_PLATFORM" in out, "CELLUI_PLATFORM=line wins: %r" % out)
code, out = on_pty(["--ui", "line"], env_with(TERM="dumb", CELLUI_PLATFORM="headless"), ["info", "quit"])
check("platform: line" in out, "--ui beats CELLUI_PLATFORM")
code, out = on_pty([], env_with(TERM="dumb", CELLUI_PLATFORM="line"), ["hello"], timeout=3)
check("hello, world" in out, "a command typed on a tty runs")

# The prompt waits for a quiet moment after a command, so what the command sets going lands before it.
def deferred_prompt():
    master, slave = pty.openpty()
    proc = subprocess.Popen([PROBE, "--ui", "line"], stdin=slave, stdout=slave, stderr=subprocess.DEVNULL, env=env_with(TERM="dumb"), close_fds=True)
    os.close(slave)
    out = b""

    def read_for(seconds, until=None):
        nonlocal out
        end = time.time() + seconds
        while time.time() < end:
            if select.select([master], [], [], 0.05)[0]:
                try:
                    out += os.read(master, 4096)
                except OSError:
                    return
            if until and until in out:
                return

    read_for(5, b"> ")
    mark = len(out)
    os.write(master, b"later\n")
    read_for(0.8)
    after_command = out[mark:].decode(errors="replace")
    os.write(master, b"quit\n")
    try:
        proc.wait(timeout=5)
    except subprocess.TimeoutExpired:
        proc.kill()
    os.close(master)
    return after_command


text = deferred_prompt()
check(text.find("later: done") != -1 and text.find("later: done") < text.rfind("> "), "output a command sets going comes before the prompt: %r" % text)
check(text == "later\r\nok\r\nlater: done\r\n> ", "and the prompt comes once, after all of it: %r" % text)

# An empty line runs nothing, so its prompt is not held back as a command's is.
def prompt_delay(line):
    master, slave = pty.openpty()
    proc = subprocess.Popen([PROBE, "--ui", "line"], stdin=slave, stdout=slave, stderr=subprocess.DEVNULL, env=env_with(TERM="dumb"), close_fds=True)
    os.close(slave)
    got = b""
    end = time.time() + 5
    while b"> " not in got and time.time() < end:
        if select.select([master], [], [], 0.05)[0]:
            got += os.read(master, 4096)
    mark = len(got)
    sent = time.time()
    os.write(master, line)
    end = time.time() + 3
    while time.time() < end:
        if select.select([master], [], [], 0.005)[0]:
            got += os.read(master, 4096)
        if got[mark:].count(b"> ") >= 1 and got.endswith(b"> "):
            break
    elapsed = time.time() - sent
    os.write(master, b"quit\n")
    try:
        proc.wait(timeout=5)
    except subprocess.TimeoutExpired:
        proc.kill()
    os.close(master)
    return elapsed


blank, command = prompt_delay(b"\n"), prompt_delay(b"silent\n")
check(blank + 0.05 < command, "the prompt after an empty line is not delayed (%.3f s against %.3f s after a command)" % (blank, command))

# Ctrl-D (end of input) on a tty quits cleanly.
def ctrl_d():
    master, slave = pty.openpty()
    proc = subprocess.Popen([PROBE, "--ui", "line"], stdin=slave, stdout=slave, stderr=subprocess.DEVNULL, env=env_with(TERM="dumb"), close_fds=True)
    os.close(slave)
    out = b""
    deadline = time.time() + 5
    while b"> " not in out and time.time() < deadline:
        if select.select([master], [], [], 0.2)[0]:
            out += os.read(master, 4096)
    os.write(master, b"\x04")
    try:
        code = proc.wait(timeout=5)
    except subprocess.TimeoutExpired:
        proc.kill()
        code = None
    os.close(master)
    return code


check(ctrl_d() == 0, "Ctrl-D on a tty quits with status 0")

# Headless: nothing reads stdin, the end of input is not the end, SIGTERM and SIGINT end it cleanly.
for sig in (signal.SIGTERM, signal.SIGINT, signal.SIGHUP):
    proc = subprocess.Popen([PROBE, "--ui", "headless"], stdin=subprocess.DEVNULL, stdout=subprocess.PIPE, stderr=subprocess.PIPE, env=env_with(TERM="dumb"))
    time.sleep(1.0)
    check(proc.poll() is None, "headless keeps running at the end of input (%s)" % sig.name)
    proc.send_signal(sig)
    try:
        code = proc.wait(timeout=5)
    except subprocess.TimeoutExpired:
        proc.kill()
        code = None
    out, err = proc.communicate()
    check(code == 0, "headless exits 0 on %s (got %r)" % (sig.name, code))
    check(out == b"", "headless writes nothing to stdout: %r" % out)
    check(b"] started caf\xc3\xa9 \xe2\x82\xac5" in err, "headless diagnostics go to stderr, timestamped, and keep their UTF-8: %r" % err)

# Headless takes no commands from a pipe.
proc = subprocess.Popen([PROBE, "--ui", "headless"], stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.PIPE, env=env_with(TERM="dumb"))
proc.stdin.write(b"quit\n")
proc.stdin.flush()
time.sleep(0.7)
check(proc.poll() is None, "headless does not read stdin")
proc.terminate()
proc.wait(timeout=5)
proc.stdout.close()
proc.stderr.close()
proc.stdin.close()

# --daemon: detached, a pid file, a log file, SIGTERM ends it.
with tempfile.TemporaryDirectory() as tmp:
    pid_file, log_file = os.path.join(tmp, "p.pid"), os.path.join(tmp, "p.log")
    launcher = subprocess.run([PROBE, "--daemon", "--pid-file", pid_file, "--log-file", log_file], stdin=subprocess.DEVNULL, capture_output=True, env=env_with(TERM="dumb"), timeout=10)
    check(launcher.returncode == 0, "the launcher of a daemon exits 0 (got %d: %r)" % (launcher.returncode, launcher.stderr))
    pid = int(open(pid_file).read())
    time.sleep(0.5)
    try:
        os.kill(pid, 0)
        alive = True
    except OSError:
        alive = False
    check(alive, "the daemon is running")
    os.kill(pid, signal.SIGTERM)
    for _ in range(50):
        try:
            os.kill(pid, 0)
            time.sleep(0.1)
        except OSError:
            break
    else:
        os.kill(pid, signal.SIGKILL)
        check(False, "the daemon ends on SIGTERM")
    check("] started" in open(log_file).read(), "a daemon's diagnostics go to the log file")
    bad = subprocess.run([PROBE, "--daemon", "--ui", "line"], capture_output=True, env=env_with(TERM="dumb"), timeout=10)
    check(bad.returncode == 1 and b"--daemon runs headless" in bad.stderr, "--daemon with another --ui is an error: %r" % bad.stderr)

# The line platform: the same prompt, edited where it stands (raw mode, Tab, history), on a terminal that can be addressed.
def line_session(steps, args=("--ui", "line"), env=None, timeout=6, encoding="utf-8"):
    """Starts the probe on a pty; each step is (bytes to send, text to wait for after it)."""
    master, slave = pty.openpty()
    proc = subprocess.Popen([PROBE, *args], stdin=slave, stdout=slave, stderr=subprocess.DEVNULL, env=env or env_with(TERM="xterm"), close_fds=True)
    os.close(slave)
    out = b""

    def read_until(text, seconds):
        nonlocal out
        end = time.time() + seconds
        while time.time() < end and (text is None or text not in out[mark:]):
            if select.select([master], [], [], 0.05)[0]:
                try:
                    out += os.read(master, 4096)
                except OSError:
                    return

    mark = 0
    read_until(b"\x1b[1m> ", timeout)
    for send, wait_for in steps:
        mark = len(out)
        os.write(master, send)
        read_until(wait_for, 3)
    try:
        code = proc.wait(timeout=timeout)
    except subprocess.TimeoutExpired:
        proc.kill()
        code = None
    os.close(master)
    return code, out.decode(encoding, errors="replace")


# Tab completes the name, editing keys work, Enter runs it.
code, out = line_session([(b"hell", None), (b"\t", b"hello"), (b"\r", b"hello, world"), (b"quit\r", None)])
check(code == 0, "--ui line: quit exits 0 (got %r)" % code)
check("hello, world" in out, "--ui line: a completed command runs: %r" % out)
check("\x1b[?2004h" in out and "\x1b[?2004l" in out, "--ui line: bracketed paste is turned on and back off")
check("\x1b[?1049h" not in out, "--ui line: no alternate screen")
code, out = line_session([(b"helo\x1b[Dl\r", b"hello, world"), (b"\x1b[A", b"hello"), (b"\x15quit\r", None)])
check("hello, world" in out, "--ui line: Left and an inserted letter edit the line: %r" % out)
check(code == 0, "--ui line: the history recalls a line, C-u clears it, quit ends")
code, out = line_session([(b"\x04", None)])
check(code == 0, "--ui line: Ctrl-D on an empty line ends the program cleanly (got %r)" % code)
code, out = line_session([("echo café €5 日本\r".encode(), "日本".encode()), (b"\x04", None)], env=env_with(TERM="xterm", LANG="en_US.UTF-8"))
check(out.count("café €5 日本") >= 2, "--ui line keeps UTF-8 in the output: %r" % out)
code, out = line_session([(b"echo caf\xe9\r", b"caf\xe9"), (b"\x04", None)], env=env_with(TERM="xterm", LANG="fi_FI.ISO-8859-1"), encoding="latin-1")
check(out.count("caf\xe9") >= 2, "--ui line in an ISO-8859-1 locale reads a typed \xe9 and writes it back, in the output too: %r" % out)
check("\xc3" not in out, "--ui line in an ISO-8859-1 locale writes no UTF-8: %r" % out)
code, out = line_session([("echo café\r".encode(), b"caf"), (b"\x04", None)], env=env_with(TERM="xterm", LANG="C"))
check(all(ord(c) < 128 for c in out) and "echo caf\r" in out, "--ui line where the locale names no set is ASCII both ways (bytes that are no character are dropped): %r" % out)
code, out = on_pty(["--ui", "line"], env_with(TERM="dumb", LANG="en_US.UTF-8"), ["echo café €5", "quit"])
check("cafe EUR5" in out or "cafe" in out and "caf\u00e9" not in out, "the plain prompt still gives ASCII: %r" % out)
code, out = line_session([(b"info\r", b"platform:"), (b"\x04", None)])
check("platform: line" in out, "--ui line: info names the platform: %r" % out)
code, out = line_session([(b"info\r", b"platform:"), (b"\x04", None)], env=env_with(TERM="dumb"))
check("platform: line" in out and "\x1b" not in out, "--ui line on TERM=dumb is the plain prompt: %r" % out)
code, out, err = run("info\n", args=("--ui", "dumb"), env=env_with(TERM="dumb"))
check(code == 1 and "unknown --ui 'dumb'" in err, "dumb is not a platform name: %r %r" % (code, err))

if failures:
    print("%d check(s) failed" % failures)
    sys.exit(1)
print("all checks passed")
