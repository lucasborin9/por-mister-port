#!/usr/bin/env bash
# soak.sh ROOM [RUNS] [FRAMES] [NAME=value ...]: looks for hangs. The room paced as on the MiSTer: the DS's clock waits for
# the work (play.sh and run_por.sh set NITROSDK_PC_FIXED_TIME too), the sound, the drawing and the stops are real. RUNS at
# a time on two CPUs each. For any change to threads, clocks or interrupts. REAL=1 takes the real clock, which can stop
# for good at a room's fade when this PC is busy (docs/decomp-notes.md). A clean soak is
# no proof: PoR's geometry thread hung only on the MiSTer.
. "$(dirname "$0")/lib.sh"
ROOM=${1:?room}; RUNS=${2:-5}; F=${3:-5600}; shift 3 2>/dev/null || shift $#
C=$(nproc); [ $((RUNS * 2)) -gt "$C" ] && RUNS=$((C / 2))
P=$(room_presses "$F")
[ -n "${REAL:-}" ] || GPU="$GPU NITROSDK_PC_FIXED_TIME=12:00"
for ((k = 0; k < RUNS; k++)); do
  host_run /tmp/soak-${ROOM//:/_}-$k "$F" $((F / 60 * 2 + 60)) "$SAVE" "$P" $GPU "$ROOM_VAR=$ROOM$ROOM_TAIL" "$@" &
done; wait
bad=0
for ((k = 0; k < RUNS; k++)); do
  docker exec "$CONTAINER" bash -c 's=$(cat $2-$1/status); echo "run $1: status $s"
    grep -a "no new frame\|Crashed\|Waited 100\|clock went\|unimplemented" $2-$1/run.txt | cut -c1-160 | sort | uniq -c
    [ "$s" = 0 ]' _ $k "/tmp/soak-${ROOM//:/_}" || bad=1
done
exit $bad
