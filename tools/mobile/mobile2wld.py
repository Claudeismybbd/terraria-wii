# Convert a Terraria mobile 1.0 (Android) .world file to a Terraria 1.0.6.1 .wld for TerraView.
#
# The phone version is built on later desktop content (1.1/1.2 era), so some blocks, walls and
# items don't exist in 1.0.6.1. They are mapped to the closest 1.0.6.1 thing, or removed:
#   blocks : silt -> clay, snow -> dirt, active stone -> stone; wooden beams, traps, switches,
#            pressure plates, boulders, explosives -> removed; anything else new -> stone/removed
#   walls  : newer walls (e.g. planked wood, 27) -> wood wall
#   items  : newer items are dropped from chests; item modifiers (prefixes) are dropped
#   furniture styles the 1.0.6.1 pictures don't have -> the first style of the same furniture
# Usage: python3 mobile2wld.py in.world out.wld [log.txt]
import struct, sys, json, os, collections
import mworld

HERE = os.path.dirname(os.path.abspath(__file__))
PC_FRAME_IMPORTANT = set(mworld.PC106)
MOBILE_FRAME_IMPORTANT = {t: True for t in set(mworld.PC106) | set(mworld.FOUND) | set(mworld.T11)}
SHEETS = {int(k): v for k, v in json.load(open(os.path.join(HERE, 'tilesizes.json'))).items()}
ITEM_NAMES = {}
for l in open(os.path.join(HERE, 'items.tsv')):
    i, t, n = l.rstrip('\n').split('\t')
    if int(i) == int(t): ITEM_NAMES[int(t)] = n

TILE_MAP = {123: 40, 147: 0, 130: 1}            # silt -> clay, snow -> dirt, active stone -> stone
TILE_REMOVE = {124, 135, 136, 137, 138, 139, 141, 142, 143, 144, 149}
SOLID_NEW = {107, 108, 109, 111, 112, 116, 117, 118, 119, 120, 121, 122, 140, 145, 146, 148}   # -> stone
UNIT = {21: (36, 36), 105: (36, 54), 42: (18, 36), 28: (36, 36), 10: (18, 54), 11: (36, 54), 14: (54, 36),
        15: (18, 36), 18: (36, 18), 26: (54, 36), 31: (36, 36), 12: (36, 36), 77: (54, 36), 27: (36, 72)}
TOWN_NAMES = {17: 'Merchant', 18: 'Nurse', 19: 'Arms Dealer', 20: 'Dryad', 22: 'Guide', 37: 'Old Man',
              38: 'Demolitionist', 54: 'Clothier'}

