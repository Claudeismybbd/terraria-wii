// TerraView - runtime for the converted block-shaping code. See frame_rt.h.
#include <string.h>
#include "frame_rt.h"

static World *rt_world;   // the world being edited (for chests)

static void init_tables(void);
static void table(unsigned char *t, const unsigned char *on, int n) {
	for (int i = 0; i < n; i++) t[on[i]] = 1;
}

// ---- block property tables (values from Main.Initialize, 1.0.6.1) ----
unsigned char tileSolid[256], tileNoAttach[256], tileStone[256],
	tileMergeDirt[256], tileFrameImportant[256], tileAlch[256], tileSolidTop[256], tileTable[256];

void frame_tables_init(void) { init_tables(); }

static void init_tables(void) {
	static int done;
	if (done) return;
	done = 1;
	static const unsigned char solid[] = { 0, 1, 2, 6, 7, 8, 9, 10, 19, 22, 23, 25, 30, 37, 38,
		39, 40, 41, 43, 44, 45, 46, 47, 48, 53, 54, 56, 57, 58, 59, 60, 63, 64, 65, 66, 67, 68,
		70, 75, 76 };
	static const unsigned char noattach[] = { 3, 4, 10, 13, 14, 15, 16, 17, 18, 19, 20, 21, 27,
		50, 86, 87, 88, 89, 90, 91, 92, 93, 94, 95, 96, 97, 98, 99, 101, 102 };
	static const unsigned char stone[] = { 63, 64, 65, 66, 67, 68 };
	static const unsigned char mergedirt[] = { 1, 6, 7, 8, 9, 22, 25, 37, 40, 53, 56, 59 };
	static const unsigned char important[] = { 3, 5, 10, 11, 12, 13, 14, 15, 16, 17, 18, 20,
		21, 24, 26, 27, 28, 29, 31, 33, 34, 35, 36, 42, 50, 55, 61, 71, 72, 73, 74, 77, 78, 79,
		81, 82, 83, 84, 85, 86, 87, 88, 89, 90, 91, 92, 93, 94, 95, 96, 97, 98, 99, 100, 101,
		102, 103, 104, 105, 106 };
	static const unsigned char alch[] = { 82, 83, 84 };
	static const unsigned char solidtop[] = { 14, 16, 18, 19, 87, 88, 101 };
	static const unsigned char table_[] = { 14, 18, 19, 87, 88, 101 };
	table(tileSolidTop, solidtop, sizeof solidtop);
	table(tileTable, table_, sizeof table_);
	table(tileSolid, solid, sizeof solid);
	table(tileNoAttach, noattach, sizeof noattach);
	table(tileStone, stone, sizeof stone);
	table(tileMergeDirt, mergedirt, sizeof mergedirt);
	table(tileFrameImportant, important, sizeof important);
	table(tileAlch, alch, sizeof alch);
}

// ---- game globals the converted code reads or writes ----
int g_Main_maxTilesX, g_Main_maxTilesY, g_Main_myPlayer, g_Main_netMode, g_Main_player,
	g_Main_projectile, g_Main_rand, g_Main_worldSurface, g_Main_rockLayer, g_Main_dayTime, g_Main_bloodMoon;
int g_WorldGen_destroyObject, g_WorldGen_genRand, g_WorldGen_mergeDown, g_WorldGen_mergeLeft,
	g_WorldGen_mergeRight, g_WorldGen_mergeUp, g_WorldGen_noLiquidCheck,
	g_WorldGen_noTileActions = 1, g_WorldGen_shadowOrbCount, g_WorldGen_shadowOrbSmashed,
	g_WorldGen_spawnMeteor, g_WorldGen_stopDrops;
float rt_block_x = -1e9f, rt_block_y = -1e9f, rt_block_w = 0, rt_block_h = 0;

int tf_depth;
VTile g_dummy_tile;

// ---- random numbers: same tile always gets the same variant ----
static unsigned rng_state;
void rand_seed_tile(int x, int y) {
	if (tf_depth > 1) return;            // nested calls keep the outer tile's sequence
	rng_state = (unsigned)x * 73856093u ^ (unsigned)y * 19349663u ^ 0x9E3779B9u;
}
int rand_next(int lo, int hi) {
	rng_state = rng_state * 1664525u + 1013904223u;
	if (hi <= lo) return lo;
	return lo + (int)((rng_state >> 8) % (unsigned)(hi - lo));
}

// ---- the tile window ----
static const World *cur_world;
static FrameWindow *cur_fw;
static VTile scratch[16];
static int scratch_next;

