#!/bin/sh
# Portrait of Ruin on NitroSDK-PC's host on the MiSTer, drawn by the GPU.
#   sh /media/fat/por-native/run_por.sh [seconds, default 180]
#   sh /media/fat/por-native/run_por.sh log      starts the game as MiSTer's menu does, as long as you like, and keeps this session's log, buttons and
#                                                 save in logs/ (KEEP_LOGS=1 in settings.txt: every session's)
#   sh /media/fat/por-native/run_por.sh measure  plays by itself into the castle grounds (~5 min) and notes where the time goes
#                                                 from the forest dialogue on (PROFILE_FROM=<frame> to choose); leave the controller alone. It starts
#                                                 without a save and never touches yours
#   sh /media/fat/por-native/run_por.sh tour     ten places of the game chosen for what they draw, five of them bosses, a minute each
#                                                 (~12 min): the frames a second of each at the end; leave the controller alone
#   sh /media/fat/por-native/run_por.sh replay por-<time> [from] [to]  plays a run of yours (here or in logs/) again from its .inputs and
#                                                 .sav up to frame <to> (default 15000, ~5 min; 60 frames a second) and
#                                                 notes where the time goes from frame <from> on (default 6500); same rules
# Needs your own ROM (USA) in this folder as "Castlevania - Portrait of Ruin (USA).nds". It is read, never changed; your
# save is the .sav file next to it.
# The game's screen is shown at 2x (every DS pixel the same size), the other one small in the corner: L3 hides it, R3
# swaps the two, R2 held shows the other screen until let go, L2 held is the touch screen (right stick the cursor, R2
# touches: to draw a new game's emblem, which START skips, and in the Sisters mode). Select, L and R stay the game's. The right
# stick pushed right or left shows the next border or the one before (the PNGs in borders/ here, and none), up or down
# fills the screen or goes back to 2x; the last one chosen stays for the next start.
# DOS_SCREENS=pip|stacked|side|top|bottom picks the layout, DOS_SCALE=fill fills the screen (2.5x, uneven pixels) and
# DOS_SCALE=border starts with the first border (borders/ here, 640 x 480 each, or DOS_BORDER=<file or folder>), PND_240P=1
# gives a 15 kHz CRT 240 lines without interlace. DOS_GPU=0 draws on the CPU.
# settings.txt here (settings.sh says what it may hold) is read as play.sh reads it; what is set when this script
# starts goes first. For playing, MiSTer's menu has the game's shortcut (por_setup.sh): this script is for tests.
# Your buttons are written next to the log (.inputs), with the save as it was at the start (.sav): the same run can
# then be played again on the PC to find a fault
# Every frame's times go to a .frames file, for tools/frame_times.py. PND_FRAMES_AHEAD and PND_CORE_AHEAD (1 here) are
# the frames that wait between the game, the driver and the GPU: 0 and 1 answer the controller sooner but show a late
# frame at once; set empty, the driver changes them by itself, which shows as a jolt
# Don't set PND_WAKE_KB: the driver of SDK 0.5.83 then hangs when a frame's GL calls fill a 4 KB batch exactly
HERE="$(cd "$(dirname "$0")" && pwd)"
SECS="${1:-180}"
ROM="$HERE/Castlevania - Portrait of Ruin (USA).nds"
[ -f "$ROM" ] || { echo "Put your ROM here first: $ROM"; exit 1; }

. "$HERE/settings.sh"

# log: the game as MiSTer's menu starts it, this once with its files kept in logs/ (play.sh)
if [ "$SECS" = log ]; then
  MGL="/media/fat/_Other/CV Portrait of Ruin.mgl"
  [ -f "$MGL" ] || { echo "Run por_setup from MiSTer's Scripts menu first"; exit 1; }
  OTHER="$(cat /tmp/por-native.lock/pid 2>/dev/null)"
  if [ -n "$OTHER" ] && grep -qE "run_por|play.sh" "/proc/$OTHER/cmdline" 2>/dev/null; then
    echo "The game is running: leave it first (load another core or the menu)"; exit 1
  fi
  "$HERE/launcher.sh"; sleep 1 # does nothing if it already waits for the core
  touch /tmp/por-log-next
  ( echo "load_core $MGL" > /dev/MiSTer_cmd ) & CMD=$!
  sleep 1; kill $CMD 2>/dev/null
  echo "Portrait of Ruin is starting. Play as long as you like; this session's files go to $HERE/logs"
  exit 0
