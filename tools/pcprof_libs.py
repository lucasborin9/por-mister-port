#!/usr/bin/env python3
"""Symbolize pcprof samples that fall in shared libraries (by exported symbol).
usage: pcprof_libs.py <pcprof.txt> <dir with the libraries as shipped> [lib-substring]"""
import bisect, collections, pathlib, re, subprocess, sys

samples_path, libdir = sys.argv[1], pathlib.Path(sys.argv[2])
only = sys.argv[3] if len(sys.argv) > 3 else None
maps, pcs = [], []
for line in open(samples_path):
    if line.startswith("# map "):
        m = re.match(r"# map ([0-9a-f]+)-([0-9a-f]+) \S+ ([0-9a-f]+) \S+ \S+\s+(\S+)", line)
        if m:
            maps.append((int(m[1], 16), int(m[2], 16), int(m[3], 16), m[4]))
    elif not line.startswith("#") and line.strip():
        pcs.append(int(line, 16))

def symbols(path):
    out = subprocess.run(["nm", "-D", "--defined-only", str(path)], capture_output=True, text=True).stdout
    out += subprocess.run(["nm", "--defined-only", str(path)], capture_output=True, text=True).stdout
    syms = sorted({(int(a, 16), n) for a, t, n in (l.split()[:3] for l in out.splitlines() if len(l.split()) >= 3)
                   if t.lower() in "tw"})
    return [a for a, _ in syms], [n for _, n in syms]

cache, counts = {}, collections.Counter()
for pc in pcs:
    for lo, hi, off, path in maps:
        if lo <= pc < hi and "nds_runner" not in path:
            name = pathlib.Path(path).name
            if only and only not in name:
                break
            local = libdir / name
            if name not in cache:
                cache[name] = symbols(local) if local.exists() else ([], [])
            addrs, names = cache[name]
            rel = pc - lo + off
            i = bisect.bisect_right(addrs, rel) - 1
            counts[f"{name}:{names[i] if i >= 0 else hex(rel)}"] += 1
            break
total = len(pcs)
for k, v in counts.most_common(25):
    print(f"{100.0 * v / total:6.2f}% {v:7d}  {k}")
