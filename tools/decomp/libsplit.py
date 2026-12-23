#!/usr/bin/env python3
"""Find where the linked libraries (NitroSDK, NitroSystem, the C library) start in the main module.

The DS linker puts the game's own objects first and the libraries after them, and library code never calls game
code directly. So the libraries are the suffix of main, from some address B, whose functions only call (bl/blx/b to
a function) other functions at B or above, or the library code the linker puts below the game: the secure area's
BIOS calls and crt0, everything below the game's entry (dsd's `main`, NitroMain). This prints, for each candidate B,
the number of direct calls from at or above B to game functions below it, and the smallest B with none.

    python3 -I tools/decomp/libsplit.py <dsd dis output dir> [--list out.txt]

Reads the disassembly in place (it is ROM-derived: keep it out of the repository). --list writes each main
function's address and side (game/lib), which is addresses only.
"""
import argparse
import os
import re
import sys
from collections import defaultdict

FUNC_RE = re.compile(r"^(\w+): ; 0x([0-9a-fA-F]{8})")
START_RE = re.compile(r"^\s*(arm|thumb)_func_start (\w+)")
END_RE = re.compile(r"^\s*(arm|thumb)_func_end (\w+)")
CALL_RE = re.compile(r"^\s*(bl|blx|b)(?:eq|ne|cs|cc|mi|pl|vs|vc|hi|ls|ge|lt|gt|le|al)?\s+(\w+)\s*$")
WORD_RE = re.compile(r"\.word (\w+)")


def parse(directory):
    funcs = {}          # name -> (addr, module)
    calls = defaultdict(list)   # caller -> [callee names]
    words = defaultdict(set)    # function -> names/values its literal pools hold
    for fn in sorted(os.listdir(directory)):
        if not fn.endswith(".s"):
            continue
        module = fn.split("@", 1)[1].rsplit("_", 1)[0] if "@" in fn else fn[:-2]
        current = None
        with open(os.path.join(directory, fn), errors="replace") as f:
            for line in f:
                m = START_RE.match(line)
                if m:
                    current = m.group(2)
                    continue
                if current is None:
                    continue
                m = FUNC_RE.match(line)
                if m and m.group(1) == current:
                    funcs[current] = (int(m.group(2), 16), module)
                    continue
                if END_RE.match(line):
                    current = None
                    continue
                m = CALL_RE.match(line)
                if m:
                    calls[current].append(m.group(2))
                    continue
                m = WORD_RE.search(line)
                if m:
                    words[current].add(m.group(1))
    return funcs, calls, words


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("asm")
    ap.add_argument("--list")
    args = ap.parse_args()
    funcs, calls, words = parse(args.asm)
    mains = sorted((a, n) for n, (a, m) in funcs.items() if m == "main")
    addr = {n: a for n, (a, m) in funcs.items()}
    module = {n: m for n, (a, m) in funcs.items()}
    print(f"functions: {len(funcs)} (main {len(mains)})")

    # Direct calls inside main, as (caller address, callee address)
    game_start = addr["main"]
    print(f"library code below the game: {sum(1 for a, _ in mains if a < game_start)} functions below 0x{game_start:08x}")
    edges = []
    for caller, callees in calls.items():
        if module.get(caller) != "main":
            continue
        for c in callees:
            if module.get(c) == "main" and c != caller and addr[c] >= game_start:
                edges.append((addr[caller], addr[c], caller, c))
    print(f"direct calls inside main: {len(edges)}")

    # violations(B) = calls from >= B to < B. Sweep B over the function starts.
    starts = [a for a, _ in mains]
    best = None
    curve = []
    for i, b in enumerate(starts):
        v = [(ca, ce, cn, en) for ca, ce, cn, en in edges if ca >= b and ce < b]
        curve.append((b, i, len(v), v))
    # Smallest B with no violations (excluding the trivial B = first function)
    zero = [(b, i) for b, i, n, _ in curve if n == 0 and b > game_start]
    print("\nB, functions below B, violating calls (every 100th candidate, and the zeros):")
    for b, i, n, _ in curve[::100]:
        print(f"  0x{b:08x}  {i:5d}  {n}")
    # Game code (the overlays) calls into the libraries far less than into main's game code: among the cuts with no
    # violating call, the libraries' is the one whose suffix the overlays call least per function
    from_ov = {addr[c] for caller, callees in calls.items() if module.get(caller, "main") != "main"
               for c in callees if module.get(c) == "main"}
    def share(b, i):
        n = len(mains) - i
        return sum(1 for a, _ in mains[i:] if a in from_ov) / n if n else 1.0
    print(f"\ncandidates with no violating call: {len(zero)} (share of their functions the overlays call)")
    for b, i in zero:
        print(f"  0x{b:08x}: {i:4d} below, {len(mains) - i:4d} from here, overlay-called {share(b, i):.3f}")
    big = [(share(b, i), b, i) for b, i in zero if len(mains) - i >= 50]
    if not big:
        return
    _, b, i = min(big)
    game = sum(1 for a, _ in mains if game_start <= a < b)
    print(f"\nlibraries from 0x{b:08x}: {len(mains) - i} functions there and {len(mains) - i + (len(mains) - game - (len(mains) - i))}"
          f" in main with the code below the game; main's game code {game} functions")
    if args.list:
        with open(args.list, "w") as f:
            for a, n in mains:
                f.write(f"0x{a:08x} {'lib' if a >= b or a < game_start else 'game'}\n")
        print(f"wrote {args.list}")

if __name__ == "__main__":
    main()