def convert(src, dst, log):
    w, tiles, r, ok = mworld.load(src, MOBILE_FRAME_IMPORTANT)
    if not ok: raise SystemExit('could not read ' + src)
    W, H = w['maxTilesX'], w['maxTilesY']
    stats = collections.Counter()
    out = bytearray()
    def u8(v): out.append(v & 255)
    def i16(v): out.extend(struct.pack('<h', v))
    def i32(v): out.extend(struct.pack('<i', v))
    def f32(v): out.extend(struct.pack('<f', v))
    def f64(v): out.extend(struct.pack('<d', v))
    def s(v):
        b = v.encode('utf-8'); n = len(b)
        while n >= 0x80: out.append((n & 0x7F) | 0x80); n >>= 7
        out.append(n); out.extend(b)
    i32(22)                                     # 1.0.6.1's release number
    s(w['name']); i32(w['worldID'])
    i32(0); i32(W * 16); i32(0); i32(H * 16)
    i32(H); i32(W)
    i32(w['spawnX']); i32(w['spawnY'])
    f64(float(w['worldSurface'])); f64(float(w['rockLayer']))
    t = struct.unpack('<f', struct.pack('<i', w['time']))[0]
    f64(float(t)); u8(w['dayTime']); i32(w['moonPhase']); u8(w['bloodMoon'])
    i32(w['dungeonX']); i32(w['dungeonY'])
    fl = w['flags']
    u8(fl[0]); u8(fl[1]); u8(fl[2])             # downed bosses 1-3
    u8(fl[9]); u8(fl[10])                       # shadow orb smashed, meteor
    u8(w['shadowOrbCount'])
    i32(0); i32(0); i32(0); f64(0.0)            # no invasion
    for x in range(W):
        for y in range(H):
            m = tiles[x * H + y]
            ty = m['type'] if m['active'] else None
            fx, fy = m.get('fx'), m.get('fy')
            if ty is not None:
                if ty in TILE_MAP: stats['block %d -> %d' % (ty, TILE_MAP[ty])] += 1; ty = TILE_MAP[ty]
                elif ty in TILE_REMOVE: stats['block %d removed' % ty] += 1; ty = None
                elif ty > 106: stats['block %d -> %s' % (ty, 'stone' if ty in SOLID_NEW else 'removed')] += 1; ty = 1 if ty in SOLID_NEW else None
            u8(1 if ty is not None else 0)
            if ty is not None:
                u8(ty)
                if ty in PC_FRAME_IMPORTANT:
                    fx = fx if fx is not None else 0; fy = fy if fy is not None else 0
                    sw, sh = SHEETS.get(ty, (1 << 15, 1 << 15))
                    uw, uh = UNIT.get(ty, (18, 18))
                    if fx >= sw: fx %= uw; stats['furniture %d: style not in 1.0.6.1' % ty] += 1
                    if fy >= sh: fy %= uh; stats['furniture %d: style not in 1.0.6.1' % ty] += 1
                    i16(fx); i16(fy)
            u8(0)                               # lighted
            wall = m['b0']
            if wall > 20: stats['wall %d -> wood wall' % wall] += 1; wall = 4
            if wall: u8(1); u8(wall)
            else: u8(0)
            liq = m['wall']                     # (the parser's names: this byte is the liquid amount)
            if liq: u8(1); u8(liq); u8(1 if m.get('wb') else 0)
            else: u8(0)
    # chests (1.0.6.1: 1000 slots, 20 items: stack byte, then the item's name)
    chests = w['chests']
    for i in range(1000):
        if i >= len(chests): u8(0); continue
        c = chests[i]; u8(1); i32(c['x']); i32(c['y'])
        for it in c['items']:
            if it and it[0] in ITEM_NAMES and it[1] > 0:
                if it[2]: stats['item modifier dropped'] += 1
                u8(min(it[1], 255)); s(ITEM_NAMES[it[0]])
            else:
                if it: stats['item %d (not in 1.0.6.1) dropped' % it[0]] += 1
                u8(0)
    for i in range(1000):                       # signs
        if i < len(w['signs']):
            g = w['signs'][i]; u8(1); s(g['text']); i32(g['x']); i32(g['y'])
        else: u8(0)
    for n in w['npcs']:                         # town NPCs
        if n['type'] not in TOWN_NAMES: stats['npc %d dropped' % n['type']] += 1; continue
        u8(1); s(TOWN_NAMES[n['type']]); f32(n['x']); f32(n['y'])
        u8(n['homeless']); i32(n['homeX']); i32(n['homeY'])
    u8(0)
    u8(1); s(w['name']); i32(w['worldID'])     # validation footer
    open(dst, 'wb').write(out)
    lines = ['%s -> %s: "%s", %d x %d, %d chests, %d NPCs' % (os.path.basename(src), os.path.basename(dst), w['name'], W, H, len(chests), len(w['npcs']))]
    lines += ['  %s: %d' % (k, v) for k, v in sorted(stats.items())]
    if log: open(log, 'a').write('\n'.join(lines) + '\n')
    print('\n'.join(lines))

if __name__ == '__main__':
    convert(sys.argv[1], sys.argv[2], sys.argv[3] if len(sys.argv) > 3 else None)
