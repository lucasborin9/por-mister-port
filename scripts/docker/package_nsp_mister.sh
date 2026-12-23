#!/usr/bin/env bash
# M2: build NitroSDK-PC's host with the MiSTer backend and the stand-in test module for armhf in the build container,
# and package them for the MiSTer into dist/dos-nsp. Nothing from the game is in it.
# Run in WSL:  bash scripts/docker/package_nsp_mister.sh
set -euo pipefail
PORT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
SRC="${DOS_SRC:-$HOME/dos-mister/src}"
NAME=dos-mister-build
OUT="$PORT/dist/dos-nsp"
docker start "$NAME" >/dev/null
TARGET="--target=arm-linux-gnueabihf --gcc-toolchain=/usr -mcpu=cortex-a9 -mfpu=neon -mfloat-abi=hard"
# Linked at a fixed address above the DS's: NitroSDK-PC maps the DS's memory at its own addresses, 0x01FF8000 up
docker exec -e SDL3_FLAGS="-L/src/armhf-prefix/lib -lSDL3" "$NAME" \
  bash /port/tools/nsp_mister/build_host.sh /src/nitrosdk-pc /src/nsp-armhf /src/nsp-work clang-20 \
  $TARGET -fuse-ld=lld-20 -no-pie -Wl,--image-base=0x20000000 -I/src/armhf-prefix/include
# With the compiler's runtime, as nitrosdk_pc_add_game_module links it: the A9 has no divide instruction, so
# divisions become calls such as __aeabi_uldivmod
docker exec "$NAME" bash -c "clang-20 $TARGET -fuse-ld=lld-20 -shared -fPIC -O2 -nostdlib -Wl,--no-undefined \
  -I/src/nitrosdk-pc/include /port/tools/nsp_mister/test_module.c \
  \$(clang-20 $TARGET -print-libgcc-file-name) -o /src/nsp-test_module.so"

rm -rf "$OUT"; mkdir -p "$OUT/lib" "$OUT/core"
cp "$SRC/nsp-armhf" "$OUT/nitrosdk-pc"
cp "$SRC/nsp-test_module.so" "$OUT/test_module.so"
docker exec "$NAME" llvm-strip-20 /port/dist/dos-nsp/nitrosdk-pc /port/dist/dos-nsp/test_module.so
python3 "$PORT/tools/nsp_mister/make_test_rom.py" "$OUT/test.nds"
sed 's/\r$//' "$PORT/mister/nsp/run_nsp_test.sh" > "$OUT/run_nsp_test.sh"
# Pinedra's driver (LGPL) and core (GPL) from the SDK release, as its ports ship them: never in the repository
PND="${PINEDRA_SDK:-$SRC/pinedra/sdk/pinedra-sdk-0.5.83}"
cp "$PND/lib/libGL.so.1" "$PND/lib/segv_report.so" "$OUT/lib/"
cp "$PND/core/Pinedra SDK.rbf" "$OUT/core/PinedraSDK.rbf"
cp -L "$SRC/armhf-prefix/lib/libSDL3.so.0" "$OUT/lib/"
chmod +x "$OUT/nitrosdk-pc" "$OUT/run_nsp_test.sh"
du -sh "$OUT"; ls -la "$OUT"
