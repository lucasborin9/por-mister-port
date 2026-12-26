#!/bin/sh
# Portrait of Ruin from MiSTer's menu: the launcher (launcher.sh, by launcher.txt) starts this once MiSTer has loaded
# the Pinedra core under the game's name, from the shortcut por_setup.sh put in the menu. It plays until the player
# loads another core from the OSD; the driver then ends the game with status 75, which goes back to the launcher as
# it is, so the core that was picked stays.
# The settings are settings.txt's, if there is one (settings.sh says what it may hold).
# Normally a run leaves no files. After "run_por.sh log" (this run only) or with KEEP_LOGS=1 in settings.txt (every run) it
# leaves three in logs/ here: the log, the buttons (.inputs) and the save as it was at the start (.sav), which together
# replay the run on a PC, so a bug report is those three files. The last ten runs are kept.
HERE="$(cd "$(dirname "$0")" && pwd)"
ROM="$HERE/Castlevania - Portrait of Ruin (USA).nds"
[ -f "$ROM" ] || { echo "No ROM: $ROM (run por_setup from MiSTer's Scripts menu)"; exit 1; }

. "$HERE/settings.sh"

# One run at a time, shared with run_por.sh
LOCK=/tmp/por-native.lock
if ! mkdir "$LOCK" 2>/dev/null; then
  OTHER="$(cat "$LOCK/pid" 2>/dev/null)"
  if [ -n "$OTHER" ] && grep -qE "run_por|play.sh" "/proc/$OTHER/cmdline" 2>/dev/null; then
    echo "The game runs already ($OTHER)"
    exit 1
  fi
  mkdir -p "$LOCK"
fi
echo $$ > "$LOCK/pid"
mkdir -p "$HERE/config" "$HERE/state"

LOGGED=
[ "$KEEP_LOGS" = 1 ] && LOGGED=1
[ -f /tmp/por-log-next ] && { rm -f /tmp/por-log-next; LOGGED=1; } # left by run_por.sh log

# The DS's clock waits for the work (with the real clock, slow frames would leave the game's code no time), so it
# starts at the time of day and runs with the game
CLOCK="$(date +%H:%M)"
LOG=/dev/null
if [ -n "$LOGGED" ]; then
  LOGS="$HERE/logs"
  RUN="por-$(date +%Y%m%d-%H%M%S)"
  # Written in memory (the SD card is slow) and copied to logs/ each minute and at the end: most sessions end with the
  # power switch, which would lose what is only in memory
  WORK="/tmp/por-native-$$"
  mkdir -p "$LOGS" "$WORK"
  LOG="$WORK/$RUN.log"
  SAVE="${ROM%.nds}.sav"
  [ -f "$SAVE" ] && cp "$SAVE" "$LOGS/$RUN.sav"
  echo "clock $CLOCK" >> "$LOG"
  echo "version $(cat "$HERE/VERSION" 2>/dev/null)" >> "$LOG"
  keep() {
    for F in "$LOG:$RUN.log" "$WORK/inputs:$RUN.inputs"; do
      [ -f "${F%%:*}" ] && ! cmp -s "${F%%:*}" "$LOGS/${F##*:}" && cp "${F%%:*}" "$LOGS/${F##*:}"
    done
  }
  ( while sleep "${KEEP_EVERY:-60}"; do [ -d "$WORK" ] || break; keep; sync; done ) > /dev/null 2>&1 &
  KEEPER=$!
fi

cd "$HERE"
env LD_LIBRARY_PATH="$HERE/lib" XDG_CONFIG_HOME="$HERE/config" XDG_STATE_HOME="$HERE/state" DOS_MISTER_PINEDRA=1 \
  NITROSDK_PC_INTERPOLATE=off PND_FRAMES_AHEAD="${PND_FRAMES_AHEAD-1}" PND_CORE_AHEAD="${PND_CORE_AHEAD-1}" \
  PND_HUD="${PND_HUD:-0}" DOS_SCREENS="${DOS_SCREENS:-pip}" NITROSDK_PC_FIXED_TIME="$CLOCK" \
  ${LOGGED:+"NITROSDK_PC_INPUT_LOG=$WORK/inputs"} \
  "$HERE/nitrosdk-pc" "$HERE/por_module.so" "$ROM" >> "$LOG" 2>&1
STATUS=$?

if [ -n "$LOGGED" ]; then
  echo "exit code $STATUS" >> "$LOG"
  kill $KEEPER 2>/dev/null
  keep
  rm -rf "$WORK"
  # The last ten runs
  ls -1 "$LOGS"/por-*.log 2>/dev/null | sort -r | tail -n +11 | while read -r OLD; do
    rm -f "${OLD%.log}".log "${OLD%.log}".inputs "${OLD%.log}".sav
  done
fi
rm -rf "$LOCK"
exit $STATUS
