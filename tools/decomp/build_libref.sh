#!/usr/bin/env bash
# Compile the decompiled NitroSDK (ntrtwl, ARM9 parts), NitroSystem (ntrtwl) and C library (pokediamond MSL_C) with
# clang for ARMv5TE, to ARM assembly that tools/decomp/libnames.py reads for each function's calls and constants
# (M1b). These are not the original compiler's code: only call order and constants are compared. Metrowerks
# inline assembly is emptied first (tools/decomp/strip_mwasm.py) in a shadow copy.
#   bash tools/decomp/build_libref.sh [src dir, default ~/dos-mister/src] [out dir, default ~/dos-mister/libref]
set -uo pipefail
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
SRC="${1:-$HOME/dos-mister/src}"
OUT="${2:-$HOME/dos-mister/libref}"
CC="${CC:-clang}"
rm -rf "$OUT"; mkdir -p "$OUT/shadow" "$OUT/gen/nitro/fx"
for t in ntrtwl-NitroSDK ntrtwl-NitroSystem; do python3 -I "$HERE/strip_mwasm.py" "$SRC/$t" "$OUT/shadow/$t"; done
python3 -I "$HERE/strip_mwasm.py" "$SRC/pokediamond/arm9/lib/MSL_C" "$OUT/shadow/MSL_C"
python3 -I "$HERE/strip_mwasm.py" "$SRC/pokediamond/arm9/lib/NitroSDK" "$OUT/shadow/pd-NitroSDK"
python3 -I "$HERE/strip_mwasm.py" "$SRC/pokediamond/arm9/lib/libnns" "$OUT/shadow/pd-libnns"
python3 -I "$SRC/ntrtwl-NitroSDK/gen/nitro/fx/gen_fx_const.py" "$SRC/ntrtwl-NitroSDK/gen/nitro/fx/fx_const.csv" "$OUT/gen/nitro/fx/fx_const.h"
SDK="$OUT/shadow/ntrtwl-NitroSDK"; NNS="$OUT/shadow/ntrtwl-NitroSystem"; MSL="$OUT/shadow/MSL_C"
FLAGS=(-target armv5te-none-eabi -marm -O2 -S -w -ffreestanding -fno-builtin -fgnu89-inline -fdeclspec
       -Wno-error=int-conversion -Wno-error=implicit-int -Wno-error=implicit-function-declaration
       -DSDK_TS -DSDK_4M -DSDK_ARM9 -DSDK_FINALROM -DSDK_CODE_ARM -DSDK_CW -DNNS_FINALROM
       -I"$SDK/include" -I"$OUT/gen" -I"$NNS/include" -isystem "$SRC/nitrosdk-pc/libc/include")
# Library-private headers sit beside the sources
mapfile -t PRIV < <(find "$SDK/libraries" "$NNS/libraries" -name "*.h" -printf "-I%h\n" | sort -u)
ok=0; fail=0
: > "$OUT/failed.txt"
compile() { # lib file [extra flags]
  local lib="$1" f="$2" rel o
  rel="${f#$OUT/shadow/}"; o="$OUT/$lib/${rel//\//__}.s"
  mkdir -p "$OUT/$lib"
  if "$CC" "${FLAGS[@]}" "${@:3}" -o "$o" "$f" 2>"$o.err"; then ok=$((ok+1)); rm -f "$o.err"
  else fail=$((fail+1)); echo "$rel: $(grep -m1 error "$o.err")" >> "$OUT/failed.txt"; rm -f "$o" "$o.err"; fi
}
while IFS= read -r f; do compile sdk "$f" -I"$(dirname "$f")/../include" "${PRIV[@]}"; done < <(find "$SDK/libraries" -name '*.c' | grep -viE '/ARM7/|_sp\.c$|wl_arm7|/arm7/')
while IFS= read -r f; do compile nns "$f" -I"$(dirname "$f")/../include" "${PRIV[@]}"; done < <(find "$NNS/libraries" -name '*.c')
while IFS= read -r f; do compile msl "$f" -I"$MSL/include"; done < <(find "$MSL/src" -name '*.c')
# pokediamond's own NitroSDK decompilation: an older SDK than ntrtwl's 4.2, nearer DoS's 2.0
PD="$OUT/shadow/pd-NitroSDK"
PDFLAGS=(-target armv5te-none-eabi -marm -O2 -S -w -ffreestanding -fno-builtin -fgnu89-inline -fdeclspec
         -Wno-error=int-conversion -Wno-error=implicit-int -Wno-error=implicit-function-declaration
         -DSDK_TS -DSDK_4M -DSDK_ARM9 -DSDK_FINALROM -DSDK_CODE_ARM -DSDK_CW
         -I"$PD/include" -I"$OUT/shadow/pd-libnns/include" -I"$MSL/include" -I"$SRC/pokediamond/arm9/include" -I"$SRC/pokediamond/include" -I"$SRC/pokediamond/include-mw" -I"$SRC/pokediamond/arm9/asm")
pdcompile() { local lib="$1" f="$2" rel o; rel="${f#$OUT/shadow/}"; o="$OUT/$lib/${rel//\//__}.s"; mkdir -p "$OUT/$lib"
  if "$CC" "${PDFLAGS[@]}" -o "$o" "$f" 2>"$o.err"; then ok=$((ok+1)); rm -f "$o.err"
  else fail=$((fail+1)); echo "$rel: $(grep -m1 error "$o.err")" >> "$OUT/failed.txt"; rm -f "$o" "$o.err"; fi; }
while IFS= read -r f; do pdcompile pdsdk "$f"; done < <(find "$PD/src" -name '*.c')
while IFS= read -r f; do pdcompile pdnns "$f"; done < <(find "$OUT/shadow/pd-libnns/src" -name '*.c')
echo "compiled $ok, failed $fail (list in $OUT/failed.txt)"
