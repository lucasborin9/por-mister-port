# swrun.sh NAME FRAMES PRESSES [env]: the host's own software renderer, headless and unpaced, with a screenshot every
# EVERY frames (120) in /tmp/sw-NAME/shots; SAV=<file> starts from a copy of that save, in the container (docker exec por-mister-build bash /port/tools/wsl/swrun.sh)
n=$1 fr=$2 pr=$3; shift 3
d=/tmp/sw-$n; rm -rf $d; mkdir -p $d/shots; cd $d; ln -s '/src/Roms/Castlevania - Portrait of Ruin (USA).nds' game.nds
[ -n "${SAV:-}" ] && cp "$SAV" game.sav   # SAV=<file>: start from that save
env LD_LIBRARY_PATH=/src/armhf-prefix/lib NITROSDK_PC_HEADLESS=1 NITROSDK_PC_UNPACED=1 SDL_AUDIODRIVER=dummy SDL_VIDEODRIVER=dummy \
 NITROSDK_PC_INTERPOLATE=off NITROSDK_PC_FIXED_TIME=12:00 NITROSDK_PC_AUTOPRESS=$pr NITROSDK_PC_EXIT_FRAME=$fr \
 NITROSDK_PC_SCREENSHOTS=$d/shots NITROSDK_PC_SCREENSHOT_EVERY=${EVERY:-120} NITROSDK_PC_SCREENSHOT_SIZE=ds XDG_CONFIG_HOME=$d XDG_STATE_HOME=$d "$@" \
 timeout -s USR1 -k 5 ${T:-300} qemu-arm -cpu cortex-a9 -L /usr/arm-linux-gnueabihf /src/nsp-armhf /src/por_module.so $d/game.nds > run.txt 2>&1
echo "== $n exit $?"; grep -v ^ALSA run.txt | cut -c1-220 | tail -${N:-14}
