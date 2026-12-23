#!/usr/bin/env bash
# Build gpuframe (x64, WSL) against a NitroSDK-PC checkout: the GPU's frames checked against recorded software ones.
#   bash tools/gpuframe/build.sh <nitrosdk-pc dir> <out binary> [cc] [extra flags...]
set -euo pipefail
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
PORT="$(cd "$HERE/../.." && pwd)"
N="$1"; OUT="$2"; CC="${3:-clang}"; shift 3 || shift $#
H="$N/host"
"$CC" -std=gnu11 -O2 -g -Wall -Wno-unused-parameter -D_GNU_SOURCE "$@" \
  -I"$H" -I"$N/include" -I"$PORT/port/gl2d" -I"$PORT/port/nsp_mister" \
  "$HERE/gpuframe.c" "$PORT/tools/gxreplay/stubs.c" \
  "$H/gpu3d.c" "$H/gpu3d_render.c" "$H/gpu3d_interp.c" "$H/vram.c" "$H/memmap.c" \
  "$PORT/port/nsp_mister/frame_state.c" "$PORT/port/nsp_mister/gpu_frame.c" \
  "$PORT/port/gl3d/gpu3d_gl.c" "$PORT/port/gl2d/gpu2d_gl.c" \
  $(pkg-config --cflags --libs sdl3 2>/dev/null || echo "${SDL3_FLAGS:--lSDL3}") -lm -lpthread -ldl \
  -o "$OUT"
echo "built $OUT"
