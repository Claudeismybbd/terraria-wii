// TerraView - Terraria 1.0.6.1 world loader
// Reads the same fields, in the same order, as WorldGen.loadWorld in 1.0.6.1.
// Save files are little-endian (.NET BinaryWriter); the Wii is big-endian,
// so every multi-byte value is assembled byte by byte.

#include "world.h"
#include "sdfast.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <fcntl.h>
#include <unistd.h>

#ifdef GEKKO
#include <ogcsys.h>
// On the Wii, the tile grid lives in one block carved out of MEM2 (the 64 MB
// memory bank) at startup, because a single 38 MB malloc is not reliable there.
static uint8_t *mem2_block;
static size_t   mem2_size;

size_t world_reserve_memory(size_t want) {
	uintptr_t lo = ((uintptr_t)SYS_GetArena2Lo() + 31) & ~(uintptr_t)31;
	uintptr_t hi = (uintptr_t)SYS_GetArena2Hi();
	size_t avail = hi > lo ? hi - lo : 0;
	size_t keep = 4 * 1024 * 1024;           // leave some MEM2 for everything else
	size_t n = want;
	if (n + keep > avail) n = avail > keep ? avail - keep : 0;
	n &= ~(size_t)31;
	SYS_SetArena2Lo((void *)(lo + n));
	mem2_block = (uint8_t *)lo;
	mem2_size = n;
	return n;
}
// Take a block straight from MEM2, outside the heap: for big buffers kept for the whole run
// (the game pictures). Going through malloc would push the heap out of MEM1 for good (libogc
// moves it to MEM2 when a request doesn't fit and stays there), stranding MEM1's free space.
void *mem2_carve(size_t n) {
	uintptr_t lo = ((uintptr_t)SYS_GetArena2Lo() + 31) & ~(uintptr_t)31;
	uintptr_t hi = (uintptr_t)SYS_GetArena2Hi();
	n = (n + 31) & ~(size_t)31;
	if (hi < lo || hi - lo < n + 1024 * 1024) return NULL;   // leave a little for the system
	SYS_SetArena2Lo((void *)(lo + n));
	return (void *)lo;
}
static void *tiles_alloc(size_t n) { return (mem2_block && n <= mem2_size) ? mem2_block : NULL; }
void *world_reserved_block(size_t *size) { *size = mem2_size; return mem2_block; }
static void  tiles_release(void *p) { (void)p; }
#else
size_t world_reserve_memory(size_t want) { return want; }
void *mem2_carve(size_t n) { (void)n; return NULL; }
void *world_reserved_block(size_t *size) { *size = 0; return NULL; }
static void *tiles_alloc(size_t n) { return malloc(n); }
static void  tiles_release(void *p) { free(p); }
#endif

// Tile types that store frameX/frameY (Main.tileFrameImportant in 1.0.6.1)
static const uint8_t frame_important_list[] = {
	3, 5, 10, 11, 12, 13, 14, 15, 16, 17, 18, 20, 21, 24, 26, 27, 28, 29, 31,
	33, 34, 35, 36, 42, 50, 55, 61, 71, 72, 73, 74, 77, 78, 79, 81, 82, 83, 84,
	85, 86, 87, 88, 89, 90, 91, 92, 93, 94, 95, 96, 97, 98, 99, 100, 101, 102,
	103, 104, 105, 106
};
static uint8_t frame_important[256];

// ---- the file buffer ----
// Worlds are big (24 to 98 MB), and the SD card's driver is only fast when it gets whole pieces at
// once: into memory lined up on 32 bytes, straight through open/read/write (stdio, or a buffer that
// isn't lined up, makes it work in pieces of 4 KB). Loading and saving share this one.
#define IO_SIZE (128 * 1024)
static uint8_t io_buf[IO_SIZE] __attribute__((aligned(32)));

// ---- buffered little-endian reader ----
typedef struct {
	int      fd;
	uint8_t *buf;
	size_t   len, pos;
	int      eof;
	long     total, consumed;
} Reader;

static int rd_fill(Reader *r) {
	r->consumed += (long)r->len;
	ssize_t n = read(r->fd, r->buf, IO_SIZE);
	r->len = n > 0 ? (size_t)n : 0;
	r->pos = 0;
	if (r->len == 0) { r->eof = 1; return 0; }
	return 1;
}

