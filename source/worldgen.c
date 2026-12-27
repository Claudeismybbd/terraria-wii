// TerraView - world generation: the runtime under the converted 1.0.6.1 generator
// (worldgen_gen.c), the tile store it works on, and writing the result as a .wld file
// laid out exactly like WorldGen.saveWorld.
#include <stdio.h>
#include <stdarg.h>
#include <string.h>
#include "worldgen.h"
#include "worldgen_gen.h"
#include "worldgen_tables.h"
#include "items.h"

// ---------------- objects ----------------
GenChest *wgg_chest[WG_MAX_CHESTS];
GenNPC wgg_npc[WG_MAX_NPCS];
GenLiquid wgg_liquid[WG_MAX_LIQUID];
GenLiqBuf wgg_liqbuf[WG_MAX_LIQBUF];
NetRand wgg_genRand, wgg_mainRand, wgg_rand_dummy;
GenItem wgg_item_dummy; GenNPC wgg_npc_dummy; GenLiquid wgg_liquid_dummy; GenLiqBuf wgg_liqbuf_dummy;
V2 wgg_v2_dummy; GRect wgg_rect_dummy; float wgg_f_dummy; double wgg_d_dummy; int wgg_i_dummy;
int wgg_ai_dummy[64]; unsigned char wgg_ab_dummy[256]; float wgg_af_dummy[64]; double wgg_ad_dummy[64];
GenChest *wgg_ac_dummy[64]; GenItem wgg_am_dummy[64]; GenNPC wgg_an_dummy[64]; GenLiquid wgg_aq_dummy[64];
GenLiqBuf wgg_aB_dummy[64]; const char *wgg_as_dummy[64];

static GenChest chest_store[WG_MAX_CHESTS];
static wg_status_fn status_cb;
static int ticks_seed;

// ---------------- the tile store: worldgen_tiles.c ----------------
int  wg_tiles_alloc(int w, int h, int force, jmp_buf *oom);
void wg_tiles_free(void);
static int W, H;

// ---------------- try/catch ----------------
static jmp_buf *tries[64];
static int ntries;
void wg_try_push(jmp_buf *jb) { if (ntries < 64) tries[ntries++] = jb; }
void wg_try_pop(jmp_buf *jb) {
	while (ntries > 0 && tries[ntries - 1] != jb) ntries--;   // (a try a callee left by jumping)
	if (ntries > 0) ntries--;
}
jmp_buf *wg_try_top(void) { return ntries ? tries[ntries - 1] : NULL; }
int wg_in_try(void) { return ntries > 0; }
void wg_raise(void) {
	if (ntries > 0) longjmp(*tries[--ntries], 1);
}

void *wg_scratch_calloc(size_t n);
int wg_tiny_tuning = 1;

// ---------------- Tiny worlds: tuned to look like the phone version's ----------------
// The phone version (Terraria mobile 1.0, whose worlds are 1750 x 1000) uses its own settings:
// much less water and lava, more caves, richer ore, more life crystals and chests, smaller
// deserts. Measured on phone worlds, these passes bring a Tiny world close to them. They run
// between the generator's own steps (from wg_status) and use the game's own functions, and
// only for worlds narrower than 4200, so Small and up stay exactly the PC game's.
float wg_tiny_site[4] = { 1.0f, 1.0f, 1.0f, 1.0f };   // per use of maxTilesX / 4200 (see rt.h)
static int tiny;                                        // tuning on for this world
static NetRand tune_rand;
static char cur_stage[64];

