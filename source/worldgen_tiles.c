// TerraView - the tiles the world generator works on.
//
// The game's Tile has 14 fields. Two ways to keep them:
//   EXACT  (8 bytes a tile) keeps every field, so the world comes out byte for byte the same
//          as Terraria 1.0.6.1's for the same seed. Used whenever it fits: on the Wii that is
//          Tiny and Small (Small is 40 MB, the block set aside for the biggest world).
//   PACKED (3.5 bytes a tile + small side tables) for Medium: the block, its wall and liquid
//          in 2 bytes, the frames of plain blocks as 5-bit codes (they only take a couple of
//          dozen values) and frameNumber in 1.5 more. Furniture frames go in a side table.
//          Only the wall frames are dropped, which nothing reads back: still the same world
//          as the game's.
//   PACKED without the frame planes (2 bytes a tile) for Large, which leaves no room for
//          more. Plain blocks' frames are not kept (the game works them out again when the
//          world loads), but the generator reads them in a few places, so a Large world is
//          complete and valid but differs a little from the PC game's for the same seed.
#include <string.h>
#include <stdlib.h>
#include "worldgen.h"
#include "worldgen_rt.h"
#include "worldgen_tables.h"

int wg_mode;                   // WG_MODE_EXACT or WG_MODE_PACKED
long wg_overflow;              // values that did not fit (never seen; counted to be safe)
int wg_lossy;
static int W, H;
static void *store;
static int store_owned;
static jmp_buf *oom_jb;        // where to go when a side table can't grow

#define IDX(t) ((uint32_t)TH_X(t) * (uint32_t)H + (uint32_t)TH_Y(t))

static int imp(int type) { return type < 107 && wgt_tileFrameImportant[type]; }

// ===================== EXACT =====================
// type, wall and liquid are whole bytes. f: bit0 active, 1 lava, 2 lighted, 3 checkingLiquid,
// 4 skipLiquid, 5-6 frameNumber. p: 0-1 wallFrameNumber, 2-5 wallFrameX/18, 6-8 wallFrameY/18,
// 9-19 frameX+1, 20-31 frameY+1.
typedef struct { uint8_t type, wall, liquid, f; uint32_t p; } XTile;
#define XT(t) (&((XTile *)store)[IDX(t)])

static inline uint32_t pget(const XTile *x, int sh, int bits) { return (x->p >> sh) & ((1u << bits) - 1); }
static inline void pset(XTile *x, int sh, int bits, int v) {
	if (v < 0 || v >= (1 << bits)) { wg_overflow++; v = v < 0 ? 0 : (1 << bits) - 1; }
	x->p = (x->p & ~(((1u << bits) - 1) << sh)) | ((uint32_t)v << sh);
}
static inline int fget(const XTile *x, int bit) { return (x->f >> bit) & 1; }
static inline void fset(XTile *x, int bit, int v) { x->f = (uint8_t)((x->f & ~(1 << bit)) | ((v & 1) << bit)); }
static int wall18(int v) { if (v % 18) wg_overflow++; return v / 18; }

// ===================== PACKED =====================
// bits 0-6 type, 7 active, 8-12 wall, 13-15 liquid: 0 none, 1 full water, 2 full lava,
// 3 lava flag with no liquid, 7 = look in the liquid table (other amounts, or the flags
// Liquid sets while a tile is in its update list).
#define PT(t) (((uint16_t *)store)[IDX(t)])
enum { LQ_NONE, LQ_WATER, LQ_LAVA, LQ_LAVAFLAG, LQ_TABLE = 7 };

