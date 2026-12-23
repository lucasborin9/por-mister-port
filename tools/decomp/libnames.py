#!/usr/bin/env python3
"""Name DoS's library functions after the decompiled NitroSDK/NitroSystem/C library sources (M1b).

The Metrowerks compiler isn't available, so the sources can't be compiled to the same bytes. They are compiled with
clang for ARMv5TE instead (tools/decomp/build_libref.sh) and compared by structure:
- the 32-bit constants in each function's literal pools (masks, register and memory addresses, magic numbers),
  weighted by how rare each constant is among the sources' functions;
- the order of calls, aligned between matched pairs (gaps allowed: the compilers inline differently);
- link order: the linker keeps an object's functions in source order, minus those it strips, so a matched
  function's neighbours in memory are tried against its neighbours in the source file;
- size, as a loose check.
Seeds are functions whose constants clearly pick one function on each side; the rest grows from them. Names
given by hand (--manual, "address name" lines) are taken as given and seed the rest.

    python3 -I tools/decomp/libnames.py <dsd dis dir> <libref dir> --config decomp/config/arm9 [--manual f]
        [--out names.txt] [--need]

--need writes only the library functions game code references (the ones the native build needs).
Writes "address module need|lib name library evidence" lines: addresses and the sources' names only, no ROM data.
"""
import argparse
import collections
import math
import os
import re
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import libsplit  # noqa: E402

IO_LO, IO_HI = 0x04000000, 0x04FFFFFF
# Where the libraries start in main and in ITCM: DoS by default, another game through LIB_START and ITCM_LIB_START
# in the environment (Portrait of Ruin: 0x0208A238, docs/decomp-notes.md)
LIB_START = int(os.environ.get("LIB_START", "0x0204FD54"), 16)
ITCM_LIB_START = int(os.environ.get("ITCM_LIB_START", "0x01FFE0B0"), 16)


# ---- Sources, from clang's assembly --------------------------------------------------------------------------------
TYPE_RE = re.compile(r"^\s*\.type\s+([\w.$]+),\s*%function")
LABEL_RE = re.compile(r"^([\w.$]+):")
CALL_RE = re.compile(r"^\s*(bl|blx|b)\s+([\w.$]+)\s*(?:@.*)?$")
LONG_RE = re.compile(r"^\s*\.long\s+(-?\w+)")
END_RE = re.compile(r"^\.Lfunc_end\d+:")
INSN_RE = re.compile(r"^\s+[a-z]")


def source_features(libref):
    feats = {}
    order = {}
    seen = collections.Counter()
    for lib in ("pdsdk", "pdnns", "sdk", "nns", "msl"):
        d = os.path.join(libref, lib)
        if not os.path.isdir(d):
            continue
        for fn in sorted(os.listdir(d)):
            if not fn.endswith(".s"):
                continue
            path = os.path.join(d, fn)
            parts = fn[:-2].split("__")
            module = parts[2] if len(parts) > 3 and parts[1] == "libraries" else parts[-2] if len(parts) > 1 else ""
            funcs_here = []
            lines = open(path).read().split("\n")
            types = {m.group(1) for m in map(TYPE_RE.match, lines) if m}
            current = None
            for line in lines:
                m = LABEL_RE.match(line)
                if m and m.group(1) in types:
                    current = m.group(1)
                    seen[current] += 1
                    if current in feats:
                        # Defined again: a header inline every file gets a copy of, or the same function in
                        # pokediamond's older SDK and ntrtwl's (the older one, read first, is kept)
                        current = None
                        continue
                    feats[current] = {"lib": f"{lib}:{module}", "file": path, "calls": [], "consts": set(),
                                      "insns": 0}
                    funcs_here.append(current)
                    continue
                if current is None:
                    continue
                if END_RE.match(line):
                    current = None
                    continue
                m = CALL_RE.match(line)
                if m and not m.group(2).startswith(".L"):
                    feats[current]["calls"].append(m.group(2))
                m = LONG_RE.match(line)
                if m:
                    v = m.group(1)
                    if re.fullmatch(r"-?\d+", v):
                        feats[current]["consts"].add(int(v) & 0xFFFFFFFF)
                elif INSN_RE.match(line) and not line.strip().startswith("."):
                    feats[current]["insns"] += 1
            order[path] = funcs_here
    # Header inlines: copies in several files of the same set
    per_lib = collections.defaultdict(collections.Counter)
    for path, fs in order.items():
        lib = os.path.basename(os.path.dirname(path))
        for n in fs:
            per_lib[lib][n] += 1
    inline = {n for cnt in per_lib.values() for n, k in cnt.items() if k > 1}
    for n in inline:
        feats.pop(n, None)
    for path in order:
        order[path] = [n for n in order[path] if n not in inline and feats.get(n, {}).get("file") == path]
    names = set(feats)
    for n, f in feats.items():
        f["calls"] = dedup([c for c in f["calls"] if c in names and c != n])
        f["consts"] = frozenset(f["consts"])
        f["regs"] = frozenset(c for c in f["consts"] if IO_LO <= c <= IO_HI)
    pos = {}
    for path, fs in order.items():
        for i, n in enumerate(fs):
            pos[n] = (path, i)
    return feats, order, pos