// tuning amounts (extra per tile of world area), measured against three phone worlds
#ifndef CAVES
#define CAVES 0.00017          // more cave tunnels (phone: 44% of the underground is open)
#define COPPER 0.00062         // extra ore veins (phone: about 2x copper, 2.6x iron, 2x silver)
#define IRON 0.00078
#define SILVER 0.00036
#define GOLD 0.0001
#define GEMS 0.00035
#define WATER_KEEP 15          // percent of underground water / lava pools kept
#define LAVA_KEEP 15
#define SAND_SCALE 0.0f        // no surface deserts (the phone worlds have none)
#endif
static int tr(int lo, int hi) { return netrand_next_range(&tune_rand, lo, hi); }
static void extra_veins(int type, int count, int ylo, int yhi, int s0, int s1, int t0, int t1) {
	for (int k = 0; k < count; k++)
		wg_WorldGen_TileRunner(tr(0, wgg_Main_maxTilesX), tr(ylo, yhi), (double)tr(s0, s1), tr(t0, t1),
		                       type, 0, 0.0f, 0.0f, 0, 1);
}
// Remove whole underground pools of a liquid, keeping about keep_pct percent of them.
static void thin_liquid(int lava, int keep_pct) {
	int W = wgg_Main_maxTilesX, H = wgg_Main_maxTilesY, surf = (int)wgg_Main_worldSurface;
	uint8_t *seen = (uint8_t *)wg_scratch_calloc(((size_t)W * H + 7) / 8);
	int *stk = (int *)wg_scratch_calloc(sizeof(int) * 2 * 65536);
	int *pool = (int *)wg_scratch_calloc(sizeof(int) * 2 * 65536);
	if (!seen || !stk || !pool) return;
#define SEEN(x, y) (seen[((size_t)(x) * H + (y)) >> 3] & (1 << (((size_t)(x) * H + (y)) & 7)))
#define MARK(x, y) (seen[((size_t)(x) * H + (y)) >> 3] |= (uint8_t)(1 << (((size_t)(x) * H + (y)) & 7)))
	for (int x = 1; x < W - 1; x++)
		for (int y = surf; y < H - 1; y++) {
			int t = TH(x, y);
			if (SEEN(x, y) || !wg_get_liquid(t) || wg_get_lava(t) != lava) continue;
			int sp = 0, np = 0, touches_surface = 0;
			MARK(x, y); stk[sp++] = x; stk[sp++] = y;
			while (sp) {
				int cy = stk[--sp], cx = stk[--sp];
				if (np < 2 * 65536) { pool[np++] = cx; pool[np++] = cy; }
				if (cy <= surf) touches_surface = 1;
				static const int d[4][2] = { { 1, 0 }, { -1, 0 }, { 0, 1 }, { 0, -1 } };
				for (int k = 0; k < 4; k++) {
					int nx = cx + d[k][0], ny = cy + d[k][1];
					if (nx < 1 || ny < 1 || nx >= W - 1 || ny >= H - 1 || SEEN(nx, ny)) continue;
					int nt = TH(nx, ny);
					if (!wg_get_liquid(nt) || wg_get_lava(nt) != lava) continue;
					MARK(nx, ny);
					if (sp < 2 * 65536) { stk[sp++] = nx; stk[sp++] = ny; }
				}
			}
			if (touches_surface || tr(0, 100) < keep_pct) continue;
			for (int i = 0; i < np; i += 2) {
				int pt = TH(pool[i], pool[i + 1]);
				wg_set_liquid(pt, 0); wg_set_lava(pt, 0);
			}
		}
#undef SEEN
#undef MARK
}
static void tiny_before(const char *stage) {
	int W = wgg_Main_maxTilesX, H = wgg_Main_maxTilesY;
	int surf = (int)wgg_Main_worldSurface, rock = (int)wgg_Main_rockLayer;
	double area = (double)W * H;
	if (!strcmp(stage, "Generating large caves")) {          // after the small caves: more of them
		for (int k = 0; k < (int)(area * CAVES); k++)
			wg_WorldGen_TileRunner(tr(0, W), tr(surf, H), (double)tr(6, 20), tr(50, 300), -1, 0, 0.0f, 0.0f, 0, 1);
	} else if (!strcmp(stage, "Adding webs")) {              // after the ore: more of it
#ifdef WG_TUNE_DEBUG
		{ long c = 0; for (int x = 0; x < W; x++) for (int y = 0; y < H; y++) c += wg_get_active(TH(x, y)) && wg_get_type(TH(x, y)) == 7; fprintf(stderr, "copper before %ld\n", c); }
#endif
		extra_veins(7, (int)(area * COPPER), surf, H - 200, 3, 7, 3, 7);    // copper
		extra_veins(6, (int)(area * IRON), surf, H - 200, 3, 7, 3, 7);    // iron
		extra_veins(9, (int)(area * SILVER), rock, H - 200, 3, 7, 3, 7);    // silver
		extra_veins(8, (int)(area * GOLD), rock, H - 200, 3, 7, 3, 7);    // gold
#ifdef WG_TUNE_DEBUG
		{ long c = 0; for (int x = 0; x < W; x++) for (int y = 0; y < H; y++) c += wg_get_active(TH(x, y)) && wg_get_type(TH(x, y)) == 7; fprintf(stderr, "copper after %ld\n", c); }
#endif
	} else if (!strcmp(stage, "Gravitating sand")) {         // after the gems: more of them
		for (int k = 0; k < (int)(area * GEMS); k++)
			wg_WorldGen_TileRunner(tr(0, W), tr(rock, H - 150), (double)tr(2, 6), tr(3, 7), 63 + tr(0, 6), 0, 0.0f, 0.0f, 0, 1);
	} else if (!strcmp(stage, "Settling liquids")) {         // before settling: fewer pools
		thin_liquid(1, LAVA_KEEP);
		thin_liquid(0, WATER_KEEP);
	} else if (!strcmp(stage, "Hiding treasure")) {          // after the life crystals: more
		int want = (int)(area * 6E-05), got = 0;
		for (int k = 0; k < want * 200 && got < want; k++)
			if (wg_WorldGen_AddLifeCrystal(tr(1, W), tr(surf + 20, H))) got++;
	} else if (!strcmp(stage, "Hiding more treasure")) {     // after the chests: more
		int want = (int)(area * 1.1E-05), got = 0;
		for (int k = 0; k < want * 2000 && got < want; k++) {
			int x = tr(1, W), y = tr(surf + 20, H - 200);
			int t = TH(x, y);
			if (!TH_BAD(t) && wg_get_wall(t) != 8 && wg_get_wall(t) != 9 &&
			    wg_WorldGen_AddBuriedChest(x, y, 0, 1, -1)) got++;
		}
	}
}

