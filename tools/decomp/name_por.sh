#!/usr/bin/env bash
# Name Portrait of Ruin's library functions in decomp/config (docs/decomp-notes.md, "Naming"):
#   1. dsd dis of PoR and of DoS (DoS's sibling repo has its own decomp workspace)
#   2. dosmatch.py: PoR's functions against DoS's named ones, by blanked instructions
#   3. libalign.py: PoR's library against pokediamond's (NitroSDK 3.2) in link order, with step 2's checked names and
#      libnames_manual_por.txt fixed
#   4. apply_libnames.py: libalign's checked names into decomp/config (only func_ names are replaced)
# Work files (disassembly: ROM-derived) go to $W, outside the repository. Run in WSL after setup_decomp.sh:
#   bash tools/decomp/name_por.sh [DoS repo dir]
# on decomp/config as setup_decomp.sh left it (to redo it: git checkout 6826839 -- decomp/config, the dsd-only config)
set -euo pipefail
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
PORT="$(cd "$HERE/../.." && pwd)"
DOS="${1:-$PORT/../DoS Mister Port}"
SRC="${POR_SRC:-$HOME/por-mister/src}"
W="${POR_WORK:-$HOME/por-mister/work}"
DSD="${DSD:-$SRC/tools/dsd}"
LIBREF="${LIBREF:-$HOME/dos-mister/libref}"   # tools/decomp/build_libref.sh's output (public sources only)
GLUE="${DOS_GLUE:-$HOME/dos-mister/src/dosmod-work/glue.txt}"
mkdir -p "$W"

rm -rf "$W/por-asm" "$W/dos-asm"
(cd "$PORT/decomp/config" && "$DSD" dis -c arm9/config.yaml -a "$W/por-asm" -u > "$W/por-dis.log" 2>&1)
(cd "$DOS/decomp/config" && "$DSD" dis -c arm9/config.yaml -a "$W/dos-asm" -u > "$W/dos-dis.log" 2>&1)

python3 -I "$HERE/dosmatch.py" "$W/por-asm" "$W/dos-asm" --por-config "$PORT/decomp/config/arm9" \
  --dos-config "$DOS/decomp/config/arm9" --glue "$GLUE" --out "$W/dosnames.txt" --pairs "$W/dospairs.txt"
{ awk '$7 == "ok" {print $1, $2}' "$W/dosnames.txt"; grep -v '^#' "$HERE/libnames_manual_por.txt" | awk 'NF {print $1, $2}'; } \
  > "$W/manual.txt"

# PoR's libraries start at 0x0208A238 in main (libsplit.py's first clean cut, NitroSystem's list functions just
# above it) and at 0x01FFE0E0 in ITCM
LIB_START=0x0208A238 ITCM_LIB_START=0x01FFE0E0 python3 -I "$HERE/libalign.py" "$W/por-asm" "$SRC/pokediamond" \
  "$LIBREF" --config "$PORT/decomp/config/arm9" --manual "$W/manual.txt" --out "$W/alignnames.txt"
python3 -I "$HERE/apply_libnames.py" "$W/alignnames.txt" "$PORT/decomp/config/arm9"
(cd "$PORT/decomp/config" && "$DSD" delink -c arm9/config.yaml > ../delink.log 2>&1 \
                          && "$DSD" lcf -c arm9/config.yaml > ../lcf.log 2>&1)
echo "[names] delink and lcf pass"
