// TerraView - crafting, ported from Terraria 1.0.6.1 (Player.AdjTiles, Recipe.FindRecipes, Recipe.Create).
#include <string.h>
#include "craft.h"

static void adj_tiles(CraftState *cs, const World *w, const Player *p) {
	memset(cs->adjTile, 0, sizeof cs->adjTile);
	cs->adjWater = 0;
	int cx = (int)((p->px + p->width * 0.5f) / 16.0f), cy = (int)((p->py + p->height) / 16.0f);
	for (int x = cx - 4; x <= cx + 4; x++)
		for (int y = cy - 3; y < cy + 3; y++) {
			if (x < 0 || y < 0 || x >= w->width || y >= w->height) continue;
			Tile t = world_tile(w, x, y);
			if (tile_type(t) != TILE_NONE) cs->adjTile[tile_type(t)] = 1;
			if (tile_liquid(t) && world_liquid(w, x, y) > 200 && !tile_lava(t)) cs->adjWater = 1;
		}
}

static int count_item(const Player *p, int id) {
	int n = 0;
	for (int i = 0; i < PLAYER_INV; i++)
		if (p->inventory[i].id == id && p->inventory[i].stack > 0) n += p->inventory[i].stack;
	return n;
}

static int can_make(const CraftState *cs, const Player *p, const Recipe *r) {
	for (int k = 0; k < r->nreq; k++)
		if (count_item(p, r->req[k].item) < r->req[k].stack) return 0;
	for (int k = 0; k < r->ntiles; k++)
		if (r->tiles[k] >= 0 && (r->tiles[k] >= 128 || !cs->adjTile[r->tiles[k]])) return 0;
	if (r->needWater && !cs->adjWater) return 0;
	return 1;
}

void craft_find(CraftState *cs, const World *w, const Player *p) {
	adj_tiles(cs, w, p);
	cs->count = 0;
	for (int i = 0; i < recipe_count && cs->count < MAX_AVAILABLE; i++)
		if (can_make(cs, p, &recipes[i])) cs->list[cs->count++] = i;
}

int craft_make(CraftState *cs, const World *w, Player *p, int ri, Slot *held) {
	if (ri < 0 || ri >= recipe_count) return 0;
	const Recipe *r = &recipes[ri];
	adj_tiles(cs, w, p);
	if (!can_make(cs, p, r)) return 0;
	// the result has to fit on the cursor
	if (!slot_empty(held)) {
		if (held->id != r->createItem || held->stack + r->createStack > item_max_stack(held->id)) return 0;
	}
	for (int k = 0; k < r->nreq; k++) {
		int need = r->req[k].stack;
		for (int i = 0; i < PLAYER_INV && need > 0; i++) {
			Slot *s = &p->inventory[i];
			if (s->id != r->req[k].item || s->stack <= 0) continue;
			int take = s->stack < need ? s->stack : need;
			s->stack -= take;
			need -= take;
			if (s->stack <= 0) slot_clear(s);
		}
	}
	if (slot_empty(held)) { held->id = (int16_t)r->createItem; held->stack = (int16_t)r->createStack; }
	else held->stack += r->createStack;
	return 1;
}