fi

# One run at a time: two would share the GPU and the sound, and the first to end would load the menu over the other
LOCK=/tmp/por-native.lock
if ! mkdir "$LOCK" 2>/dev/null; then
  OTHER="$(cat "$LOCK/pid" 2>/dev/null)"
  if [ -n "$OTHER" ] && grep -q run_por "/proc/$OTHER/cmdline" 2>/dev/null; then
    echo "It is already running. Wait for it to end, or stop it with: kill $OTHER"
    exit 1
  fi
  mkdir -p "$LOCK"
fi
echo $$ > "$LOCK/pid"

# The log is written in memory (the SD card is slow) and copied here after every part
NAME="por-$(date +%Y%m%d-%H%M%S).log"
WORK="/tmp/por-native-$$"
mkdir -p "$WORK"
LOG="$WORK/$NAME"
GAME=

mister_cmd() {
  # MiSTer's main program reads the commands; without it the write would block
  ( echo "$1" > /dev/MiSTer_cmd ) & CMD=$!
  sleep 1; kill $CMD 2>/dev/null
}

finish() {
  trap - EXIT INT TERM HUP
  if [ -n "$GAME" ]; then
    kill "$GAME" 2>/dev/null
    wait "$GAME" 2>/dev/null
  fi
  echo "Back to MiSTer's menu ..." | tee -a "$LOG"
  mister_cmd "load_core /media/fat/menu.rbf"
  [ -f "$WORK/inputs" ] && cp "$WORK/inputs" "$HERE/${NAME%.log}.inputs"
  [ -f "$WORK/frames" ] && cp "$WORK/frames" "$HERE/${NAME%.log}.frames"
  [ -f "$WORK/driver" ] && cp "$WORK/driver" "$HERE/${NAME%.log}.driver"
  cp "$LOG" "$HERE/$NAME" && rm -rf "$WORK"
  rm -rf "$LOCK"
  echo "Send back: $HERE/$NAME"
}
trap finish EXIT
trap 'exit 1' INT TERM HUP

echo "Loading the Pinedra SDK core ..." | tee -a "$LOG"
mister_cmd "load_core $HERE/core/PinedraSDK.rbf"
sleep 8

grep -iE "^ *(\[|vsync_adjust|video_mode|direct_video|vga_scaler|vrr_mode)" /media/fat/MiSTer.ini >> "$LOG" 2>/dev/null
echo "version $(cat "$HERE/VERSION" 2>/dev/null)" >> "$LOG"

cd "$HERE"
# The host keeps its settings and console file under XDG folders; /root/.local is read-only on the MiSTer
mkdir -p "$HERE/config" "$HERE/state"
run() {
  TITLE="$1"; T="$2"; shift 2
  FROM=$(wc -l < "$LOG")
  echo "== $TITLE, $T s" | tee -a "$LOG"
  env LD_LIBRARY_PATH="$HERE/lib" XDG_CONFIG_HOME="$HERE/config" XDG_STATE_HOME="$HERE/state" DOS_MISTER_PINEDRA=1 \
    NITROSDK_PC_INTERPOLATE=off \
    PND_FRAMES_AHEAD="${PND_FRAMES_AHEAD-1}" PND_CORE_AHEAD="${PND_CORE_AHEAD-1}" DOS_FRAME_LOG="$WORK/frames" \
    PND_HUD="${PND_HUD:-1}" DOS_SCREENS="${DOS_SCREENS:-pip}" \
    "$@" \
    timeout -s USR1 -k 5 "$T" ${PROFILE:+env "LD_PRELOAD=$PROFILE"} "$HERE/nitrosdk-pc" "$HERE/por_module.so" "$ROM" >> "$LOG" 2>&1 &
  GAME=$!
  wait $GAME
  echo "exit code $?" >> "$LOG"
  GAME=
  cp "$LOG" "$HERE/$NAME"
  tail -n +$((FROM + 1)) "$LOG" | grep -E "^\[dos-speed|exit code|Crashed|no new frame" | tail -n ${LINES_SHOWN:-4}
}