static long read_all(int fd, uint8_t *to, long n) {
	long got = 0;
	while (got < n) {
		ssize_t k = read(fd, to + got, (size_t)(n - got));
		if (k <= 0) break;
		got += (long)k;
	}
	return got;
}

static inline uint8_t rd_u8(Reader *r) {
	if (r->pos >= r->len && !rd_fill(r)) return 0;
	return r->buf[r->pos++];
}
static inline int16_t rd_i16(Reader *r) {      // (one after the other: in one expression the order is up to the compiler)
	unsigned a = rd_u8(r), b;
	b = rd_u8(r);
	return (int16_t)(a | (b << 8));
}
static int32_t rd_i32(Reader *r) {
	uint32_t a = rd_u8(r), b = rd_u8(r), c = rd_u8(r), d = rd_u8(r);
	return (int32_t)(a | (b << 8) | (c << 16) | (d << 24));
}
static double rd_f64(Reader *r) {
	uint64_t v = 0;
	for (int i = 0; i < 8; i++) v |= (uint64_t)rd_u8(r) << (8 * i);
	double d;
	memcpy(&d, &v, sizeof d);
	return d;
}
// .NET string: 7-bit encoded length, then UTF-8 bytes
static void rd_str(Reader *r, char *out, size_t cap) {
	uint32_t len = 0;
	int shift = 0;
	uint8_t b;
	do {
		b = rd_u8(r);
		len |= (uint32_t)(b & 0x7F) << shift;
		shift += 7;
	} while ((b & 0x80) && shift < 35);
	for (uint32_t i = 0; i < len; i++) {
		uint8_t c = rd_u8(r);
		if (i + 1 < cap) out[i] = (char)c;
	}
	out[len < cap ? len : cap - 1] = 0;
}

static int keep_frame(World *w, uint32_t index, int16_t fx, int16_t fy) {
	if (w->frameCount == w->frameCap) {
		uint32_t cap = w->frameCap ? w->frameCap * 2 : 16384;
		uint32_t *ni = (uint32_t *)realloc(w->frameIndex, cap * sizeof *ni);
		if (!ni) return 0;
		w->frameIndex = ni;
		int16_t *nf = (int16_t *)realloc(w->frameXY, cap * 2 * sizeof *nf);
		if (!nf) return 0;
		w->frameXY = nf;
		w->frameCap = cap;
	}
	w->frameIndex[w->frameCount] = index;
	w->frameXY[w->frameCount * 2] = fx;
	w->frameXY[w->frameCount * 2 + 1] = fy;
	w->frameCount++;
	return 1;
}

int world_saved_frame(const World *w, int x, int y, int *fx, int *fy) {
	uint32_t key = (uint32_t)((size_t)x * w->height + y);
	uint32_t lo = 0, hi = w->frameCount;
	while (lo < hi) {
		uint32_t mid = (lo + hi) / 2;
		if (w->frameIndex[mid] < key) lo = mid + 1; else hi = mid;
	}
	if (lo < w->frameCount && w->frameIndex[lo] == key) {
		*fx = w->frameXY[lo * 2];
		*fy = w->frameXY[lo * 2 + 1];
		return 1;
	}
	return 0;
}

// Chests sit at the start of the tail (WorldGen.loadWorld): for each of 1000,
// bool active; if active: int32 x, int32 y, then 20 x { u8 stack; if stack > 0: name }.
// ---- exact liquid amounts (see world.h) ----
#define LIQ_BITS 17
#define LIQ_SIZE (1u << LIQ_BITS)
typedef struct { uint32_t key; uint8_t amount, flags, used, pad; } LiqEntry;   // key = x * 4096 + y + 1
static LiqEntry *liq_tab;
static unsigned liq_count;

void world_liquid_clear(void) {
	if (liq_tab) memset(liq_tab, 0, sizeof(LiqEntry) * LIQ_SIZE);
	liq_count = 0;
}

// Entries are never taken out one by one (open addressing can't leave holes), so when the
// table gets full, rebuild it without the ones that hold nothing any more.
static void liq_compact(void) {
	static LiqEntry *old;
	if (!old) old = (LiqEntry *)malloc(sizeof(LiqEntry) * LIQ_SIZE);
	if (!old) return;
	memcpy(old, liq_tab, sizeof(LiqEntry) * LIQ_SIZE);
	memset(liq_tab, 0, sizeof(LiqEntry) * LIQ_SIZE);
	liq_count = 0;
	for (unsigned i = 0; i < LIQ_SIZE; i++) {
		LiqEntry *o = &old[i];
		if (!o->key || (!(o->used & 1) && !o->flags)) continue;
		uint32_t h = (o->key * 2654435761u) >> (32 - LIQ_BITS);
		while (liq_tab[h].key) h = (h + 1) & (LIQ_SIZE - 1);
		liq_tab[h] = *o;
		liq_count++;
	}
}

