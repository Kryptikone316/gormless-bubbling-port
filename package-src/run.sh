#!/bin/sh
set -u

PORT_DIR=/mnt/sdcard/roms/ports/gormlessbubbling
cd "$PORT_DIR"
rm -f /mnt/sdcard/cubegm/port_error.txt
export LD_LIBRARY_PATH=/mnt/sdcard/cubegm/lib:/mnt/sdcard/cubegm/usr/lib:${LD_LIBRARY_PATH:-}

# No real SDL video or audio device on this hardware: SDL's dummy drivers let SDL start,
# the frames go to the device driver directly and the sound through the software mixer.
export SDL_VIDEODRIVER=dummy
export SDL_AUDIODRIVER=dummy

# The port draws its own 640x360 picture (the 800x600 game, reduced).

# Output goes to log.txt, with an exit code line. The previous run's log is kept as log.prev.txt, and the
# log of any run shorter than 10 seconds (a launch that dropped back to the front-end) as log.short.txt.
[ -f log.txt ] && cp log.txt log.prev.txt
: > log.txt
rc=0
t0=$(date +%s)
"$PORT_DIR/gormless.mipsel" "$PORT_DIR/gamedata" "$PORT_DIR/save" < /dev/null >> log.txt 2>&1 || rc=$?
echo "EXIT CODE: $rc" >> log.txt
t1=$(date +%s)
if [ $((t1 - t0)) -lt 10 ]; then cp log.txt log.short.txt; fi
exit "$rc"