// ---------------- helpers the converted code calls ----------------
void wg_status(const char *text) {
	if (tiny && text) {                                     // a new step starting?
		char st[64];
		size_t n = strcspn(text, ":");
		if (n >= sizeof st) n = sizeof st - 1;
		memcpy(st, text, n); st[n] = 0;
		while (n && (st[n - 1] == '.' || st[n - 1] == ' ')) st[--n] = 0;
		if (strcmp(st, cur_stage)) { snprintf(cur_stage, sizeof cur_stage, "%s", st); tiny_before(st); }
	}
	if (status_cb && text) status_cb(text);
}

static char strbuf[8][128];
static int strnext;
static char *next_buf(void) { return strbuf[strnext++ & 7]; }
const char *wg_itoa(int v) { char *b = next_buf(); snprintf(b, 128, "%d", v); return b; }
const char *wg_ftoa(double v) { char *b = next_buf(); snprintf(b, 128, "%g", v); return b; }
const char *wg_cat(int n, ...) {
	char *b = next_buf();
	b[0] = 0;
	va_list ap;
	va_start(ap, n);
	for (int i = 0; i < n; i++) {
		const char *s = va_arg(ap, const char *);
		if (s) strncat(b, s, 127 - strlen(b));
	}
	va_end(ap);
	return b;
}

void wg_item_set(GenItem *m, int type) {
	memset(m, 0, sizeof *m);
	if (type <= 0) return;
	m->type = type;
	m->stack = 1;
	snprintf(m->name, sizeof m->name, "%s", item_name(type));
}
void wg_item_set_name(GenItem *m, const char *name) {
	memset(m, 0, sizeof *m);
	int id = item_find(name);
	if (id <= 0) return;
	m->type = item_def(id)->type;
	m->stack = 1;
	snprintf(m->name, sizeof m->name, "%s", name);
}