// Scratch memory (on the Wii: the game pictures' block, lent while making a world). Handed
// out front to back; anything that doesn't fit falls back to malloc.
static uint8_t *scr;
static size_t scr_size, scr_used;
void worldgen_set_scratch(void *block, size_t size) { scr = (uint8_t *)block; scr_size = size; scr_used = 0; }
void *wg_scratch_calloc(size_t n) {
	n = (n + 31) & ~(size_t)31;
	if (!n) n = 32;
	void *p;
	if (scr && scr_used + n <= scr_size) { p = scr + scr_used; scr_used += n; }
	else p = malloc(n);
	if (p) memset(p, 0, n);
	return p;
}
static void scratch_free(void *p) {
	if (scr && (uint8_t *)p >= scr && (uint8_t *)p < scr + scr_size) return;   // freed all at once
	free(p);
}

// open-addressing hash: uint32 key -> uint32 value, backward-shift deletion
typedef struct { uint32_t *k, *v; uint32_t mask, n; } Hash;
#define HEMPTY 0xFFFFFFFFu
static Hash liq_h, frame_h;
static uint8_t *litbits;

static void h_free(Hash *h) { scratch_free(h->k); scratch_free(h->v); memset(h, 0, sizeof *h); }
static int h_init(Hash *h, uint32_t slots) {
	h_free(h);
	h->k = (uint32_t *)wg_scratch_calloc(slots * 4);
	h->v = (uint32_t *)wg_scratch_calloc(slots * 4);
	if (!h->k || !h->v) { h_free(h); return 0; }
	memset(h->k, 0xFF, slots * 4);
	h->mask = slots - 1;
	return 1;
}
static inline uint32_t h_slot(const Hash *h, uint32_t key) { return (key * 2654435761u) & h->mask; }
static int h_find(const Hash *h, uint32_t key, uint32_t *val) {
	if (!h->n) return 0;
	for (uint32_t i = h_slot(h, key);; i = (i + 1) & h->mask) {
		if (h->k[i] == key) { if (val) *val = h->v[i]; return 1; }
		if (h->k[i] == HEMPTY) return 0;
	}
}
static void h_put(Hash *h, uint32_t key, uint32_t val);
static void h_grow(Hash *h) {
	Hash old = *h, nw = { 0 };
	if (!h_init(&nw, (old.mask + 1) * 2)) {
		if (oom_jb) longjmp(*oom_jb, 1);
		return;
	}
	*h = nw;
	for (uint32_t i = 0; i <= old.mask; i++)
		if (old.k[i] != HEMPTY) h_put(h, old.k[i], old.v[i]);
	scratch_free(old.k); scratch_free(old.v);
}
static void h_put(Hash *h, uint32_t key, uint32_t val) {
	if ((h->n + 1) * 4 > (h->mask + 1) * 3) h_grow(h);
	for (uint32_t i = h_slot(h, key);; i = (i + 1) & h->mask) {
		if (h->k[i] == key) { h->v[i] = val; return; }
		if (h->k[i] == HEMPTY) { h->k[i] = key; h->v[i] = val; h->n++; return; }
	}
}
static void h_del(Hash *h, uint32_t key) {
	if (!h->n) return;
	uint32_t i = h_slot(h, key);
	while (h->k[i] != key) { if (h->k[i] == HEMPTY) return; i = (i + 1) & h->mask; }
	for (uint32_t j = i;;) {                        // pull later entries of the run back
		j = (j + 1) & h->mask;
		if (h->k[j] == HEMPTY) break;
		uint32_t home = h_slot(h, h->k[j]);
		if (i <= j ? (i < home && home <= j) : (i < home || home <= j)) continue;
		h->k[i] = h->k[j]; h->v[i] = h->v[j];
		i = j;
	}
	h->k[i] = HEMPTY;
	h->n--;
}

