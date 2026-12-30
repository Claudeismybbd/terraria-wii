// TerraView - items lying in the world, ported from Terraria 1.0.6.1
// (Item.NewItem, Item.UpdateItem, Player.UpdatePlayer item grabbing, Player.GetItem).
#include <string.h>
#include "sound.h"
#include "light.h"
#include "drops.h"
#include "combat.h"
#include "npc.h"
#include "frame_rt.h"

Drop drops[MAX_DROPS];
static const World *drop_world;

#define GRAB_RANGE     38       // Player.itemGrabRange
#define GRAB_SPEED     0.45f    // Player.itemGrabSpeed
#define GRAB_SPEED_MAX 4.0f     // Player.itemGrabSpeedMax

void drops_clear(void) { memset(drops, 0, sizeof drops); }

static int hook(int x, int y, int w, int h, int type, int stack) { return drops_new(x, y, w, h, type, stack); }

void drops_set_world(const World *w) {
	drop_world = w;
	rt_item_hook = hook;
}

static int is_coin(int id) { return id >= 71 && id <= 74; }

int drops_new(int x, int y, int w, int h, int id, int stack) {
	if (id <= 0 || id >= ITEM_ALL) return -1;
	int n = MAX_DROPS;
	for (int i = 0; i < MAX_DROPS; i++) if (!drops[i].active) { n = i; break; }
	if (n == MAX_DROPS) {                             // full: replace the oldest
		int best = 0;
		n = 0;
		for (int i = 0; i < MAX_DROPS; i++) if (drops[i].spawnTime > best) { best = drops[i].spawnTime; n = i; }
	}
	Drop *d = &drops[n];
	memset(d, 0, sizeof *d);
	const ItemDef *def = item_def(id);
	d->width = def->width > 0 ? def->width : 16;
	d->height = def->height > 0 ? def->height : 16;
	d->x = (float)(x + w / 2 - d->width / 2);
	d->y = (float)(y + h / 2 - d->height / 2);
	if (drop_world) d->wet = collision_wet(drop_world, d->x, d->y, d->width, d->height, NULL);
	d->vx = rand_next(-30, 31) * 0.1f;
	d->vy = rand_next(-40, -15) * 0.1f;
	d->item.id = (int16_t)id;
	d->item.stack = (int16_t)(stack > 0 ? stack : 1);
	d->active = 1;
	return n;
}

void drops_throw(const Player *p, Slot it) {
	if (slot_empty(&it)) return;
	int n = drops_new((int)p->px, (int)p->py, p->width, p->height, it.id, it.stack);
	if (n < 0) return;
	drops[n].noGrabDelay = 100;
	drops[n].vx = p->direction * 4.0f + p->vx;    // Player.dropItem-like toss
	drops[n].vy = -2.0f;
}

static void update_one(const World *w, Drop *d) {
	float gravity = 0.1f, maxFall = 7.0f;
	if (d->wet) { maxFall = 5.0f; gravity = 0.08f; }
	float halfX = d->vx * 0.5f, halfY = d->vy * 0.5f;   // movement in water is halved
	if (!d->beingGrabbed) {
		d->vy += gravity;
		if (d->vy > maxFall) d->vy = maxFall;
		d->vx *= 0.95f;
		if (d->vx < 0.1f && d->vx > -0.1f) d->vx = 0;
		int lava = 0;
		int wet = collision_wet(w, d->x, d->y, d->width, d->height, &lava);
		if (lava) d->lavaWet = 1;
		d->wet = wet;
		if (!d->wet) d->lavaWet = 0;
		if (d->wet) {
			float ox = d->vx, oy = d->vy;
			collision_tile(w, d->x, d->y, &d->vx, &d->vy, d->width, d->height, 0, 0);
			halfX = d->vx == ox ? halfX : d->vx;
			halfY = d->vy == oy ? halfY : d->vy;
		} else {
			collision_tile(w, d->x, d->y, &d->vx, &d->vy, d->width, d->height, 0, 0);
		}
		// lava burns items, except a few and anything rare
		int t = item_def(d->item.id)->type;
		if (d->lavaWet && t != 312 && t != 318 && t != 173 && t != 174 && t != 175 && !item_def(d->item.id)->rare) {
			if (t == 267)                                  // a Guide Voodoo Doll in lava: the Guide dies
				for (int i = 0; i < NPC_COUNT; i++)
					if (g_npc[i].active && g_npc[i].type == 22) NPC_StrikeNPC(&g_npc[i], 9999, 10, -g_npc[i].direction, 0);
			d->active = 0;
			return;
		}
		if (t == 75 && npc_world && npc_world->dayTime) {  // fallen stars fade away at dawn
			for (int k = 0; k < 10; k++)
				Dust_NewDust(v2(d->x, d->y), d->width, d->height, 15, d->vx, d->vy, 150, 0, 1.2);
			d->active = 0;
			return;
		}
	} else {
		d->beingGrabbed = 0;
	}
	if (d->spawnTime < 2147483646) d->spawnTime++;
	if (d->wet) { d->x += halfX; d->y += halfY; }
	else { d->x += d->vx; d->y += d->vy; }
	if (d->noGrabDelay > 0) d->noGrabDelay--;
	if (d->y > w->height * 16.0f || d->x < 0 || d->x > w->width * 16.0f) d->active = 0;
}