static void set_globals(const World *world) {
	g_Main_maxTilesX = world->width;
	g_Main_maxTilesY = world->height;
	g_Main_worldSurface = (int)world->worldSurface;
	g_Main_rockLayer = (int)world->rockLayer;
	g_Main_dayTime = world->dayTime;
	g_Main_bloodMoon = world->bloodMoon;
}

static void materialize(VTile *v, int x, int y) {
	memset(v, 0, sizeof *v);
	v->frameX = v->frameY = -1;
	if (x < 0 || y < 0 || x >= cur_world->width || y >= cur_world->height) return;
	Tile t = world_tile(cur_world, x, y);
	int type = tile_type(t);
	if (type != TILE_NONE) {
		v->active = 1;
		v->type = type;
		if (tileFrameImportant[type]) {
			int fx, fy;
			if (world_saved_frame(cur_world, x, y, &fx, &fy)) { v->frameX = fx; v->frameY = fy; }
		}
	}
	v->wall = tile_wall(t);
	v->wallFrameX = v->wallFrameY = -1;
	v->liquid = world_liquid(cur_world, x, y);
	v->lava = tile_lava(t);
}

// Tiles outside the window that were asked for. They have to remember changes just like the ones
// inside: breaking a long vine or a tall stack goes from block to block, and if the far ones came
// back each time they'd be broken again and again (which froze the game).
#define EXTRA_SIZE 2048                       // a power of 2
typedef struct { int x, y; unsigned stamp; VTile v, before; } ExtraTile;
static ExtraTile *extra;
static unsigned extra_stamp = 1;
static int extra_count;
static void extra_reset(void) {
	if (!extra) extra = (ExtraTile *)calloc(EXTRA_SIZE, sizeof(ExtraTile));
	extra_stamp++;
	extra_count = 0;
}

VTile *vt_get(int x, int y) {
	FrameWindow *fw = cur_fw;
	if (fw && x >= fw->x0 - FRAME_MARGIN && x < fw->x0 + fw->w + FRAME_MARGIN &&
	    y >= fw->y0 - FRAME_MARGIN && y < fw->y0 + fw->h + FRAME_MARGIN)
		return frame_at(fw, x, y);
	if (fw && extra) {
		unsigned h = ((unsigned)x * 73856093u ^ (unsigned)y * 19349663u) & (EXTRA_SIZE - 1);
		while (extra[h].stamp == extra_stamp) {
			if (extra[h].x == x && extra[h].y == y) return &extra[h].v;
			h = (h + 1) & (EXTRA_SIZE - 1);
		}
		if (extra_count < EXTRA_SIZE * 3 / 4) {
			ExtraTile *e = &extra[h];
			e->x = x; e->y = y; e->stamp = extra_stamp;
			extra_count++;
			materialize(&e->v, x, y);
			e->before = e->v;
			return &e->v;
		}
	}
	// a throw-away copy (changes to it are discarded)
	VTile *v = &scratch[scratch_next++ & 15];
	materialize(v, x, y);
	if (fw) v->active = 0;                    // no room left: nothing there, so that chains end
	return v;
}

void frame_window(FrameWindow *fw, const World *world, int x0, int y0, int w, int h) {
	init_tables();
	int W = w + 2 * FRAME_MARGIN, H = h + 2 * FRAME_MARGIN;
	if (fw->cap < W * H) {
		free(fw->v);
		fw->v = (VTile *)malloc(sizeof(VTile) * W * H);
		fw->cap = fw->v ? W * H : 0;
		if (!fw->v) return;
	}
	fw->x0 = x0; fw->y0 = y0; fw->w = w; fw->h = h;
	cur_world = world;
	cur_fw = fw;
	set_globals(world);
	for (int yy = 0; yy < H; yy++)
		for (int xx = 0; xx < W; xx++)
			materialize(&fw->v[yy * W + xx], x0 - FRAME_MARGIN + xx, y0 - FRAME_MARGIN + yy);
	// Like WorldGen.EveryTileFrame after loading a world
	for (int y = y0; y < y0 + h; y++)
		for (int x = x0; x < x0 + w; x++) {
			tf_depth = 0;
			extra_reset();
			tf_TileFrame(x, y, 1, 0);
			tf_depth = 0;
			tf_WallFrame(x, y, 1);
		}
	cur_fw = NULL;
}