// liquid state of a packed tile: amount, lava, checkingLiquid, skipLiquid
typedef struct { int amt, lava, chk, skip; } Liq;
static Liq liq_get(int t) {
	Liq q = { 0, 0, 0, 0 };
	switch (PT(t) >> 13) {
	case LQ_WATER: q.amt = 255; break;
	case LQ_LAVA: q.amt = 255; q.lava = 1; break;
	case LQ_LAVAFLAG: q.lava = 1; break;
	case LQ_TABLE: {
		uint32_t v = 0;
		h_find(&liq_h, IDX(t), &v);
		q.amt = v & 255; q.lava = (v >> 8) & 1; q.chk = (v >> 9) & 1; q.skip = (v >> 10) & 1;
	} break;
	}
	return q;
}
static void liq_put(int t, Liq q) {
	int code;
	if (!q.chk && !q.skip && q.amt == 0) code = q.lava ? LQ_LAVAFLAG : LQ_NONE;
	else if (!q.chk && !q.skip && q.amt == 255) code = q.lava ? LQ_LAVA : LQ_WATER;
	else code = LQ_TABLE;
	int was = PT(t) >> 13;
	if (code == LQ_TABLE) h_put(&liq_h, IDX(t), (uint32_t)q.amt | (uint32_t)q.lava << 8 | (uint32_t)q.chk << 9 | (uint32_t)q.skip << 10);
	else if (was == LQ_TABLE) h_del(&liq_h, IDX(t));
	PT(t) = (uint16_t)((PT(t) & 0x1FFF) | (code << 13));
}

// Frame planes (Medium): B = 1 byte a tile (bits 0-4 frameX code, 5-6 frameNumber, 7 bit 4
// of the frameY code), C = 4 bits a tile (frameY code bits 0-3). A code indexes a table of
// the values seen so far; code 0 is 0, a new tile's frame.
static uint8_t *planeB, *planeC;
static int16_t fcode[2][32];
static int fcodes[2];
static int code_of_frame(int axis, int v) {
	for (int i = 0; i < fcodes[axis]; i++) if (fcode[axis][i] == v) return i;
	if (fcodes[axis] < 32) { fcode[axis][fcodes[axis]] = (int16_t)v; return fcodes[axis]++; }
	wg_overflow++;
	return 0;
}
static void plane_get(uint32_t i, int *fx, int *fy) {
	int b = planeB[i];
	int cy = ((planeC[i >> 1] >> ((i & 1) * 4)) & 15) | ((b >> 7) << 4);
	*fx = fcode[0][b & 31];
	*fy = fcode[1][cy];
}
static void plane_set(uint32_t i, int fx, int fy) {
	int cx = code_of_frame(0, fx), cy = code_of_frame(1, fy);
	planeB[i] = (uint8_t)((planeB[i] & 0x60) | cx | ((cy >> 4) << 7));
	planeC[i >> 1] = (uint8_t)((planeC[i >> 1] & ~(15 << ((i & 1) * 4))) | ((cy & 15) << ((i & 1) * 4)));
}

// Frames: kept for furniture-type blocks (they are saved). The game sometimes sets a frame
// just before the type ("frameX = 0; ... type = 21"), so the last few frame writes on
// other tiles are remembered and picked up if the tile turns into furniture.
#define RING 256
static struct { uint32_t idx; int16_t fx, fy; } ring[RING];
static int ring_pos;
static int ring_find(uint32_t idx) {
	for (int k = 0; k < RING; k++) {
		int i = (ring_pos - 1 - k) & (RING - 1);
		if (ring[i].idx == idx) return i;
	}
	return -1;
}
static void ring_put(uint32_t idx, int fx, int fy) {
	int i = ring_find(idx);
	if (i < 0) { i = ring_pos; ring_pos = (ring_pos + 1) & (RING - 1); ring[i].idx = idx; }
	ring[i].fx = (int16_t)fx; ring[i].fy = (int16_t)fy;
}
static void ring_drop(uint32_t idx) { int i = ring_find(idx); if (i >= 0) ring[i].idx = HEMPTY; }
static void frame_get(int t, int *fx, int *fy) {
	uint32_t idx = IDX(t), v;
	if (imp(PT(t) & 127)) {
		if (h_find(&frame_h, idx, &v)) { *fx = (int16_t)(v & 0xFFFF); *fy = (int16_t)(v >> 16); }
		else *fx = *fy = 0;
		return;
	}
	if (planeB) { plane_get(idx, fx, fy); return; }
	int i = ring_find(idx);
	if (i >= 0) { *fx = ring[i].fx; *fy = ring[i].fy; }
	else *fx = *fy = -1;                            // "not framed yet": the game frames it on load
}
static void frame_set(int t, int fx, int fy) {
	if (imp(PT(t) & 127)) h_put(&frame_h, IDX(t), (uint16_t)fx | (uint32_t)(uint16_t)fy << 16);
	else if (planeB) plane_set(IDX(t), fx, fy);
	else ring_put(IDX(t), fx, fy);
}

