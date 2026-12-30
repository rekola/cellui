#!/bin/sh
# All runs for one GPU inside a mutter of their own, which is a window of the session: a compositor that crashes takes
# nothing else with it. Usage: nested.sh PROGRAM GPU [SECONDS]
set -eu
program=$(realpath "$1") gpu=$2 seconds=${3:-8}
command -v mutter >/dev/null || { echo "nested.sh: needs the mutter package" >&2; exit 1; }
inside='
SDL_VIDEO_DRIVER=wayland "$0" all "$1"
echo
MAILBOX=1 SDL_VIDEO_DRIVER=wayland "$0" all "$1"
echo
SDL_VIDEO_DRIVER=x11 "$0" all "$1"
echo
echo finished
true'
GPU=$gpu MUTTER_DEBUG_DUMMY_MODE_SPECS=1600x1000 exec dbus-run-session -- \
  mutter --nested --wayland --wayland-display="driver-wait-$$" -- sh -c "$inside" "$program" "$seconds"