static LiqEntry *liq_find(int x, int y, int make) {
	if (!liq_tab) {
		if (!make) return NULL;
		liq_tab = (LiqEntry *)calloc(LIQ_SIZE, sizeof(LiqEntry));
		if (!liq_tab) return NULL;
	}
	if (make && liq_count > LIQ_SIZE * 3 / 4) liq_compact();
	uint32_t key = (uint32_t)x * 4096u + (uint32_t)y + 1u;
	uint32_t h = (key * 2654435761u) >> (32 - LIQ_BITS);
	for (unsigned n = 0; n < LIQ_SIZE; n++, h = (h + 1) & (LIQ_SIZE - 1)) {
		LiqEntry *e = &liq_tab[h];
		if (e->key == key) return e;
		if (!e->key) {
			if (!make || liq_count > LIQ_SIZE * 3 / 4) return NULL;   // full: fall back to levels
			e->key = key;
			e->amount = 0; e->flags = 0;
			liq_count++;
			return e;
		}
	}
	return NULL;
}

int world_liquid(const World *w, int x, int y) {
	Tile t = world_tile(w, x, y);
	int level = tile_liquid(t);
	LiqEntry *e = liq_count ? liq_find(x, y, 0) : NULL;
	if (e && (e->used & 1)) return e->amount;
	return liquid_canon(level);
}

int world_liquid_full(const World *w, int x, int y, Tile t, int *flags) {
	(void)w;
	int level = tile_liquid(t);
	LiqEntry *e = liq_count ? liq_find(x, y, 0) : NULL;
	*flags = e ? e->flags : 0;
	if (e && (e->used & 1) && level) return e->amount;
	return liquid_canon(level);
}

int world_liquid_flags(const World *w, int x, int y) {
	(void)w;
	LiqEntry *e = liq_count ? liq_find(x, y, 0) : NULL;
	return e ? e->flags : 0;
}

// (entries are never taken out, only marked unused: open addressing can't leave holes)
void world_set_liquid(World *w, int x, int y, int amount, int lava) {
	if (x < 0 || y < 0 || x >= w->width || y >= w->height) return;
	if (amount < 0) amount = 0;
	if (amount > 255) amount = 255;
	int level = liquid_level(amount);
	Tile t = world_tile(w, x, y);
	t = (Tile)((t & ~(0x7u << 13) & ~0x80u) | (level << 13) | ((lava && level) ? 0x80 : 0));
	world_set_tile(w, x, y, t);
	int exact = amount == liquid_canon(level);
	LiqEntry *e = liq_find(x, y, !exact);
	if (!e) return;
	e->amount = (uint8_t)amount;
	e->used = exact ? (uint8_t)(e->used & ~1) : (uint8_t)(e->used | 1);
}

void world_set_liquid_flags(World *w, int x, int y, int flags) {
	if (x < 0 || y < 0 || x >= w->width || y >= w->height) return;
	LiqEntry *e = liq_find(x, y, flags != 0);
	if (e) e->flags = (uint8_t)flags;
}

static uint32_t le32(uint32_t v) {          // the file's little-endian value on this machine
	const uint8_t *b = (const uint8_t *)&v;
	return (uint32_t)b[0] | (uint32_t)b[1] << 8 | (uint32_t)b[2] << 16 | (uint32_t)b[3] << 24;
}