// ===================== the accessors the converted code calls =====================
#define BAD_GET(t) if (TH_BAD(t)) { wg_raise(); return 0; }
#define BAD_SET(t) if (TH_BAD(t)) { wg_raise(); return; }

int wg_get_active(int t) { BAD_GET(t) return wg_mode ? (PT(t) >> 7) & 1 : fget(XT(t), 0); }
void wg_set_active(int t, int v) {
	BAD_SET(t)
	if (wg_mode) PT(t) = (uint16_t)((PT(t) & ~0x80) | ((v & 1) << 7)); else fset(XT(t), 0, v);
}
int wg_get_type(int t) { BAD_GET(t) return wg_mode ? PT(t) & 127 : XT(t)->type; }
void wg_set_type(int t, int v) {
	BAD_SET(t)
	v &= 255;
	if (!wg_mode) { XT(t)->type = (uint8_t)v; return; }
	if (v > 127) { wg_overflow++; v = 127; }
	int fx, fy;
	frame_get(t, &fx, &fy);                         // the frame as it stands, kept across the change
	uint32_t idx = IDX(t);
	if (imp(PT(t) & 127) && !imp(v)) {
		h_del(&frame_h, idx);
		if (planeB) plane_set(idx, fx, fy); else ring_put(idx, fx, fy);
	}
	PT(t) = (uint16_t)((PT(t) & ~127) | v);
	if (imp(v) && !h_find(&frame_h, idx, NULL)) {
		if (!planeB && fx == -1 && fy == -1 && ring_find(idx) < 0) fx = fy = 0;
		h_put(&frame_h, idx, (uint16_t)fx | (uint32_t)(uint16_t)fy << 16);
		ring_drop(idx);
	}
}
int wg_get_wall(int t) { BAD_GET(t) return wg_mode ? (PT(t) >> 8) & 31 : XT(t)->wall; }
void wg_set_wall(int t, int v) {
	BAD_SET(t)
	v &= 255;
	if (!wg_mode) { XT(t)->wall = (uint8_t)v; return; }
	if (v > 31) { wg_overflow++; v = 31; }
	PT(t) = (uint16_t)((PT(t) & ~0x1F00) | (v << 8));
}
int wg_get_liquid(int t) { BAD_GET(t) return wg_mode ? liq_get(t).amt : XT(t)->liquid; }
void wg_set_liquid(int t, int v) {
	BAD_SET(t)
	if (!wg_mode) { XT(t)->liquid = (uint8_t)v; return; }
	Liq q = liq_get(t); q.amt = v & 255; liq_put(t, q);
}
int wg_get_lava(int t) { BAD_GET(t) return wg_mode ? liq_get(t).lava : fget(XT(t), 1); }
void wg_set_lava(int t, int v) {
	BAD_SET(t)
	if (!wg_mode) { fset(XT(t), 1, v); return; }
	Liq q = liq_get(t); q.lava = v & 1; liq_put(t, q);
}
int wg_get_checkingLiquid(int t) { BAD_GET(t) return wg_mode ? liq_get(t).chk : fget(XT(t), 3); }
void wg_set_checkingLiquid(int t, int v) {
	BAD_SET(t)
	if (!wg_mode) { fset(XT(t), 3, v); return; }
	Liq q = liq_get(t); q.chk = v & 1; liq_put(t, q);
}
int wg_get_skipLiquid(int t) { BAD_GET(t) return wg_mode ? liq_get(t).skip : fget(XT(t), 4); }
void wg_set_skipLiquid(int t, int v) {
	BAD_SET(t)
	if (!wg_mode) { fset(XT(t), 4, v); return; }
	Liq q = liq_get(t); q.skip = v & 1; liq_put(t, q);
}
int wg_get_lighted(int t) {
	BAD_GET(t)
	if (!wg_mode) return fget(XT(t), 2);
	uint32_t i = IDX(t);
	return (litbits[i >> 3] >> (i & 7)) & 1;
}
void wg_set_lighted(int t, int v) {
	BAD_SET(t)
	if (!wg_mode) { fset(XT(t), 2, v); return; }
	uint32_t i = IDX(t);
	litbits[i >> 3] = (uint8_t)((litbits[i >> 3] & ~(1 << (i & 7))) | ((v & 1) << (i & 7)));
}
int wg_get_frameNumber(int t) {
	BAD_GET(t)
	if (!wg_mode) return (XT(t)->f >> 5) & 3;
	return planeB ? (planeB[IDX(t)] >> 5) & 3 : 0;
}
void wg_set_frameNumber(int t, int v) {
	BAD_SET(t)
	v &= 255;
	if (v > 3) { wg_overflow++; v = 3; }
	if (!wg_mode) XT(t)->f = (uint8_t)((XT(t)->f & ~0x60) | (v << 5));
	else if (planeB) planeB[IDX(t)] = (uint8_t)((planeB[IDX(t)] & ~0x60) | (v << 5));
}
int wg_get_wallFrameNumber(int t) { BAD_GET(t) return wg_mode ? 0 : (int)pget(XT(t), 0, 2); }
void wg_set_wallFrameNumber(int t, int v) { BAD_SET(t) if (!wg_mode) pset(XT(t), 0, 2, v & 255); }
int wg_get_wallFrameX(int t) { BAD_GET(t) return wg_mode ? 0 : (int)pget(XT(t), 2, 4) * 18; }
void wg_set_wallFrameX(int t, int v) { BAD_SET(t) if (!wg_mode) pset(XT(t), 2, 4, wall18(v & 255)); }
int wg_get_wallFrameY(int t) { BAD_GET(t) return wg_mode ? 0 : (int)pget(XT(t), 6, 3) * 18; }
void wg_set_wallFrameY(int t, int v) { BAD_SET(t) if (!wg_mode) pset(XT(t), 6, 3, wall18(v & 255)); }
int wg_get_frameX(int t) {
	BAD_GET(t)
	if (!wg_mode) return (int)pget(XT(t), 9, 11) - 1;
	int fx, fy; frame_get(t, &fx, &fy); return fx;
}
void wg_set_frameX(int t, int v) {
	BAD_SET(t)
	v = (int16_t)v;
	if (!wg_mode) { pset(XT(t), 9, 11, v + 1); return; }
	int fx, fy; frame_get(t, &fx, &fy); frame_set(t, v, fy);
}
int wg_get_frameY(int t) {
	BAD_GET(t)
	if (!wg_mode) return (int)pget(XT(t), 20, 12) - 1;
	int fx, fy; frame_get(t, &fx, &fy); return fy;
}
void wg_set_frameY(int t, int v) {
	BAD_SET(t)
	v = (int16_t)v;
	if (!wg_mode) { pset(XT(t), 20, 12, v + 1); return; }
	int fx, fy; frame_get(t, &fx, &fy); frame_set(t, fx, v);
}

