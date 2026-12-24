#!/usr/bin/env bash
# Build NitroSDK-PC's host (nitrosdk-pc) with the MiSTer backend (port/nsp_mister: screens through Pinedra, sound to
# /dev/MrAudio, the MiSTer's controller as an SDL gamepad). Without CMake: the MiSTer build has no glslc (the SDL GPU
# path is not used there, so its shaders are placeholders) and no OpenSSL for armhf (the network is stubbed offline).
#   bash tools/nsp_mister/build_host.sh <nitrosdk-pc dir> <out binary> <work dir> [cc] [extra flags...]
# armhf (container): scripts/docker/package_nsp_mister.sh
set -euo pipefail
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
PORT="$(cd "$HERE/../.." && pwd)"
N="$1"; OUT="$2"; WORK="$3"; CC="${4:-clang}"; shift 4 || shift $#
H="$N/host"
GEN="$WORK/gen"
mkdir -p "$GEN"

# Placeholder SPIR-V (just the magic number) for each shader the SDL GPU path would load
for f in $(grep -o '"[a-z_0-9]*\.\(vert\|frag\)\.inc"' "$H/gpu_shaders.c" | tr -d '"'); do
  echo "{ 0x07230203u }" > "$GEN/$f"
done
for font in Lato-Regular.ttf Lato-Bold.ttf; do
  [ -f "$GEN/$font.inc" ] || python3 "$N/cmake/embed.py" "$N/third_party/lato/$font" "$GEN/$font.inc"
done

SRCS=""
for f in "$H"/*.c; do
  case "$(basename "$f")" in net.c) ;; *) SRCS="$SRCS $f" ;; esac
done

SRCS="$SRCS $N/third_party/stb/stb_truetype.c"
# The port's own files (the repository's path has spaces, which $SRCS can't hold: hence the copies)
rm -f "$GEN"/dos_*.c
for f in nsp_mister/nsp_mister.c nsp_mister/fast_clock.c nsp_mister/gx_ports.c nsp_mister/frame_state.c nsp_mister/gpu_frame.c nsp_mister/net_stub.c \
         mister/mister_present.c gl3d/gpu3d_gl.c gl2d/gpu2d_gl.c; do
  cp "$PORT/port/$f" "$GEN/dos_$(basename "$f")"
done

# Each file on its own, on all the cores
OBJ="$WORK/obj"
rm -rf "$OBJ"
mkdir -p "$OBJ"
export CC H N GEN OBJ PORT
compile() {
  local f="$1"; shift
  "$CC" -c -std=gnu11 -O2 -g -fno-omit-frame-pointer -Wall -Wno-unused-parameter -Wno-unused-command-line-argument \
    -D_GNU_SOURCE -D_FILE_OFFSET_BITS=64 -D_TIME_BITS=64 -DDOS_MISTER "$@" \
    -I"$H" -I"$N/include" -I"$GEN" -I"$N/third_party/stb" \
    -I"$PORT/port/nsp_mister" -I"$PORT/port/mister" -I"$PORT/port/gl3d" -I"$PORT/port/gl2d" \
    "$f" -o "$OBJ/$(basename "$f" .c).o"
}
export -f compile
printf '%s\0' $SRCS "$GEN"/dos_*.c | xargs -0 -P "$(nproc)" -I{} bash -c 'compile "$@"' _ {} "$@"

"$CC" "$@" "$OBJ"/*.o ${SDL3_FLAGS:--lSDL3} -lm -lpthread -ldl -rdynamic -o "$OUT"
echo "built $OUT"