static int read_chests(World *w) {
	w->chests = (Chest *)calloc(MAX_CHESTS, sizeof(Chest));
	if (!w->chests) return -1;
	if (!w->signs) w->signs = (WSign *)calloc(MAX_SIGNS, sizeof(WSign));
	if (!w->signs) return -1;
	const uint8_t *d = w->tail;
	long len = w->tailLen, pos = 0;
	for (int i = 0; i < MAX_CHESTS; i++) {
		if (pos >= len) return -1;
		if (!d[pos++]) continue;
		Chest *c = &w->chests[i];
		if (pos + 8 > len) return -1;
		c->active = 1;
		c->x = (int32_t)(d[pos] | d[pos + 1] << 8 | d[pos + 2] << 16 | (uint32_t)d[pos + 3] << 24);
		c->y = (int32_t)(d[pos + 4] | d[pos + 5] << 8 | d[pos + 6] << 16 | (uint32_t)d[pos + 7] << 24);
		pos += 8;
		for (int k = 0; k < CHEST_ITEMS; k++) {
			if (pos >= len) return -1;
			int stack = d[pos++];
			if (stack > 0) {
				char name[64];
				int n = str_read(d + pos, len - pos, name, sizeof name);
				if (n < 0) return -1;
				pos += n;
				c->item[k].id = (int16_t)item_find(name);
				c->item[k].stack = (int16_t)(c->item[k].id ? stack : 0);
			}
		}
	}
	w->chestsEnd = pos;
	// signs: 1000 x { bool; if active: string text, int32 x, int32 y }
	for (int i = 0; i < MAX_SIGNS; i++) { free(w->signs[i].text); w->signs[i].text = NULL; }
	for (int i = 0; i < 1000; i++) {
		if (pos >= len) return -1;
		if (!d[pos++]) continue;
		char *text = (char *)malloc(SIGN_TEXT);
		if (!text) return -1;
		int n = str_read(d + pos, len - pos, text, SIGN_TEXT);
		if (n < 0 || pos + n + 8 > len) { free(text); return -1; }
		pos += n;
		uint32_t sx, sy;
		memcpy(&sx, d + pos, 4); memcpy(&sy, d + pos + 4, 4);
		sx = le32(sx); sy = le32(sy);                             // little-endian, like the PC
		pos += 8;
		w->signs[i].x = (int32_t)sx; w->signs[i].y = (int32_t)sy;
		w->signs[i].text = text;
	}
	// town NPCs: while (bool) { string name, float x, float y, bool homeless, int32 homeX, int32 homeY }
	w->npcsStart = pos;
	w->ntowns = 0;
	for (;;) {
		if (pos >= len) return -1;
		if (!d[pos++]) break;
		TownSave t;
		memset(&t, 0, sizeof t);
		int n = str_read(d + pos, len - pos, t.name, sizeof t.name);
		if (n < 0 || pos + n + 17 > len) return -1;
		pos += n;
		memcpy(&t.x, d + pos, 4);                 // little-endian floats, like the PC
		memcpy(&t.y, d + pos + 4, 4);
		{
			uint32_t u;
			memcpy(&u, &t.x, 4); u = le32(u); memcpy(&t.x, &u, 4);
			memcpy(&u, &t.y, 4); u = le32(u); memcpy(&t.y, &u, 4);
		}
		t.homeless = d[pos + 8];
		t.homeX = (int32_t)(d[pos + 9] | d[pos + 10] << 8 | d[pos + 11] << 16 | (uint32_t)d[pos + 12] << 24);
		t.homeY = (int32_t)(d[pos + 13] | d[pos + 14] << 8 | d[pos + 15] << 16 | (uint32_t)d[pos + 16] << 24);
		pos += 17;
		if (w->ntowns < MAX_TOWN) w->towns[w->ntowns++] = t;
	}
	w->npcsEnd = pos;
	return 0;
}

