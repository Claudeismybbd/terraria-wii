// TerraView - lighting, following Terraria 1.0.6.1's Lighting.LightTiles and LightColor.
//
// Light in 1.0.6.1 is one brightness value per tile (no colored light). Light
// sources set a starting brightness; then 2 passes of 4 sweeps (down, up, right,
// left) carry the brightest value along each line, losing 0.04 per tile through
// air and 0.16 per tile through blocks that stop light.

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "light.h"
#include "frame_rt.h"

// Main.tileBlockLight in 1.0.6.1
static const unsigned char block_light_list[] = { 0, 1, 2, 6, 7, 8, 9, 10, 22, 23, 25, 30, 32, 37, 38,
	39, 40, 41, 43, 44, 45, 46, 47, 48, 51, 52, 53, 56, 57, 58, 59, 60, 62, 63, 64, 65, 66, 67, 68,
	70, 75, 76 };
static unsigned char block_light[256];

// Tiles that can give light (the list at the start of the source check in LightTiles)
static const unsigned char source_list[] = { 4, 17, 31, 33, 34, 35, 36, 37, 42, 49, 58, 61, 70, 71, 72,
	76, 77, 19, 22, 26, 84, 92, 93, 95, 98, 100 };
static unsigned char is_source[256];

static void init_tables(void) {
	static int done;
	if (done) return;
	done = 1;
	for (size_t i = 0; i < sizeof block_light_list; i++) block_light[block_light_list[i]] = 1;
	for (size_t i = 0; i < sizeof source_list; i++) is_source[source_list[i]] = 1;
}

static unsigned rng = 12345;
static int rnd(int lo, int hi) {           // like Random.Next(lo, hi): lo <= n < hi
	rng = rng * 1664525u + 1013904223u;
	return lo + (int)((rng >> 8) % (unsigned)(hi - lo));
}

// ---- time of day ----
static void day_colors(const World *w, float *tr, float *tg, float *tb) {
	// loc6 in Main.Draw: the light color for tiles, white at midday
	float r = 255, g = 255, b = 255;
	double t = w->time;
	if (w->dayTime) {
		if (t < 13500.0) {
			float v = (float)(t / 13500.0);
			r = g = b = v * 200.0f + 55.0f;
		}
		if (t > 45900.0) {
			float v = (float)(1.0 - (t / 54000.0 - 0.85) * 6.66667);
			r = v * 200.0f + 55.0f; g = v * 85.0f + 55.0f; b = v * 135.0f + 55.0f;
		} else if (t > 37800.0) {
			float v = (float)(1.0 - (t / 54000.0 - 0.7) * 6.66667);
			r = v * 0.0f + 255.0f; g = v * 115.0f + 140.0f; b = v * 75.0f + 180.0f;
		}
	} else {
		float v = t < 16200.0 ? (float)(1.0 - t / 16200.0) : (float)((t / 32400.0 - 0.5) * 2.0);
		if (w->bloodMoon) { r = (60.0f - v * 60.0f) + 55.0f; g = v * 40.0f + 15.0f; b = v * 40.0f + 15.0f; }
		else { r = g = b = v * 40.0f + 15.0f; }
	}
	*tr = r; *tg = g; *tb = b;
}

float light_day_level(const World *w) {
	float r, g, b;
	day_colors(w, &r, &g, &b);
	int avg = (int)((unsigned char)r + (unsigned char)g + (unsigned char)b) / 3;   // tileColor = average
	return avg / 255.0f;
}

void light_sky_tint(const World *w, float *r, float *g, float *b) {
	day_colors(w, r, g, b);
	*r /= 255.0f; *g /= 255.0f; *b /= 255.0f;
}

void world_tick_time(World *w) {
	w->time += 1.0;
	if (!w->dayTime && w->time > 32400.0) { w->time = 0; w->dayTime = 1; w->bloodMoon = 0; }
	else if (w->dayTime && w->time > 54000.0) { w->time = 0; w->dayTime = 0; }
}

void world_time_text(const World *w, char *out, int n) {
	double t = w->time;
	if (!w->dayTime) t += 54000.0;
	t = t / 86400.0 * 24.0 - 7.5 - 12.0;          // the game's clock: day starts at 4:30 AM
	if (t < 0) t += 24.0;
	int h = (int)t, m = (int)((t - h) * 60.0);
	int am = h < 12;
	h %= 12;
	if (h == 0) h = 12;
	snprintf(out, n, "%d:%02d %s", h, m, am ? "AM" : "PM");
}

