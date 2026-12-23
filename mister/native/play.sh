#!/bin/sh
# Dawn of Sorrow from MiSTer's menu: the launcher (launcher.sh, by launcher.txt) starts this once MiSTer has loaded
# the Pinedra core under the game's name, from the shortcut dos_setup.sh put in the menu. It plays until the player
# loads another core from the OSD; the driver then ends the game with status 75, which goes back to the launcher as
# it is, so the core that was picked stays.
# The settings are settings.txt's, if there is one (settings.sh says what it may hold). Each run's files go to
# logs/ here: the log, the buttons (.inputs) and the save as it was at the start (.sav), which together replay the run
# on a PC, so a bug report is those three files. The last ten runs are kept.
HERE="$(cd "$(dirname "$0")" && pwd)"
ROM="$HERE/Castlevania - Dawn of Sorrow (USA).nds"
[ -f "$ROM" ] || { echo "No ROM: $ROM (run dos_setup from MiSTer's Scripts menu)"; exit 1; }

. "$HERE/settings.sh"

# One run at a time, shared with run_dos.sh
LOCK=/tmp/dos-native.lock
if ! mkdir "$LOCK" 2>/dev/null; then
  OTHER="$(cat "$LOCK/pid" 2>/dev/null)"
  if [ -n "$OTHER" ] && grep -qE "run_dos|play.sh" "/proc/$OTHER/cmdline" 2>/dev/null; then
    echo "The game runs already ($OTHER)"
    exit 1
  fi
  mkdir -p "$LOCK"
fi
echo $$ > "$LOCK/pid"

LOGS="$HERE/logs"
mkdir -p "$LOGS" "$HERE/config" "$HERE/state"
RUN="dos-$(date +%Y%m%d-%H%M%S)"
# Written in memory (the SD card is slow) and copied to logs/ at the end
WORK="/tmp/dos-native-$$"
mkdir -p "$WORK"
LOG="$WORK/$RUN.log"
SAVE="${ROM%.nds}.sav"
[ -f "$SAVE" ] && cp "$SAVE" "$LOGS/$RUN.sav"

# The DS's clock waits for the work (with the real clock, slow frames would leave the game's code no time), so it
# starts at the time of day and runs with the game
CLOCK="$(date +%H:%M)"
echo "clock $CLOCK" >> "$LOG"
echo "version $(cat "$HERE/VERSION" 2>/dev/null)" >> "$LOG"

cd "$HERE"
env LD_LIBRARY_PATH="$HERE/lib" XDG_CONFIG_HOME="$HERE/config" XDG_STATE_HOME="$HERE/state" DOS_MISTER_PINEDRA=1 \
  NITROSDK_PC_INTERPOLATE=off PND_FRAMES_AHEAD="${PND_FRAMES_AHEAD-1}" PND_CORE_AHEAD="${PND_CORE_AHEAD-1}" \
  PND_HUD="${PND_HUD:-0}" DOS_SCREENS="${DOS_SCREENS:-pip}" NITROSDK_PC_FIXED_TIME="$CLOCK" \
  NITROSDK_PC_INPUT_LOG="$WORK/inputs" NITROSDK_PC_ROM_PATCH="$HERE/dos_no_required_touch_screen_v1.1.ips" \
  "$HERE/nitrosdk-pc" "$HERE/dos_module.so" "$ROM" >> "$LOG" 2>&1
STATUS=$?
echo "exit code $STATUS" >> "$LOG"

cp "$LOG" "$LOGS/$RUN.log"
[ -f "$WORK/inputs" ] && cp "$WORK/inputs" "$LOGS/$RUN.inputs"
rm -rf "$WORK" "$LOCK"
# The last ten runs
ls -1 "$LOGS"/dos-*.log 2>/dev/null | sort -r | tail -n +11 | while read -r OLD; do
  rm -f "${OLD%.log}".log "${OLD%.log}".inputs "${OLD%.log}".sav
done
exit $STATUS
