#!/usr/bin/env python3
"""Name PoR's library functions after DoS's named ones (DoS decomp/config), by their instructions.

Code built from the same library source by the same compiler is the same instructions in both games, apart from the
addresses it refers to. Both disassemblies (dsd dis) are read with tools/decomp/libalign.py's normalization, which
blanks addresses, labels and names. Matching runs in four passes:
  exact    the blanked instructions are the same and occur once in each game (at least 4 instructions);
  ordered  the same instructions occur more than once, and only one of the copies lies between the PoR images of
           the nearest exact matches below and above it in DoS (the linker keeps the libraries' order);
  near     no copy is the same; the most similar PoR function in that window (difflib ratio >= --near, length within
           25%, clearly ahead of the next best);
  call     the k-th call of a matched pair whose call lists have the same length names the k-th callee, when every
           vote agrees.
Passes repeat until nothing new is found. Each name is then checked against its callees: those already named on the
PoR side must be the DoS function's callees.

    python3 -I tools/decomp/dosmatch.py <PoR dis dir> <DoS dis dir> --por-config decomp/config/arm9
        --dos-config <DoS>/decomp/config/arm9 [--glue <DoS glue.txt>] [--out names.txt] [--pairs pairs.txt]

--out writes apply_libnames.py's format ("address name evidence score need|lib object check"); --pairs every DoS
address -> PoR address pair. Both hold addresses and library names only, no ROM data.
"""
import argparse
import collections
import difflib
import os
import re
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import libalign  # noqa: E402
import libsplit  # noqa: E402

SYM_RE = re.compile(r"^(\S+) kind:function(?:\(([^)]*)\))? addr:0x([0-9a-fA-F]+)")
PLACEHOLDER = re.compile(r"^(func|_dsd|data|bss)_|^main$")
GLUE_RE = re.compile(r"^\s+(patch|veneer) (\S+) 0x([0-9a-f]+)")


def load(asm_dir):
    """name -> {addr, module, ins, calls}, for every function in a dsd disassembly"""
    funcs, _, _ = libsplit.parse(asm_dir)
    out = {}
    for fn in sorted(os.listdir(asm_dir)):
        if fn.endswith(".s"):
            for name, (ins, calls) in libalign.parse_disassembly(os.path.join(asm_dir, fn)).items():
                if name in funcs:
                    a, m = funcs[name]
                    out[name] = {"addr": a, "module": m, "ins": ins, "calls": calls}
    return out


