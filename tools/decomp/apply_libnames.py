#!/usr/bin/env python3
"""Write the library names libalign.py found into the dsd config's symbols.txt files (M1c).

Only names that passed libalign's check ("ok": named by hand, instruction-for-instruction, or callees agreeing)
are written; the rest keep their func_ names. Relocations refer to addresses, so only symbols.txt changes.

    python3 -I tools/decomp/apply_libnames.py <libalign output> decomp/config/arm9 [--dry-run]

The libalign output holds addresses and NitroSDK/NitroSystem/C library names only, no ROM data.
"""
import argparse
import collections
import os
import re
import sys

SYM_RE = re.compile(r"^(\S+)( kind:\S+ addr:(0x[0-9a-fA-F]+)\b.*)$")
FILES = ("symbols.txt", "itcm/symbols.txt", "dtcm/symbols.txt")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("names")
    ap.add_argument("config")
    ap.add_argument("--dry-run", action="store_true")
    args = ap.parse_args()

    names = {}
    for line in open(args.names):
        f = line.split()
        if len(f) >= 7 and f[6] == "ok":
            names[int(f[0], 16)] = (f[1], f[4] == "need")
    taken = collections.Counter(n for n, _ in names.values())
    dup = {n for n, k in taken.items() if k > 1}
    if dup:
        sys.exit(f"names given to two addresses: {sorted(dup)}")

    renamed = need = 0
    seen = set()
    for rel in FILES:
        path = os.path.join(args.config, rel)
        out = []
        for line in open(path):
            m = SYM_RE.match(line.rstrip("\n"))
            if m:
                seen.add(m.group(1))
            if m and int(m.group(3), 16) in names and m.group(1).startswith("func_"):
                name, is_need = names[int(m.group(3), 16)]
                out.append(name + m.group(2) + "\n")
                renamed += 1
                need += is_need
            else:
                out.append(line)
        if not args.dry_run:
            with open(path, "w", newline="\n") as f:
                f.writelines(out)
    clash = [n for n, _ in names.values() if n in seen and not n.startswith("func_")]
    print(f"renamed {renamed} functions ({need} referenced by game code) of {len(names)} checked names")
    if clash:
        print(f"already present before this run (left as they were): {len(clash)}")


if __name__ == "__main__":
    main()
