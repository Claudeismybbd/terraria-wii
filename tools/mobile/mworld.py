# Reader for Terraria mobile 1.0 (Android) .world files, as decoded from libTerraria.so
# (WorldGen::loadNewWorld). Little-endian; strings are int32 length + bytes.
import struct, sys
class R:
    def __init__(s, d, o=0): s.d, s.o = d, o
    def u8(s): v = s.d[s.o]; s.o += 1; return v
    def i16(s): v = struct.unpack_from('<h', s.d, s.o)[0]; s.o += 2; return v
    def u16(s): v = struct.unpack_from('<H', s.d, s.o)[0]; s.o += 2; return v
    def i32(s): v = struct.unpack_from('<i', s.d, s.o)[0]; s.o += 4; return v
    def f32(s): v = struct.unpack_from('<f', s.d, s.o)[0]; s.o += 4; return v
    def string(s): n = s.i32(); v = s.d[s.o:s.o + n].decode('utf-8', 'replace'); s.o += n; return v

def load(path, frame_important):
    r = R(open(path, 'rb').read())
    w = {}
    w['release'] = r.i32()
    w['check'] = r.i32()
    w['name'] = r.string()
    w['worldID'] = r.i32()
    if w['release'] > 47: w['timestamp'] = r.i32()
    w['rightWorld'] = r.i32(); w['bottomWorld'] = r.i16()
    w['maxTilesY'] = r.i16(); w['maxTilesX'] = r.i16()
    w['spawnX'] = r.i16(); w['spawnY'] = r.i16()
    w['worldSurface'] = r.i16(); w['rockLayer'] = r.i16()
    w['time'] = r.i32(); w['dayTime'] = r.u8(); w['moonPhase'] = r.u8(); w['bloodMoon'] = r.u8()
    w['time2'] = r.i16()
    w['dungeonX'] = r.i16(); w['dungeonY'] = r.i16()
    w['flags'] = [r.u8() for _ in range(11)]   # downedBoss1-3, savedGoblin, savedWizard, savedMech, downedGoblins, downedClown, downedFrost, shadowOrbSmashed, spawnMeteor
    w['shadowOrbCount'] = r.u8(); w['altarCount'] = r.i32(); w['hardMode'] = r.u8()
    w['invasionDelay'] = r.u8(); w['invasionSize'] = r.i16(); w['invasionType'] = r.u8(); w['invasionX'] = r.i32()
    w['tiles_marker'] = r.i32()
    w['header_end'] = r.o
    W, H = w['maxTilesX'], w['maxTilesY']
    tiles = [None] * (W * H)
    bad = 0
    for x in range(W):
        y = 0
        while y < H:
            t = {}
            t['active'] = r.u8() & 1
            if t['active']:
                t['type'] = r.u8()
                if t['type'] == 127: t['active'] = 0
                if frame_important.get(t['type'], False):
                    t['fx'] = r.u16(); t['fy'] = r.u16()
            t['b0'] = r.u8()
            t['wall'] = r.u8()
            if t['wall']: t['wb'] = r.u8()
            t['b2'] = r.u8()
            run = r.i16()
            n = 1 + max(run, 0)
            for k in range(n):
                if y + k < H: tiles[x * H + y + k] = t
            y += n
        if y != H:
            bad += 1
            if bad < 4: print('column', x, 'ended at', y, 'offset', r.o)
            if bad > 3: return w, tiles, r, False
    w['tiles_end'] = r.o
    # chests: 1000 slots; each: active, x, y, 20 items (stack; if stack: netID, prefix)
    w['chest_marker'] = r.i32()
    chests = []
    for i in range(1000):
        if not r.u8(): continue
        c = {'x': r.i16(), 'y': r.i16(), 'items': []}
        for k in range(20):
            st = r.u8()
            if st: c['items'].append((r.i16(), st, r.u8()))
            else: c['items'].append(None)
        chests.append(c)
    w['chests'] = chests
    w['sign_marker'] = r.i32()
    signs = []
    for i in range(1000):
        if not r.u8(): continue
        signs.append({'text': r.string(), 'x': r.i16(), 'y': r.i16()})
    w['signs'] = signs
    w['npc_marker'] = r.i32()
    npcs = []
    while r.u8():
        npcs.append({'type': r.u8(), 'x': r.f32(), 'y': r.f32(), 'homeless': r.u8(), 'homeX': r.i16(), 'homeY': r.i16()})
    w['npcs'] = npcs
    w['names_marker'] = r.i32()
    w['npc_names'] = [r.string() for _ in range(10)]
    w['end'] = r.o
    return w, tiles, r, True

PC106 = [3,5,10,11,12,13,14,15,16,17,18,20,21,24,26,27,28,29,31,33,34,35,36,42,50,55,61,71,72,73,74,77,78,79,81,82,83,84,85,86,87,88,89,90,91,92,93,94,95,96,97,98,99,100,101,102,103,104,105,106]
FOUND = [3,4,5,10,11,33,34,35,36,42,50,55,61,71,72,73,74,77,78,136,137,138,139,142,143,144,149]
T11 = [110,113,114,125,126,128,129,132,133,134,135,136,137,138,139,141,142,143,144,149]
if __name__ == '__main__':
    fi = {t: True for t in set(PC106) | set(FOUND) | set(T11)}
    for p in sys.argv[1:]:
        w, tiles, r, ok = load(p, fi)
        print(p, w['name'], w['maxTilesX'], 'x', w['maxTilesY'], 'ok' if ok else 'FAILED', 'end', r.o, 'of', len(r.d),
              'chests', len(w.get('chests', [])), 'signs', len(w.get('signs', [])), 'npcs', w.get('npcs'), w.get('npc_names'))