int wg_chest_create(int x, int y) {
	for (int i = 0; i < WG_MAX_CHESTS; i++)
		if (wgg_chest[i] && wgg_chest[i]->x == x && wgg_chest[i]->y == y) return -1;
	for (int i = 0; i < WG_MAX_CHESTS; i++)
		if (!wgg_chest[i]) {
			wgg_chest[i] = &chest_store[i];
			memset(wgg_chest[i], 0, sizeof(GenChest));
			wgg_chest[i]->x = x;
			wgg_chest[i]->y = y;
			return i;
		}
	return -1;
}
int wg_chest_destroy(int x, int y) {
	for (int i = 0; i < WG_MAX_CHESTS; i++)
		if (wgg_chest[i] && wgg_chest[i]->x == x && wgg_chest[i]->y == y) {
			for (int k = 0; k < 20; k++) if (wgg_chest[i]->item[k].type > 0 && wgg_chest[i]->item[k].stack > 0) return 0;
			wgg_chest[i] = NULL;
		}
	return 1;
}

// NPC.NewNPC: only the Old Man is placed while generating (by the dungeon). Its size
// decides where it stands: position = (x - width / 2, y - height).
int wg_new_npc(int x, int y, int type, int start) {
	for (int i = start > 0 ? start : 0; i < 1000; i++) {
		GenNPC *n = &wgg_npc[i];
		if (n->active) continue;
		memset(n, 0, sizeof *n);
		n->active = 1;
		n->type = type;
		int wdt = 18, hgt = 40;                      // town NPCs (the Old Man) are 18 x 40
		n->x = (float)(x - wdt / 2);
		n->y = (float)(y - hgt);
		n->direction = 1;
		return i;
	}
	return 1000;
}

int wg_time_ticks(void) { return ticks_seed; }
// "new int[n]" in the game: from the scratch memory (worldgen_tiles.c), never freed one by
// one (the game leaves them to its garbage collector); all of it goes when the world is done.
int *wg_newarr_i(int n) { return (int *)wg_scratch_calloc((size_t)(n > 0 ? n : 1) * sizeof(int)); }
unsigned char *wg_newarr_b(int n) { return (unsigned char *)wg_scratch_calloc((size_t)(n > 0 ? n : 1)); }
float *wg_newarr_f(int n) { return (float *)wg_scratch_calloc((size_t)(n > 0 ? n : 1) * sizeof(float)); }
double *wg_newarr_d(int n) { return (double *)wg_scratch_calloc((size_t)(n > 0 ? n : 1) * sizeof(double)); }
void wg_throw(void) { fprintf(stderr, "worldgen: exception\n"); }

// ---------------- generating ----------------
const WorldSize wg_sizes[4] = {
	{ "Tiny", 1750, 1000 },              // Terraria 1.0 on phones (the only world size there)
	{ "Small", 4200, 1200 },
	{ "Medium", 6300, 1800 },
	{ "Large", 8400, 2400 },
};

static void set_tables(void) {
	wgg_Main_tileAlch = wgt_tileAlch;
	wgg_Main_tileDungeon = wgt_tileDungeon;
	wgg_Main_tileFrameImportant = wgt_tileFrameImportant;
	wgg_Main_tileLavaDeath = wgt_tileLavaDeath;
	wgg_Main_tileMergeDirt = wgt_tileMergeDirt;
	wgg_Main_tileNoAttach = wgt_tileNoAttach;
	wgg_Main_tileSolid = wgt_tileSolid;
	wgg_Main_tileSolidTop = wgt_tileSolidTop;
	wgg_Main_tileStone = wgt_tileStone;
	wgg_Main_tileTable = wgt_tileTable;
	wgg_Main_tileWaterDeath = wgt_tileWaterDeath;
}

