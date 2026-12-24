# Sourced by the check scripts. Run them in WSL (docker is used from there).
CHECK="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
. "${CHECK_ENV:-$CHECK/port.env}"
docker start "$CONTAINER" >/dev/null || exit 1     # WSL stops it when idle

# Walks left and right, jumps and attacks for N frames: NITROSDK_PC_AUTOPRESS's FRAME:BUTTON[*HELD],...
room_presses() {
  local n=$1 p= f
  for ((f = 60; f <= n; f += 240)); do p+=",$f:RIGHT*110,$((f + 120)):LEFT*110"; done
  for ((f = 70; f <= n; f += 45)); do p+=",$f:B*12"; done
  for ((f = 65; f <= n; f += 20)); do p+=",$f:Y"; done
  echo "${p#,}"
}

# host_run DIR FRAMES SECONDS SAVE PRESSES [NAME=value ...]: one run in the container, its output in DIR/run.txt
host_run() {
  local d=$1 frames=$2 secs=$3 save=$4 presses=$5; shift 5
  docker exec "$CONTAINER" bash -c '
    d=$1 frames=$2 secs=$3 save=$4 presses=$5 host=$6 module=$7 rom=$8; shift 8
    rm -rf "$d"; mkdir -p "$d"; cd "$d"; ln -s "$rom" game.nds
    [ -n "$save" ] && { cp "$save" game.sav || exit 3; }
    env SDL_AUDIODRIVER=dummy SDL_VIDEODRIVER=dummy NITROSDK_PC_INTERPOLATE=off NITROSDK_PC_AUTOPRESS="$presses" \
      NITROSDK_PC_EXIT_FRAME="$frames" XDG_CONFIG_HOME="$d" XDG_STATE_HOME="$d" "$@" \
      timeout -s USR1 -k 5 "$secs" qemu-arm -cpu cortex-a9 -L /usr/arm-linux-gnueabihf "$host" "$module" game.nds > run.txt 2>&1
    echo $? > status' _ "$d" "$frames" "$secs" "$save" "$presses" "$HOST" "$MODULE" "$ROM" "$@"
}
# On the fixed clock the host stops game code that has run 5 ms without calling it, in case it waits: on a busy PC that hits
# code that only computes, and the runs differ (in the sound). Checks give it a second (500 signals)
SOFT="NITROSDK_PC_SPIN_GIVE_UP=500 LD_LIBRARY_PATH=/src/armhf-prefix/lib NITROSDK_PC_HEADLESS=1 NITROSDK_PC_UNPACED=1 NITROSDK_PC_FIXED_TIME=12:00"
GPU="LD_LIBRARY_PATH=/src/pnd-emu:/src/armhf-prefix/lib PND_EMULATE=1 DOS_MISTER_PINEDRA=1 DOS_SCREENS=stacked PND_SPLASH=0 DOS_VSYNC=0"
