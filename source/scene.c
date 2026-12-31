// TerraView - sprites for an area of the world, following Terraria 1.0.6.1's
// Main.DrawWalls, Main.DrawTiles and Main.DrawWater (without lighting and dust).

#include <stdlib.h>
#include <string.h>
#include "scene.h"

static const uint8_t solid_top[] = { 14, 16, 18, 19, 87, 88, 101 };
static int is_solid_top(int t) {
	for (size_t i = 0; i < sizeof solid_top; i++) if (solid_top[i] == t) return 1;
	return 0;
}

static Sprite *add(SpriteList *l) {
	if (l->count == l->cap) {
		int cap = l->cap ? l->cap * 2 : 4096;
		Sprite *n = (Sprite *)realloc(l->s, cap * sizeof(Sprite));
		if (!n) return NULL;
		l->s = n;
		l->cap = cap;
	}
	return &l->s[l->count++];
}

static int cur_tx, cur_ty;     // tile the next sprites belong to (for lighting)

static void put(SpriteList *l, int kind, int id, int sx, int sy, int sw, int sh, int dx, int dy, uint32_t color) {
	Sprite *s = add(l);
	if (!s) return;
	s->kind = (uint8_t)kind; s->id = (uint8_t)id;
	s->sx = (int16_t)sx; s->sy = (int16_t)sy; s->sw = (int16_t)sw; s->sh = (int16_t)sh;
	s->dx = dx; s->dy = dy; s->dw = (int16_t)sw; s->dh = (int16_t)sh;
	s->color = color;
	s->tx = (int16_t)cur_tx; s->ty = (int16_t)cur_ty;
}

// ---- world access for the liquid and tree rules ----
typedef struct { int active, type, liquid; } TileInfo;
static TileInfo info(const World *w, int x, int y) {
	TileInfo t = { 0, 0, 0 };
	if (x < 0 || y < 0 || x >= w->width || y >= w->height) return t;
	Tile p = world_tile(w, x, y);
	if (tile_type(p) != TILE_NONE) { t.active = 1; t.type = tile_type(p); }
	t.liquid = tile_liquid(p) ? world_liquid(w, x, y) : 0;
	return t;
}
static int solid_not_top(TileInfo t) { return t.active && tileSolid[t.type] && !is_solid_top(t.type); }

// ---- DrawTiles: size and offset of each block type ----
static void tile_size(int type, int *w, int *h, int *oy) {
	*oy = 0;
	if (type == 78 || type == 85) *oy = 2;
	if (type == 33 || type == 49) *oy = -4;
	switch (type) {
	case 3: case 4: case 5: case 24: case 33: case 49: case 61: case 71: *h = 20; break;
	case 14: case 15: case 16: case 17: case 18: case 20: case 21: case 26: case 27:
	case 32: case 69: case 72: case 77: case 80: *h = 18; break;
	default: *h = 16;
	}
	*w = (type == 4 || type == 5) ? 20 : 16;
	if (type == 73 || type == 74) { *oy -= 12; *h = 32; }
	if (type == 81) { *oy -= 8; *h = 26; *w = 24; }
	if (tileAlch[type]) { *h = 20; *oy = -1; }
}

// Tree style from the grass the tree grows on (searching down from y)
static int tree_style(const World *w, int x, int y) {
	for (int j = y; j < y + 100; j++) {
		TileInfo t = info(w, x, j);
		if (!t.active) continue;
		if (t.type == 2) return 0;
		if (t.type == 23) return 1;
		if (t.type == 60) return 2;
	}
	return 0;
}