// Main.tile[x, y] = new Tile() / = Main.tile[a, b]: storing into the array never throws
void wg_tile_reset(int t) {
	if (TH_BAD(t)) return;
	if (!wg_mode) { memset(XT(t), 0, sizeof(XTile)); return; }
	uint32_t idx = IDX(t);
	if ((PT(t) >> 13) == LQ_TABLE) h_del(&liq_h, idx);
	h_del(&frame_h, idx);
	ring_drop(idx);
	if (planeB) { planeB[idx] = 0; planeC[idx >> 1] &= (uint8_t)~(15 << ((idx & 1) * 4)); }
	PT(t) = 0;
	litbits[idx >> 3] &= (uint8_t)~(1 << (idx & 7));
}
void wg_tile_copy(int dst, int src) {
	if (TH_BAD(dst)) return;
	if (TH_BAD(src)) { wg_tile_reset(dst); return; }
	if (!wg_mode) { *XT(dst) = *XT(src); return; }
	Liq q = liq_get(src);
	int fx, fy; frame_get(src, &fx, &fy);
	int lit = wg_get_lighted(src), fn = wg_get_frameNumber(src);
	wg_tile_reset(dst);
	PT(dst) = (uint16_t)(PT(src) & 0x1FFF);
	liq_put(dst, q);
	frame_set(dst, fx, fy);
	wg_set_frameNumber(dst, fn);
	wg_set_lighted(dst, lit);
}

