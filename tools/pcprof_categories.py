#!/usr/bin/env python3
"""Group pcprof samples into categories (game code vs emulation layers).
Usage: python3 pcprof_categories.py samples.txt unstripped_binary [symbolizer]"""
import collections, re, subprocess, sys
sys.path.insert(0, __file__.rsplit('/', 1)[0])
from pcprof_report import parse

CATS = [
    ("game ARM9 native (dos_arm9_* / dosprom_arm9_*)", r"^dos(prom)?_arm9_"),
    ("game ARM7 native (dos_arm7_* / dosprom_arm7_*)", r"^dos(prom)?_arm7_"),
    ("BIOS native (freebios_*)", r"^freebios_"),
    ("interpreter / tier3 / decode", r"armv4t::|armv5|tier3|Interpreter|Decoder|cond_passes|eval_op2"),
    ("dispatch / link / lookup", r"dispatch|lookup_static|resolve\(|runtime_call|NdsLinkSlot|link_slot|should_return|should_yield"),
    ("memory bus / provenance / coverage", r"^bus_|provenance|coverage|exec_page|nds_has_bank|StaticGuard|arm7_region|access_cycles|publish_fast"),
    ("cycle accounting / scheduler", r"cycle|scheduler|run_slice|next_scheduled|insn_retired|refill"),
    ("devices (timers, dma, io, spu, rtc, wifi, display)", r"^nds_(tick|dma|io|run_system|wifi|video|spu|rtc|irq|timer)|ipc|fifo"),
    ("3D soft renderer (melonDS)", r"SoftRenderer|GPU3D|gpu3d|melonDS"),
    ("2D renderer", r"render_engine_line|decode_text|render_obj|compose|gpu2d|LineJob"),
    ("startup only (hash, ROM read, mod audit)", r"process_block|istreambuf|dos_nds_|sha1|strcoll"),
]

def main():
    samples, binary = sys.argv[1], sys.argv[2]
    sym = sys.argv[3] if len(sys.argv) > 3 else "llvm-symbolizer-20"
    base, maps, pcs, header = parse(samples)
    exe = next(n for lo, hi, n in maps if n.endswith("nds_runner"))
    lo_hi = [(lo, hi) for lo, hi, n in maps if n == exe]
    in_exe = collections.Counter(pc - base for pc in pcs if any(lo <= pc < hi for lo, hi in lo_hi))
    offs = sorted(in_exe)
    out = subprocess.run([sym, "--obj", binary, "--functions=linkage", "--demangle", "--no-inlines"],
                         input="".join(f"0x{o:x}\n" for o in offs), capture_output=True, text=True).stdout
    blocks = [b for b in out.split("\n\n") if b.strip()]
    cat = collections.Counter()
    for o, b in zip(offs, blocks):
        name = b.split("\n")[0]
        for label, rx in CATS:
            if re.search(rx, name):
                cat[label] += in_exe[o]; break
        else:
            cat["other runtime"] += in_exe[o]
    total = len(pcs)
    cat["shared libraries (libgcc division, libc, SDL, pthread)"] = total - sum(in_exe.values())
    for h in header: print(h)
    for label, n in cat.most_common():
        print(f"{100.0 * n / total:6.2f}%  {n:7d}  {label}")

main()