def dedup(seq):
    out = []
    for x in seq:
        if not out or out[-1] != x:
            out.append(x)
    return out


# ---- DoS -------------------------------------------------------------------------------------------------------------
SIZE_RE = re.compile(r"^(\w+) kind:function\([^)]*size=(0x[0-9a-fA-F]+)\)")
NUM_RE = re.compile(r"^-?(?:0x[0-9a-fA-F]+|\d+)$")


def symbol_sizes(config_dir):
    sizes = {}
    for d, _, files in os.walk(config_dir):
        for fn in files:
            if fn == "symbols.txt":
                for line in open(os.path.join(d, fn)):
                    m = SIZE_RE.match(line)
                    if m:
                        sizes[m.group(1)] = int(m.group(2), 16)
    return sizes


def dos_features(asm_dir, config_dir):
    funcs, calls, words = libsplit.parse(asm_dir)
    sizes = symbol_sizes(config_dir)
    addr = {n: a for n, (a, m) in funcs.items()}
    mod = {n: m for n, (a, m) in funcs.items()}
    game_start = addr["main"]

    def is_lib(n):
        if mod[n] == "main":
            return addr[n] >= LIB_START or addr[n] < game_start
        if mod[n] == "itcm":
            return addr[n] >= ITCM_LIB_START
        return mod[n] == "dtcm"
    D = {}
    for n in funcs:
        if not is_lib(n):
            continue
        consts = set()
        for w in words.get(n, ()):
            if NUM_RE.match(w):
                consts.add(int(w, 0) & 0xFFFFFFFF)
        D[n] = {"addr": addr[n], "module": mod[n], "size": sizes.get(n, 0),
                "calls": dedup([c for c in calls.get(n, []) if c in funcs and c != n]),
                "consts": frozenset(consts), "regs": frozenset(c for c in consts if IO_LO <= c <= IO_HI)}
    need = set()
    for c in funcs:
        if is_lib(c):
            continue
        for t in list(calls.get(c, [])) + list(words.get(c, ())):
            if t in D:
                need.add(t)
    return D, need


# ---- Matching --------------------------------------------------------------------------------------------------------
def align(a, b, score):
    n, m = len(a), len(b)
    if n == 0 or m == 0:
        return []
    S = [[0.0] * (m + 1) for _ in range(n + 1)]
    for i in range(1, n + 1):
        for j in range(1, m + 1):
            s = score(a[i - 1], b[j - 1])
            S[i][j] = max(S[i - 1][j], S[i][j - 1], S[i - 1][j - 1] + s if s > 0 else -1e9)
    pairs = []
    i, j = n, m
    while i > 0 and j > 0:
        s = score(a[i - 1], b[j - 1])
        if s > 0 and S[i][j] == S[i - 1][j - 1] + s:
            pairs.append((i - 1, j - 1))
            i, j = i - 1, j - 1
        elif S[i][j] == S[i - 1][j]:
            i -= 1
        else:
            j -= 1
    return pairs[::-1]


