"""Private Weston for trials 4 and 8. No desktop or privileged process control."""
import array
import os
import select
import socket
import struct
import subprocess
import sys
import time

server, upstream = socket.socketpair()
downstream, client = socket.socketpair()
weston = subprocess.Popen(
    ["weston", "-B", "headless", "--renderer=pixman", "--shell=kiosk-shell.so",
     "--idle-time=0", "--width=2048", "--height=1200"],
    pass_fds=(server.fileno(),),
    env=dict(os.environ, WAYLAND_SERVER_SOCKET=str(server.fileno())))
server.close()
trial = subprocess.Popen(sys.argv[1:], pass_fds=(client.fileno(),),
                         env=dict(os.environ, WAYLAND_SOCKET=str(client.fileno()),
                                  SDL_VIDEO_DRIVER="wayland"))
client.close()
start = time.monotonic()
pending = b""
try:
    while trial.poll() is None:
        # Keep draining requests. Withhold all replies including releases and callbacks.
        stalled = sys.argv[-1] == "8" and 2.95 <= time.monotonic()-start < 12.95
        sockets = [downstream] if stalled else [upstream, downstream]
        for src in select.select(sockets, [], [], .01)[0]:
            dest = downstream if src is upstream else upstream
            data, ancillary, flags, _ = src.recvmsg(65536, socket.CMSG_SPACE(1024))
            if not data:
                sys.exit(trial.wait(timeout=5))
            assert not flags & socket.MSG_CTRUNC
            if src is upstream and os.getenv("NO_VIEWPORT"):
                pending += data
                data = b""
                while len(pending) >= 8:
                    size = struct.unpack_from("=I", pending, 4)[0] >> 16
                    if size > len(pending):
                        break
                    message, pending = pending[:size], pending[size:]
                    data += message.replace(b"wp_viewporter\0", b"xx_viewporter\0")
                if not data:
                    assert not ancillary
                    continue
            sent = dest.sendmsg([data], ancillary)
            dest.sendall(data[sent:])
            for level, kind, value in ancillary:
                if level == socket.SOL_SOCKET and kind == socket.SCM_RIGHTS:
                    for fd in array.array("i", value):
                        os.close(fd)
    sys.exit(trial.returncode)
finally:
    for process in (trial, weston):
        if process.poll() is None:
            process.terminate()
            process.wait(timeout=5)
