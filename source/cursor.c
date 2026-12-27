// TerraView - the console edition's cursor, from Player.UpdateMouse / UpdateMouseSmart
// (TerrariaOGC decompile), with the 1.0.6.1 tile rules.
#include <math.h>
#include "cursor.h"
#include "items.h"
#include "edit.h"
#include "frame_rt.h"

int cursor_smart;
static float rel_x, rel_y;                 // Player.relativeTargetX / Y

void cursor_console_reset(void) { rel_x = rel_y = 0; }

void cursor_console_move(const Player *p, float sx, float sy, float *wx, float *wy) {
	const ItemDef *d = item_def(p->inventory[p->selectedItem].id);
	int range = d->tileBoost;                              // + blockRange (0 in 1.0.6)
	float cx = p->px + p->width * 0.5f, cy = p->py + p->height * 0.5f;
	rel_x += sx * 6;
	rel_y -= sy * 6;
	float lx = (5 + range) * 16, ly = (4 + range) * 16;
	if (rel_x <= -lx) rel_x = -(lx - 1); else if (rel_x >= lx) rel_x = lx - 1;
	if (rel_y <= -ly) rel_y = -(ly - 1); else if (rel_y >= ly) rel_y = ly - 1;
	*wx = cx + rel_x;
	*wy = cy + rel_y;
}

static int axe_tile(int t) { return t == 5 || t == 30 || t == 72 || t == 80; }   // what an axe cuts in 1.0.6.1

static int active_at(const World *w, int x, int y, int *type) {
	if (x < 1 || y < 1 || x >= w->width - 1 || y >= w->height - 1) { *type = 0; return 0; }
	Tile t = world_tile(w, x, y);
	*type = tile_type(t);
	return *type != TILE_NONE;
}
static int wall_at(const World *w, int x, int y) {
	if (x < 1 || y < 1 || x >= w->width - 1 || y >= w->height - 1) return 0;
	return tile_wall(world_tile(w, x, y));
}
static int is_trunk(const World *w, int x, int y) { int t; return active_at(w, x, y, &t) && axe_tile(t); }

int cursor_smart_find(const World *w, const Player *p, float dx, float dy, float strength, float *wx, float *wy) {
	const ItemDef *d = item_def(p->inventory[p->selectedItem].id);
	int has_item = !slot_empty(&p->inventory[p->selectedItem]);
	float len = sqrtf(dx * dx + dy * dy);
	float cdx, cdy;                                        // controlDir: unit aim
	if (len < 0.001f) { cdx = (float)p->direction; cdy = 0; }
	else { cdx = dx / len; cdy = dy / len; }
	float cx = p->px + p->width * 0.5f, cy = p->py + p->height * 0.5f;
	int found = 0;
	float bestx = cx, besty = cy;
	if (has_item && (d->pick > 0 || d->axe > 0 || d->hammer > 0 || d->createTile >= 0 || d->createWall >= 0)) {
		int range = d->tileBoost;
		float vx = -cdy * 16, vy = cdx * 16;               // one tile across the aim
		float hx = p->px + (cdx >= 0 ? 20 : 0), hy = p->py + 21;   // the hand
		float sx = hx, sy = hy;
		int locx[3], locy[3], n = 0;
		for (int ray = 2; ray >= 0; ray--) {
			double fx = sx / 16.0, fy = sy / 16.0;
			int endx = (int)fx + (5 + range) * (cdx < 0 ? -1 : 1);
			int endy = (int)fy + (5 + range) * (cdy < 0 ? -1 : 1);
			for (int guard = 0; guard < 64; guard++) {
				int x = (int)fx, y = (int)fy, type;
				if (x < 0 || y < 0) break;
				int act = active_at(w, x, y, &type);
				int tool = (d->axe > 0 && act && axe_tile(type)) ||
				           (d->hammer > 0 && ((act && edit_tile_hammer(type)) || wall_at(w, x, y) > 0));
				int hit = tool || ((d->pick > 0 || d->createTile >= 0) && act && tileSolid[type]) || (d->pick > 0 && act && type == 51) ||
				          (d->createWall >= 0 && wall_at(w, x, y) == 0);
				if (hit) {
					int ok = 1;
					if (tool) {
						// a tree: aim at the trunk with two more trunk blocks above
						if (act && axe_tile(type) && !(is_trunk(w, x, y - 1) && is_trunk(w, x, y - 2))) {
							x--;
							if (!(is_trunk(w, x, y) && is_trunk(w, x, y - 1) && is_trunk(w, x, y - 2))) {
								x += 2;
								if (!(is_trunk(w, x, y) && is_trunk(w, x, y - 1) && is_trunk(w, x, y - 2))) x--;
							}
						}
					} else if (d->createWall < 0 || act) {
						if (!act) ok = 0;
						else if (d->pick > 0) {
							if (axe_tile(type) || edit_tile_hammer(type)) ok = 0;
						} else if (d->createTile >= 0) {
							// back off from the block toward the player, to an empty spot
							int t2;
							x = (int)(fx - cdx);
							if (active_at(w, x, y, &t2) && tileSolid[t2]) {
								x = (int)fx; y = (int)(fy - cdy);
								if (active_at(w, x, y, &t2) && tileSolid[t2]) {
									x = (int)(fx - cdx);
									if (active_at(w, x, y, &t2) && tileSolid[t2]) ok = 0;
								}
							}
							if (ok && active_at(w, x, y, &t2)) ok = 0;   // WorldGen.CanPlaceTile: the spot must be free
							if (!ok) { x = (int)fx; y = (int)fy; }
						}
					}
					if (ok && edit_in_reach(p, x, y, range)) {
						locx[n] = (x << 4) + 8; locy[n] = (y << 4) + 8; n++;
						break;
					}
				}
				if ((int)fx == endx || (int)fy == endy) break;
				fx += cdx; fy += cdy;
			}
			if (ray == 1) { sx -= 2 * vx; sy -= 2 * vy; }
			else { sx += vx; sy += vy; }
		}
		if (n > 0) {
			// the nearest of the rays' finds (torches: the farthest; axes alone: the lowest)
			float tx = hx, ty = hy;
			if (d->createTile == 4) { tx += cdx * 256; ty += cdy * 256; }
			else if (d->pick <= 0 && d->hammer <= 0 && d->createWall < 0 && d->createTile < 0 && d->axe > 0) ty += 42;
			int best = 0;
			float bd = (tx - locx[0]) * (tx - locx[0]) + (ty - locy[0]) * (ty - locy[0]);
			for (int k = 1; k < n; k++) {
				float dd = (tx - locx[k]) * (tx - locx[k]) + (ty - locy[k]) * (ty - locy[k]);
				if (dd < bd) { bd = dd; best = k; }
			}
			bestx = (float)locx[best]; besty = (float)locy[best];
			found = 1;
		}
	}
	if (!found) {
		// nothing to snap to: point out along the aim (32 px for a light push, 80 for a full one)
		float reach = len < 0.001f ? 16 : strength < 0.5f ? 32 : 80;
		bestx = cx + cdx * reach;
		besty = cy + cdy * reach;
	}
	*wx = bestx; *wy = besty;
	return found;
}
