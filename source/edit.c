// TerraView - mining and building, following Terraria 1.0.6.1's Player.ItemCheck.

#include <stdlib.h>
#include "edit.h"
#include "frame_rt.h"
#include <stdio.h>
#include "combat.h"
#include "npc.h"
#include "sound.h"

// Block types broken with a hammer (furniture and the like), from ItemCheck
int edit_tile_hammer(int t) {
	switch (t) {
	case 4: case 10: case 11: case 12: case 13: case 14: case 15: case 16: case 17: case 18:
	case 19: case 21: case 26: case 28: case 29: case 31: case 33: case 34: case 35: case 36:
	case 42: case 48: case 49: case 50: case 54: case 55: case 77: case 78: case 79: case 81:
	case 85: case 86: case 87: case 88: case 89: case 90: case 91: case 92: case 93: case 94:
	case 95: case 96: case 97: case 98: case 99: case 100: case 101: case 102: case 103:
	case 104: case 105: case 106:
		return 1;
	}
	return 0;
}

static const unsigned char no_fail[] = { 3, 4, 24, 32, 50, 61, 69, 73, 74, 82, 83, 84 };
static int tile_no_fail(int t) {
	for (size_t i = 0; i < sizeof no_fail; i++) if (no_fail[i] == t) return 1;
	return 0;
}
static int tile_dungeon(int t) { return t == 41 || t == 43 || t == 44; }
// Main.wallHouse in 1.0.6.1
static int wall_house(int w) {
	switch (w) { case 1: case 4: case 5: case 6: case 10: case 11: case 12: case 16: case 17: case 18: case 19: case 20: return 1; }
	return 0;
}
// Main.tileLavaDeath (only matters for the items on the hotbar)
static int tile_lava_death(int t) { return t == 4 || t == 19; }

int edit_in_reach(const Player *p, int tx, int ty, int boost) {
	const int rx = 5, ry = 4;
	if (p->px / 16.0f - rx - boost > tx) return 0;
	if ((p->px + p->width) / 16.0f + rx + boost - 1.0f < tx) return 0;
	if (p->py / 16.0f - ry - boost > ty) return 0;
	if ((p->py + p->height) / 16.0f + ry + boost - 2.0f < ty) return 0;
	return 1;
}

// Window of tiles the converted code may touch for one action (falling trees reach far up)
#define EDIT_R 40

static FrameWindow edit_fw;

static void begin(World *w, Player *p, int tx, int ty) {
	rt_block_x = p->px; rt_block_y = p->py; rt_block_w = (float)p->width; rt_block_h = (float)p->height;
	frame_edit_begin(&edit_fw, w, tx - EDIT_R, ty - EDIT_R, EDIT_R * 2 + 1, EDIT_R * 2 + 1);
}

static int finish(World *w) { return frame_edit_end(&edit_fw, w) > 0; }

// Take one of the selected item (consumable items used up, like ItemCheck's stack--)
static void use_one(Player *p) {
	Slot *s = &p->inventory[p->selectedItem];
	if (--s->stack <= 0) slot_clear(s);
}

