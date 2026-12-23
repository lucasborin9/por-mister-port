#!/usr/bin/env python3
"""The late frames of a run_dos.sh run, from its .frames file (DOS_FRAME_LOG, port/nsp_mister/nsp_mister.c).

    frame_times.py <file.frames> [--from FRAME] [--top N]

A frame is late when its swap came more than a refresh and a half after the one before. What made it late is guessed
from its own times: the game's thread, the drawing, or neither (the GPU, the screen, other programs). Logs since
2026-12-22 also say what the drawing did (polygons, 3D draws, texture uploads and their texels): shown for the longest."""
import argparse, csv, statistics

ap = argparse.ArgumentParser()
ap.add_argument("file"), ap.add_argument("--from", dest="first", type=int, default=600)
ap.add_argument("--top", type=int, default=25)
a = ap.parse_args()
rows, work = [], {}
counts = ("polygons", "draws3d", "uploads", "texels_k")
for r in csv.DictReader(open(a.file)):
    try:
        rows.append((int(r["frame"]), *(float(r[k]) for k in ("swapped_ms", "game_cpu_ms", "waited_ms", "draw_ms", "draw_cpu_ms", "swap_ms"))))
        if r.get("texels_k"):
            work[rows[-1][0]] = tuple(float(r[k]) for k in counts)
    except (TypeError, ValueError):
        pass  # a last line cut short
steps = [(b[0], b[1] - p[1], *b[2:]) for p, b in zip(rows, rows[1:]) if b[0] >= a.first]
if not steps:
    raise SystemExit("no frames")


def spread(name, values):
    v = sorted(values)
    at = lambda p: v[min(len(v) - 1, int(p * len(v)))]
    print(f"{name:14s} mean {statistics.fmean(v):6.2f}  50% {at(.5):6.2f}  90% {at(.9):6.2f}  99% {at(.99):6.2f}  max {v[-1]:7.2f}")


print(f"{len(steps)} frames, {1000 * len(steps) / sum(s[1] for s in steps):.3f} a second (ms below)")
for i, name in enumerate(("between swaps", "game CPU", "game waited", "drawing", "drawing CPU", "swap"), 1):
    spread(name, [s[i] for s in steps])
late = [s for s in steps if s[1] > 25]
why = {"game": 0, "drawing": 0, "neither": 0}
for s in late:
    why["game" if s[2] > 16.7 else "drawing" if s[4] > 14 else "neither"] += 1
print(f"late: {len(late)}, one every {len(steps) / 60 / max(1, len(late)):.1f} s; " + ", ".join(f"{k} {v}" for k, v in why.items()))
print("late frames in each 1000:", " ".join(f"{k}:{sum(s[0] // 1000 == k for s in late)}" for k in sorted({s[0] // 1000 for s in steps})))
if work:
    up = [s for s in steps if s[0] in work and work[s[0]][2] > 0]
    print(f"frames with texture uploads: {len(up)}, {sum(s[1] > 25 for s in up)} of them late; drawing "
          f"{statistics.fmean(s[4] for s in up) if up else 0:.2f} ms on average, without "
          f"{statistics.fmean(s[4] for s in steps if s not in up):.2f}")
print("the longest: frame, between swaps, game CPU, waited, drawing, its CPU, swap" + (", " + ", ".join(counts) if work else ""))
for s in sorted(late, key=lambda s: -s[1])[: a.top]:
    print("  %6d %7.1f %6.1f %6.1f %6.1f %6.1f %6.1f" % s + ("  %4d %4d %3d %6.1f" % work[s[0]] if s[0] in work else ""))