static void tree_extras(SpriteList *l, const World *w, int x, int y, int type, int frameX, int frameY) {
	if (type == 5 && frameY >= 198 && frameX >= 22) {
		int var = frameY == 220 ? 1 : frameY == 242 ? 2 : 0;
		if (frameX == 22) {                                 // tree top
			int style = tree_style(w, x, y);
			int tw = 80, th = 80, ox = 32;
			if (style == 2) { tw = 114; th = 96; ox = 48; }
			put(l, TEX_MISC, MISC_TREE_TOPS + style, var * (tw + 2), 0, tw, th,
			    x * 16 - ox, y * 16 - th + 16, 0xFFFFFFFF);
		} else if (frameX == 44) {                          // branch on the left
			put(l, TEX_MISC, MISC_TREE_BRANCHES + tree_style(w, x + 1, y), 0, var * 42, 40, 40,
			    x * 16 - 24, y * 16 - 12, 0xFFFFFFFF);
		} else if (frameX == 66) {                          // branch on the right
			put(l, TEX_MISC, MISC_TREE_BRANCHES + tree_style(w, x - 1, y), 42, var * 42, 40, 40,
			    x * 16, y * 16 - 12, 0xFFFFFFFF);
		}
	}
	if (type == 72 && frameX >= 36) {                          // giant glowing mushroom cap
		int var = frameY == 18 ? 1 : frameY == 36 ? 2 : 0;
		put(l, TEX_MISC, MISC_SHROOM_TOPS, var * 62, 0, 60, 42, x * 16 - 22, y * 16 - 26, 0xFFFFFFFF);
	}
}

// ---- DrawWater (the normal, non-background pass) ----
static void liquid(SpriteList *l, const World *w, int x, int y) {
	TileInfo me = info(w, x, y);
	if (me.liquid <= 0) return;
	int lava = tile_lava(world_tile(w, x, y));
	TileInfo below = info(w, x, y + 1), above = info(w, x, y - 1);
	float gapf = (256 - me.liquid) / 32.0f;
	int gap = (int)gapf * 2;
	float alpha = 0.5f;
	int dx = x * 16, dy = y * 16 + gap;
	int sx = 0, sy = 0, sw = 16, sh = 16 - gap;

	if (below.liquid < 245 && !solid_not_top(below)) {
		float bgap = (256 - below.liquid) / 32.0f;
		alpha = 0.5f * (8.0f - gapf) / 4.0f;
		if (alpha > 0.55f) alpha = 0.55f;
		if (alpha < 0.35f) alpha = 0.35f;
		float half = gapf / 2.0f;
		if (below.liquid >= 200) {
			alpha = 0.5f;
			sy = 4; sh = (16 - gap) + (int)bgap * 2;
		} else if (above.liquid > 0) {
			sy = 4; sw = 16; sh = 16;
			alpha = 0.5f;
		} else if (below.liquid > 0) {
			dy = y * 16 + gap + (int)bgap * 2;
			sy = 4; sh = 16 - gap;
		} else {
			dx = x * 16 + (int)half;
			dy = y * 16 + (int)half * 2 + (int)bgap * 2;
			sy = 4; sw = 16 - (int)half * 2; sh = 16 - (int)half * 2;
		}
	} else if (above.liquid > 32) {
		sy = 4;
	} else if (gapf < 1.0f && solid_not_top(above)) {
		dy = y * 16;
		sy = 4; sh = 16;
	} else {
		int full = 1;
		for (int j = y + 1; j < y + 6; j++) {
			TileInfo t = info(w, x, j);
			if (solid_not_top(t)) break;
			if (t.liquid < 200) { full = 0; break; }
		}
		if (!full) { alpha = 0.5f; sy = 4; sh = 16; }
		else if (above.liquid > 0) sy = 2;
	}
	if (lava) { alpha *= 1.8f; if (alpha > 1.0f) alpha = 1.0f; }
	uint32_t a = (uint32_t)(alpha * 255.0f);
	if (sw <= 0 || sh <= 0) return;
	put(l, TEX_MISC, lava ? MISC_LAVA : MISC_WATER, sx, sy, sw, sh, dx, dy, 0xFFFFFF00u | a);
}