class Matcher:
    def __init__(self, D, C, order, pos):
        self.D, self.C, self.order, self.pos = D, C, order, pos
        self.d2c, self.c2d, self.ev = {}, {}, {}
        df = collections.Counter(c for f in C.values() for c in f["consts"])
        n = len(C)
        self.idf = {c: math.log(n / k) for c, k in df.items()}
        self.by_const = collections.defaultdict(list)
        for name, f in C.items():
            for c in f["consts"]:
                self.by_const[c].append(name)
        self.seq = sorted((f["addr"], d) for d, f in D.items())
        self.index = {d: i for i, (_, d) in enumerate(self.seq)}

    def add(self, d, c, why):
        if d in self.d2c or c in self.c2d or c not in self.C:
            return False
        self.d2c[d], self.c2d[c], self.ev[d] = c, d, why
        return True

    def const_score(self, d, c):
        dc, cc = self.D[d]["consts"], self.C[c]["consts"]
        shared = dc & cc
        if not shared:
            return 0.0
        w = lambda s: sum(self.idf.get(x, 0.0) for x in s)  # noqa: E731
        return w(shared) / max(w(dc | cc), 1e-9) * min(1.0, w(shared) / 6.0)

    def size_ok(self, d, c, lo=0.3, hi=4.0):
        size, insns = self.D[d]["size"], self.C[c]["insns"]
        if not size or not insns:
            return True
        r = size / (4.0 * insns)
        return lo <= r <= hi

    def consistency(self, d, c):
        reach = set(self.C[c]["calls"])
        for x in self.C[c]["calls"]:
            if x in self.C:
                reach.update(self.C[x]["calls"])
        hits = misses = 0
        for x in self.D[d]["calls"]:
            if x in self.d2c:
                if self.d2c[x] in reach:
                    hits += 1
                else:
                    misses += 1
        return hits, misses

    def plausible(self, d, c):
        rd, rc = self.D[d]["regs"], self.C[c]["regs"]
        if rd and rc and not (rd & rc):
            return False
        if not self.size_ok(d, c):
            return False
        nd, nc = len(self.D[d]["calls"]), len(self.C[c]["calls"])
        return nd <= 2 * nc + 3 and nc <= 2 * nd + 3

    def seed_constants(self, threshold=0.45, margin=0.15):
        best_c = collections.defaultdict(lambda: (0.0, None))
        best_d = {}
        for d, f in self.D.items():
            if d in self.d2c or not f["consts"]:
                continue
            cands = {c for x in f["consts"] for c in self.by_const.get(x, ())}
            scored = sorted(((self.const_score(d, c), c) for c in cands if c not in self.c2d), reverse=True)
            if not scored or scored[0][0] < threshold:
                continue
            if len(scored) > 1 and scored[1][0] > scored[0][0] - margin:
                continue
            if not self.size_ok(d, scored[0][1], 0.2, 6.0):
                continue
            best_d[d] = scored[0]
            if scored[0][0] > best_c[scored[0][1]][0]:
                best_c[scored[0][1]] = (scored[0][0], d)
        n = 0
        for d, (v, c) in best_d.items():
            if best_c[c][1] == d and self.add(d, c, f"consts({v:.2f})"):
                n += 1
        return n

    def propagate_calls(self, rnd):
        votes = collections.defaultdict(collections.Counter)
        for d, c in list(self.d2c.items()):
            a, b = self.D[d]["calls"], self.C[c]["calls"]

            def score(x, y):
                if x in self.d2c:
                    return 3.0 if self.d2c[x] == y else 0.0
                if y in self.c2d or x not in self.D or y not in self.C:
                    return 0.0
                return 1.0 + self.const_score(x, y) if self.plausible(x, y) else 0.0
            for i, j in align(a, b, score):
                x, y = a[i], b[j]
                if x not in self.d2c and y not in self.c2d and x in self.D:
                    votes[x][y] += 1
        best_for_c = collections.defaultdict(lambda: (0, None))
        for x, cnt in votes.items():
            for y, v in cnt.items():
                if v > best_for_c[y][0]:
                    best_for_c[y] = (v, x)
        n = 0
        for x, cnt in votes.items():
            (y, v), *rest = cnt.most_common()
            if rest and rest[0][1] == v:
                continue
            if best_for_c[y][1] != x:
                continue
            # One vote alone needs support: constants, or a named callee that agrees, or a leaf on both sides
            if v < 2 and self.const_score(x, y) < 0.2 and self.consistency(x, y)[0] == 0 and \
                    (self.D[x]["calls"] or self.C[y]["calls"]):
                continue
            if self.add(x, y, f"calls(r{rnd},{v})"):
                n += 1
        return n

    def extend_order(self, rnd, max_step=4):
        n = 0
        for d, c in list(self.d2c.items()):
            if c not in self.pos or d not in self.index:
                continue
            path, p = self.pos[c]
            fs = self.order[path]
            for step in (1, -1):
                i = self.index[d] + step
                if not (0 <= i < len(self.seq)):
                    continue
                nd = self.seq[i][1]
                if nd in self.d2c or self.D[nd]["module"] != self.D[d]["module"]:
                    continue
                for k in range(1, max_step + 1):
                    j = p + step * k
                    if not (0 <= j < len(fs)):
                        break
                    cand = fs[j]
                    if cand in self.c2d or not self.plausible(nd, cand):
                        continue
                    hits, misses = self.consistency(nd, cand)
                    if misses > hits:
                        continue
                    cs = self.const_score(nd, cand)
                    if k > 1 and hits == 0 and cs < 0.2:
                        continue
                    if self.add(nd, cand, f"order(r{rnd},k{k},h{hits},c{cs:.2f})"):
                        n += 1
                    break
        return n

    def run(self):
        print(f"  seeds from constants: {self.seed_constants()}")
        for rnd in range(50):
            a = self.propagate_calls(rnd)
            b = self.extend_order(rnd)
            c = self.seed_constants(0.35, 0.12) if not (a or b) else 0
            if not (a or b or c):
                break


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("asm")
    ap.add_argument("libref")
    ap.add_argument("--config", required=True)
    ap.add_argument("--manual")
    ap.add_argument("--out")
    ap.add_argument("--need", action="store_true")
    args = ap.parse_args()
    D, need = dos_features(args.asm, args.config)
    C, order, pos = source_features(args.libref)
    print(f"DoS library functions: {len(D)} ({len(need)} referenced by game code); source functions: {len(C)}")
    m = Matcher(D, C, order, pos)
    by_addr = {f["addr"]: d for d, f in D.items()}
    if args.manual and os.path.exists(args.manual):
        for line in open(args.manual):
            parts = line.split("#")[0].split()
            if len(parts) >= 2 and int(parts[0], 16) in by_addr:
                if not m.add(by_addr[int(parts[0], 16)], parts[1], "manual"):
                    m.ev[by_addr[int(parts[0], 16)]] = "manual-unknown:" + parts[1]
    m.run()
    named = m.d2c
    dsd_named = {d for d in D if not d.startswith("func_")}
    print(f"named {len(named)} of {len(D)}; of the {len(need)} game code references: "
          f"{sum(1 for d in need if d in named or d in dsd_named)}")
    print("  by evidence:", dict(collections.Counter(e.split("(")[0] for d, e in m.ev.items() if d in named)))
    print("  by library:", dict(collections.Counter(C[c]["lib"].split(":")[0] for c in named.values())))
    bad = sorted((D[d]["addr"], c) + m.consistency(d, c) for d, c in named.items())
    bad = [b for b in bad if b[3] > b[2]]
    print(f"  matches whose named callees mostly disagree with the source: {len(bad)}")
    for a, c, h, mi in bad[:15]:
        print(f"    0x{a:08x} {c} hits {h} misses {mi}")
    if args.out:
        with open(args.out, "w") as f:
            for d in sorted(D, key=lambda n: D[n]["addr"]):
                if args.need and d not in need:
                    continue
                c = named.get(d)
                name = c or (d if d in dsd_named else "-")
                lib = C[c]["lib"] if c else "-"
                f.write(f"0x{D[d]['addr']:08x} {D[d]['module']} {'need' if d in need else 'lib '} {name} {lib} "
                        f"{m.ev.get(d, '-')}\n")
        print(f"wrote {args.out}")


if __name__ == "__main__":
    main()