// ---- LightTiles ----
static World *cur;
static LightMap *map;
int light_night_vision, light_blind;

#define MAX_TEMP_LIGHTS 2000                     // Lighting.maxTempLights
static struct { short x, y; float v; } temp_light[MAX_TEMP_LIGHTS];
static int temp_count;

static short light_head[256], light_next[MAX_TEMP_LIGHTS];      // index + 1; 0: none
void light_add(int x, int y, float v) {
	int h = (x * 31 + y) & 255;
	for (int i = light_head[h]; i; i = light_next[i - 1])     // brightest one per tile
		if (temp_light[i - 1].x == x && temp_light[i - 1].y == y) { if (temp_light[i - 1].v < v) temp_light[i - 1].v = v; return; }
	if (temp_count >= MAX_TEMP_LIGHTS) return;
	temp_light[temp_count].x = (short)x;
	temp_light[temp_count].y = (short)y;
	temp_light[temp_count].v = v;
	light_next[temp_count] = light_head[h];
	light_head[h] = (short)++temp_count;
}
static float negLight, negLight2;

static inline float *cell(int x, int y) { return &map->c[(y - map->y0) * map->w + (x - map->x0)]; }

// Lighting.LightColor(i, j), which carries the brightness along the 8 sweeps. The world is in the
// Wii's slow memory, so what a tile does to light is noted once per tile (in tile_kind) and the
// sweeps only use that and the brightness map: the same results, several times faster.
enum { K_AIR, K_BLOCK, K_OUTSIDE, K_CAN_LIT = 4 };    // can be marked as lit (WorldGen's "lighted" flag)
static unsigned char *tile_kind;
static int kind_cap;
static float dec_of[2];

static inline float carry(float lc, float *c, unsigned char *k, int x, int y) {
	if (*c > lc) lc = *c;
	else if (lc == 0.0f) return 0.0f;
	else *c = lc;
	int kind = *k & 3;
	if (kind == K_OUTSIDE) return lc;                 // the game stops here too
	lc -= dec_of[kind];
	if (!(lc > 0.0f)) return 0.0f;
	if (*k & K_CAN_LIT) { *k &= 3; world_set_lit(cur, x, y); }
	return lc;
}
static void sweeps(int x0, int y0, int W, int H) {
	static float line[512];                          // up and down go row by row, all columns together
	int wide = W <= 512;
	for (int d = 0; d < 2; d++) {
		if (wide) {
			for (int i = 0; i < W; i++) line[i] = 0;
			for (int n = 0; n < H; n++) {
				int j = d ? H - 1 - n : n;
				float *c = map->c + j * W;
				unsigned char *k = tile_kind + j * W;
				for (int i = 0; i < W; i++) line[i] = carry(line[i], c + i, k + i, x0 + i, y0 + j);
			}
		} else for (int i = 0; i < W; i++) {
			float lc = 0;
			for (int n = 0; n < H; n++) { int j = d ? H - 1 - n : n; lc = carry(lc, map->c + j * W + i, tile_kind + j * W + i, x0 + i, y0 + j); }
		}
	}
	for (int d = 0; d < 2; d++)
		for (int j = 0; j < H; j++) {
			float lc = 0, *c = map->c + j * W;
			unsigned char *k = tile_kind + j * W;
			if (d) for (int i = W - 1; i >= 0; i--) lc = carry(lc, c + i, k + i, x0 + i, y0 + j);
			else for (int i = 0; i < W; i++) lc = carry(lc, c + i, k + i, x0 + i, y0 + j);
		}
}