int edit_use(World *w, Player *p, EditState *st, int tx, int ty, int use) {
	if (st->itemTime > 0) st->itemTime--;
	if (!use || st->itemTime > 0) return 0;
	Slot *slot = &p->inventory[p->selectedItem];
	if (slot_empty(slot)) return 0;
	const ItemDef *it = item_def(slot->id);
	if (tx < 1 || ty < 1 || tx >= w->width - 1 || ty >= w->height - 1) return 0;
	// potions and life crystals work anywhere (ItemCheck: healLife, Life Crystal)
	// and so do the buff potions, food and ale (ItemCheck: buffType once itemTime is 0)
	if (it->healLife > 0 || it->healMana > 0 || it->type == 29 || it->type == 109 || (it->buffType > 0 && it->mana <= 0)) {
		if (it->type == 29) {                       // Life Crystal
			if (p->statLifeMax >= 400) return 0;
			p->statLifeMax += 20;
			p->statLife += 20;
			combat_text_new(p->px, p->py, p->width, p->height, 0x64FF64FF, "20", 0);
		} else if (it->type == 109) {               // Mana Crystal
			if (p->statManaMax >= 200) return 0;
			p->statManaMax += 20;
			p->statMana += 20;
			combat_text_new(p->px, p->py, p->width, p->height, 0x6464FFFF, "20", 0);
		} else {
			char t[12];
			if (it->healLife > 0) {                 // Player.HealEffect / ManaEffect
				p->statLife += it->healLife;
				snprintf(t, sizeof t, "%d", it->healLife);
				combat_text_new(p->px, p->py, p->width, p->height, 0x64FF64FF, t, 0);
			}
			if (it->healMana > 0) {
				p->statMana += it->healMana;
				snprintf(t, sizeof t, "%d", it->healMana);
				combat_text_new(p->px, p->py, p->width, p->height, 0x6464FFFF, t, 0);
			}
			if (it->buffType > 0) player_add_buff(p, it->buffType, it->buffTime);
		}
		if (p->statLife > p->statLifeMax) p->statLife = p->statLifeMax;
		if (p->statMana > p->statManaMax2) p->statMana = p->statManaMax2;
		st->itemTime = it->useTime;
		if (it->consumable) use_one(p);
		return 0;
	}
	if (it->type == 361) {                         // the Goblin Battle Standard
		if (npc_invaded() || p->statLifeMax < 200) return 0;   // (kept if nobody would come)
		st->itemTime = it->useTime;
		sound_play(SND_ROAR, (int)p->px, (int)p->py, 0);
		npc_goblins();
		if (it->consumable) use_one(p);
		return 0;
	}
	if (!edit_in_reach(p, tx, ty, it->tileBoost)) return 0;
	int changed = 0;

	// ---- buckets ----
	if (it->type >= 205 && it->type <= 207) {
		int now = npc_bucket(it->type, tx, ty);
		if (!now) return 0;
		sound_play(SND_SPLASH, (int)p->px, (int)p->py, 1);
		st->itemTime = it->useTime;
		slot->id = (int16_t)now;
		slot->stack = 1;
		return 1;
	}

	// ---- tools: pickaxe, axe, hammer ----
	if (it->pick > 0 || it->axe > 0 || it->hammer > 0) {
		begin(w, p, tx, ty);
		VTile *v = vt_get(tx, ty);
		int acted = 0;
		if (v->active) {
			if (st->hitTileX != tx || st->hitTileY != ty) { st->hitTile = 0; st->hitTileX = tx; st->hitTileY = ty; }
			if (tile_no_fail(v->type)) st->hitTile = 100;
			int type = v->type;
			if (type == 27) {
				// sunflowers can't be hit at all
			} else if (edit_tile_hammer(type)) {
				st->hitTile += type == 48 ? it->hammer / 2 : it->hammer;
				if (ty > w->rockLayer && type == 77 && it->hammer < 60) st->hitTile = 0;
				if (it->hammer > 0 && type == 26) {              // a Demon Altar can't be broken: it hurts you
					player_hurt(p, p->statLife / 2, -p->direction);
					tf_KillTile(tx, ty, 1, 0, 0);
					st->hitTile = 0;
					st->itemTime = it->useTime;
					acted = 1;
				} else if (it->hammer > 0) {
					if (st->hitTile >= 100) { st->hitTile = 0; tf_KillTile(tx, ty, 0, 0, 0); }
					else tf_KillTile(tx, ty, 1, 0, 0);
					st->itemTime = it->useTime;
					acted = 1;
				}
			} else if (type == 5 || type == 30 || type == 72 || type == 80) {
				st->hitTile += type == 30 ? it->axe * 5 : type == 80 ? it->axe * 3 : it->axe;
				if (it->axe > 0) {
					if (st->hitTile >= 100) { st->hitTile = 0; tf_KillTile(tx, ty, 0, 0, 0); }
					else tf_KillTile(tx, ty, 1, 0, 0);
					st->itemTime = it->useTime;
					acted = 1;
				}
			} else if (it->pick > 0) {
				int half = tile_dungeon(type) || type == 37 || type == 25 || type == 58;
				st->hitTile += half ? it->pick / 2 : it->pick;
				if (type == 25 && it->pick < 65) st->hitTile = 0;
				else if (type == 37 && it->pick < 55) st->hitTile = 0;
				else if (type == 22 && ty > w->worldSurface && it->pick < 55) st->hitTile = 0;
				else if (type == 56 && it->pick < 65) st->hitTile = 0;
				else if (type == 58 && it->pick < 65) st->hitTile = 0;
				else if (tile_dungeon(type) && it->pick < 65 &&
				         (tx < w->width * 0.25 || tx > w->width * 0.75)) st->hitTile = 0;
				if (type == 0 || type == 40 || type == 53 || type == 57 || type == 59) st->hitTile += it->pick;
				if (st->hitTile >= 100) { st->hitTile = 0; tf_KillTile(tx, ty, 0, 0, 0); }
				else tf_KillTile(tx, ty, 1, 0, 0);
				st->itemTime = it->useTime;
				acted = 1;
			}
		}
		// hammer on a wall: house walls, or natural walls at an edge
		v = vt_get(tx, ty);
		if (!acted && it->hammer > 0 && v->wall > 0) {
			int ok = wall_house(v->wall);
			if (!ok)
				for (int x = tx - 1; x < tx + 2 && !ok; x++)
					for (int y = ty - 1; y < ty + 2 && !ok; y++)
						if (vt_get(x, y)->wall != v->wall) ok = 1;
			if (ok) {
				if (st->hitTileX != tx || st->hitTileY != ty) { st->hitTile = 0; st->hitTileX = tx; st->hitTileY = ty; }
				st->hitTile += (int)(it->hammer * 1.5f);
				if (st->hitTile >= 100) { st->hitTile = 0; tf_KillWall(tx, ty, 0); }
				else tf_KillWall(tx, ty, 1);
				st->itemTime = it->useTime / 2;
			}
		}
		return finish(w);
	}

	// ---- placing blocks ----
	if (it->createTile >= 0) {
		begin(w, p, tx, ty);
		int ct = it->createTile;
		VTile *v = vt_get(tx, ty);
		int lava_blocks = v->liquid > 0 && v->lava && (tileSolid[ct] || tile_lava_death(ct));
		int seeds = ct == 2 || ct == 23 || ct == 60 || ct == 70;   // grass seeds go onto dirt / mud
		if ((!v->active && !lava_blocks) || seeds) {
			int ok = 0;
			if (ct == 4) {                                      // torch: needs something to hang on
				VTile *b = vt_get(tx, ty + 1), *l = vt_get(tx - 1, ty), *r = vt_get(tx + 1, ty);
				VTile *lu = vt_get(tx - 1, ty - 1), *ru = vt_get(tx + 1, ty - 1);
				VTile *ld = vt_get(tx - 1, ty + 1), *rd = vt_get(tx + 1, ty + 1);
				int bt = b->active ? b->type : -1, lt = l->active ? l->type : -1, rt = r->active ? r->type : -1;
				int lut = lu->active ? lu->type : -1, rut = ru->active ? ru->type : -1;
				int ldt = ld->active ? ld->type : -1, rdt = rd->active ? rd->type : -1;
				(void)ldt;
				if (bt >= 0 && tileSolid[bt] && !tileNoAttach[bt]) ok = 1;
				else if ((lt >= 0 && tileSolid[lt] && !tileNoAttach[lt]) || (lt == 5 && lut == 5 && lut == 5)) ok = 1;
				else if ((rt >= 0 && tileSolid[rt] && !tileNoAttach[rt]) || (rt == 5 && rut == 5 && rdt == 5)) ok = 1;
			} else if (seeds) {
				ok = v->active && v->type == (ct == 2 || ct == 23 ? 0 : 59);   // dirt, or mud
			} else if (ct == 78 || ct == 98 || ct == 100) {     // pots and candelabras: on something
				VTile *b = vt_get(tx, ty + 1);
				ok = b->active && (tileSolid[b->type] || tileTable[b->type]);
			} else if (ct == 13 || ct == 29 || ct == 33 || ct == 49 || ct == 50 || ct == 103) {
				VTile *b = vt_get(tx, ty + 1);                   // bottles, candles, books...: on a table
				ok = b->active && tileTable[b->type];
			} else if (ct == 51) {                               // cobwebs hang on anything
				int dx[4] = { 1, -1, 0, 0 }, dy[4] = { 0, 0, 1, -1 };
				for (int k = 0; k < 4 && !ok; k++) { VTile *n = vt_get(tx + dx[k], ty + dy[k]); ok = n->active || n->wall > 0; }
			} else {
				int dx[4] = { 1, -1, 0, 0 }, dy[4] = { 0, 0, 1, -1 };
				for (int k = 0; k < 4 && !ok; k++) {
					VTile *n = vt_get(tx + dx[k], ty + dy[k]);
					if ((n->active && tileSolid[n->type]) || n->wall > 0) ok = 1;
				}
			}
			if (tileAlch[ct]) ok = 1;
			if (ok && tf_PlaceTile(tx, ty, ct, 0, 0, 0, it->placeStyle)) {
				st->itemTime = it->useTime;
				if (ct == 15 && p->direction == 1) {          // chairs face the way the player faces
					vt_get(tx, ty)->frameX += 18;
					vt_get(tx, ty - 1)->frameX += 18;
				}
				if (it->consumable) use_one(p);
				changed = 1;
			}
		}
		finish(w);
		return changed;
	}

	// ---- placing walls ----
	if (it->createWall > 0) {
		begin(w, p, tx, ty);
		int cw = it->createWall, ok = 0;
		int dx[4] = { 1, -1, 0, 0 }, dy[4] = { 0, 0, 1, -1 };
		for (int k = 0; k < 4 && !ok; k++) {
			VTile *n = vt_get(tx + dx[k], ty + dy[k]);
			if (n->active || n->wall > 0) ok = 1;
		}
		if (ok && vt_get(tx, ty)->wall != cw) {
			tf_PlaceWall(tx, ty, cw, 0);
			if (vt_get(tx, ty)->wall == cw) {
				st->itemTime = it->useTime;
				if (it->consumable) use_one(p);
				// fill one-block holes next to it, like the game
				for (int k = 0; k < 4; k++) {
					int nx = tx + dx[k], ny = ty + dy[k];
					if (vt_get(nx, ny)->wall) continue;
					int around = 0;
					for (int q = 0; q < 4; q++) if (vt_get(nx + dx[q], ny + dy[q])->wall == cw) around++;
					if (around == 4 && !slot_empty(slot) && slot->id) {
						tf_PlaceWall(nx, ny, cw, 0);
						if (vt_get(nx, ny)->wall == cw) use_one(p);
					}
				}
			}
		}
		return finish(w);
	}
	return 0;
}