// ---- Player.DoCoins / FillAmmo / ItemSpace / GetItem ----
static void do_coins(Player *p, int i) {
	Slot *s = &p->inventory[i];
	if (s->stack != 100 || !(s->id == 71 || s->id == 72 || s->id == 73)) return;
	s->id++;
	s->stack = 1;
	for (int j = 0; j < PLAYER_INV; j++) {
		Slot *o = &p->inventory[j];
		if (j == i || o->id != s->id || o->stack >= item_max_stack(o->id)) continue;
		o->stack++;
		slot_clear(s);
		do_coins(p, j);
		return;
	}
}

static Slot fill_ammo(Player *p, Slot it) {
	for (int j = 0; j < 4 && it.stack > 0; j++) {
		Slot *a = &p->ammo[j];
		if (a->id != it.id || a->stack >= item_max_stack(a->id)) continue;
		int room = item_max_stack(a->id) - a->stack;
		int take = it.stack < room ? it.stack : room;
		a->stack += take;
		it.stack -= take;
	}
	for (int j = 0; j < 4 && it.stack > 0; j++)
		if (slot_empty(&p->ammo[j])) { p->ammo[j] = it; it.stack = 0; }
	if (it.stack <= 0) slot_clear(&it);
	return it;
}

int player_item_space(const Player *p, int id) {
	if (id == 58 || id == 184) return 1;              // hearts and stars are used right away
	int n = is_coin(id) ? 44 : 40;
	for (int i = 0; i < n; i++) if (slot_empty(&p->inventory[i])) return 1;
	for (int i = 0; i < n; i++)
		if (p->inventory[i].id == id && p->inventory[i].stack < item_max_stack(id)) return 1;
	return 0;
}

Slot player_get_item(Player *p, Slot it) {
	int start = 0, end = 40;
	if (is_coin(it.id)) { start = -4; end = 44; }
	if (item_def(it.id)->ammo > 0) {
		it = fill_ammo(p, it);
		if (slot_empty(&it)) return it;
	}
	for (int k = start; k < 40; k++) {                // add to stacks of the same item (coins first)
		int i = k < 0 ? 44 + k : k;
		Slot *s = &p->inventory[i];
		int max = item_max_stack(s->id);
		if (slot_empty(s) || s->stack >= max || s->id != it.id) continue;
		if (it.stack + s->stack <= max) {
			s->stack += it.stack;
			do_coins(p, i);
			slot_clear(&it);
			return it;
		}
		it.stack -= max - s->stack;
		s->stack = (int16_t)max;
		do_coins(p, i);
	}
	for (int i = end - 1; i >= 0; i--)                // then the last empty slot
		if (slot_empty(&p->inventory[i])) {
			p->inventory[i] = it;
			do_coins(p, i);
			slot_clear(&it);
			return it;
		}
	return it;
}

