#!/usr/bin/env bash
# Build NitroSDK-PC's host with the MiSTer backend and the PoR module for armhf in the build container,
# and package them for the MiSTer into dist/por-native (M3). Nothing from the ROM is in it.
# Run in WSL:  bash scripts/docker/package_por_native.sh
set -euo pipefail
PORT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
SRC="${POR_SRC:-$HOME/por-mister/src}"
NAME=por-mister-build
OUT="$PORT/dist/por-native"
docker start "$NAME" >/dev/null
TARGET="--target=arm-linux-gnueabihf --gcc-toolchain=/usr -mcpu=cortex-a9 -mfpu=neon -mfloat-abi=hard"
# Linked at a fixed address above the DS's: NitroSDK-PC maps the DS's memory at its own addresses, 0x01FF8000 up
docker exec -e SDL3_FLAGS="-L/src/armhf-prefix/lib -lSDL3" "$NAME" \
  bash /port/tools/nsp_mister/build_host.sh /src/nitrosdk-pc /src/nsp-armhf /src/nsp-work clang-20 \
  $TARGET -fuse-ld=lld-20 -no-pie -Wl,--image-base=0x20000000 -I/src/armhf-prefix/include
docker exec "$NAME" bash /port/tools/por_module/build_module.sh /src/nitrosdk-pc /src/ntrtwl-NitroSDK \
  /src/pormod-work /src/por_module.so

rm -rf "$OUT"; mkdir -p "$OUT/lib" "$OUT/core"
cp "$SRC/nsp-armhf" "$OUT/nitrosdk-pc"
cp "$SRC/por_module.so" "$OUT/por_module.so"
docker exec "$NAME" llvm-strip-20 /port/dist/por-native/nitrosdk-pc /port/dist/por-native/por_module.so
# The same two with their symbols, for the profile that run_por.sh measure brings back (tools/nsp_prof.py)
mkdir -p "$SRC/packaged"; cp "$SRC/nsp-armhf" "$SRC/por_module.so" "$SRC/packaged/"
docker exec "$NAME" clang-20 $TARGET -O2 -shared -fPIC -fuse-ld=lld-20 -o /port/dist/por-native/lib/libpcprof.so \
  /port/tools/pcprof.c
for f in run_por.sh play.sh settings.sh launcher.txt; do sed 's/\r$//' "$PORT/mister/native/$f" > "$OUT/$f"; done
# The setup for MiSTer's Scripts menu goes to /media/fat/Scripts, beside por-native
mkdir -p "$PORT/dist/Scripts"; sed 's/\r$//' "$PORT/mister/native/por_setup.sh" > "$PORT/dist/Scripts/por_setup.sh"
rm -rf "$OUT/borders" "$OUT/border.png"; mkdir -p "$OUT/borders"; cp "$PORT/mister/native/borders/"*.png "$OUT/borders/"
# Pinedra's driver (LGPL) and core (GPL) from the SDK release, as its ports ship them: never in the repository
PND="${PINEDRA_SDK:-$SRC/pinedra/sdk/pinedra-sdk-0.5.83}"   # $SRC/pinedra links to the shared Pinedra sources
cp "$PND/lib/libGL.so.1" "$PND/lib/segv_report.so" "$OUT/lib/"
cp "$PND/core/Pinedra SDK.rbf" "$OUT/core/PinedraSDK.rbf"
cp -L "$SRC/armhf-prefix/lib/libSDL3.so.0" "$OUT/lib/"
# The SDK's launcher, which starts play.sh when MiSTer loads the core under the game's name (launcher.txt)
sed 's/\r$//' "$PND/standalone/launcher.sh" > "$OUT/launcher.sh"
# Whose each file is, and the licenses that ship with them
cp "$PORT/mister/native/NOTICE.md" "$OUT/"
mkdir -p "$OUT/licenses"
cp "$SRC/nitrosdk-pc/LICENSE" "$OUT/licenses/NitroSDK-PC.txt"
cp "$SRC/SDL3-src/LICENSE.txt" "$OUT/licenses/SDL3.txt"
# The version, for the logs: the tag, or the commit after it
git -C "$PORT" describe --tags --always --dirty > "$OUT/VERSION" 2>/dev/null || echo unknown > "$OUT/VERSION"
chmod +x "$OUT/nitrosdk-pc" "$OUT/run_por.sh" "$OUT/play.sh" "$OUT/launcher.sh" "$PORT/dist/Scripts/por_setup.sh"
du -sh "$OUT"; ls -la "$OUT"