// WorldGen.clearWorld (the parts the generator reads) and setWorldSize
static void clear_world(int w, int h) {
	// The game's static setup, again for every world: its arrays live in the scratch memory,
	// which on the Wii is handed back (to the game pictures) when the world is done.
	wg_WorldGen_cctor();
	wg_Liquid_cctor();
	set_tables();
	wgg_Main_maxTilesX = w;
	wgg_Main_maxTilesY = h;
	wgg_Main_maxSectionsX = w / 200;
	wgg_Main_maxSectionsY = h / 150;
	wgg_Main_dayTime = 1;
	wgg_Main_time = 13500.0;
	wgg_Main_moonPhase = 0;
	wgg_Main_bloodMoon = 0;
	wgg_Main_dungeonX = wgg_Main_dungeonY = 0;
	wgg_WorldGen_spawnEye = wgg_WorldGen_spawnNPC = 0;
	wgg_WorldGen_shadowOrbCount = 0;
	wgg_WorldGen_shadowOrbSmashed = wgg_WorldGen_spawnMeteor = 0;
	wgg_WorldGen_stopDrops = 0;
	wgg_WorldGen_noLiquidCheck = 0;
	wgg_Liquid_numLiquid = 0;
	wgg_LiquidBuffer_numLiquidBuffer = 0;
	wgg_WorldGen_lastMaxTilesX = w;
	wgg_WorldGen_lastMaxTilesY = h;
	memset(wgg_chest, 0, sizeof wgg_chest);
	memset(wgg_npc, 0, sizeof wgg_npc);
	memset(wgg_liquid, 0, sizeof wgg_liquid);
	memset(wgg_liqbuf, 0, sizeof wgg_liqbuf);
	wgg_WorldGen_worldCleared = 1;
}

static jmp_buf oom;
int worldgen_generate(int width, int height, int seed, wg_status_fn status) {
	return worldgen_generate_mode(width, height, seed, -1, status);
}
int worldgen_generate_mode(int width, int height, int seed, int mode, wg_status_fn status) {
	status_cb = status;
	W = width;
	H = height;
	ntries = 0;
	if (!wg_tiles_alloc(width, height, mode, &oom)) return 0;
	if (setjmp(oom)) {                              // a side table could not grow
		ntries = 0;
		wg_tiles_free();
		return 0;
	}
	ticks_seed = seed;
	netrand_seed(&wgg_mainRand, 0);
	tiny = width < 4200 && wg_tiny_tuning;
	wg_tiny_site[0] = tiny ? SAND_SCALE : 1.0f;
	cur_stage[0] = 0;
	netrand_seed(&tune_rand, seed ^ 0x2A1C);
	clear_world(width, height);
	wg_WorldGen_generateWorld(seed);
	return 1;
}

// ---------------- writing the .wld (WorldGen.saveWorld) ----------------
static void wr_u8(FILE *f, int v) { fputc(v & 255, f); }
static void wr_i16(FILE *f, int v) { wr_u8(f, v); wr_u8(f, v >> 8); }
static void wr_i32(FILE *f, int v) { wr_i16(f, v); wr_i16(f, v >> 16); }
static void wr_f32(FILE *f, float v) { uint32_t u; memcpy(&u, &v, 4); wr_i32(f, (int)u); }
static void wr_f64(FILE *f, double v) { uint64_t u; memcpy(&u, &v, 8); wr_i32(f, (int)u); wr_i32(f, (int)(u >> 32)); }
static void wr_str(FILE *f, const char *s) {            // BinaryWriter.Write(string): 7-bit length, UTF-8
	unsigned n = (unsigned)strlen(s);
	while (n >= 0x80) { wr_u8(f, (int)(n | 0x80)); n >>= 7; }
	wr_u8(f, (int)n);
	fwrite(s, 1, strlen(s), f);
}

