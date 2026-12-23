#!/usr/bin/env python3
"""Name DoS's library functions by lining them up against pokediamond's libraries in link order (M1b).

pokediamond (pret) links the same NitroSystem, NitroSDK and C library objects in the same order as DoS, built by
the same Metrowerks compiler, a few SDK versions later. Its arm9.lsf gives the object order. Of those objects,
about two thirds are kept as disassembly (arm9/asm/<object>.s) with the original instructions; the rest are
matching C, compiled with clang for reference by build_libref.sh.

DoS's library functions, in address order, are aligned with pokediamond's, in link order, in one global pass
(Needleman-Wunsch with gaps: each side has functions the other lacks). The score of a pair:
- against disassembly: instructions compared with addresses, labels and callee names blanked; identical
  sequences score highest, near-identical ones by similarity;
- against C: shared literal-pool constants (hardware registers above all) and a loose size check.
A second pass names leftover DoS functions whose blanked instructions match exactly one pokediamond function
anywhere (objects linked in another order, TCM code).

    python3 -I tools/decomp/libalign.py <dsd dis dir> <pokediamond dir> <libref dir> --config decomp/config/arm9
        [--out names.txt]

Writes "address name evidence score need|lib" lines: addresses and pokediamond's names only, no ROM data.
"""
import argparse
import collections
import difflib
import math
import os
import re
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import libnames  # noqa: E402
import libsplit  # noqa: E402

FIRST_OBJECT = "NNS_FND_list"
OBJ_RE = re.compile(r"^\s*Object\s+(\S+)\.o\b")
LABEL_TOKEN = re.compile(r"\b(?:\.L_\w+|_[0-9A-Fa-f]{8}|func_\w+|[A-Za-z_][\w$]*_[0-9A-Fa-f]{8}|"
                         r"(?:NNS|NNSi|OS|OSi|MI|MIi|GX|GXS|GXx|G2|G2S|G2x|G3|G3X|G3B|G3C|FX|FS|FSi|CARD|CARDi|"
                         r"PXI|SND|SNDi|CTRDG|CTRDGi|WM|WMi|RTC|RTCi|PM|SPI|TP|MIC|CP|CPi|MATH|STD|VEC|MTX|DGT|"
                         r"OS_|DWC)\w*)\b")
WORD_LINE = re.compile(r"^\s*\.word\s+(\S+)")
NUM = re.compile(r"^-?(?:0x[0-9a-fA-F]+|\d+)$")


REG_ALIAS = {"ip": "r12", "fp": "r11", "sl": "r10", "sb": "r9"}
REG_ALIAS_RE = re.compile(r"\b(ip|fp|sl|sb)\b")
REGLIST_RE = re.compile(r"\{([^}]*)\}")
BRANCH_RE = re.compile(r"^(b|bl|blx)(eq|ne|cs|hs|cc|lo|mi|pl|vs|vc|hi|ls|ge|lt|gt|le|al)? (\S+)$")
LEAD_LABEL_RE = re.compile(r"^[\w.$]+:\s*")
REG_NAMES = {f"r{i}" for i in range(16)} | {"sp", "lr", "pc"}


def reglist(body):
    regs = []
    for part in body.replace(" ", "").split(","):
        m = re.fullmatch(r"r(\d+)-r(\d+)", part)
        regs.extend(f"r{i}" for i in range(int(m.group(1)), int(m.group(2)) + 1)) if m else regs.append(part)
    return "{" + ",".join(regs) + "}"


def normalize(line):
    """One instruction or literal with addresses and names blanked, in one spelling for both disassemblers
    (register aliases, register-list ranges, branch targets); None for anything else."""
    line = line.split(";")[0].split("@")[0].split("//")[0].strip()
    line = LEAD_LABEL_RE.sub("", line)
    if not line or line.startswith((".global", ".section", ".align", ".balign", "arm_func", "thumb_func",
                                    ".type", ".size", ".public", ".extern", ".include")):
        return None
    m = WORD_LINE.match(line)
    if m:
        v = m.group(1)
        return f".word {int(v, 0) & 0xFFFFFFFF:#x}" if NUM.match(v) else ".word L"
    if line.startswith("."):
        return None
    line = re.sub(r"\s+", " ", line)
    line = REG_ALIAS_RE.sub(lambda m: REG_ALIAS[m.group(1)], line)
    line = REGLIST_RE.sub(lambda m: reglist(m.group(1)), line)
    line = re.sub(r"#(-?)(\d+)\b(?!x)", lambda m: f"#{m.group(1)}{int(m.group(2)):#x}", line)
    mn, _, rest = line.partition(" ")
    mn = re.sub(r"(?<=.)(hs)(?=ia|ib|da|db|$|s$|b$|h$)", "cs", mn)
    mn = re.sub(r"(?<=.)(lo)(?=ia|ib|da|db|$|s$|b$|h$)", "cc", mn)
    line = mn + (" " + rest if rest else "")
    m = BRANCH_RE.match(line)
    if m and m.group(3) not in REG_NAMES:
        return f"{'bl' if m.group(1) != 'b' else 'b'}{m.group(2) or ''} L"
    line = re.sub(r"\.L_\w+", "L", line)
    return LABEL_TOKEN.sub("L", line)