int edit_interact(World *w, Player *p, int tx, int ty) {
	if (tx < 1 || ty < 1 || tx >= w->width - 1 || ty >= w->height - 1) return 0;
	if (!edit_in_reach(p, tx, ty, 0)) return 0;
	int t = tile_type(world_tile(w, tx, ty));
	if (t != 10 && t != 11) return 0;
	begin(w, p, tx, ty);
	if (t == 10) tf_OpenDoor(tx, ty, p->direction);     // Player: right click on a closed door
	else tf_CloseDoor(tx, ty, 0);
	return finish(w);
}

int edit_door(World *w, int open, int x, int y, int direction) {
	if (x < 2 || y < 2 || x >= w->width - 2 || y >= w->height - 2) return 0;
	static FrameWindow fw;
	float bx = rt_block_x, by = rt_block_y, bw = rt_block_w, bh = rt_block_h;
	frame_edit_begin(&fw, w, x - 6, y - 6, 13, 13);
	int r = open ? tf_OpenDoor(x, y, direction) : tf_CloseDoor(x, y, 0);
	int changed = frame_edit_end(&fw, w);
	rt_block_x = bx; rt_block_y = by; rt_block_w = bw; rt_block_h = bh;
	return r && changed;
}

int edit_no_drop;
int edit_kill_tile(World *w, int x, int y) {
	if (x < 2 || y < 2 || x >= w->width - 2 || y >= w->height - 2) return 0;
	static FrameWindow fw;
	frame_edit_begin(&fw, w, x - 8, y - 8, 17, 17);
	tf_KillTile(x, y, 0, 0, edit_no_drop);
	int changed = frame_edit_end(&fw, w);
	return changed > 0;
}

int edit_place_tile(World *w, int x, int y, int type) {
	if (x < 2 || y < 2 || x >= w->width - 2 || y >= w->height - 2) return 0;
	static FrameWindow fw;
	frame_edit_begin(&fw, w, x - 8, y - 8, 17, 17);
	int r = tf_PlaceTile(x, y, type, 0, 0, -1, 0);
	int changed = frame_edit_end(&fw, w);
	return r && changed > 0;
}

int edit_kill_wall(World *w, int x, int y) {
	if (x < 2 || y < 2 || x >= w->width - 2 || y >= w->height - 2) return 0;
	static FrameWindow fw;
	frame_edit_begin(&fw, w, x - 8, y - 8, 17, 17);
	tf_KillWall(x, y, 0);
	int changed = frame_edit_end(&fw, w);
	return changed > 0;
}
