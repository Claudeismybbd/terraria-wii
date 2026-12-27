// TerraView - lighting and time of day, from Terraria 1.0.6.1
// (Lighting.LightTiles / LightColor, and the day/night colors in Main.Draw / Main.UpdateTime).
#ifndef TERRAVIEW_LIGHT_H
#define TERRAVIEW_LIGHT_H

#include "world.h"

#define LIGHT_MARGIN 21   // the game lights 21 tiles past each screen edge
extern int light_margin;   // (fewer when zoomed out)

typedef struct {
	int x0, y0, w, h;     // area covered, in tiles
	float *c;             // brightness 0..1 per tile, row by row
	int cap;
	int counter;          // the game recomputes every other frame (lightSkip = 1)
} LightMap;

// Brightness of daylight for the current time (Main.tileColor, as 0..1).
float light_day_level(const World *w);
// Sky color multiplier for the background (0..1 per channel).
void  light_sky_tint(const World *w, float *r, float *g, float *b);

// Lighting.addLight: a moving light (held torch, glowstick, Shine potion...) for the next
// lighting pass, at tile (x, y) with brightness 0..1. Call it every frame the light is on.
void  light_add(int x, int y, float v);
// Player.nightVision (Night Owl) / Player.blind (Darkness): set each frame, used by the next pass
extern int light_night_vision, light_blind;

// Light the area around the visible tiles [vx0, vx1) x [vy0, vy1).
// Also updates the world's "lighted" flags, like the game.
void  light_compute(LightMap *m, World *w, int vx0, int vy0, int vx1, int vy1);

static inline float light_at(const LightMap *m, int x, int y) {
	x -= m->x0; y -= m->y0;
	if (!m->c || x < 0 || y < 0 || x >= m->w || y >= m->h) return 0.0f;
	return m->c[y * m->w + x];
}

// Main.UpdateTime: one tick (1/60 s). Day = 54000 ticks, night = 32400.
void  world_tick_time(World *w);
// Time of day as text, like the game's watch ("4:30 AM").
void  world_time_text(const World *w, char *out, int n);

#endif