def fold_returns(ins):
    """'ldm<c>ia sp!, {..,lr}' then 'bx<c> lr' (interworking return) is the same as popping into pc."""
    out = []
    for x in ins:
        m = re.fullmatch(r"bx(\w*) lr", x)
        if m and out:
            p = re.fullmatch(r"ldm(\w*)ia sp!, \{(.*),lr\}", out[-1]) or re.fullmatch(r"ldm(\w*)ia sp!, \{()lr\}",
                                                                                      out[-1])
            if p and (p.group(1) == m.group(1)):
                regs = p.group(2)
                out[-1] = f"ldm{p.group(1)}ia sp!, {{{regs + ',' if regs else ''}pc}}"
                continue
        out.append(x)
    return out


def parse_disassembly(path, want=None):
    """Functions in file order: name -> (list of normalized lines, list of callee names)."""
    out = collections.OrderedDict()
    cur = None
    for raw in open(path, errors="replace"):
        m = libsplit.START_RE.match(raw)
        if m:
            cur = m.group(2)
            if want is not None and cur not in want:
                cur = None
                continue
            out.setdefault(cur, ([], []))
            continue
        m = libsplit.END_RE.match(raw)
        if m:
            cur = None
            continue
        if cur is None:
            continue
        n = normalize(raw)
        if n is None:
            continue
        out[cur][0].append(n)
        m = libsplit.CALL_RE.match(raw.split(";")[0])
        if m:
            out[cur][1].append(m.group(2))
    for name, (ins, calls) in out.items():
        out[name] = (fold_returns(ins), calls)
    return out


# ---- Reference: pokediamond, in link order --------------------------------------------------------------------------
def reference(pd, libref, keep_order=False):
    arm9 = os.path.join(pd, "arm9")
    objects = []
    started = False
    for line in open(os.path.join(arm9, "arm9.lsf")):
        if re.match(r"^\s*(Overlay|Autoload EXT)\b", line):
            break  # static arm9 and the ITCM/DTCM autoloads only
        m = OBJ_RE.match(line)
        if not m:
            continue
        if m.group(1) == FIRST_OBJECT:
            started = True
        if started and m.group(1) not in objects:
            objects.append(m.group(1))
    C, order, _ = libnames.source_features(libref)
    by_base = collections.defaultdict(list)
    for path in order:
        if "/pdsdk/" in path or "/pdnns/" in path or "/msl/" in path:
            by_base[re.sub(r"\.c$", "", os.path.basename(path)[:-2].split("__")[-1])].append(path)
    ref = []
    missing = []
    for obj in objects:
        asm = os.path.join(arm9, "asm", obj + ".s")
        if os.path.exists(asm):
            for name, (ins, calls) in parse_disassembly(asm).items():
                ref.append({"name": name, "obj": obj, "kind": "asm", "ins": ins, "calls": calls,
                            "size": 4 * len(ins)})
            continue
        paths = by_base.get(obj, [])
        if not paths:
            missing.append(obj)
            continue
        # Some objects DoS lays out in reverse source order (GX.c and GX_vramcnt.c, checked by registers), others
        # in source order: both are offered, one after the other, and the alignment uses whichever fits
        fwd = order[paths[0]]
        for names_in in ((fwd,) if keep_order else (fwd, fwd[::-1])):
            for name in names_in:
                f = C[name]
                ref.append({"name": name, "obj": obj, "kind": "c", "consts": f["consts"], "regs": f["regs"],
                            "size": 4 * f["insns"], "calls": f["calls"]})
    return ref, missing


