#!/bin/sh
# Drive a running Manta emulator window without touching the keyboard.
#
# The X11 window never takes keyboard focus (see docs/frontend.md), so this named pipe is the way to send remote
# keys and the run-time device models. It is the local equivalent of the buttons on the showcase page.
#
#   tools/manta-remote.sh MENU DOWN DOWN OK
#   tools/manta-remote.sh 'usb-insert=/tmp/usb.img'
#   tools/manta-remote.sh 'dtv-stations=682|8|/path/clip.ts'
#   printf 'DOWN\nDOWN\nOK\n' | tools/manta-remote.sh -
#
# The pipe path is printed when the window starts; override with MANTA_REMOTE_FIFO.
set -eu
fifo=${MANTA_REMOTE_FIFO:-/tmp/manta-remote-$(id -u).fifo}
[ -p "$fifo" ] || { echo "no remote pipe at $fifo -- is the emulator window running?" >&2; exit 1; }
[ $# -gt 0 ] || { echo "usage: $0 FUNCTION [FUNCTION...]   ('-' reads one per line from stdin)" >&2; exit 2; }
if [ "$1" = "-" ]; then cat > "$fifo"; else for f in "$@"; do printf '%s\n' "$f"; done > "$fifo"; fi
