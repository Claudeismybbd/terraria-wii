// TerraView - map colors (0xRRGGBB)
#ifndef TERRAVIEW_COLORS_H
#define TERRAVIEW_COLORS_H

#include <stdint.h>
#include "world.h"

extern const uint32_t tile_colors[128];
extern const uint32_t wall_colors[32];
extern const uint32_t color_water, color_lava;

uint32_t background_color(const World *w, int y);
// Final map color of the tile at (x, y): block, else wall/background with liquid on top.
uint32_t tile_color(const World *w, int x, int y);

#endif