# ---- DoS ---------------------------------------------------------------------------------------------------------------
def dos_library(asm_dir, config_dir):
    D, need = libnames.dos_features(asm_dir, config_dir)
    want = set(D)
    ins = {}
    raw = {}
    for fn in sorted(os.listdir(asm_dir)):
        if fn.endswith(".s"):
            for name, (lines, calls) in parse_disassembly(os.path.join(asm_dir, fn), want).items():
                ins[name] = lines
                raw[name] = calls
    seq = sorted((n for n in D if D[n]["module"] == "main"), key=lambda n: D[n]["addr"])
    rest = sorted((n for n in D if D[n]["module"] != "main"), key=lambda n: D[n]["addr"])
    for n in D:
        D[n]["ins"] = ins.get(n, [])
        D[n]["rawcalls"] = raw.get(n, [])
        D[n]["size"] = D[n]["size"] or 4 * len(D[n]["ins"])
    return D, need, seq, rest


# ---- Scoring and alignment ---------------------------------------------------------------------------------------------
EXACT = 10.0
ANCHOR = 15.0
PLACEHOLDER = re.compile(r"^(?:sub|func|FUN|thunk|Unk|unk)_|_[0-9A-Fa-f]{8}$")


def propagate(D, ref, names, known):
    """Callees of near-identical pairs: the k-th call of the DoS function is the k-th call of pokediamond's.
    Returns DoS function -> name, for callees all votes agree on."""
    votes = collections.defaultdict(collections.Counter)
    for d, (j, why, s) in names.items():
        r = ref[j]
        if r["kind"] != "asm" or s < 8.0:
            continue
        a, b = D[d]["rawcalls"], r["calls"]
        if len(a) != len(b):
            continue
        for x, y in zip(a, b):
            if x in D and not PLACEHOLDER.search(y):
                votes[x][y] += 1
    out = {}
    taken = set(known.values())
    for x, c in votes.items():
        if len(c) != 1:
            continue
        (y, _), = c.items()
        if known.get(x, y) != y or (y in taken and known.get(x) != y):
            continue
        out[x] = y
    return out


