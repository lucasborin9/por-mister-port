# pinedra_model.sh NAME FRAME...: draws recorded frames (src/frames/NAME.dosf) through Pinedra's own bit-exact GPU model,
# to see what the real GPU would show (the PC checks use Mesa, not Pinedra). Pictures: ~/dos-mister/pmodel/mK.png.
# Builds once an x64 copy of the emulated driver (src/pnd-emu) whose frame capture is chosen by PND_CAPF.
# The model takes about 45 s a frame; run few frames.
W=$(cd "$(dirname "$0")" && pwd); n=$1; shift
mkdir -p ~/dos-mister/pmodel/x64 && cd ~/dos-mister/pmodel
if [ ! -f x64/libGL.so.1 ]; then
  rm -rf esrc; cp -r ../src/pnd-emu/src esrc
  sed -i 's/0xFFFFFFFFu, !env_off("PND_FAST")/getenv("PND_CAPF") ? (unsigned)atoi(getenv("PND_CAPF")) : 0xFFFFFFFFu, !env_off("PND_FAST")/' esrc/glue.c
  for f in esrc/*.c; do gcc -c -g -std=gnu11 -O2 -fPIC -ffp-contract=off -w -I../src/pnd-emu/include -DPND_VERSION='"0.5.83"' $f -o x64/$(basename $f .c).o & done; wait
  gcc -shared -Wl,-soname,libGL.so.1 -o x64/libGL.so.1 x64/*.o -lm -lpthread -ldl
fi
python3 $W/cut.py ../src/frames/$n.dosf pick.dosf "$@"
k=0; for f in "$@"; do rm -rf cap$k
  (DOS_LAYOUT=int PND_EMULATE=1 PND_SPLASH=0 PND_CAPTURE=$PWD/cap$k PND_CAPF=$k LD_LIBRARY_PATH=$PWD/x64 timeout 60 ../gpuframe-x64 pick.dosf >/dev/null 2>&1
   timeout 300 python3 ../src/pinedra/pinedra-gpu/driver/tools/render_capture.py cap$k --png m$k.png) & k=$((k+1)); done; wait; ls -la m*.png