static int load_world(const char *path, World *w, world_progress_fn progress, const char **err) {
	Reader r;
	memset(w, 0, sizeof *w);
	memset(&r, 0, sizeof r);
	world_liquid_clear();
	memset(frame_important, 0, sizeof frame_important);
	for (size_t i = 0; i < sizeof frame_important_list; i++)
		frame_important[frame_important_list[i]] = 1;

	r.buf = io_buf;
	r.fd = open(path, O_RDONLY);
	if (r.fd < 0) { *err = "could not open file"; return -1; }
	r.total = (long)lseek(r.fd, 0, SEEK_END);
	lseek(r.fd, 0, SEEK_SET);

	// ---- header ----
	w->release = rd_i32(&r);
	if (w->release != WORLD_RELEASE) {
		*err = "not a Terraria 1.0.6.1 world (wrong release number)";
		close(r.fd);
		return -2;
	}
	rd_str(&r, w->name, sizeof w->name);
	w->worldID = rd_i32(&r);
	rd_i32(&r); rd_i32(&r); rd_i32(&r); rd_i32(&r);   // left/right/top/bottom (pixels)
	w->height = rd_i32(&r);                            // maxTilesY comes first
	w->width  = rd_i32(&r);                            // then maxTilesX
	w->spawnX = rd_i32(&r);
	w->spawnY = rd_i32(&r);
	w->worldSurface = rd_f64(&r);
	w->rockLayer    = rd_f64(&r);
	w->timeOffset = r.consumed + (long)r.pos;
	w->time = rd_f64(&r);
	w->dayTime = rd_u8(&r);
	w->moonPhase = rd_i32(&r);
	w->bloodMoon = rd_u8(&r);
	w->dungeonX = rd_i32(&r);
	w->dungeonY = rd_i32(&r);
	for (int k = 0; k < 3; k++) w->downedBoss[k] = rd_u8(&r);
	w->shadowOrbSmashed = rd_u8(&r);
	w->spawnMeteor = rd_u8(&r);
	w->shadowOrbCount = rd_u8(&r);
	rd_i32(&r); rd_i32(&r); rd_i32(&r);  // invasionDelay/Size/Type
	rd_f64(&r);                          // invasionX

	long header_len = r.consumed + (long)r.pos;
	if (w->width <= 0 || w->height <= 0 || w->width > 20000 || w->height > 5000) {
		*err = "world size looks wrong";
		close(r.fd);
		return -3;
	}

	size_t count = (size_t)w->width * (size_t)w->height;
	w->tiles = (Tile *)tiles_alloc(count * sizeof(Tile));
	if (!w->tiles) { *err = "not enough memory for this world"; close(r.fd); return -4; }

	w->lit = (uint8_t *)calloc((count + 7) / 8, 1);
	if (!w->lit) { *err = "not enough memory for the lighting flags"; tiles_release(w->tiles); w->tiles = NULL; close(r.fd); return -7; }

	// ---- tiles, column by column ----
	int last_pct = -1;
	for (int x = 0; x < w->width; x++) {
		Tile *col = &w->tiles[(size_t)x * w->height];
		for (int y = 0; y < w->height; y++) {
			unsigned type = TILE_NONE, wall = 0, level = 0, lava = 0;
			if (rd_u8(&r)) {                 // active
				type = rd_u8(&r);
				if (frame_important[type]) {
					int16_t fx = rd_i16(&r);
					int16_t fy = rd_i16(&r);
					w->frameTiles++;
					if (!keep_frame(w, (uint32_t)((size_t)x * w->height + y), fx, fy)) {
						*err = "not enough memory for furniture frames";
						tiles_release(w->tiles); w->tiles = NULL; free(w->lit); w->lit = NULL;
						close(r.fd);
						return -6;
					}
				}
				if (type >= TILE_NONE) type = TILE_NONE;   // unknown type: treat as empty
			}
			if (rd_u8(&r)) {                 // lighted
				size_t li = (size_t)x * w->height + y;
				w->lit[li >> 3] |= (uint8_t)(1 << (li & 7));
			}
			if (rd_u8(&r)) {                 // has wall
				wall = rd_u8(&r);
				if (wall > 31) wall = 0;
			}
			if (rd_u8(&r)) {                 // has liquid
				unsigned amount = rd_u8(&r);
				lava = rd_u8(&r) ? 1 : 0;
				level = liquid_level((int)amount);          // 1..7, the exact amount goes to the table below
				if (amount && (int)amount != liquid_canon(level)) {
					LiqEntry *e = liq_find(x, y, 1);
					if (e) { e->amount = (uint8_t)amount; e->used |= 1; }
				}
			}
			col[y] = (Tile)(type | (lava << 7) | (wall << 8) | (level << 13));
		}
		if (r.eof) {
			*err = "file ended early (world is cut off or not a 1.0.6 world)";
			tiles_release(w->tiles); w->tiles = NULL; free(w->lit); w->lit = NULL;
			close(r.fd);
			return -5;
		}
		int pct = (int)((long long)(x + 1) * 100 / w->width);
		if (progress && pct != last_pct) { progress(pct); last_pct = pct; }
	}
	// Chests, signs and NPCs follow. They're kept as they are, for saving.
	w->tilesEnd = r.consumed + (long)r.pos;
	w->headerLen = header_len;
	w->tailLen = r.total - w->tilesEnd;
	w->header = (uint8_t *)malloc(header_len);
	w->tail = (uint8_t *)malloc(w->tailLen > 0 ? w->tailLen : 1);
	if (!w->header || !w->tail) {
		*err = "not enough memory";
		free(w->header); free(w->tail); w->header = w->tail = NULL;
		tiles_release(w->tiles); w->tiles = NULL; free(w->lit); w->lit = NULL;
		close(r.fd);
		return -8;
	}
	lseek(r.fd, 0, SEEK_SET);
	long got = read_all(r.fd, w->header, header_len);
	lseek(r.fd, w->tilesEnd, SEEK_SET);
	got += read_all(r.fd, w->tail, w->tailLen);
	close(r.fd);
	if (got != header_len + w->tailLen) {
		*err = "could not read the whole file";
		free(w->header); free(w->tail); w->header = w->tail = NULL;
		tiles_release(w->tiles); w->tiles = NULL; free(w->lit); w->lit = NULL;
		return -9;
	}
	if (read_chests(w) != 0) {
		*err = "the chest data is damaged";
		world_free(w);
		return -10;
	}
	return 0;
}