if [ "$SECS" = measure ]; then
  # The same presses as the tests on the PC: a new game, the story, the first street and its first fight. The DS's clock waits for the
  # work, so they land on the same frames every time. The save goes next to the ROM's name, so the ROM gets one in
  # $WORK: the run starts without a save, and yours stays as it is
  { uname -a; ls -la "$HERE"; } >> "$LOG" 2>&1
  ln -s "$ROM" "$WORK/measure.nds"
  ROM="$WORK/measure.nds"
  # PoR: the title, a new game on file 1 named "0", the emblem left blank (START), the prologue's text
  # with A, then right through the forest into the castle grounds
  PRESSES="1800:START,2100:A,2400:A,2700:A,3000:A,3300:A,3450:START,3550:A"
  PRESSES="$PRESSES,3700:START"
  F=4000; while [ $F -le 13000 ]; do PRESSES="$PRESSES,$F:A"; F=$((F + 60)); done
  PRESSES="$PRESSES,13200:RIGHT*300,13600:RIGHT*300,14000:RIGHT*400,14500:RIGHT*300,15000:RIGHT*600"
  F=15700; while [ $F -le 16300 ]; do PRESSES="$PRESSES,$F:A"; F=$((F + 120)); done
  PRESSES="$PRESSES,16500:RIGHT*600,17200:LEFT*300"
  PROFILE="$HERE/lib/libpcprof.so"
  LINES_SHOWN=50 run "into the castle grounds, fixed clock" 420 NITROSDK_PC_FIXED_TIME=12:00 NITROSDK_PC_EXIT_FRAME=17600 \
    XDG_CONFIG_HOME="$WORK" XDG_STATE_HOME="$WORK" NITROSDK_PC_AUTOPRESS="$PRESSES" \
    DOS_PROFILE_FROM="${PROFILE_FROM:-6500}" PCPROF_OUT="$WORK/profile"
  [ -f "$WORK/profile" ] && cp "$WORK/profile" "$HERE/${NAME%.log}.profile"
elif [ "$SECS" = tour ]; then
  # Ten places in the game, a minute each, by the module's test room (POR_TEST_ROOM, port/por_module/por_boot.c), from
  # file 6 of a copy of your save (yours stays as it is): an empty file, so that no boss is beaten yet, and the player
  # can't die in a test room. Walking left and right, jumping and attacking. Chosen by a scan of every room on the PC
  # (tools/por_room_stats.py, docs/decomp-notes.md): the biggest room (0:5:2, 5x4 screens, 15 enemies), the most
  # enemies (Sandy Grave 3:0:19, 13, translucent sand), the most 3D (the keep's stairway 0:9:3), a translucent layer
  # (0:3:4), the portraits' effects (0:11:0); then Legion (Boss Rush 10:1:5, where it starts at once), Dracula, Brauner,
  # Mummy Man and Death.
  # TOUR_ROOMS="<area>:<sector>:<room>[:<x>:<y>[:<file - 1>]] ..." picks others (bosses: tools/por_rooms.txt)
  SAVE="${ROM%.nds}.sav"
  [ -f "$SAVE" ] || { echo "The tour needs your save: start the game once first" | tee -a "$LOG"; exit 1; }
  { uname -a; ls -la "$HERE"; } >> "$LOG" 2>&1
  ln -s "$ROM" "$WORK/tour.nds"
  ROM="$WORK/tour.nds"
  ROOMS="${TOUR_ROOMS:-0:5:2:128:96:5 3:0:19:128:96:5 0:9:3:128:96:5 0:3:4:128:96:5 0:11:0:128:96:5
    10:1:5:128:96:5 0:9:1:128:96:5 11:0:0:128:96:5 4:1:8:128:96:5 0:7:2:128:96:5}"
  PRESSES=
  F=60; while [ $F -le 3600 ]; do
    PRESSES="$PRESSES,$F:RIGHT*110,$((F + 120)):LEFT*110"; F=$((F + 240))
  done
  F=70; while [ $F -le 3600 ]; do PRESSES="$PRESSES,$F:B*12"; F=$((F + 45)); done
  F=65; while [ $F -le 3600 ]; do PRESSES="$PRESSES,$F:Y"; F=$((F + 20)); done
  # Each place's frame times and a profile of its minute from frame 300 go next to the log, numbered
  PROFILE="$HERE/lib/libpcprof.so"
  I=0
  for ROOM in $ROOMS; do
    I=$((I + 1))
    cp "$SAVE" "$WORK/tour.sav"
    rm -f "$WORK/profile"
    LINES_SHOWN=2 run "tour $I: room $ROOM" 90 NITROSDK_PC_FIXED_TIME=12:00 NITROSDK_PC_EXIT_FRAME=3660 \
      XDG_CONFIG_HOME="$WORK" XDG_STATE_HOME="$WORK" NITROSDK_PC_AUTOPRESS="${PRESSES#,}" POR_TEST_ROOM="$ROOM" \
      DOS_FRAME_LOG="$WORK/frames" DOS_PROFILE_FROM=300 PCPROF_OUT="$WORK/profile"
    [ -f "$WORK/frames" ] && mv "$WORK/frames" "$HERE/${NAME%.log}-$I.frames"
    [ -f "$WORK/profile" ] && mv "$WORK/profile" "$HERE/${NAME%.log}-$I.profile"
  done
  # Each place's frames a second and the game's CPU time, from its speed lines after the first
  echo "== tour: frames a second (lowest of its 5 s lines), CPU ms a frame (highest), per place" | tee -a "$LOG"
  awk '/^== tour/ { room = $5; sub(/,$/, "", room); n = 0; next }
       /^\[dos-speed\] frame/ { n++; if (n < 2) next; f = $7 + 0; c = $9 + 0
         if (!(room in lo) || f < lo[room]) lo[room] = f; if (c > hi[room]) hi[room] = c; sum[room] += f; cnt[room]++
         if (!(room in seen)) { seen[room] = 1; order[++k] = room } }
       END { for (i = 1; i <= k; i++) { r = order[i]; printf "%-10s %5.1f fps average, %5.1f lowest, %5.1f ms CPU highest\n", r, sum[r] / cnt[r], lo[r], hi[r] } }' \
    "$LOG" | tee -a "$LOG"
