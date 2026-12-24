#!/usr/bin/env python3
"""PoR's rooms whose entity lists hold a boss, and how many rooms each sector has, for run_por.sh tour (TOUR_ROOMS).

    por_rooms.py <decomp/extracted>

It reads the player's own extracted ROM (tools/decomp), as DSVEdit reads rooms (LagoLunatic/DSVEdit, MIT): the area
list at 0x020DF36C, each area's sector pointers, each sector's room pointers (its room overlay loaded, DSVEdit's
AREA_INDEX_TO_OVERLAY_INDEX), each room's entity list (word 5 of its 32 bytes; 12-byte entities to x = 0x7FFF), and
enemies (type 1) of the boss IDs 0x81-0x9A. Prints <area>:<sector>:<room> for each."""
import sys, struct, re
X = sys.argv[1]
arm9 = open(X + '/arm9/arm9.bin', 'rb').read()
ov = {}
cur = None
for l in open(X + '/arm9_overlays/overlays.yaml'):
    m = re.match(r'\s*- id: (\d+)', l)
    if m: cur = {'id': int(m.group(1))}; ov[cur['id']] = cur
    m = re.match(r'\s*(base_address|code_size|file_name): (\S+)', l)
    if m and cur is not None: cur[m.group(1)] = m.group(2)
AREA_OV = {0: list(range(78, 91)), 1: [93, 94, 95], 2: [104, 105, 106], 3: [91, 92], 4: [102, 103], 5: [96, 97, 98],
           6: [107, 108], 7: [99, 100, 101], 8: [109, 110, 111, 112], 9: [113], 10: [114, 114, 114], 11: [115], 12: [117]}
NAMES = {0: "Dracula's Castle", 1: "City of Haze", 2: "13th Street", 3: "Sandy Grave", 4: "Forgotten City",
         5: "Nation of Fools", 6: "Burnt Paradise", 7: "Forest of Doom", 8: "Dark Academy", 9: "Nest of Evil",
         10: "Boss Rush", 11: "Lost Gallery", 12: "Epilogue"}
BOSS = {0x86: 'Doppelganger', 0x8A: 'Dullahan', 0x8B: 'Behemoth', 0x8C: 'Keremet', 0x8D: 'Astarte', 0x8E: 'Legion',
        0x8F: 'Dagon', 0x90: 'Death', 0x91: 'Stella', 0x92: 'Loretta', 0x93: 'Brauner', 0x94: 'The Creature',
        0x95: 'Werewolf', 0x96: 'Medusa', 0x97: 'Mummy Man', 0x98: "Whip's Memory", 0x99: 'Dracula'}
segs = [(0x02000000, arm9)]
def loaded(extra):
    return [extra] + segs if extra else segs
def ovseg(i):
    o = ov[i]; return (int(o['base_address']), open(X + '/arm9_overlays/' + o['file_name'], 'rb').read())
def rd(mem, a, n):
    for base, data in mem:
        if base <= a and a + n <= base + len(data): return data[a - base:a - base + n]
    return None
def u32(mem, a):
    b = rd(mem, a, 4); return struct.unpack('<I', b)[0] if b else None
isp = lambda p: p is not None and 0x02000000 <= p < 0x02400000
# the area list may sit in an overlay too: try arm9 alone first
for area in range(13):
    mem0 = segs
    ap = u32(mem0, 0x020DF36C + area * 4)
    if not isp(ap): print('area', area, 'pointer?', ap); continue
    s = 0
    while True:
        sp = u32(mem0, ap + s * 4)
        if not isp(sp): break
        nxt = u32(mem0, ap + (s + 1) * 4)
        ovs = AREA_OV[area]; mem = loaded(ovseg(ovs[s])) if s < len(ovs) else mem0
        r = 0
        while True:
            off = sp + r * 4
            if isp(nxt) and off == nxt: break
            rp = u32(mem, off)
            if not isp(rp): break
            ents = u32(mem, rp + 20); found = []; n = 0
            while isp(ents) and n < 200:
                e = rd(mem, ents + n * 12, 12)
                if not e: break
                x, y, uid, typ, sub, b8, va, vb = struct.unpack('<hhBBBBHH', e)
                if x == 0x7FFF: break
                if typ == 1 and 0x81 <= sub <= 0x9A: found.append('%s(0x%02x) at %d,%d' % (BOSS.get(sub, '?'), sub, x, y))
                n += 1
            if found: print('%d:%d:%d  %-18s %s' % (area, s, r, NAMES[area], '; '.join(found)))
            r += 1
        print("  sector %d:%d has %d rooms" % (area, s, r)); s += 1
    print('area %d: %d sectors' % (area, s))