static void source(int x, int y, float day) {
	float *c = cell(x, y);
	Tile t = world_tile(cur, x, y);
	int type = tile_type(t), active = type != TILE_NONE;
	int liquid = tile_liquid(t) ? world_liquid(cur, x, y) : 0;
	if (liquid && tile_lava(t)) {
		float v = (float)(liquid / 255) * 0.4f + 0.1f;      // integer division, as in the game
		if (*c < v) *c = v;
	}
	if (active && tileSolid[type] && type != 22 && type != 37 && type != 58 && type != 70 && type != 76)
		return;
	if (!world_lit(cur, x, y) && !(active && is_source[type])) return;
	// sky light
	if (day * 255.0f > *c * 255.0f && !tile_wall(t) && y < cur->worldSurface && liquid < 200)
		*c = day;
	if (!active) return;
	int fx = 0, fy = 0;
	if (tileFrameImportant[type]) world_saved_frame(cur, x, y, &fx, &fy);
	switch (type) {
	case 93: case 100: if (fy == 0) *c = 1.0f; return;
	case 98: *c = 1.0f; return;
	case 92: if (fy <= 18) *c = 1.0f; return;
	case 4: case 33: case 34: case 35: case 36: *c = 1.0f; return;
	case 17: case 77: if (*c < 0.8f) *c = 0.8f; return;
	case 37: if (*c < 0.6f) *c = 0.6f; return;
	case 22: if (*c < 0.2f) *c = 0.2f; return;
	case 42: case 49: if (*c < 0.75f) *c = 0.75f; return;
	case 95: if (*c < 0.85f) *c = 0.85f; return;
	case 70: case 71: case 72: { float v = rnd(48, 52) * 0.01f; if (*c < v) *c = v; return; }
	case 61: if (fx == 144 && *c < 0.75f) *c = 0.75f; return;
	case 31: case 26: { float v = 0.4f + rnd(-5, 6) * 0.01f; if (*c < v) *c = v; return; }
	case 84: {
		float v = 0.0f;
		if (fx / 18 == 2) v = 0.35f;        // daybloom-type glow (the game pulses it with the text color)
		if (fx / 18 == 5) v = 0.7f;
		if (*c < v) *c = v;
		return;
	}
	}
}

int light_margin = LIGHT_MARGIN;
void light_compute(LightMap *m, World *w, int vx0, int vy0, int vx1, int vy1) {
	init_tables();
	int x0 = vx0 - light_margin, y0 = vy0 - light_margin;
	int x1 = vx1 + light_margin, y1 = vy1 + light_margin;
	int W = x1 - x0, H = y1 - y0;
	// lightSkip = 1: recompute every other frame, also while moving as long as the last
	// map still covers the screen with some light from off-screen around it
	int covers = m->c && vx0 - 4 >= m->x0 && vy0 - 4 >= m->y0 && vx1 + 4 <= m->x0 + m->w && vy1 + 4 <= m->y0 + m->h;
	if (covers && (++m->counter & 1)) return;
	if (m->cap < W * H) {
		free(m->c);
		m->c = (float *)malloc(sizeof(float) * W * H);
		m->cap = m->c ? W * H : 0;
		if (!m->c) return;
	}
	if (kind_cap < W * H) {
		free(tile_kind);
		tile_kind = (unsigned char *)malloc(W * H);
		kind_cap = tile_kind ? W * H : 0;
		if (!tile_kind) return;
	}
	m->x0 = x0; m->y0 = y0; m->w = W; m->h = H;
	for (int i = 0; i < W * H; i++) m->c[i] = 0.0f;
	cur = w;
	map = m;
	float day = light_day_level(w);
	for (int x = x0; x < x1; x++)
		for (int y = y0; y < y1; y++)
			if (x >= 0 && y >= 0 && x < w->width && y < w->height) {
				int type = tile_type(world_tile(w, x, y)), active = type != TILE_NONE;
				tile_kind[(y - y0) * W + (x - x0)] = (active && block_light[type] ? K_BLOCK : K_AIR) |
					((!active || !tileSolid[type]) && y < w->worldSurface && !world_lit(w, x, y) ? K_CAN_LIT : 0);
				source(x, y, day);
			} else tile_kind[(y - y0) * W + (x - x0)] = K_OUTSIDE;
	for (int i = 0; i < temp_count; i++) {          // moving lights (Lighting.addLight)
		int x = temp_light[i].x, y = temp_light[i].y;
		if (x < x0 || y < y0 || x >= x1 || y >= y1) continue;
		float *c = cell(x, y);
		if (*c < temp_light[i].v) *c = temp_light[i].v;
	}
	temp_count = 0;
	memset(light_head, 0, sizeof light_head);
	negLight = 0.04f;
	negLight2 = 0.16f;
	if (light_night_vision) { negLight -= 0.013f; negLight2 -= 0.04f; }   // Night Owl
	if (light_blind) { negLight += 0.03f; negLight2 += 0.06f; }           // Darkness
	light_night_vision = light_blind = 0;            // the player sets them again each frame
	dec_of[K_AIR] = negLight; dec_of[K_BLOCK] = negLight2;
	for (int pass = 0; pass < 2; pass++) sweeps(x0, y0, W, H);        // lightPasses = 2

}