// ===================== setting up =====================
static void *ext_block;
static size_t ext_size;
void worldgen_set_memory(void *block, size_t size) { ext_block = block; ext_size = size; }

void wg_tiles_free(void) {
	if (store_owned) free(store);
	store = NULL; store_owned = 0;
	planeB = planeC = NULL;
	h_free(&liq_h); h_free(&frame_h);
	scratch_free(litbits); litbits = NULL;
}

// Pick the layout and get the memory. force: -1 auto, WG_MODE_EXACT or WG_MODE_PACKED.
int wg_tiles_alloc(int w, int h, int force, jmp_buf *oom) {
	wg_tiles_free();
	scr_used = 0;
	W = w; H = h;
	oom_jb = oom;
	wg_overflow = 0;
	size_t n = (size_t)w * h;
	size_t room = ext_block ? ext_size : (size_t)-1;
	size_t planes = n + (n + 1) / 2;                 // frame planes B and C
	if (force >= 0) wg_mode = force;
	else if (n * sizeof(XTile) <= room) wg_mode = WG_MODE_EXACT;
	else if (n * 2 + planes <= room) wg_mode = WG_MODE_PACKED;
	else wg_mode = WG_MODE_PACKED_LOSSY;
	size_t need = wg_mode == WG_MODE_EXACT ? n * sizeof(XTile) : wg_mode == WG_MODE_PACKED ? n * 2 + planes : n * 2;
	if (need > room) return 0;
	if (ext_block) { store = ext_block; store_owned = 0; }
	else { store = malloc(need); store_owned = 1; }
	if (!store) return 0;
	memset(store, 0, need);
	planeB = planeC = NULL;
	fcodes[0] = fcodes[1] = 1;
	fcode[0][0] = fcode[1][0] = 0;
	if (wg_mode == WG_MODE_PACKED) {
		planeB = (uint8_t *)store + n * 2;
		planeC = planeB + n;
	}
	wg_lossy = wg_mode == WG_MODE_PACKED_LOSSY;
	if (wg_mode != WG_MODE_EXACT) {
		wg_mode = WG_MODE_PACKED;          // the accessors only ask "exact or packed"
		// sized so they rarely need to grow: about one liquid entry per 100 tiles and one
		// furniture frame per 150 at most (measured on the game's own worlds)
		uint32_t ls = 1 << 16, fs = 1 << 16;
		while (ls < n / 64) ls <<= 1;
		while (fs < n / 128) fs <<= 1;
		litbits = (uint8_t *)wg_scratch_calloc((n + 7) / 8);
		if (!litbits || !h_init(&liq_h, ls) || !h_init(&frame_h, fs)) { wg_tiles_free(); return 0; }
		for (int i = 0; i < RING; i++) ring[i].idx = HEMPTY;
	}
	return 1;
}