int world_find_chest(const World *w, int x, int y) {
	if (!w->chests) return -1;
	for (int i = 0; i < MAX_CHESTS; i++)
		if (w->chests[i].active && w->chests[i].x == x && w->chests[i].y == y) return i;
	return -1;
}

void world_free(World *w) {
	if (w->signs) for (int i = 0; i < MAX_SIGNS; i++) free(w->signs[i].text);
	free(w->signs); w->signs = NULL;
	free(w->chests); w->chests = NULL;
	free(w->lit); w->lit = NULL;
	free(w->header); w->header = NULL;
	free(w->tail); w->tail = NULL;
	free(w->frameIndex); w->frameIndex = NULL;
	free(w->frameXY); w->frameXY = NULL;
	w->frameCount = w->frameCap = 0;
	tiles_release(w->tiles);
	w->tiles = NULL;
}

// ---- changing saved frames ----
static uint32_t frame_slot(const World *w, uint32_t key) {
	uint32_t lo = 0, hi = w->frameCount;
	while (lo < hi) {
		uint32_t mid = (lo + hi) / 2;
		if (w->frameIndex[mid] < key) lo = mid + 1; else hi = mid;
	}
	return lo;
}

int world_set_saved_frame(World *w, int x, int y, int fx, int fy) {
	uint32_t key = (uint32_t)((size_t)x * w->height + y);
	uint32_t i = frame_slot(w, key);
	if (i < w->frameCount && w->frameIndex[i] == key) {
		w->frameXY[i * 2] = (int16_t)fx;
		w->frameXY[i * 2 + 1] = (int16_t)fy;
		return 1;
	}
	// insert: grow by appending, then move the entry into its sorted place
	if (!keep_frame(w, key, (int16_t)fx, (int16_t)fy)) return 0;
	uint32_t last = w->frameCount - 1;
	if (i < last) {
		memmove(&w->frameIndex[i + 1], &w->frameIndex[i], (last - i) * sizeof(uint32_t));
		memmove(&w->frameXY[(i + 1) * 2], &w->frameXY[i * 2], (last - i) * 2 * sizeof(int16_t));
		w->frameIndex[i] = key;
		w->frameXY[i * 2] = (int16_t)fx;
		w->frameXY[i * 2 + 1] = (int16_t)fy;
	}
	return 1;
}

void world_remove_saved_frame(World *w, int x, int y) {
	uint32_t key = (uint32_t)((size_t)x * w->height + y);
	uint32_t i = frame_slot(w, key);
	if (i >= w->frameCount || w->frameIndex[i] != key) return;
	uint32_t n = w->frameCount - i - 1;
	memmove(&w->frameIndex[i], &w->frameIndex[i + 1], n * sizeof(uint32_t));
	memmove(&w->frameXY[i * 2], &w->frameXY[(i + 1) * 2], n * 2 * sizeof(int16_t));
	w->frameCount--;
}

int world_load(const char *path, World *w, world_progress_fn progress, const char **err) {
	sd_fast_begin(0);
	int rc = load_world(path, w, progress, err);
	sd_fast_end();
	return rc;
}

