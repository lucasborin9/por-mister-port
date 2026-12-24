#!/usr/bin/env bash
# timing.sh TAG ROOM [FRAMES]: one room on Pinedra's emulated driver, paced: the game thread's time a frame.
# qemu isn't the A9: it makes calls through pointers and faults dear and system calls cheap. Use it to rank, and to
# see that something got no worse; only the MiSTer says what was gained. Nothing else heavy may run beside it.
. "$(dirname "$0")/lib.sh"
TAG=${1:?tag}; ROOM=${2:?room}; F=${3:-2400}; D=/tmp/timing-$TAG
host_run $D "$F" 600 "$SAVE" "$(room_presses "$F")" $GPU NITROSDK_PC_FIXED_TIME=12:00 "$ROOM_VAR=$ROOM$ROOM_TAIL" DOS_FRAME_LOG=$D/frames
docker cp "$CONTAINER:$D/frames" "/tmp/timing-$TAG.frames" >/dev/null || { docker exec "$CONTAINER" tail -5 $D/run.txt; exit 1; }
python3 -I "$CHECK/../frame_times.py" "/tmp/timing-$TAG.frames" --from 300 --top 0 | head -4