void drops_update(const World *w, Player *p) {
	for (int i = 0; i < MAX_DROPS; i++) {
		Drop *d = &drops[i];
		if (!d->active) continue;
		update_one(w, d);
		if (d->active) {                                   // glowing items on the ground (Item.UpdateItem)
			int t = item_def(d->item.id)->type;
			float v = 0;
			if ((t == 8 || t == 41 || t == 75 || t == 105 || t == 116) && !d->wet) v = 1.0f;
			else if (t == 282 || t == 286) v = 1.0f;
			else if (t == 331) v = 0.8f;
			else if (t == 183) v = 0.5f;
			if (v > 0) light_add((int)((d->x - 7) / 16), (int)((d->y - 7) / 16), v);
		}
		if (!d->active || d->noGrabDelay || !p || p->dead) continue;   // (Player.UpdatePlayer picks nothing up while dead)
		int px = (int)p->px, py = (int)p->py, dx = (int)d->x, dy = (int)d->y;
		int touch = px < dx + d->width && dx < px + p->width && py < dy + d->height && dy < py + p->height;
		if (touch) {
			if (d->item.id == 58) {                        // heart
				sound_play(SND_GRAB, px, py, 1);
				p->statLife += 20;
				if (p->statLife > p->statLifeMax) p->statLife = p->statLifeMax;
				d->active = 0;
			} else if (d->item.id == 184) {                // star: 100 mana
				sound_play(SND_GRAB, px, py, 1);
				p->statMana += 100;
				if (p->statMana > p->statManaMax2) p->statMana = p->statManaMax2;
				d->active = 0;
			} else {
				int before = d->item.stack, id = d->item.id;
				d->item = player_get_item(p, d->item);
				int got = before - (slot_empty(&d->item) ? 0 : d->item.stack);
				if (got > 0) item_text_new(p, id, got);       // ItemText.NewText
				if (d->item.stack != before || slot_empty(&d->item)) sound_play(SND_GRAB, px, py, 1);
				if (slot_empty(&d->item)) d->active = 0;
			}
			continue;
		}
		int r = GRAB_RANGE;
		int near = px - r < dx + d->width && dx < px + p->width + r && py - r < dy + d->height && dy < py + p->height + r;
		if (!near || !player_item_space(p, d->item.id)) continue;
		d->beingGrabbed = 1;
		if (p->px + p->width * 0.5 > d->x + d->width * 0.5) {
			if (d->vx < GRAB_SPEED_MAX + p->vx) d->vx += GRAB_SPEED;
			if (d->vx < 0) d->vx += GRAB_SPEED * 0.75f;
		} else {
			if (d->vx > -GRAB_SPEED_MAX + p->vx) d->vx -= GRAB_SPEED;
			if (d->vx > 0) d->vx -= GRAB_SPEED * 0.75f;
		}
		if (p->py + p->height * 0.5 > d->y + d->height * 0.5) {
			if (d->vy < GRAB_SPEED_MAX) d->vy += GRAB_SPEED;
			if (d->vy < 0) d->vy += GRAB_SPEED * 0.75f;
		} else {
			if (d->vy > -GRAB_SPEED_MAX) d->vy -= GRAB_SPEED;
			if (d->vy > 0) d->vy -= GRAB_SPEED * 0.75f;
		}
	}
}

// ---- money (Player.BuyItem / SellItem): coins anywhere in the inventory ----
static const int coin_value[4] = { 1, 100, 10000, 1000000 };   // copper, silver, gold, platinum (ids 71-74)

long player_money(const Player *p) {
	long m = 0;
	for (int i = 0; i < PLAYER_INV; i++)
		if (is_coin(p->inventory[i].id) && p->inventory[i].stack > 0) m += (long)p->inventory[i].stack * coin_value[p->inventory[i].id - 71];
	return m;
}

void player_give_money(Player *p, long amount) {
	for (int c = 3; c >= 0 && amount > 0; c--) {
		long n = amount / coin_value[c];
		amount -= n * coin_value[c];
		while (n > 0) {
			Slot s = { (int16_t)(71 + c), (int16_t)(n > 100 ? 100 : n) };
			n -= s.stack;
			s = player_get_item(p, s);
			if (!slot_empty(&s)) drops_throw(p, s);       // no room: it drops at the player's feet
		}
	}
}

int player_pay(Player *p, long price) {
	long have = player_money(p);
	if (price <= 0) return 1;
	if (have < price) return 0;
	for (int i = 0; i < PLAYER_INV; i++) if (is_coin(p->inventory[i].id)) slot_clear(&p->inventory[i]);
	player_give_money(p, have - price);
	return 1;
}
