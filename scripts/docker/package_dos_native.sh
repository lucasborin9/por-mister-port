#!/usr/bin/env bash
# M5: build NitroSDK-PC's host with the MiSTer backend and the DoS module for armhf in the build container,
# and package them for the MiSTer into dist/dos-native. Nothing from the ROM is in it.
# Run in WSL:  bash scripts/docker/package_dos_native.sh
set -euo pipefail
PORT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
SRC="${DOS_SRC:-$HOME/dos-mister/src}"
NAME=dos-mister-build
OUT="$PORT/dist/dos-native"
docker start "$NAME" >/dev/null
TARGET="--target=arm-linux-gnueabihf --gcc-toolchain=/usr -mcpu=cortex-a9 -mfpu=neon -mfloat-abi=hard"
# Linked at a fixed address above the DS's: NitroSDK-PC maps the DS's memory at its own addresses, 0x01FF8000 up
docker exec -e SDL3_FLAGS="-L/src/armhf-prefix/lib -lSDL3" "$NAME" \
  bash /port/tools/nsp_mister/build_host.sh /src/nitrosdk-pc /src/nsp-armhf /src/nsp-work clang-20 \
  $TARGET -fuse-ld=lld-20 -no-pie -Wl,--image-base=0x20000000 -I/src/armhf-prefix/include
docker exec "$NAME" bash /port/tools/dos_module/build_module.sh /src/nitrosdk-pc /src/ntrtwl-NitroSDK \
  /src/dosmod-work /src/dos_module.so

rm -rf "$OUT"; mkdir -p "$OUT/lib" "$OUT/core"
cp "$SRC/nsp-armhf" "$OUT/nitrosdk-pc"
cp "$SRC/dos_module.so" "$OUT/dos_module.so"
docker exec "$NAME" llvm-strip-20 /port/dist/dos-native/nitrosdk-pc /port/dist/dos-native/dos_module.so
# The same two with their symbols, for the profile that run_dos.sh measure brings back (tools/nsp_prof.py)
mkdir -p "$SRC/packaged"; cp "$SRC/nsp-armhf" "$SRC/dos_module.so" "$SRC/packaged/"
docker exec "$NAME" clang-20 $TARGET -O2 -shared -fPIC -fuse-ld=lld-20 -o /port/dist/dos-native/lib/libpcprof.so \
  /port/tools/pcprof.c
cp "$PORT/patches/dos_no_required_touch_screen_v1.1.ips" "$OUT/"
for f in run_dos.sh play.sh settings.sh launcher.txt; do sed 's/\r$//' "$PORT/mister/native/$f" > "$OUT/$f"; done
# The setup for MiSTer's Scripts menu goes to /media/fat/Scripts, beside dos-native
mkdir -p "$PORT/dist/Scripts"; sed 's/\r$//' "$PORT/mister/native/dos_setup.sh" > "$PORT/dist/Scripts/dos_setup.sh"
rm -rf "$OUT/borders" "$OUT/border.png"; mkdir -p "$OUT/borders"; cp "$PORT/mister/native/borders/"*.png "$OUT/borders/"
# Pinedra's driver (LGPL) and core (GPL) from the SDK release, as its ports ship them: never in the repository
PND="${PINEDRA_SDK:-$SRC/pinedra/sdk/pinedra-sdk-0.5.83}"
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
chmod +x "$OUT/nitrosdk-pc" "$OUT/run_dos.sh" "$OUT/play.sh" "$OUT/launcher.sh" "$PORT/dist/Scripts/dos_setup.sh"
du -sh "$OUT"; ls -la "$OUT"