elif [ "$SECS" = replay ]; then
  RUN="$HERE/$(basename "${2:-none}")"
  RUN="${RUN%.inputs}"
  # A run started from MiSTer's menu (play.sh) is in logs/
  [ -f "$RUN.inputs" ] || RUN="$HERE/logs/$(basename "$RUN")"
  [ -f "$RUN.inputs" ] || { echo "No such run: $(basename "$RUN").inputs, here or in logs/"; exit 1; }
  CLOCK="$(sed -n 's/^clock //p' "$RUN.log" | head -n 1)"
  echo "replay of $RUN, clock $CLOCK" >> "$LOG"
  ln -s "$ROM" "$WORK/measure.nds"
  ROM="$WORK/measure.nds"
  [ -f "$RUN.sav" ] && cp "$RUN.sav" "$WORK/measure.sav"
  FROM="${3:-6500}" TO="${4:-15000}"
  PROFILE="$HERE/lib/libpcprof.so"
  LINES_SHOWN=60 run "replay, fixed clock" $((TO / 50 + 120)) NITROSDK_PC_FIXED_TIME="$CLOCK" NITROSDK_PC_EXIT_FRAME="$TO" \
    XDG_CONFIG_HOME="$WORK" XDG_STATE_HOME="$WORK" NITROSDK_PC_AUTOPRESS="@$RUN.inputs" \
    PND_FRAMELOG="$WORK/driver" DOS_PROFILE_FROM="$FROM" PCPROF_OUT="$WORK/profile"
  [ -f "$WORK/profile" ] && cp "$WORK/profile" "$HERE/${NAME%.log}.profile"
else
  # The DS's clock waits for the work. With the real clock a frame falls due every 16.7 ms whether or not the last one
  # is done, and while frames take longer than that the game's own code hardly gets to run: a black screen
  CLOCK="$(date +%H:%M)"
  echo "clock $CLOCK" >> "$LOG"
  SAVE="${ROM%.nds}.sav"
  [ -f "$SAVE" ] && cp "$SAVE" "$HERE/${NAME%.log}.sav"
  run "Portrait of Ruin" "$SECS" NITROSDK_PC_FIXED_TIME="$CLOCK" NITROSDK_PC_INPUT_LOG="$WORK/inputs"
fi