class Scorer:
    def __init__(self, D, ref):
        self.D = D
        self.ref = ref
        df = collections.Counter(c for r in ref if r["kind"] == "c" for c in r["consts"])
        df.update(c for d in D.values() for c in d["consts"])
        self.idf = {c: 1.0 / k for c, k in df.items()}
        self.cache = {}
        self.forced = {}  # DoS function -> reference index, from names passed down calls

    def __call__(self, d, j):
        key = (d, j)
        if d in self.forced:
            return ANCHOR if self.forced[d] == j else 0.0
        if key in self.cache:
            return self.cache[key]
        f, r = self.D[d], self.ref[j]
        s = 0.0
        if r["kind"] == "asm":
            a, b = f["ins"], r["ins"]
            if a == b and a:
                s = EXACT
            elif a and b and 0.7 <= len(a) / len(b) <= 1.43:
                sm = difflib.SequenceMatcher(None, a, b, autojunk=False)
                if sm.real_quick_ratio() >= 0.75 and sm.quick_ratio() >= 0.75:
                    q = sm.ratio()
                    if q >= 0.75:
                        s = 2.0 + 6.0 * (q - 0.75) / 0.25
        elif r["size"] and f["size"]:
            # Against clang's output: size within 2x (link order does most of the work), hardware registers
            # and other rare constants, and a similar number of distinct callees
            q = 1.0 - abs(math.log(f["size"] / r["size"])) / math.log(2.0)
            if q > 0:
                s = q
                if f["regs"] or r["regs"]:
                    s += 3.0 * len(f["regs"] & r["regs"]) / len(f["regs"] | r["regs"]) - (
                        1.0 if not (f["regs"] and r["regs"]) else 0.0)
                shared = f["consts"] & r["consts"]
                if shared:
                    union = f["consts"] | r["consts"]
                    s += 2.0 * sum(self.idf.get(c, 0) for c in shared) / max(
                        1e-9, sum(self.idf.get(c, 0) for c in union))
                nc, rc = len(set(f["calls"])), len(r["calls"])
                if abs(nc - rc) > max(1, rc // 2):
                    s -= 0.5
                s = max(s, 0.0)
        self.cache[key] = s
        return s


def global_align(seq, ref, score, gap=-0.05):
    """Ordered alignment of DoS functions (seq) with reference indexes; returns [(dos name, ref index)]."""
    n, m = len(seq), len(ref)
    NEG = float("-inf")
    prev = [0.0] * (m + 1)
    back = []
    for i in range(1, n + 1):
        cur = [0.0] * (m + 1)
        bi = bytearray(m + 1)
        cur[0] = prev[0] + gap
        bi[0] = 1
        d = seq[i - 1]
        for j in range(1, m + 1):
            best, how = prev[j] + gap, 1
            v = cur[j - 1] + gap
            if v > best:
                best, how = v, 2
            s = score(d, j - 1)
            if s > 0:
                v = prev[j - 1] + s
                if v > best:
                    best, how = v, 3
            cur[j] = best
            bi[j] = how
        back.append(bi)
        prev = cur
    pairs = []
    i, j = n, m
    while i > 0 and j > 0:
        how = back[i - 1][j]
        if how == 3:
            pairs.append((seq[i - 1], j - 1))
            i, j = i - 1, j - 1
        elif how == 1:
            i -= 1
        else:
            j -= 1
    return pairs[::-1]


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("asm_dir")
    ap.add_argument("pokediamond")
    ap.add_argument("libref")
    ap.add_argument("--config", required=True)
    ap.add_argument("--out")
    ap.add_argument("--manual", help="names given by hand: 'address name' lines, taken as fixed")
    ap.add_argument("--min", type=float, default=2.0, help="lowest pair score kept against disassembly")
    ap.add_argument("--cmin", type=float, default=0.5, help="lowest pair score kept against C (clang)")
    args = ap.parse_args()

    ref, missing = reference(args.pokediamond, args.libref)
    D, need, seq, rest = dos_library(args.asm_dir, args.config)
    print(f"pokediamond: {len(ref)} functions in link order ({sum(r['kind'] == 'asm' for r in ref)} from "
          f"disassembly); objects without a source: {missing or 'none'}")
    print(f"DoS: {len(seq)} library functions in main, {len(rest)} in TCM; game code references {len(need)}")

    score = Scorer(D, ref)
    ref_index = {}
    for j, r in enumerate(ref):
        ref_index.setdefault(r["name"], j)
    by_addr = {D[n]["addr"]: n for n in D}
    manual = {}
    if args.manual:
        for line in open(args.manual):
            f = line.split("#")[0].split()
            if len(f) >= 2:
                d = by_addr[int(f[0], 16)]
                manual[d] = f[1]
                # The reversed copy of a C object comes second: anchor manual names there when both exist
                js = [j for j, r in enumerate(ref) if r["name"] == f[1]]
                if js and d in seq:
                    score.forced[d] = js[-1]
    called = dict(manual)  # DoS function -> name, passed down calls (and the manual names)
    for rnd in range(6):
        names = {}
        for d, j in global_align(seq, ref, score):
            s = score(d, j)
            if s >= (args.min if ref[j]["kind"] == "asm" else args.cmin):
                names[d] = (j, "call" if s == ANCHOR else "exact" if s == EXACT else ref[j]["kind"], s)
        known = {d: ref[j]["name"] for d, (j, _, _) in names.items()}
        known.update(called)
        new = {x: y for x, y in propagate(D, ref, names, known).items() if x not in called}
        print(f"  round {rnd}: aligned {len(names)}, names passed down calls: {len(new)} new")
        if not new:
            break
        called.update(new)
        for x, y in new.items():
            if y in ref_index and x in seq:
                score.forced[x] = ref_index[y]

    # Second pass: exact blanked-instruction matches that are unique on both sides
    by_ins = collections.defaultdict(list)
    for j, r in enumerate(ref):
        if r["kind"] == "asm" and len(r["ins"]) >= 4:
            by_ins[tuple(r["ins"])].append(j)
    dos_by_ins = collections.Counter(tuple(D[d]["ins"]) for d in D)
    used = {j for j, _, _ in names.values()}
    for d in seq + rest:
        if d in names:
            continue
        key = tuple(D[d]["ins"])
        js = [j for j in by_ins.get(key, []) if j not in used]
        if len(js) == 1 and dos_by_ins[key] == 1:
            names[d] = (js[0], "unique", EXACT)
            used.add(js[0])

    # Reference names that two DoS functions got: keep the better
    taken = {}
    for d, (j, why, s) in sorted(names.items(), key=lambda kv: -kv[1][2]):
        if ref[j]["name"] in taken:  # by name: each C object is offered in both orders
            continue
        taken[ref[j]["name"]] = d
    names = {d: names[d] for d in taken.values()}
    # Runs of unnamed DoS functions between two named ones, against pokediamond's functions between the same
    # two: the same count, sizes within 2.5x pair by pair, pair them in order
    pos_of = {d: j for d, (j, _, _) in names.items()}
    anchors = [(i, pos_of[d]) for i, d in enumerate(seq) if d in pos_of]
    gap_filled = 0
    for (i0, j0), (i1, j1) in zip(anchors, anchors[1:]):
        dd, rr = seq[i0 + 1:i1], list(range(j0 + 1, j1))
        if not dd or len(dd) != len(rr) or len(dd) > 12:
            continue
        if all(ref[j]["size"] and 0.4 <= D[d]["size"] / ref[j]["size"] <= 2.5 for d, j in zip(dd, rr)):
            for d, j in zip(dd, rr):
                names[d] = (j, "gap", 0.0)
                gap_filled += 1
    print(f"  runs between anchors paired in order: {gap_filled}")
    # Shorter runs than pokediamond's (the linker strips functions nothing calls): an ordered alignment inside
    # the run, on size and registers alone. Weaker evidence, marked "gap?".
    pos_of = {d: j for d, (j, _, _) in names.items()}
    anchors = [(i, pos_of[d]) for i, d in enumerate(seq) if d in pos_of]
    weak = 0

    def size_score(d, j):
        f, r = D[d], ref[j]
        if not (f["size"] and r["size"]):
            return 0.0
        q = 1.0 - abs(math.log(f["size"] / r["size"])) / math.log(2.0)
        if r["kind"] == "c" and (f["regs"] or r["regs"]):
            q += 2.0 * len(f["regs"] & r["regs"]) / len(f["regs"] | r["regs"]) - 1.0
        return q if q > 0.3 else 0.0
    for (i0, j0), (i1, j1) in zip(anchors, anchors[1:]):
        dd, rr = seq[i0 + 1:i1], list(range(j0 + 1, j1))
        if not dd or len(dd) >= len(rr) or len(rr) > 40:
            continue
        sub = [ref[j] for j in rr]
        for d, k in global_align(dd, sub, lambda d, k: size_score(d, rr[k])):
            names[d] = (rr[k], "gap?", 0.0)
            weak += 1
    print(f"  shorter runs aligned on size: {weak}")
    rank = {"manual": -1, "exact": 0, "unique": 0, "call": 1, "asm": 2, "c": 3, "gap": 4, "gap?": 5}
    final, used_names = {}, set()
    for d, (j, why, s) in sorted(names.items(), key=lambda kv: (rank[kv[1][1]], -kv[1][2])):
        if ref[j]["name"] not in used_names:
            used_names.add(ref[j]["name"])
            final[d] = (ref[j]["name"], ref[j]["obj"], why, s)
    for d, y in manual.items():
        for x in [x for x, v in final.items() if v[0] == y and x != d]:
            del final[x]
        final[d] = (y, final.get(d, (y, "?"))[1] if final.get(d, (None,))[0] == y else "?", "manual", ANCHOR)
    for x, y in called.items():
        if x not in final and y not in {v[0] for v in final.values()}:
            final[x] = (y, "?", "call", ANCHOR)

    # Check each name against its callees: the DoS callees already named should be among the reference's callees,
    # and against C, the hardware registers should agree
    ref_calls = collections.defaultdict(set)
    ref_regs = {}
    for r in ref:
        ref_calls[r["name"]].update(r["calls"])
        if r["kind"] == "c":
            ref_regs[r["name"]] = r["regs"]
    check = {}
    for d, (name, obj, why, s) in final.items():
        hits = misses = 0
        for c in set(D[d]["rawcalls"]):
            if c in final and c != d and ref_calls.get(name):
                if final[c][0] in ref_calls[name]:
                    hits += 1
                else:
                    misses += 1
        # clang often builds a register address without a literal, so only registers on both sides that
        # share nothing count against a name; names set by hand carry their own evidence
        rr = ref_regs.get(name, frozenset())
        regs_ok = not (rr and D[d]["regs"]) or bool(rr & D[d]["regs"])
        if why == "manual":
            check[d] = "ok"
            continue
        check[d] = "ok" if not misses and regs_ok else f"check(calls {hits}/{hits + misses}{'' if regs_ok else ', regs'})"
    ev = collections.Counter(why for _, _, why, _ in final.values())
    for kind in ("ok", "check"):
        print(f"  {kind}: {sum(1 for d in final if check[d].startswith(kind))} "
              f"({sum(1 for d in final if check[d].startswith(kind) and d in need)} referenced by game code)")
    got_need = sum(1 for d in final if d in need)
    print(f"named {len(final)} of {len(D)}; of the {len(need)} game code references: {got_need}")
    print(f"  by evidence: {dict(ev)}")
    if args.out:
        with open(args.out, "w") as f:
            for d in sorted(final, key=lambda n: (D[n]["module"] != "main", D[n]["addr"])):
                name, obj, why, s = final[d]
                f.write(f"{D[d]['addr']:#010x} {name} {why} {s:.2f} {'need' if d in need else 'lib'} {obj} "
                        f"{check[d]}\n")
        print(f"wrote {args.out}")


if __name__ == "__main__":
    main()