def window(f, d_sorted, d_pos, img, P, p_sorted):
    """PoR functions between the PoR images of the nearest matched DoS functions below and above f (same module)"""
    seq = d_sorted[f["module"]]
    i = d_pos[f["name"]]
    lo = next((img[seq[k]] for k in range(i - 1, -1, -1) if seq[k] in img), None)
    hi = next((img[seq[k]] for k in range(i + 1, len(seq)) if seq[k] in img), None)
    if lo is None or hi is None or P[lo]["module"] != P[hi]["module"] or P[lo]["addr"] >= P[hi]["addr"]:
        return None
    mod = p_sorted[P[lo]["module"]]
    a, b = P[lo]["addr"], P[hi]["addr"]
    return [n for n in mod if a < P[n]["addr"] < b]


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("por_asm")
    ap.add_argument("dos_asm")
    ap.add_argument("--por-config", required=True)
    ap.add_argument("--dos-config", required=True)
    ap.add_argument("--glue")
    ap.add_argument("--near", type=float, default=0.85)
    ap.add_argument("--out")
    ap.add_argument("--pairs")
    a = ap.parse_args()

    P, D = load(a.por_asm), load(a.dos_asm)
    for n, f in P.items():
        f["name"] = n
    for n, f in D.items():
        f["name"] = n
    named = [n for n in D if not PLACEHOLDER.search(n)]
    # The glue's functions that the DoS decomp left unnamed (patched by address) are wanted too
    glue = []
    if a.glue:
        by_addr = {f["addr"]: n for n, f in D.items()}
        for line in open(a.glue):
            m = GLUE_RE.match(line)
            if m:
                addr = int(m.group(3), 16) & ~1
                if addr in by_addr:
                    glue.append((m.group(1), m.group(2), by_addr[addr]))
        named += [d for _, _, d in glue if PLACEHOLDER.search(d)]
    named = sorted(set(named), key=lambda n: (D[n]["module"], D[n]["addr"]))

    p_by_key = collections.defaultdict(list)
    for n, f in P.items():
        p_by_key[tuple(f["ins"])].append(n)
    d_key_count = collections.Counter(tuple(f["ins"]) for f in D.values())
    d_sorted = collections.defaultdict(list)
    for n in sorted(D, key=lambda n: D[n]["addr"]):
        d_sorted[D[n]["module"]].append(n)
    d_pos = {n: i for seq in d_sorted.values() for i, n in enumerate(seq)}
    p_sorted = collections.defaultdict(list)
    for n in sorted(P, key=lambda n: P[n]["addr"]):
        p_sorted[P[n]["module"]].append(n)

    img, why, score = {}, {}, {}  # DoS name -> PoR name, evidence, similarity
    taken = set()

    def take(d, p, w, s):
        img[d], why[d], score[d] = p, w, s
        taken.add(p)

    # exact, unique on both sides
    for d in named:
        key = tuple(D[d]["ins"])
        ps = p_by_key.get(key, [])
        if len(key) >= 4 and len(ps) == 1 and d_key_count[key] == 1 and ps[0] not in taken:
            take(d, ps[0], "exact", 1.0)

    # The BIOS calls (a SWI and a return, below the game's NitroMain): the same instructions, once in that block
    d_main, p_main = D["main"]["addr"], P["main"]["addr"]
    for d in named:
        f = D[d]
        if d in img or f["module"] != "main" or f["addr"] >= d_main or not any("svc" in x or "swi" in x for x in f["ins"]):
            continue
        ps = [p for p in p_by_key.get(tuple(f["ins"]), []) if P[p]["module"] == "main" and P[p]["addr"] < p_main]
        if len(ps) == 1 and ps[0] not in taken:
            take(d, ps[0], "exact", 1.0)

    for rnd in range(8):
        before = len(img)
        # ordered: one copy of the same instructions in the window
        for d in named:
            if d in img:
                continue
            key = tuple(D[d]["ins"])
            if not key or key not in p_by_key:
                continue
            w = window(D[d], d_sorted, d_pos, img, P, p_sorted)
            if w is None:
                continue
            ws = set(w)
            ps = [p for p in p_by_key[key] if p in ws and p not in taken]
            if len(ps) == 1:
                take(d, ps[0], "ordered", 1.0)
        # near: the most similar function in the window
        for d in named:
            if d in img or len(D[d]["ins"]) < 4:
                continue
            w = window(D[d], d_sorted, d_pos, img, P, p_sorted)
            if not w or len(w) > 300:
                continue
            x = D[d]["ins"]
            best = []
            for p in w:
                if p in taken:
                    continue
                y = P[p]["ins"]
                if not y or not 0.75 <= len(x) / len(y) <= 1.33:
                    continue
                sm = difflib.SequenceMatcher(None, x, y, autojunk=False)
                if sm.real_quick_ratio() < a.near or sm.quick_ratio() < a.near:
                    continue
                r = sm.ratio()
                if r >= a.near:
                    best.append((r, p))
            best.sort(reverse=True)
            if best and (len(best) == 1 or best[0][0] - best[1][0] >= 0.05):
                take(d, best[0][1], "near", best[0][0])
        # call: callees of matched pairs with call lists of the same length
        votes = collections.defaultdict(collections.Counter)
        for d, p in img.items():
            if score[d] < 0.9:
                continue
            cd, cp = D[d]["calls"], P[p]["calls"]
            if len(cd) != len(cp):
                continue
            for x, y in zip(cd, cp):
                if x in D and y in P:
                    votes[x][y] += 1
        for x, c in votes.items():
            if x in img or len(c) != 1:
                continue
            (y, _), = c.items()
            if y not in taken:
                take(x, y, "call", 1.0)
                if x not in named:
                    named.append(x)
        if len(img) == before:
            break

    # The check: PoR callees already named must be DoS callees' images
    check = {}
    for d, p in img.items():
        dc = {img[c] for c in D[d]["calls"] if c in img}
        bad = [c for c in set(P[p]["calls"]) if c in taken and c != p and c not in dc]
        check[d] = "ok" if not bad else f"check(calls {len(bad)})"
        if why[d] == "near" and score[d] < 0.9 and check[d] == "ok":
            check[d] = "check(near)"

    # Game code's references, PoR side: the matched functions that unmatched code in main below the lowest matched
    # address of the long run (or in an overlay) calls or loads
    lib_p = set(img.values())
    _, calls, words = libsplit.parse(a.por_asm)
    need = set()
    for c in P:
        if c in lib_p:
            continue
        for t in list(calls.get(c, [])) + list(words.get(c, ())):
            if t in lib_p:
                need.add(t)

    ev = collections.Counter(why.values())
    dn = [d for d in named if not PLACEHOLDER.search(d)]
    print(f"DoS: {len(dn)} named functions (+{len(named) - len(dn)} unnamed glue functions); PoR: {len(P)} functions")
    print(f"matched {len(img)}: " + ", ".join(f"{k} {v}" for k, v in ev.most_common()))
    near = [score[d] for d in img if why[d] == "near"]
    if near:
        print(f"  near: >=0.95 {sum(s >= 0.95 for s in near)}, 0.90-0.95 {sum(0.9 <= s < 0.95 for s in near)}, "
              f"<0.90 {sum(s < 0.9 for s in near)}")
    print(f"  checked ok {sum(v == 'ok' for v in check.values())}, to check {sum(v != 'ok' for v in check.values())}")
    print(f"  PoR modules: {dict(collections.Counter(P[p]['module'] for p in img.values()))}")
    print(f"  referenced by PoR's other code: {sum(1 for p in img.values() if p in need)}")
    if glue:
        kinds = collections.Counter()
        missing = []
        for k, gname, d in glue:
            hit = d in img
            kinds[(k, hit, why.get(d, "-"))] += 1
            if not hit:
                missing.append(f"{gname}")
        for k in ("patch", "veneer"):
            tot = sum(v for (kk, _, _), v in kinds.items() if kk == k)
            got = {w: v for (kk, h, w), v in kinds.items() if kk == k and h}
            print(f"DoS glue {k}es: {tot}, found {sum(got.values())} {got}")
        print(f"  glue not found: {' '.join(missing)}")
    if a.out:
        lines = []
        for d, p in img.items():
            name = d if not PLACEHOLDER.search(d) else None
            if name is None:
                continue
            lines.append((P[p]["module"] != "main", P[p]["addr"],
                          f"{P[p]['addr']:#010x} {name} {why[d]} {score[d]:.2f} {'need' if p in need else 'lib'} "
                          f"dos:{D[d]['addr']:#010x} {check[d]}"))
        with open(a.out, "w") as f:
            f.writelines(t + "\n" for _, _, t in sorted(lines))
        print(f"wrote {a.out}")
    if a.pairs:
        with open(a.pairs, "w") as f:
            for d, p in sorted(img.items(), key=lambda kv: D[kv[0]]["addr"]):
                f.write(f"{D[d]['addr']:#010x} {P[p]['addr']:#010x} {d} {why[d]} {score[d]:.2f} {check[d]}\n")


if __name__ == "__main__":
    main()