// The view moved a few tiles: keep the tiles already worked out, and only read and frame
// the new edge. Returns 0 if it moved too far (the caller does a whole frame_window).
int frame_window_scroll(FrameWindow *fw, const World *world, int x0, int y0) {
	static VTile *tmp;
	static int tmp_cap;
	if (!fw->v) return 0;
	int dx = x0 - fw->x0, dy = y0 - fw->y0;
	if (dx == 0 && dy == 0) return 1;
	if (abs(dx) * 2 >= fw->w || abs(dy) * 2 >= fw->h) return 0;
	int W = fw->w + 2 * FRAME_MARGIN, H = fw->h + 2 * FRAME_MARGIN;
	if (tmp_cap < W * H) {
		free(tmp);
		tmp = (VTile *)malloc(sizeof(VTile) * W * H);
		tmp_cap = tmp ? W * H : 0;
		if (!tmp) return 0;
	}
	init_tables();
	cur_world = world;
	set_globals(world);
	int ox0 = fw->x0, oy0 = fw->y0;
	for (int yy = 0; yy < H; yy++) {
		int oy = yy + dy;                      // the same world tile in the old buffer
		for (int xx = 0; xx < W; xx++) {
			int ox = xx + dx;
			if (ox >= 0 && oy >= 0 && ox < W && oy < H) tmp[yy * W + xx] = fw->v[oy * W + ox];
			else materialize(&tmp[yy * W + xx], x0 - FRAME_MARGIN + xx, y0 - FRAME_MARGIN + yy);
		}
	}
	memcpy(fw->v, tmp, sizeof(VTile) * W * H);
	fw->x0 = x0; fw->y0 = y0;
	cur_fw = fw;
	for (int y = y0; y < y0 + fw->h; y++)
		for (int x = x0; x < x0 + fw->w; x++) {
			if (x >= ox0 && x < ox0 + fw->w && y >= oy0 && y < oy0 + fw->h) continue;   // framed before
			tf_depth = 0;
			extra_reset();
			tf_TileFrame(x, y, 1, 0);
			tf_depth = 0;
			tf_WallFrame(x, y, 1);
		}
	cur_fw = NULL;
	return 1;
}

// ---- editing ----
static VTile *snapshot;
static int snapshot_cap;

void frame_edit_begin(FrameWindow *fw, World *world, int x0, int y0, int w, int h) {
	init_tables();
	rt_world = world;
	int W = w + 2 * FRAME_MARGIN, H = h + 2 * FRAME_MARGIN;
	if (fw->cap < W * H) {
		free(fw->v);
		fw->v = (VTile *)malloc(sizeof(VTile) * W * H);
		fw->cap = fw->v ? W * H : 0;
	}
	if (snapshot_cap < W * H) {
		free(snapshot);
		snapshot = (VTile *)malloc(sizeof(VTile) * W * H);
		snapshot_cap = snapshot ? W * H : 0;
	}
	if (!fw->v || !snapshot) { cur_fw = NULL; return; }
	fw->x0 = x0; fw->y0 = y0; fw->w = w; fw->h = h;
	cur_world = world;
	cur_fw = fw;
	set_globals(world);
	for (int yy = 0; yy < H; yy++)
		for (int xx = 0; xx < W; xx++) {
			VTile *v = &fw->v[yy * W + xx];
			materialize(v, x0 - FRAME_MARGIN + xx, y0 - FRAME_MARGIN + yy);
		}
	memcpy(snapshot, fw->v, sizeof(VTile) * W * H);
	extra_reset();
	tf_depth = 0;
}

// put a tile that changed back into the world
static int write_back(World *world, int x, int y, const VTile *n, const VTile *o) {
	if (x < 0 || y < 0 || x >= world->width || y >= world->height) return 0;
	int important = n->active && n->type < 256 && tileFrameImportant[n->type];
	int frames_changed = important && (n->frameX != o->frameX || n->frameY != o->frameY);
	if (n->active == o->active && (!n->active || n->type == o->type) && n->wall == o->wall &&
	    n->liquid == o->liquid && n->lava == o->lava && !frames_changed)
		return 0;
	unsigned type = (n->active && n->type < TILE_NONE) ? (unsigned)n->type : TILE_NONE;
	unsigned wall = (n->wall > 0 && n->wall < 32) ? (unsigned)n->wall : 0;
	int amount = n->liquid < 0 ? 0 : n->liquid > 255 ? 255 : n->liquid;
	Tile keep = world_tile(world, x, y);
	world_set_tile(world, x, y, (Tile)(type | (wall << 8) | (keep & (0x80 | (7u << 13)))));
	if (n->liquid != o->liquid || n->lava != o->lava) {
		world_set_liquid(world, x, y, amount, n->lava);
		if (amount) rt_add_water(x, y);      // moved liquid starts flowing again
	}
	if (type != TILE_NONE && tileFrameImportant[type])
		world_set_saved_frame(world, x, y, n->frameX < 0 ? 0 : n->frameX, n->frameY < 0 ? 0 : n->frameY);
	else
		world_remove_saved_frame(world, x, y);
	return 1;
}

