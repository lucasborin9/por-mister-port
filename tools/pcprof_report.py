#!/usr/bin/env python3
"""Summarize a pcprof sample file: top functions by sample count.

Usage: python3 pcprof_report.py samples.txt unstripped_binary [--top N] [--symbolizer PATH]
PCs inside the main executable are symbolized with llvm-symbolizer (or addr2line);
PCs in shared libraries are attributed to the library file.
"""
from __future__ import annotations

import argparse
import collections
import shutil
import subprocess
import sys


def parse(path: str):
    base = 0
    maps = []  # (start, end, name)
    pcs = []
    header = []
    with open(path) as f:
        for line in f:
            if line.startswith("# base"):
                base = int(line.split()[2], 16)
                header.append(line.strip())
            elif line.startswith("# map "):
                parts = line[6:].split()
                lo, hi = (int(x, 16) for x in parts[0].split("-"))
                name = parts[5] if len(parts) > 5 else "[anon]"
                maps.append((lo, hi, name))
            elif line.startswith("#"):
                header.append(line.strip())
            elif line.strip():
                pcs.append(int(line, 16))
    return base, maps, pcs, header


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("samples")
    ap.add_argument("binary")
    ap.add_argument("--top", type=int, default=40)
    ap.add_argument("--symbolizer", default=None)
    a = ap.parse_args()

    base, maps, pcs, header = parse(a.samples)
    exe_name = None
    for lo, hi, name in maps:
        if lo <= base + 0x1000 < hi or name.endswith("nds_runner"):
            exe_name = name
            break

    def region(pc: int) -> str:
        for lo, hi, name in maps:
            if lo <= pc < hi:
                return name
        return "[unknown]"

    in_exe = collections.Counter()
    libs = collections.Counter()
    for pc in pcs:
        r = region(pc)
        if exe_name and r == exe_name:
            in_exe[pc - base] += 1
        else:
            libs[r.rsplit("/", 1)[-1]] += 1

    sym = a.symbolizer or shutil.which("llvm-symbolizer") or next(
        (shutil.which(f"llvm-symbolizer-{v}") for v in range(30, 10, -1) if shutil.which(f"llvm-symbolizer-{v}")), None)
    offsets = sorted(in_exe)
    names: dict[int, str] = {}
    if offsets:
        if sym:
            inp = "".join(f"0x{o:x}\n" for o in offsets)
            out = subprocess.run([sym, "--obj", a.binary, "--functions=linkage", "--demangle", "--no-inlines"],
                                 input=inp, capture_output=True, text=True).stdout.split("\n")
            # llvm-symbolizer prints: function, file:line, blank
            blocks = [b for b in "\n".join(out).split("\n\n") if b.strip()]
            for o, b in zip(offsets, blocks):
                names[o] = b.split("\n")[0]
        else:
            out = subprocess.run(["addr2line", "-f", "-C", "-e", a.binary] + [f"0x{o:x}" for o in offsets],
                                 capture_output=True, text=True).stdout.split("\n")
            for i, o in enumerate(offsets):
                names[o] = out[2 * i] if 2 * i < len(out) else "??"

    by_func = collections.Counter()
    for o, n in in_exe.items():
        by_func[names.get(o, "??")] += n

    total = len(pcs)
    for h in header:
        print(h)
    print(f"total samples {total}; in executable {sum(in_exe.values())}")
    print("\n== shared libraries / other")
    for name, n in libs.most_common(10):
        print(f"{100.0 * n / total:6.2f}%  {n:7d}  {name}")
    print(f"\n== top {a.top} functions in the executable")
    for name, n in by_func.most_common(a.top):
        print(f"{100.0 * n / total:6.2f}%  {n:7d}  {name[:140]}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
