# Read by play.sh and run_por.sh (sourced, with HERE set): settings.txt in this folder, lines of NAME=value, sets
# any of the names below for the game. Something already set when the game starts goes first, so a test over ssh can
# still override them. The file is written by hand; without it the game's defaults apply.
#   DOS_SCREENS=pip|stacked|side|top|bottom   the layout (pip: the game's screen big, the map small in a corner)
#   DOS_PIP_CORNER=tr|tl|br|bl                the small screen's corner
#   DOS_PIP_MAIN=bottom|top                   which screen is the big one at the start
#   DOS_SCALE=int|fill|border                 2x, the whole screen, or 2x with the first border
#   DOS_BORDER=<file or folder>               the borders (default the folder borders/ here)
#   DOS_PIP_SIZE=N                            the small screen's width in percent (fill only)
#   PND_240P=1                                240 lines without interlace, for a 15 kHz CRT
#   KEEP_LOGS=1                               every session from the menu leaves its log, buttons and save in logs/
if [ -f "$HERE/settings.txt" ]; then
  while IFS='=' read -r KEY VALUE; do
    VALUE="$(echo "$VALUE" | tr -d '\r')"
    case "$KEY" in
      DOS_SCREENS|DOS_SCALE|DOS_BORDER|DOS_PIP_CORNER|DOS_PIP_MAIN|DOS_PIP_SIZE|PND_240P|KEEP_LOGS)
        eval "[ -n \"\${$KEY+x}\" ]" || export "$KEY=$VALUE" ;;
    esac
  done < "$HERE/settings.txt"
fi