// ---- saving (WorldGen.saveWorld, release 22) ----
int wr_open(Writer *o, const char *path) {
	memset(o, 0, sizeof *o);
	o->buf = io_buf;
	o->cap = IO_SIZE;
	o->fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0666);
	if (o->fd < 0) return 0;
	sd_fast_begin(1);
	return 1;
}
void wr_flush(Writer *o) {
	size_t at = 0;
	while (at < o->n && !o->bad) {
		ssize_t k = write(o->fd, o->buf + at, o->n - at);
		if (k <= 0) o->bad = 1; else at += (size_t)k;
	}
	o->n = 0;
}
int wr_close(Writer *o) {                     // 1 if everything was written
	wr_flush(o);
	if (close(o->fd) != 0) o->bad = 1;
	if (!sd_fast_end()) o->bad = 1;
	return !o->bad;
}
void wr_i32(Writer *o, int32_t v) {
	wr_u8(o, (uint8_t)v); wr_u8(o, (uint8_t)(v >> 8)); wr_u8(o, (uint8_t)(v >> 16)); wr_u8(o, (uint8_t)(v >> 24));
}
void wr_bytes(Writer *o, const uint8_t *p, long len) {
	for (long i = 0; i < len; i++) wr_u8(o, p[i]);
}

int world_save(const World *w, const char *path, world_progress_fn progress, const char **err) {
	Writer o;
	char tmp[300], bak[300];
	snprintf(tmp, sizeof tmp, "%s.tmp", path);
	snprintf(bak, sizeof bak, "%s.bak", path);
	if (!w->chests) { *err = "no chest data"; return -5; }
	if (!wr_open(&o, tmp)) { *err = "could not create the save file"; return -1; }

	// header, with the current time of day put back in
	uint8_t *h = (uint8_t *)malloc(w->headerLen);
	if (!h) { wr_close(&o); remove(tmp); *err = "not enough memory"; return -2; }
	memcpy(h, w->header, w->headerLen);
	uint64_t tb;
	memcpy(&tb, &w->time, sizeof tb);
	for (int i = 0; i < 8; i++) h[w->timeOffset + i] = (uint8_t)(tb >> (8 * i));
	h[w->timeOffset + 8] = (uint8_t)(w->dayTime ? 1 : 0);
	h[w->timeOffset + 8 + 1 + 4] = (uint8_t)(w->bloodMoon ? 1 : 0);
	// after moonPhase and bloodMoon: dungeonX, dungeonY (int32 each), then downedBoss1..3
	for (int k = 0; k < 3; k++) h[w->timeOffset + 8 + 1 + 4 + 1 + 8 + k] = w->downedBoss[k];
	h[w->timeOffset + 8 + 1 + 4 + 1 + 8 + 3] = w->shadowOrbSmashed;
	h[w->timeOffset + 8 + 1 + 4 + 1 + 8 + 4] = w->spawnMeteor;
	h[w->timeOffset + 8 + 1 + 4 + 1 + 8 + 5] = w->shadowOrbCount;
	wr_bytes(&o, h, w->headerLen);
	free(h);

	// tiles, column by column
	uint32_t fi = 0;                      // walks the saved frames in step with the tiles
	int last_pct = -1;
	for (int x = 0; x < w->width; x++) {
		for (int y = 0; y < w->height; y++) {
			Tile t = world_tile(w, x, y);
			int type = tile_type(t);
			uint32_t key = (uint32_t)((size_t)x * w->height + y);
			while (fi < w->frameCount && w->frameIndex[fi] < key) fi++;
			if (type != TILE_NONE) {
				wr_u8(&o, 1);
				wr_u8(&o, (uint8_t)type);
				if (frame_important[type]) {
					int16_t fx = 0, fy = 0;
					if (fi < w->frameCount && w->frameIndex[fi] == key) {
						fx = w->frameXY[fi * 2];
						fy = w->frameXY[fi * 2 + 1];
					}
					wr_u8(&o, (uint8_t)(fx & 255)); wr_u8(&o, (uint8_t)((fx >> 8) & 255));
					wr_u8(&o, (uint8_t)(fy & 255)); wr_u8(&o, (uint8_t)((fy >> 8) & 255));
				}
			} else {
				wr_u8(&o, 0);
			}
			wr_u8(&o, (uint8_t)world_lit(w, x, y));
			int wall = tile_wall(t);
			if (wall) { wr_u8(&o, 1); wr_u8(&o, (uint8_t)wall); } else wr_u8(&o, 0);
			int level = tile_liquid(t);
			if (level) {
				int amount = world_liquid(w, x, y);
				wr_u8(&o, 1);
				wr_u8(&o, (uint8_t)(amount > 255 ? 255 : amount < 1 ? 1 : amount));
				wr_u8(&o, (uint8_t)tile_lava(t));
			} else {
				wr_u8(&o, 0);
			}
		}
		int pct = (int)((long long)(x + 1) * 100 / w->width);
		if (progress && pct != last_pct) { progress(pct); last_pct = pct; }
	}
	// chests, then signs, NPCs and the closing name/ID unchanged
	for (int i = 0; i < MAX_CHESTS; i++) {
		const Chest *c = &w->chests[i];
		wr_u8(&o, (uint8_t)(c->active != 0));
		if (!c->active) continue;
		wr_i32(&o, c->x);
		wr_i32(&o, c->y);
		for (int k = 0; k < CHEST_ITEMS; k++) {
			const Slot *it = &c->item[k];
			int stack = slot_empty(it) || it->id == ITEM_ZAPINATOR ? 0 : it->stack > 255 ? 255 : it->stack;
			wr_u8(&o, (uint8_t)stack);
			if (stack) {
				uint8_t buf[80];
				int n = str_write(buf, item_name(it->id));
				wr_bytes(&o, buf, n);
			}
		}
	}
	for (int i = 0; i < MAX_SIGNS; i++) {                                   // signs (Sign.TextSign:
		const WSign *sg = &w->signs[i];                                     // only where one still stands)
		int ok = sg->text && sg->x >= 0 && sg->y >= 0 && sg->x < w->width && sg->y < w->height;
		if (ok) { int t = tile_type(world_tile(w, sg->x, sg->y)); ok = t == 55 || t == 85; }
		wr_u8(&o, (uint8_t)ok);
		if (!ok) continue;
		static uint8_t buf[SIGN_TEXT + 8];
		wr_bytes(&o, buf, str_write(buf, sg->text));
		wr_i32(&o, sg->x);
		wr_i32(&o, sg->y);
	}
	for (int i = 0; i < w->ntowns; i++) {
		const TownSave *t = &w->towns[i];
		uint8_t buf[64];
		wr_u8(&o, 1);
		wr_bytes(&o, buf, str_write(buf, t->name));
		uint32_t u;
		memcpy(&u, &t->x, 4); wr_i32(&o, (int32_t)u);
		memcpy(&u, &t->y, 4); wr_i32(&o, (int32_t)u);
		wr_u8(&o, (uint8_t)(t->homeless != 0));
		wr_i32(&o, t->homeX);
		wr_i32(&o, t->homeY);
	}
	wr_u8(&o, 0);
	wr_bytes(&o, w->tail + w->npcsEnd, w->tailLen - w->npcsEnd);           // name and ID check
	if (!wr_close(&o)) { remove(tmp); *err = "writing the save file failed (card full?)"; return -3; }

	// keep the previous save as .bak, like the game
	remove(bak);
	rename(path, bak);
	if (rename(tmp, path) != 0) { *err = "could not replace the world file (saved as .tmp)"; return -4; }
	return 0;
}

