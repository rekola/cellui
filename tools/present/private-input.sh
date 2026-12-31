#!/bin/sh
# No desktop socket, host input devices, system bus or host network.
set -eu
binary=$(realpath "${1:?usage: private-input.sh ./b1/present-trial}")
test -x "$binary"
script=$(realpath "$(dirname "$0")/private_input.py")
command -v mutter >/dev/null || { echo "Needs standalone Mutter" >&2; exit 1; }
# Use the distribution's merged /usr and the locally built SDL under /usr/local.
# The private /run and /tmp are essential. Never fall back to a desktop session.
exec bwrap --unshare-all --new-session --die-with-parent --clearenv \
    --ro-bind /usr /usr --symlink usr/bin /bin --symlink usr/lib /lib \
    --symlink usr/lib64 /lib64 --ro-bind /etc /etc \
    --proc /proc --dev /dev --tmpfs /tmp --tmpfs /run \
    --perms 0700 --dir /run/b1 --dir /tmp/home \
    --ro-bind "$binary" /trial --ro-bind "$script" /driver.py \
    --setenv PATH /usr/bin:/bin --setenv HOME /tmp/home \
    --setenv XDG_RUNTIME_DIR /run/b1 --setenv GSETTINGS_BACKEND memory \
    --setenv LIBGL_ALWAYS_SOFTWARE 1 --setenv LANG C.UTF-8 \
    --chdir /tmp -- /usr/bin/dbus-run-session -- /usr/bin/python3 -I /driver.py
