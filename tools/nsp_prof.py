#!/usr/bin/env python3
"""Where the native build's CPU time goes: the samples of a run_dos.sh measure (dos-<time>.profile, tools/pcprof.c) by
part and by function.

    nsp_prof.py <file.profile> <folder with the packaged nsp-armhf and por_module.so> [--top N]

The folder holds the unstripped builds of the same run (~/por-mister/src), and the MiSTer's libc as libc.so.6 if its
samples are to be named. The game's own code gets its
names from decomp/config (an address in an overlay can belong to several: it is given as ov?:address)."""
import argparse, bisect, collections, pathlib, re, subprocess

ap = argparse.ArgumentParser()
ap.add_argument("profile"), ap.add_argument("folder", type=pathlib.Path), ap.add_argument("--top", type=int, default=45)
a = ap.parse_args()
repo = pathlib.Path(__file__).resolve().parent.parent


class Names:
    def __init__(self, rows):
        rows = sorted(set(rows))
        self.at, self.name = [r[0] for r in rows], [r[1] for r in rows]

    def __call__(self, address):
        i = bisect.bisect_right(self.at, address) - 1
        return self.name[i] if i >= 0 else hex(address)


def nm(path, dynamic=False):
    out = subprocess.run(["nm", "--defined-only"] + ["-D"] * dynamic + [str(path)], capture_output=True, text=True).stdout
    rows = [l.split() for l in out.splitlines()]
    return Names((int(r[0], 16) & ~1, r[2]) for r in rows if len(r) == 3 and r[1] in "tTwW" and r[2][0] != "$")


def segments(path):
    """file offset, size, address of what is loaded"""
    out = subprocess.run(["readelf", "-lW", str(path)], capture_output=True, text=True).stdout
    return [tuple(int(x, 16) for x in m) for m in re.findall(r"LOAD\s+0x(\w+) 0x(\w+) 0x\w+ 0x(\w+)", out)]


def game(*files):
    rows = []
    for f in files:
        for m in re.finditer(r"^(\S+) kind:function\S* addr:0x(\w+)", (repo / "decomp/config/arm9" / f).read_text(), re.M):
            rows.append((int(m[2], 16), m[1]))
    return Names(rows)


head, maps, pcs = [], [], []
for line in open(a.profile):
    if line.startswith("# map "):
        m = re.match(r"# map (\w+)-(\w+) \S+ (\w+) \S+ \S+\s+(.*)", line)
        maps.append((int(m[1], 16), int(m[2], 16), int(m[3], 16), pathlib.Path(m[4].strip()).name))
    elif line.startswith("#"):
        head.append(line.strip())
    elif line.strip():
        pcs.append(int(line, 16))

host, module = nm(a.folder / "nsp-armhf"), nm(a.folder / "por_module.so")
offsets = {"por_module.so": segments(a.folder / "por_module.so")}
# The MiSTer's libc, if it is in the folder as libc.so.6: its exported names (it is stripped)
libc_file = a.folder / "libc.so.6"
libc = nm(libc_file, dynamic=True) if libc_file.exists() else None
if libc: offsets["libc"] = segments(libc_file)
# The host is linked at a fixed address: code at its executable segment
flags = subprocess.run(["readelf", "-lW", str(a.folder / "nsp-armhf")], capture_output=True, text=True).stdout
code = re.search(r"LOAD\s+0x\w+ 0x(\w+) 0x\w+ 0x(\w+) 0x\w+ R E", flags)
host_code = int(code[1], 16), int(code[1], 16) + int(code[2], 16)
arm9 = game("symbols.txt", "itcm/symbols.txt")
MAIN_END = 0x0219E000  # the overlays start past it
parts, functions, second = collections.Counter(), collections.Counter(), collections.Counter()
for pc in pcs:
    core, pc = pc & 1, pc & ~1  # bit 0: the core
    if 0x01FF0000 <= pc < 0x01FF8000:
        part, name = "game", "jumps to the module"
    elif host_code[0] <= pc < host_code[1]:
        part, name = "host", host(pc)
    elif 0x01FF8000 <= pc < 0x02800000:
        part = "game"
        name = arm9(pc) if pc < MAIN_END else f"ov?:{pc & ~0xff:#x}"
    else:
        lo, hi, off, lib = next((m for m in maps if m[0] <= pc < m[1]), (0, 0, 0, "kernel or other"))
        if lib == "por_module.so":
            at = pc - lo + off
            address = next((at - o + v for o, v, s in offsets[lib] if o <= at < o + s), at)
            part, name = "module", module(address)
        elif libc and lib.startswith("libc"):
            at = pc - lo + off
            address = next((at - o + v for o, v, s in offsets["libc"] if o <= at < o + s), at)
            part, name = lib, libc(address)
        else:
            part = name = lib
    parts[part] += 1
    second["all samples"] += core
    second[part] += core
    second[f"{part}: {name}"] += core
    functions[f"{part}: {name}"] += 1
print("\n".join(head))
print(f"on the second core: {100 * second['all samples'] / len(pcs):.1f}%; the last column is each row's share there")
for table, top in ((parts, 20), (functions, a.top)):
    print()
    for k, v in table.most_common(top):
        print(f"{100 * v / len(pcs):6.2f}% {v:7d} {100 * second[k] / v:4.0f}%  {k}")