// ---- signs (Sign.ReadSign / TextSign) ----
int world_read_sign(World *w, int x, int y) {
	if (!w->signs || x < 0 || y < 0 || x >= w->width || y >= w->height) return -1;
	int fx = 0, fy = 0;
	world_saved_frame(w, x, y, &fx, &fy);
	int cx = fx / 18, cy = fy / 18;
	while (cx > 1) cx -= 2;
	int sx = x - cx, sy = y - cy;
	if (sx < 0 || sy < 0) return -1;
	int t = tile_type(world_tile(w, sx, sy));
	if (t != 55 && t != 85) return -1;
	for (int i = 0; i < MAX_SIGNS; i++)
		if (w->signs[i].text && w->signs[i].x == sx && w->signs[i].y == sy) return i;
	for (int i = 0; i < MAX_SIGNS; i++)
		if (!w->signs[i].text) {
			w->signs[i].text = (char *)calloc(1, SIGN_TEXT);
			if (!w->signs[i].text) return -1;
			w->signs[i].x = sx; w->signs[i].y = sy;
			return i;
		}
	return -1;
}

void world_set_sign_text(World *w, int i, const char *text) {
	if (!w->signs || i < 0 || i >= MAX_SIGNS || !w->signs[i].text) return;
	snprintf(w->signs[i].text, SIGN_TEXT, "%s", text);
}