// Put sprites with the same picture together (a counting sort: the order inside a group stays).
static void group_by_texture(Sprite *s, int n) {
	static Sprite *tmp;
	static int cap;
	static int at[16 * 256 + 1];
	if (n < 2) return;
	if (cap < n) {
		free(tmp);
		cap = n + 1024;
		tmp = (Sprite *)malloc(cap * sizeof(Sprite));
		if (!tmp) { cap = 0; return; }                // (drawn in more pieces, but the same)
	}
	memset(at, 0, sizeof at);
#define KEY(q) ((((q).kind & 15) << 8 | ((q).id & 255)) + 1)
	for (int i = 0; i < n; i++) at[KEY(s[i])]++;
	for (int i = 1; i <= 16 * 256; i++) at[i] += at[i - 1];
	for (int i = 0; i < n; i++) tmp[at[KEY(s[i]) - 1]++] = s[i];
#undef KEY
	memcpy(s, tmp, n * sizeof(Sprite));
}

void scene_build(const World *w, FrameWindow *fw, SpriteList *back, SpriteList *liquids) {
	back->count = 0;
	liquids->count = 0;
	if (!fw->v) return;
	// walls: 32 x 32 frames centred on the tile (frames are stored at half size)
	for (int y = fw->y0; y < fw->y0 + fw->h; y++)
		for (int x = fw->x0; x < fw->x0 + fw->w; x++) {
			VTile *v = frame_at(fw, x, y);
			if (!v->wall) continue;
			cur_tx = x; cur_ty = y;
			if (v->wallFrameX >= 0 && v->wallFrameY >= 0)
				put(back, TEX_WALL, v->wall, v->wallFrameX * 2, v->wallFrameY * 2, 32, 32,
				    x * 16 - 8, y * 16 - 8, 0xFFFFFFFF);
			else
				put(back, TEX_COLOR, v->wall, 0, 0, 16, 16, x * 16, y * 16, 0xFFFFFFFF);
		}
	int walls_end = back->count;
	group_by_texture(back->s, walls_end);
	// blocks
	for (int y = fw->y0; y < fw->y0 + fw->h; y++)
		for (int x = fw->x0; x < fw->x0 + fw->w; x++) {
			VTile *v = frame_at(fw, x, y);
			if (!v->active) continue;
			cur_tx = x; cur_ty = y;
			int tw, th, oy;
			tile_size(v->type, &tw, &th, &oy);
			int fx = v->frameX, fy = v->frameY < 0 ? 0 : v->frameY;   // torches keep frameY = -1
			if (fx >= 0)
				put(back, TEX_TILE, v->type, fx, fy, tw, th, x * 16 - (tw - 16) / 2, y * 16 + oy, 0xFFFFFFFF);
			else
				put(back, TEX_COLOR, 128 + v->type, 0, 0, 16, 16, x * 16, y * 16, 0xFFFFFFFF);
		}
	group_by_texture(back->s + walls_end, back->count - walls_end);
	// tree tops, branches and mushroom caps on top of the blocks. A tree top reaches
	// up to 6 tiles above its trunk tile, so look a few rows below the area too.
	for (int y = fw->y0 - 1; y < fw->y0 + fw->h + 6 && y < w->height; y++)
		for (int x = fw->x0 - 3; x < fw->x0 + fw->w + 3; x++) {
			TileInfo t = info(w, x, y);
			int fx, fy;
			if (t.active && (t.type == 5 || t.type == 72) && world_saved_frame(w, x, y, &fx, &fy)) {
				cur_tx = x; cur_ty = y;
				tree_extras(back, w, x, y, t.type, fx, fy);
			}
		}
	scene_build_liquids(w, fw, liquids);
}

// only the water and lava (they move often; blocks don't)
void scene_build_liquids(const World *w, FrameWindow *fw, SpriteList *liquids) {
	liquids->count = 0;
	if (!fw->v) return;
	for (int y = fw->y0; y < fw->y0 + fw->h; y++)
		for (int x = fw->x0; x < fw->x0 + fw->w; x++) {
			cur_tx = x; cur_ty = y;
			liquid(liquids, w, x, y);
		}
}