int frame_edit_end(FrameWindow *fw, World *world) {
	if (!cur_fw || !fw->v) return 0;
	int W = fw->w + 2 * FRAME_MARGIN, H = fw->h + 2 * FRAME_MARGIN, changed = 0;
	for (int yy = 0; yy < H; yy++)
		for (int xx = 0; xx < W; xx++)
			changed += write_back(world, fw->x0 - FRAME_MARGIN + xx, fw->y0 - FRAME_MARGIN + yy,
			                      &fw->v[yy * W + xx], &snapshot[yy * W + xx]);
	if (extra && extra_count)
		for (int i = 0; i < EXTRA_SIZE; i++)
			if (extra[i].stamp == extra_stamp) changed += write_back(world, extra[i].x, extra[i].y, &extra[i].v, &extra[i].before);
	cur_fw = NULL;
	return changed;
}

// Falling sand: the game turns it into a projectile that lands as a block again.
// Here it drops straight down to where it would land.
int rt_new_projectile(double x, double y, double vx, double vy, int type, int damage, double knockBack, int owner) {
	(void)vx; (void)vy; (void)damage; (void)knockBack; (void)owner;
	if (type != 31 || !cur_fw) return 0;          // 31 = falling sand
	int tx = (int)(x / 16), ty = (int)(y / 16);
	int bottom = ty + 600 < g_Main_maxTilesY - 5 ? ty + 600 : g_Main_maxTilesY - 5;
	while (ty + 1 <= bottom) {
		VTile *below = vt_get(tx, ty + 1);
		if (below->active && (tileSolid[below->type] || tileSolidTop[below->type])) break;
		ty++;
	}
	VTile *v = vt_get(tx, ty);
	if (!v->active) {
		v->active = 1;
		v->type = 53;
		v->frameX = v->frameY = -1;
		tf_SquareTileFrame(tx, ty, 1);
	}
	return 0;
}

// Collision.EmptyTile: is the tile free (no block, unless ignored, and not inside the player)?
int (*rt_item_hook)(int x, int y, int w, int h, int type, int stack);

int rt_new_item(int x, int y, int w, int h, int type, int stack, int noBroadcast) {
	(void)noBroadcast;
	if (!rt_item_hook || type <= 0 || type >= ITEM_TYPES) return 0;
	return rt_item_hook(x, y, w, h, type, stack > 0 ? stack : 1);
}

static int water_q[1024][2], water_n;
void rt_add_water(int x, int y) {
	for (int i = water_n - 1; i >= 0 && i >= water_n - 8; i--)
		if (water_q[i][0] == x && water_q[i][1] == y) return;
	if (water_n < 1024) { water_q[water_n][0] = x; water_q[water_n][1] = y; water_n++; }
}
int rt_take_water(int *x, int *y) {
	if (!water_n) return 0;
	water_n--;
	*x = water_q[water_n][0];
	*y = water_q[water_n][1];
	return 1;
}

int rt_create_chest(int x, int y) {
	if (!rt_world || !rt_world->chests) return -1;
	if (world_find_chest(rt_world, x, y) >= 0) return -1;
	for (int i = 0; i < MAX_CHESTS; i++) {
		Chest *c = &rt_world->chests[i];
		if (c->active) continue;
		memset(c, 0, sizeof *c);
		c->active = 1; c->x = x; c->y = y;
		return i;
	}
	return -1;
}

int rt_destroy_chest(int x, int y) {
	if (!rt_world || !rt_world->chests) return 1;
	for (int i = 0; i < MAX_CHESTS; i++) {
		Chest *c = &rt_world->chests[i];
		if (!c->active || c->x != x || c->y != y) continue;
		for (int k = 0; k < CHEST_ITEMS; k++)
			if (!slot_empty(&c->item[k])) return 0;      // not empty: the chest stays
		c->active = 0;
	}
	return 1;
}

int rt_empty_tile(int i, int j, int ignoreTiles) {
	if (!ignoreTiles && vt_get(i, j)->active) return 0;
	float tx = (float)(i * 16), ty = (float)(j * 16);
	if (rt_block_x + rt_block_w > tx && rt_block_x < tx + 16 && rt_block_y + rt_block_h > ty && rt_block_y < ty + 16)
		return 0;
	return 1;
}
