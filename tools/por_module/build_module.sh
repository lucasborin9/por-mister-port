#!/usr/bin/env bash
# Build the PoR game module for the MiSTer (armhf): NitroSDK-PC's SDK layer and C library, the module's own start and
# BIOS stand-ins (port/por_module), and the glue that tools/por_module/gen_glue.py writes from the decomp's symbols.
# The game's own code is not in it: the module reads it from the ROM at start (DoS's docs/native-port-plan.md, M4).
# Runs in the build container (tools/wsl/build_module.sh):
#   bash tools/por_module/build_module.sh <nitrosdk-pc dir> <SDK headers dir> <work dir> <out .so>
set -euo pipefail
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
PORT="$(cd "$HERE/../.." && pwd)"
N="$1"; SDKINC="$2"; WORK="$3"; OUT="$4"
CC="${CC:-clang-20}"
NM="${NM:-llvm-nm-20}"
TARGET="--target=arm-linux-gnueabihf -mcpu=cortex-a9 -mfpu=neon -marm"
# The game's code passes floats in integer registers (soft-float), so the module does too; it has no float
# arguments to the host's table
ABI="-mfloat-abi=softfp"
mkdir -p "$WORK/obj"
rm -f "$WORK"/obj/*.o

# Layer sources that don't build against these headers yet, or aren't needed: the game's own code keeps these
# functions (math, digest, cartridge), and the online and download-play parts are left out
SKIP='/(dwc|nitrowifi|dsprot)/|/math/math\.c$|/dgt/dgt\.c$|/ctrdg/ctrdg\.c$|/mb/mb\.c$'
LAYER=$(find "$N/sdk" -name '*.c' | grep -Ev "$SKIP" | grep -v '/overlay_sections\.c$' | sort)

# No overlay of the game is code in the module, so the overlay data table is empty
cat > "$WORK/overlays.c" <<EOF
#include "$N/sdk/overlay_sections.h"
const PcOverlaySections pc_overlay_sections[] = {{0}};
const unsigned int pc_overlay_section_count = 0;
EOF

COMMON="$TARGET $ABI -fPIC -O2 -g -std=gnu11 -nostdinc -fno-strict-aliasing -fwrapv -fno-common -fno-stack-protector \
  -fno-builtin -fno-delete-null-pointer-checks -w ${MODULE_CFLAGS:-}"
SDKDEF="-DSDK_ARM9 -DSDK_CODE_ARM -DSDK_TS -DSDK_FINALROM -DSDK_CW"
# nitro/fx/fx_const.h is generated in the SDK's own build, from its table
mkdir -p "$WORK/gen/nitro/fx"
python3 "$SDKINC/gen/nitro/fx/gen_fx_const.py" "$SDKINC/gen/nitro/fx/fx_const.csv" "$WORK/gen/nitro/fx/fx_const.h"
# PoR, like DoS, was built by CodeWarrior, which aligns 64-bit integers to 4 bytes in structures where clang's ARM ABI aligns them
# to 8. The SDK's structures holding them (CPContext, and so OSContext and OSThread) then have the game's layout only with
# u64 and s64 aligned to 4: a copy of the SDK's types.h with that, searched before the SDK's own
mkdir -p "$WORK/gen/nitro"
sed -E 's/^(\s*typedef unsigned long long int u64);/\1 __attribute__((aligned(4)));/; s/^(\s*typedef signed long long int s64);/\1 __attribute__((aligned(4)));/' \
  "$SDKINC/include/nitro/types.h" > "$WORK/gen/nitro/types.h"
grep -q "u64 __attribute__((aligned(4)))" "$WORK/gen/nitro/types.h" || { echo "types.h: u64 not found"; exit 1; }
# PoR links NitroSDK 3.1 (SDK version 0x03017534, docs/decomp-notes.md): the headers are 4.2's, set to the game's
# version (major 3 and up: threads in a list, thread queues as head and tail, SDK_THREAD_INFINITY)
sed -E 's/^(#define SDK_VERSION_MAJOR\s+)[0-9]+/\13/; s/^(#define SDK_VERSION_MINOR\s+)[0-9]+/\11/' "$SDKINC/include/nitro/version.h" > "$WORK/gen/nitro/version.h"
grep -qE "define SDK_VERSION_MAJOR\s+3" "$WORK/gen/nitro/version.h" || { echo "version.h: major not set"; exit 1; }
INC="-I$N/sdk/include -I$N/libc/include -I$WORK/gen -I$SDKINC/include -I$N/include -I$N/sdk"

fail=0
for f in $LAYER "$N/sdk/overlay_sections.c" "$WORK/overlays.c"; do
  o="$WORK/obj/sdk_$(echo "${f#$N/}" | tr '/' '_' | sed 's/\.c$//').o"
  "$CC" $COMMON $SDKDEF $INC -include "$N/sdk/hw_reg.h" -include "$N/sdk/pc_section.h" -c "$f" -o "$o" || {
    echo "FAILED: $f"; fail=1; }
done
for f in "$N"/libc/src/*.c; do
  "$CC" $COMMON $INC -c "$f" -o "$WORK/obj/libc_$(basename "$f" .c).o" || { echo "FAILED: $f"; fail=1; }
done
for f in "$PORT"/port/por_module/*.c; do
  "$CC" $COMMON $SDKDEF $INC -I"$PORT/port/por_module" -include "$N/sdk/hw_reg.h" -c "$f" \
    -o "$WORK/obj/por_$(basename "$f" .c).o" || { echo "FAILED: $f"; fail=1; }
done
[ $fail = 0 ] || exit 1

# The linker symbols the SDK headers name: PoR keeps DTCM at 0x027C0000 (its autoload list), as DoS does
printf "    .globl SDK_AUTOLOAD_DTCM_START\n    .set SDK_AUTOLOAD_DTCM_START, 0x027c0000\n" > "$WORK/linker_syms.s"
"$CC" $TARGET $ABI -c "$WORK/linker_syms.s" -o "$WORK/obj/linker_syms.o"

# The module before its glue, and the compiler's runtime
"$CC" $TARGET $ABI -fuse-ld=lld-20 -r -nostdlib "$WORK"/obj/*.o -o "$WORK/partial.o"
RUNTIME=$("$CC" $TARGET -mfloat-abi=hard --gcc-toolchain=/usr -print-libgcc-file-name)

# The patches (game functions to the module's C) and the veneers (the module's calls to game functions)
python3 "$HERE/gen_glue.py" --nm "$NM" --object "$WORK/partial.o" --runtime "$RUNTIME" \
  --symbols "$PORT/decomp/config/arm9/symbols.txt" --symbols "$PORT/decomp/config/arm9/itcm/symbols.txt" \
  --symbols "$PORT/decomp/config/arm9/dtcm/symbols.txt" \
  --extra "$HERE/extra_patches.txt" --keep "$HERE/keep_native.txt" \
  --out-c "$WORK/glue.c" --out-s "$WORK/glue.s" --report "$WORK/glue.txt"
"$CC" $COMMON -I"$PORT/port/por_module" -I"$N/include" -c "$WORK/glue.c" -o "$WORK/glue_c.o"
"$CC" $TARGET $ABI -c "$WORK/glue.s" -o "$WORK/glue_s.o"

"$CC" $TARGET $ABI -fuse-ld=lld-20 -shared -nostdlib -Wl,--version-script="$N/cmake/module.map" \
  -Wl,--undefined-version -Wl,--no-undefined "$WORK/partial.o" "$WORK/glue_c.o" "$WORK/glue_s.o" "$RUNTIME" -o "$OUT"
echo "built $OUT"
tail -5 "$WORK/glue.txt"