int worldgen_save(const char *path, const char *name, wg_status_fn status) {
	FILE *f = fopen(path, "wb");
	if (!f) return 0;
	wr_i32(f, 22);                                       // Main.curRelease for 1.0.6.1
	wr_str(f, name);
	wr_i32(f, wgg_Main_worldID);
	wr_i32(f, 0);                                        // leftWorld
	wr_i32(f, W * 16);                                   // rightWorld
	wr_i32(f, 0);                                        // topWorld
	wr_i32(f, H * 16);                                   // bottomWorld
	wr_i32(f, H);
	wr_i32(f, W);
	wr_i32(f, wgg_Main_spawnTileX);
	wr_i32(f, wgg_Main_spawnTileY);
	wr_f64(f, wgg_Main_worldSurface);
	wr_f64(f, wgg_Main_rockLayer);
	wr_f64(f, 13500.0);                                  // a fresh world starts in the morning
	wr_u8(f, 1);                                         // dayTime
	wr_i32(f, 0);                                        // moonPhase
	wr_u8(f, 0);                                         // bloodMoon
	wr_i32(f, wgg_Main_dungeonX);
	wr_i32(f, wgg_Main_dungeonY);
	wr_u8(f, 0); wr_u8(f, 0); wr_u8(f, 0);               // downedBoss1-3
	wr_u8(f, wgg_WorldGen_shadowOrbSmashed);
	wr_u8(f, wgg_WorldGen_spawnMeteor);
	wr_u8(f, wgg_WorldGen_shadowOrbCount);
	wr_i32(f, 0); wr_i32(f, 0); wr_i32(f, 0);            // invasion delay, size, type
	wr_f64(f, 0.0);                                      // invasionX
	for (int x = 0; x < W; x++) {
		if (status && (x & 63) == 0) {
			char t[64];
			snprintf(t, sizeof t, "Saving world data: %d%%", (int)((float)x / W * 100.0f + 1.0f));
			status(t);
		}
		for (int y = 0; y < H; y++) {
			int t = TH(x, y);
			int act = wg_get_active(t);
			wr_u8(f, act);
			if (act) {
				int type = wg_get_type(t);
				wr_u8(f, type);
				if (type < 107 && wgt_tileFrameImportant[type]) { wr_i16(f, wg_get_frameX(t)); wr_i16(f, wg_get_frameY(t)); }
			}
			wr_u8(f, wg_get_lighted(t));
			int wall = wg_get_wall(t);
			if (wall > 0) { wr_u8(f, 1); wr_u8(f, wall); } else wr_u8(f, 0);
			int liq = wg_get_liquid(t);
			if (liq > 0) { wr_u8(f, 1); wr_u8(f, liq); wr_u8(f, wg_get_lava(t)); } else wr_u8(f, 0);
		}
	}
	for (int i = 0; i < WG_MAX_CHESTS; i++) {
		const GenChest *c = wgg_chest[i];
		if (!c) { wr_u8(f, 0); continue; }
		wr_u8(f, 1);
		wr_i32(f, c->x);
		wr_i32(f, c->y);
		for (int k = 0; k < 20; k++) {
			const GenItem *m = &c->item[k];
			if (m->type == 0) { wr_u8(f, 0); continue; }   // an empty slot: stack 0
			wr_u8(f, m->stack);
			if (m->stack > 0) wr_str(f, m->name);
		}
	}
	for (int i = 0; i < 1000; i++) wr_u8(f, 0);          // no signs yet
	for (int i = 0; i < 1000; i++) {                     // town NPCs (the Old Man)
		const GenNPC *n = &wgg_npc[i];
		if (!n->active) continue;
		wr_u8(f, 1);
		wr_str(f, n->type == 37 ? "Old Man" : "Guide");
		wr_f32(f, n->x);
		wr_f32(f, n->y);
		wr_u8(f, n->homeless);
		wr_i32(f, n->homeTileX);
		wr_i32(f, n->homeTileY);
	}
	wr_u8(f, 0);
	wr_u8(f, 1);                                         // validation: true, name, ID
	wr_str(f, name);
	wr_i32(f, wgg_Main_worldID);
	int ok = !ferror(f);
	if (fclose(f)) ok = 0;
	return ok;
}

void worldgen_free(void) { wg_tiles_free(); }
