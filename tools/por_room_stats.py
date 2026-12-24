#!/usr/bin/env python3
"""Every room of PoR with its size, its entities and its layers' opacity, to choose rooms for run_por.sh tour.

    por_room_stats.py <decomp/extracted>

It reads the player's own extracted ROM (tools/decomp) as por_rooms.py does, by DSVEdit's layout (LagoLunatic/DSVEdit,
MIT, dsvlib/room.rb and layer.rb): a room is 32 bytes, word 2 its layer list (4 entries of 16 bytes: z index, scroll
mode, opacity, -, width and height in pixels, gfx page, palette offset, -, metadata pointer; the metadata starts with
the width and height in screens), word 5 its entity list (12 bytes each: x, y, uid, type, subtype, ...; ends at
x = 0x7FFF). Type 1 is an enemy (bosses 0x81-0x9A), 2 a special object. An opacity under 0x1F is a translucent layer.
One line a room: area:sector:room, screens (the largest layer's width x height), enemies, all entities, translucent
layers as opacity values."""
import sys, struct, re
X = sys.argv[1]
arm9 = open(X + '/arm9/arm9.bin', 'rb').read()
ov, cur = {}, None
for l in open(X + '/arm9_overlays/overlays.yaml'):
    m = re.match(r'\s*- id: (\d+)', l)
    if m: cur = {'id': int(m.group(1))}; ov[cur['id']] = cur
    m = re.match(r'\s*(base_address|code_size|file_name): (\S+)', l)
    if m and cur is not None: cur[m.group(1)] = m.group(2)
AREA_OV = {0: list(range(78, 91)), 1: [93, 94, 95], 2: [104, 105, 106], 3: [91, 92], 4: [102, 103], 5: [96, 97, 98],
           6: [107, 108], 7: [99, 100, 101], 8: [109, 110, 111, 112], 9: [113], 10: [114, 114, 114], 11: [115], 12: [117]}
segs = [(0x02000000, arm9)]
def ovseg(i):
    o = ov[i]; return (int(o['base_address']), open(X + '/arm9_overlays/' + o['file_name'], 'rb').read())
def rd(mem, a, n):
    for base, data in mem:
        if base <= a and a + n <= base + len(data): return data[a - base:a - base + n]
    return None
def u32(mem, a):
    b = rd(mem, a, 4); return struct.unpack('<I', b)[0] if b else None
isp = lambda p: p is not None and 0x02000000 <= p < 0x02400000
for area in range(13):
    ap = u32(segs, 0x020DF36C + area * 4)
    if not isp(ap): continue
    s = 0
    while True:
        sp = u32(segs, ap + s * 4)
        if not isp(sp): break
        nxt = u32(segs, ap + (s + 1) * 4)
        ovs = AREA_OV[area]; mem = [ovseg(ovs[s])] + segs if s < len(ovs) else segs
        r = 0
        while True:
            off = sp + r * 4
            if isp(nxt) and off == nxt: break
            rp = u32(mem, off)
            if not isp(rp): break
            size, clear = 0, []
            layers = u32(mem, rp + 8)
            for i in range(4):
                e = rd(mem, layers + i * 16, 16) if isp(layers) else None
                if not e: break
                z, scroll, opacity, _, wpx, hpx, page, pal, unk, meta = struct.unpack('<BBBBHHBBHI', e)
                if not isp(meta): continue
                md = rd(mem, meta, 2)
                if md and 0 < md[0] <= 15 and 0 < md[1] <= 15:
                    size = max(size, md[0] * md[1]); wh = (md[0], md[1]) if md[0] * md[1] == size else locals().get('wh', (0, 0))
                    if opacity < 0x1F: clear.append('%02x' % opacity)
            ents = u32(mem, rp + 20); enemies = total = bosses = 0
            while isp(ents) and total < 200:
                e = rd(mem, ents + total * 12, 12)
                if not e: break
                x, y, uid, typ, sub = struct.unpack('<hhBBB', e[:7])
                if x == 0x7FFF: break
                enemies += typ == 1; bosses += typ == 1 and 0x81 <= sub <= 0x9A; total += 1
            print('%d:%d:%d %dx%d %d %d %d %s' % (area, s, r, wh[0], wh[1], enemies, total, bosses, ','.join(clear) or '-'))
            wh = (0, 0)
            r += 1
        s += 1
