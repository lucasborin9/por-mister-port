# emur.sh NAME FRAMES SAV PRESSES [env]: the host on Pinedra's real driver with its emulated device, in the
# container (docker exec por-mister-build bash /port/tools/wsl/emur.sh ...). Output in /tmp/em-NAME/run.txt
n=$1 fr=$2 sav=$3 pr=$4; shift 4
d=/tmp/em-$n; rm -rf $d; mkdir -p $d; cd $d; ln -s '/src/Roms/Castlevania - Portrait of Ruin (USA).nds' game.nds
[ "$sav" != - ] && cp "$sav" game.sav
env LD_LIBRARY_PATH=/src/pnd-emu:/src/armhf-prefix/lib PND_EMULATE=1 DOS_MISTER_PINEDRA=1 DOS_SCREENS=stacked PND_SPLASH=0 DOS_VSYNC=0 SDL_AUDIODRIVER=dummy SDL_VIDEODRIVER=dummy \
 NITROSDK_PC_INTERPOLATE=off NITROSDK_PC_FIXED_TIME=12:00 NITROSDK_PC_AUTOPRESS=$pr NITROSDK_PC_EXIT_FRAME=$fr XDG_CONFIG_HOME=$d XDG_STATE_HOME=$d "$@" \
 timeout -s USR1 -k 5 ${T:-75} qemu-arm -cpu cortex-a9 -L /usr/arm-linux-gnueabihf /src/nsp-armhf /src/por_module.so $d/game.nds > run.txt 2>&1
echo "== $n exit $?"; grep -v ^ALSA run.txt | cut -c1-260 | tail -${N:-14}
