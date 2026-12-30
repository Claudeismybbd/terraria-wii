// TerraView - fighting, ported from Terraria 1.0.6.1 (see combat.h).
#include <stdio.h>
#include <string.h>
#include "combat.h"
#include "npc.h"
#include "drops.h"
#include "edit.h"
#include "frame_rt.h"
#include "sound.h"
#include "light.h"

CombatText combat_text[MAX_COMBAT_TEXT];
extern const short item_tex_size[364][2];

static const unsigned char tile_cut[] = { 3, 24, 28, 32, 51, 52, 61, 62, 69, 71, 73, 74, 82, 83, 84 };

void combat_text_new(float rx, float ry, float rw, float rh, uint32_t color, const char *text, int crit) {
	for (int i = 0; i < MAX_COMBAT_TEXT; i++) {
		CombatText *c = &combat_text[i];
		if (c->active) continue;
		memset(c, 0, sizeof *c);
		c->active = 1;
		c->x = rx + rw * 0.5f + rand_next(-(int)(rw * 0.5f), (int)(rw * 0.5f) + 1);   // somewhere on the target
		c->y = ry + rh * 0.25f + rand_next(-(int)(rh * 0.5f), (int)(rh * 0.5f) + 1);
		c->color = color;
		snprintf(c->text, sizeof c->text, "%s", text);
		c->vy = -7;
		c->life = 60;
		c->crit = crit;
		if (crit) {                                    // crits: orange, twice as long, flung sideways
			c->color = 0xFF641EFF;
			c->life *= 2;
			c->vy *= 2;
			c->vx = rand_next(-25, 26) * 0.01f;
		}
		return;
	}
}

static void add_text(float x, float y, int value, uint32_t color) {
	char t[12];
	snprintf(t, sizeof t, "%d", value);
	combat_text_new(x - 10, y, 20, 42, color, t, 0);   // Player.Hurt: the player's rectangle
}

void combat_text_update(void) {
	for (int i = 0; i < MAX_COMBAT_TEXT; i++) {
		CombatText *c = &combat_text[i];
		if (!c->active) continue;
		c->x += c->vx;
		c->y += c->vy;
		c->vy *= 0.9f;
		if (--c->life <= 0) c->active = 0;
	}
}

// ---- ItemText (pickup text) ----
ItemTextT item_text[MAX_ITEM_TEXT];
static int item_text_active;

const char *item_text_string(const ItemTextT *t) {
	static char b[64];
	if (t->stack > 1) snprintf(b, sizeof b, "%s (%d)", item_name(t->id), t->stack);
	else snprintf(b, sizeof b, "%s", item_name(t->id));
	return b;
}

int gx_text_width(const char *s);                     // render_gx.c (the font in use)
static float it_w(const ItemTextT *t) { return (float)gx_text_width(item_text_string(t)); }
#define IT_H 16.0f                                     // a line of the font, in world pixels

void item_text_new(const Player *p, int id, int stack) {
	if (id <= 0 || stack <= 0) return;
	float cx = p->px + p->width * 0.5f, cy = p->py + p->height * 0.25f;
	for (int i = 0; i < MAX_ITEM_TEXT; i++) {           // the same item: count up and start again
		ItemTextT *t = &item_text[i];
		if (!t->active || t->id != id) continue;
		if (t->lifeTime < 0) t->scale = 1;
		t->lifeTime = 60;
		t->stack += stack;
		t->scale = 0;
		t->x = cx - it_w(t) * 0.5f;
		t->y = cy - IT_H * 0.5f;
		t->vy = -7;
		return;
	}
	for (int i = 0; i < MAX_ITEM_TEXT; i++) {
		ItemTextT *t = &item_text[i];
		if (t->active) continue;
		memset(t, 0, sizeof *t);
		t->active = 1; t->alpha = 1; t->alphaDir = -1; t->id = id; t->stack = stack;
		t->x = cx - it_w(t) * 0.5f;
		t->y = cy - IT_H * 0.5f;
		int rare = item_def(id)->rare;
		t->color = rare == 1 ? 0x9696FFFF : rare == 2 ? 0x96FF96FF : rare == 3 ? 0xFFC896FF : rare == 4 ? 0xFF9696FF : 0xFFFFFFFF;
		t->vy = -7;
		t->lifeTime = 60;
		return;
	}
}

static void item_text_one(ItemTextT *t, int k) {
	t->alpha += t->alphaDir * 0.01f;
	if (t->alpha <= 0.7f) { t->alpha = 0.7f; t->alphaDir = 1; }
	if (t->alpha >= 1) { t->alpha = 1; t->alphaDir = -1; }
	float w = it_w(t) * t->scale, h = IT_H * t->scale * 0.8f;
	int pushed = 0;                                    // texts that overlap push each other up
	for (int j = 0; j < MAX_ITEM_TEXT; j++) {
		ItemTextT *o = &item_text[j];
		if (!o->active || j == k) continue;
		float ow = it_w(o) * o->scale, oh = IT_H * o->scale * 0.8f;
		int hit = (int)(t->x - w / 2) < (int)(o->x - ow / 2) + (int)ow && (int)(o->x - ow / 2) < (int)(t->x - w / 2) + (int)w &&
		          (int)(t->y - h / 2) < (int)(o->y - oh / 2) + (int)oh && (int)(o->y - oh / 2) < (int)(t->y - h / 2) + (int)h;
		if (!hit) continue;
		if (t->y < o->y || (t->y == o->y && k < j)) {
			pushed = 1;
			o->lifeTime = t->lifeTime = 60 + 15 * item_text_active;
		}
	}
	if (!pushed) { t->vy *= 0.86f; if (t->scale == 1) t->vy *= 0.4f; }
	else if (t->vy > -6) t->vy -= 0.2f;
	else t->vy *= 0.86f;
	t->vx *= 0.93f;
	t->x += t->vx; t->y += t->vy;
	if (--t->lifeTime <= 0) {
		t->scale -= 0.03f;
		if (t->scale < 0.1f) t->active = 0;
		t->lifeTime = 0;
		return;
	}
	if (t->scale < 1) t->scale += 0.1f;
	if (t->scale > 1) t->scale = 1;
}

void item_text_update(void) {
	int n = 0;
	for (int i = 0; i < MAX_ITEM_TEXT; i++) if (item_text[i].active) { n++; item_text_one(&item_text[i], i); }
	item_text_active = n;
}

// ---- Main.NewText chat lines ----
ChatLine chat_line[CHAT_LINES];
void chat_new_text(const char *text, int r, int g, int b) {
	for (int i = CHAT_LINES - 1; i > 0; i--) chat_line[i] = chat_line[i - 1];
	snprintf(chat_line[0].text, sizeof chat_line[0].text, "%s", text);
	chat_line[0].color = (r || g || b) ? ((uint32_t)r << 24 | (uint32_t)g << 16 | (uint32_t)b << 8 | 255) : 0xFFFFFFFF;
	chat_line[0].showTime = 600;                       // Main.chatLength
	sound_play(SND_MENU_TICK, -1, -1, 1);              // PlaySound(12)
}
void chat_update(void) { for (int i = 0; i < CHAT_LINES; i++) if (chat_line[i].showTime > 0) chat_line[i].showTime--; }

// Main.DamageVar: +-15%
// ItemCheck: the held weapon's damage with the melee / ranged / magic bonuses
static int item_damage(const Player *p, const ItemDef *def) {
	int d = def->damage;
	if (d > 0) {
		if (def->melee) d = (int)((float)d * p->meleeDamage);
		else if (def->ranged) d = (int)((float)d * p->rangedDamage);
		else if (def->magic) d = (int)((float)d * p->magicDamage);
	}
	return d;
}

static int damage_var(float dmg) {
	return (int)rint(dmg * (1.0f + rand_next(-15, 16) * 0.01f));
}

// Player.ItemCheck: where the item in the hand is (itemLocation) and how it is turned
// (itemRotation), for each useStyle and for held torches (holdStyle 1).
void combat_item_location(const Player *p, float tw, float th, float *lx, float *ly, float *rot) {
	const ItemDef *def = item_def(p->inventory[p->selectedItem].id);
	int dir = p->direction;
	float cx = p->px + p->width * 0.5f;
	float a = (float)p->itemAnimation / (p->itemAnimationMax > 0 ? p->itemAnimationMax : 1);
	float r = 0;
	// between auto-fire shots the gun stays aimed (it would otherwise drop to the torch pose for a frame)
	int gun_between = p->itemAnimation <= 0 && p->holdingUse && def->useStyle == 5;
	if (p->itemAnimation <= 0 && !gun_between) {     // not in use: a held torch
		*lx = cx + (tw * 0.5f + 4) * dir;
		if (def->type == 282 || def->type == 286) { *lx -= dir * 4; }
		*ly = p->py + 24;
		if (rot) *rot = 0;
		return;
	}
	switch (def->useStyle) {
	case 1: {                                        // swing
		float num;
		if (a < 0.333f) { num = tw > 32 ? 14 : 10; *lx = cx + (tw * 0.5f - num) * dir; *ly = p->py + 24; }
		else if (a < 0.666f) { num = tw > 32 ? 18 : 10; *lx = cx + (tw * 0.5f - num) * dir; *ly = p->py + (th > 32 ? 8 : 10); }
		else { num = tw > 32 ? 14 : 6; *lx = cx - (tw * 0.5f - num) * dir; *ly = p->py + 10; }
		r = (a - 0.5f) * -dir * 3.5f - dir * 0.3f;
		break;
	}
	case 2:                                          // eat / drink
		r = a * dir * 2 - 1.4f * dir;
		if (p->itemAnimation < p->itemAnimationMax * 0.5f) {
			*lx = cx + (tw * 0.5f - 9 - r * 12 * dir) * dir;
			*ly = p->py + 38 + r * dir * 4;
		} else {
			*lx = cx + (tw * 0.5f - 9 - r * 16 * dir) * dir;
			*ly = p->py + 38 + r * dir;
		}
		break;
	case 3: {                                        // stab
		if (p->itemAnimation > p->itemAnimationMax * 0.666f) {
			*lx = *ly = -1000;
			r = -1.3f * dir;
			break;
		}
		float sc = def->scale > 0 ? def->scale : 1;
		*lx = cx + (tw * 0.5f - 4) * dir;
		*ly = p->py + 24;
		float n = a * tw * dir * sc * 1.2f - 10 * dir;
		if (n > -4 && dir == -1) n = -8;
		if (n < 4 && dir == 1) n = 8;
		*lx -= n;
		r = 0.8f * dir;
		break;
	}
	case 4:                                          // hold up
		*lx = cx + (tw * 0.5f - 9) * dir;
		*ly = p->py + th * 0.5f;
		break;
	case 5:                                          // aim (guns, bows, staffs)
		*lx = cx - tw * 0.5f - dir * 2;
		*ly = p->py + p->height * 0.5f - th * 0.5f;
		r = p->itemRotation;
		break;
	default:
		*lx = cx + 6 * dir;
		*ly = p->py + 24;
	}
	if (rot) *rot = r;
}

int combat_item_hitbox(const Player *p, int *x, int *y, int *w, int *h) {
	const Slot *s = &p->inventory[p->selectedItem];
	if (slot_empty(s) || p->itemAnimation <= 0) return 0;
	const ItemDef *def = item_def(s->id);
	if (def->damage <= 0 || def->noMelee) return 0;
	int t = def->type;
	float tw = 32, th = 32;
	if (t > 0 && t < 364 && item_tex_size[t][0]) { tw = item_tex_size[t][0]; th = item_tex_size[t][1]; }
	float lx, ly;
	combat_item_location(p, tw, th, &lx, &ly, NULL);
	float sc = def->scale > 0 ? def->scale : 1;
	int rx = (int)lx, ry = (int)ly, rw = (int)(tw * sc), rh = (int)(th * sc);
	if (p->direction == -1) rx -= rw;
	ry -= rh;
	float a = (float)p->itemAnimation / (p->itemAnimationMax > 0 ? p->itemAnimationMax : 1);
	if (def->useStyle == 1) {
		if (a < 0.333f) {
			if (p->direction == -1) rx -= (int)(rw * 1.4 - rw);
			rw = (int)(rw * 1.4);
			ry += (int)(rh * 0.5);
			rh = (int)(rh * 1.1);
		} else if (a >= 0.666f) {
			if (p->direction == 1) rx -= (int)(rw * 1.2);
			rw *= 2;
			ry -= (int)(rh * 1.4 - rh);
			rh = (int)(rh * 1.4);
		}
	} else if (def->useStyle == 3) {
		if (a > 0.666f) return 0;
		if (p->direction == -1) rx -= (int)(rw * 1.4 - rw);
		rw = (int)(rw * 1.4);
		ry += (int)(rh * 0.6);
		rh = (int)(rh * 0.6);
	}
	if (p->gravUp) ry = (int)(p->py * 2 + p->height) - (ry + rh);   // upside down: mirrored about the player
	*x = rx; *y = ry; *w = rw; *h = rh;
	return 1;
}

static void drop_coins(Player *p) {           // Player.DropCoins (softcore): half of each coin stack
	for (int i = 0; i < PLAYER_INV; i++) {
		Slot *s = &p->inventory[i];
		if (s->id < 71 || s->id > 74 || s->stack <= 0) continue;
		int keep = s->stack / 2, drop = s->stack - keep;
		int n = drops_new((int)p->px, (int)p->py, p->width, p->height, s->id, drop);
		if (n >= 0) {
			drops[n].vx = rand_next(-20, 21) * 0.2f;
			drops[n].vy = rand_next(-20, 1) * 0.2f;
			drops[n].noGrabDelay = 100;
		}
		s->stack = (int16_t)keep;
		if (!keep) slot_clear(s);
	}
}

static void drop_items(Player *p) {           // Player.DropItems (mediumcore and hardcore)
	Slot *lists[3] = { p->inventory, p->armor, p->ammo };
	int counts[3] = { PLAYER_INV, 11, 4 };
	for (int l = 0; l < 3; l++)
		for (int i = 0; i < counts[l]; i++) {
			Slot *s = &lists[l][i];
			if (slot_empty(s)) continue;
			const char *nm = item_name(s->id);
			if (l == 0 && (!strcmp(nm, "Copper Pickaxe") || !strcmp(nm, "Copper Axe") || !strcmp(nm, "Copper Shortsword"))) {
				slot_clear(s);                          // (you get these back below)
				continue;
			}
			int n = drops_new((int)p->px, (int)p->py, p->width, p->height, s->id, s->stack);
			if (n >= 0) {
				drops[n].vx = rand_next(-20, 21) * 0.2f;
				drops[n].vy = rand_next(-20, 1) * 0.2f;
				drops[n].noGrabDelay = 100;
			}
			slot_clear(s);
		}
	static const char *keep[3] = { "Copper Shortsword", "Copper Pickaxe", "Copper Axe" };
	for (int i = 0; i < 3; i++) { p->inventory[i].id = (int16_t)item_find(keep[i]); p->inventory[i].stack = 1; }
}

static const char *death_text = " was slain...";

// Player.getDeathMessage: killed by an NPC (name), or by a fall (0), drowning (1), lava (2), a block (3)
static const char *death_message(const char *npc, const char *proj, int other) {
	static char buf[96];
	static const char *verbs[11] = { " was slain", " was eviscerated", " was murdered", "'s face was torn off",
		"'s entrails were ripped out", " was destroyed", "'s skull was crushed", " got massacred", " got impaled",
		" was torn in half", " was decapitated" };
	const char *v = verbs[rand_next(0, 11)];
	if (npc && npc[0]) { snprintf(buf, sizeof buf, "%s by %s.", v, npc); return buf; }
	if (proj && proj[0]) { snprintf(buf, sizeof buf, "%s by %s.", v, proj); return buf; }
	static const char *fall[5] = { " fell to their death.", " faceplanted the ground.", " fell victim to gravity.",
		" left a small crater.", " didn't bounce." };
	static const char *water[4] = { " forgot to breathe.", " is sleeping with the fish.", " drowned.", " is shark food." };
	static const char *lava[4] = { " got melted.", " was incinerated.", " tried to swim in lava.", " likes to play in magma." };
	if (other == 0) return fall[rand_next(0, 5)];
	if (other == 1) return water[rand_next(0, 4)];
	if (other == 2) return lava[rand_next(0, 4)];
	snprintf(buf, sizeof buf, "%s.", v);
	return buf;
}

// Collision.DrownCollision: the player's head (a 10 x 12 box at the top) in water
static int collision_drown(const World *w, float px, float py, int width, int height) {
	float cx = px + width / 2, cy;
	int bw = 10, bh = 12;
	if (bw > width) bw = width;
	if (bh > height) bh = height;
	cx -= bw / 2;
	cy = py - 2.0f;
	int x0 = (int)(px / 16.0f) - 1, x1 = (int)((px + width) / 16.0f) + 2;
	int y0 = (int)(py / 16.0f) - 1, y1 = (int)((py + height) / 16.0f) + 2;
	if (x0 < 0) x0 = 0;
	if (x1 > w->width) x1 = w->width;
	if (y0 < 0) y0 = 0;
	if (y1 > w->height) y1 = w->height;
	for (int i = x0; i < x1; i++)
		for (int j = y0; j < y1; j++) {
			Tile t = world_tile(w, i, j);
			int amount = tile_liquid(t) ? world_liquid(w, i, j) : 0;
			if (amount <= 0) continue;
			float tx = (float)(i * 16), ty = (float)(j * 16);
			float gap = (float)(256 - amount) / 32.0f;
			ty += gap * 2.0f;
			int th = 16 - (int)(gap * 2.0f);
			if (cx + bw > tx && cx < tx + 16.0f && cy + bh > ty && cy < ty + th) return 1;
		}
	return 0;
}
static int hurt_dir;                                    // which way the last hit pushed
static void kill_me(Player *p, const char *why) {
	if (p->dead) return;
	p->dead = 1;
	sound_play(SND_PLAYER_KILLED, (int)p->px, (int)p->py, 1);
	p->respawnTimer = 600;
	p->itemAnimation = 0;
	if (p->difficulty == 0) drop_coins(p);
	else {
		// Player.KillMe: a tombstone flies out, with how you died written on it
		static char epitaph[128];
		snprintf(epitaph, sizeof epitaph, "%s%s", p->name, why ? why : " was slain...");
		float side;
		do side = rand_next(-35, 36) * 0.1f; while (side < 2 && side > -2);
		int k = Projectile_NewProjectile(p->px + p->width / 2, p->py,
		                                 rand_next(10, 30) * 0.1f * hurt_dir + side, rand_next(-40, -20) * 0.1f, 43, 50, 0, 0);
		if (k >= 0 && k < PROJ_COUNT) g_proj[k].miscText = epitaph;
		drop_items(p);
		if (p->difficulty == 2) p->goneForGood = 1;     // Player.KillMeForGood (main.c deletes the file)
	}
	{
		char t[96];
		snprintf(t, sizeof t, "%s%s", p->name, why ? why : " was slain...");
		chat_new_text(t, 225, 25, 25);                 // Player.KillMe: Main.NewText(name + deathText, 225, 25, 25)
	}
}

int player_hurt(Player *p, int damage, int hitDirection) {
	if (p->immune || p->dead) return 0;
	int d = (int)Main_CalculateDamage(damage, p->statDefense);
	if (d < 1) return 0;
	add_text(p->px + p->width / 2, p->py, d, 0xFF505AFF);
	p->statLife -= d;
	// Player.Hurt: the Necro set rattles, otherwise a male or female cry
	const ItemDef *h = item_def(p->armor[0].id), *b = item_def(p->armor[1].id), *l = item_def(p->armor[2].id);
	if (!slot_empty(&p->armor[0]) && !slot_empty(&p->armor[1]) && !slot_empty(&p->armor[2]) &&
	    h->headSlot == 7 && b->bodySlot == 7 && l->legSlot == 7)
		sound_play(SND_NPC_HIT, (int)p->px, (int)p->py, 2);
	else
		sound_play(p->male ? SND_PLAYER_HIT : SND_FEMALE_HIT, (int)p->px, (int)p->py, 1);
	p->immune = 1;
	p->immuneTime = 40;
	p->lifeRegenTime = 0;
	hurt_dir = hitDirection;
	if (hitDirection && !p->noKnockback) {                      // (the Cobalt Shield stops it)
		p->vx = 4.5f * hitDirection;
		p->vy = -3.5f;
	}
	if (p->statLife <= 0) {
		p->statLife = 0;
		kill_me(p, death_text);
	}
	return d;
}

int has_buff(const Player *p, int type) {
	for (int k = 0; k < 10; k++) if (p->buffType[k] == type && p->buffTime[k] > 0) return 1;
	return 0;
}

void player_add_buff(Player *p, int type, int time) {
	if (type <= 0) return;
	for (int k = 0; k < 10; k++)
		if (p->buffType[k] == type) { if (p->buffTime[k] < time) p->buffTime[k] = time; return; }
	for (int k = 0; k < 10; k++)
		if (p->buffTime[k] <= 0) { p->buffType[k] = type; p->buffTime[k] = time; return; }
	for (int k = 0; k < 10; k++)                       // all ten used: the first good one makes room
		if (p->buffType[k] < 20 || p->buffType[k] > 24) {
			for (int j = k; j < 9; j++) { p->buffType[j] = p->buffType[j + 1]; p->buffTime[j] = p->buffTime[j + 1]; }
			p->buffType[9] = type; p->buffTime[9] = time;
			return;
		}
}

static void life_regen(Player *p) {
	// Player.UpdatePlayer: regeneration speeds up the longer you go without being hurt
	p->lifeRegenTime++;
	float r = 0;
	static const int steps[9] = { 300, 600, 900, 1200, 1500, 1800, 2400, 3000, 3600 };
	for (int k = 0; k < 9; k++) if (p->lifeRegenTime >= steps[k]) r += 1;
	if (p->lifeRegenTime > 3600) p->lifeRegenTime = 3600;
	r *= p->vx == 0 ? 1.25f : 0.5f;
	r *= p->statLifeMax / 400.0f * 0.75f + 0.25f;
	p->lifeRegen = (int)rint(r);
	for (int i = 0; i < 8; i++) if (!slot_empty(&p->armor[i])) p->lifeRegen += item_def(p->armor[i].id)->lifeRegen;
	if (has_buff(p, 2)) p->lifeRegen += 2;                           // Regeneration
	if (has_buff(p, 20)) { if (p->lifeRegen > 0) p->lifeRegen = 0; p->lifeRegenTime = 0; p->lifeRegen -= 4; }   // Poisoned
	if (has_buff(p, 24)) { if (p->lifeRegen > 0) p->lifeRegen = 0; p->lifeRegenTime = 0; p->lifeRegen -= 8; }   // On Fire!
	p->lifeRegenCount += p->lifeRegen;
	while (p->lifeRegenCount >= 120) {
		p->lifeRegenCount -= 120;
		if (p->statLife < p->statLifeMax) p->statLife++;
	}
	while (p->lifeRegenCount <= -120) {
		p->lifeRegenCount += 120;
		if (--p->statLife <= 0) {
			p->statLife = 0;
			kill_me(p, has_buff(p, 24) ? " burned to death." : " was poisoned.");
			return;
		}
	}
}

static void mana_regen(Player *p) {
	if (p->statManaMax2 <= 0) { p->statMana = 0; return; }
	int still = p->vx == 0 && p->vy == 0, buff = has_buff(p, 6);
	if (p->manaRegenDelay > 0 && !p->channel) {
		p->manaRegenDelay--;
		if (still || buff) p->manaRegenDelay--;
	}
	if (buff && p->manaRegenDelay > 20) p->manaRegenDelay = 20;
	if (p->manaRegenDelay <= 0) {
		p->manaRegenDelay = 0;
		p->manaRegen = p->statManaMax2 / 7 + 1;
		if (still || buff) p->manaRegen += p->statManaMax2 / 2;
		float f = buff ? 1.0f : (float)p->statMana / p->statManaMax2 * 0.8f + 0.2f;
		p->manaRegen = (int)(p->manaRegen * f);
	} else {
		p->manaRegen = 0;
	}
	p->manaRegenCount += p->manaRegen;
	while (p->manaRegenCount >= 120) {
		p->manaRegenCount -= 120;
		if (p->statMana < p->statManaMax2) {
			p->statMana++;
			if (p->statMana >= p->statManaMax2) sound_play(SND_MAX_MANA, -1, -1, 1);   // full again
		}
	}
	if (p->statMana > p->statManaMax2) p->statMana = p->statManaMax2;
}

// Player.UpdatePlayer: what buffs, armor, accessories and armor sets do this frame
void player_stats(Player *p) {
	p->statDefense = 0;
	p->accWatch = p->accDepthMeter = 0;
	p->manaCost = 1; p->meleeSpeed = 1; p->meleeDamage = 1; p->rangedDamage = 1; p->magicDamage = 1; p->moveSpeed = 1;
	p->rocketBoots = p->fireWalk = p->noKnockback = p->jumpBoost = p->noFallDmg = p->accFlipper = 0;
	p->spaceGun = p->killGuide = p->lavaImmune = p->gills = p->slowFall = p->findTreasure = p->invis = 0;
	p->nightVision = p->enemySpawns = p->thorns = p->waterWalk = p->detectCreature = p->gravControl = 0;
	p->statManaMax2 = p->statManaMax;
	p->ammoCost80 = p->manaRegenBuff = 0;
	p->meleeCrit = p->rangedCrit = p->magicCrit = 4;
	p->lightOrb = p->archery = p->poisoned = p->blind = p->onFire = p->noItems = 0;
	p->accRunFast = 0;
	for (int k = 0; k < 10; k++) {
		if (p->buffType[k] <= 0 || p->buffTime[k] <= 0) continue;
		switch (p->buffType[k]) {
		case 1: p->lavaImmune = 1; p->fireWalk = 1; break;          // Obsidian Skin
		case 3: p->moveSpeed += 0.25f; break;                       // Swiftness
		case 4: p->gills = 1; break;
		case 5: p->statDefense += 10; break;                        // Ironskin
		case 6: p->manaRegenBuff = 1; break;
		case 7: p->magicDamage += 0.2f; break;                      // Magic Power
		case 8: p->slowFall = 1; break;                             // Featherfall
		case 9: p->findTreasure = 1; break;                         // Spelunker
		case 10: p->invis = 1; break;
		case 12: p->nightVision = 1; break;
		case 13: p->enemySpawns = 1; break;                         // Battle
		case 14: p->thorns = 1; break;
		case 15: p->waterWalk = 1; break;
		case 16: p->archery = 1; break;
		case 17: p->detectCreature = 1; break;                      // Hunter
		case 18: p->gravControl = 1; break;                         // Gravitation
		case 19: p->lightOrb = 1; break;                            // the Shadow Orb's light
		case 20: p->poisoned = 1; break;
		case 22: p->blind = 1; break;
		case 23: p->noItems = 1; break;                             // Cursed
		case 24: p->onFire = 1; break;
		case 25: p->statDefense -= 4; p->meleeCrit += 2; p->meleeDamage += 0.1f; p->meleeSpeed += 0.1f; break;   // Tipsy
		case 26: p->statDefense += 1; p->meleeCrit += 1; p->meleeDamage += 0.05f; p->meleeSpeed += 0.05f;   // Well Fed
			p->magicCrit += 1; p->magicDamage += 0.05f; p->rangedCrit += 1; p->magicDamage += 0.05f; p->moveSpeed += 0.1f; break;
		}
	}
	if (p->lightOrb) {                                              // the orb of light follows the player
		int have = 0;
		for (int i = 0; i < PROJ_COUNT && !have; i++)
			if (g_proj[i].active && g_proj[i].owner == 0 && g_proj[i].type == 18) have = 1;
		if (!have) Projectile_NewProjectile(p->px + p->width / 2, p->py + p->height / 2, 0, 0, 18, 0, 0, 0);
	}
	p->doubleJump = 0;
	for (int i = 0; i < 8; i++) {                                    // armor and accessories
		if (slot_empty(&p->armor[i])) continue;
		const ItemDef *d = item_def(p->armor[i].id);
		int t = d->type;
		p->statDefense += d->defense;
		if (t == 193) p->fireWalk = 1;                              // Obsidian Skull
		if (t == 238) p->magicDamage += 0.15f;                      // Wizard Hat
		if (t == 123 || t == 124 || t == 125) p->magicDamage += 0.05f;   // Meteor armor
		if (t == 151 || t == 152 || t == 153) p->rangedDamage += 0.05f;  // Necro armor
		if (t == 111 || t == 228 || t == 229 || t == 230) p->statManaMax2 += 20;   // Band of Starpower, Jungle armor
		if (t == 228 || t == 229 || t == 230) p->magicCrit += 3;
		if (t == 100 || t == 101 || t == 102) p->meleeSpeed += 0.07f;    // Shadow armor
	}
	for (int i = 3; i < 8; i++) {                                    // accessories only
		if (slot_empty(&p->armor[i])) continue;
		int t = item_def(p->armor[i].id)->type;
		if (t == 15 && p->accWatch < 1) p->accWatch = 1;
		if (t == 16 && p->accWatch < 2) p->accWatch = 2;
		if (t == 17 && p->accWatch < 3) p->accWatch = 3;
		if (t == 18 && p->accDepthMeter < 1) p->accDepthMeter = 1;
		if (t == 53) p->doubleJump = 1;                             // Cloud in a Bottle
		if (t == 54) p->accRunFast = 1;                             // Hermes Boots
		if (t == 128) p->rocketBoots = 1;
		if (t == 156) p->noKnockback = 1;                           // Cobalt Shield
		if (t == 158) p->noFallDmg = 1;                             // Lucky Horseshoe
		if (t == 159) p->jumpBoost = 1;                             // Shiny Red Balloon
		if (t == 187) p->accFlipper = 1;
		if (t == 211) p->meleeSpeed += 0.12f;                       // Feral Claws
		if (t == 223) p->manaCost -= 0.06f;                         // Nature's Gift
		if (t == 285) p->moveSpeed += 0.05f;                        // Aglet
		if (t == 212) p->moveSpeed += 0.1f;                         // Anklet of the Wind
		if (t == 267) p->killGuide = 1;                             // Guide Voodoo Doll
	}
	// armor sets (head, body and legs of one kind)
	int head = slot_empty(&p->armor[0]) ? -1 : item_def(p->armor[0].id)->headSlot;
	int body = slot_empty(&p->armor[1]) ? -1 : item_def(p->armor[1].id)->bodySlot;
	int legs = slot_empty(&p->armor[2]) ? -1 : item_def(p->armor[2].id)->legSlot;
	p->setBonus = "";
	if (head == body && body == legs && head > 0) {
		switch (head) {
		case 1: case 2: p->setBonus = "2 defense"; p->statDefense += 2; break;            // copper, iron
		case 3: case 4: p->setBonus = "3 defense"; p->statDefense += 3; break;            // silver, gold
		case 5: p->setBonus = "15% increased movement speed"; p->moveSpeed += 0.15f; break;   // shadow
		case 6: p->setBonus = "Space Gun costs 0 mana"; p->spaceGun = 1; break;          // meteor
		case 7: p->setBonus = "20% chance to not consume ammo"; p->ammoCost80 = 1; break; // necro
		case 8: p->setBonus = "16% reduced mana usage"; p->manaCost -= 0.16f; break;     // jungle
		case 9: p->setBonus = "17% extra melee damage"; p->meleeDamage += 0.17f; break;  // molten
		}
	}
	if (p->meleeSpeed > 4) p->meleeSpeed = 4;
	if ((double)p->moveSpeed > 1.4) p->moveSpeed = 1.4f;
	if (p->statManaMax2 > 400) p->statManaMax2 = 400;
	if (p->statDefense < 0) p->statDefense = 0;
	p->meleeSpeed = 1.0f / p->meleeSpeed;
}

static void update_buffs(Player *p) {
	for (int k = 0; k < 10; k++) {
		if (p->buffTime[k] > 0 && --p->buffTime[k] <= 0) p->buffType[k] = 0;
	}
}

// ---- starting to use an item, and shooting (Player.ItemCheck) ----
int combat_can_use(Player *p) {
	const Slot *s = &p->inventory[p->selectedItem];
	if (slot_empty(s)) return 0;
	const ItemDef *def = item_def(s->id);
	if (p->noItems) return 0;                                         // Cursed
	int shoot = def->shoot;
	if (shoot == 6 || shoot == 19 || shoot == 33 || shoot == 52) {   // one boomerang out at a time
		for (int i = 0; i < PROJ_COUNT; i++)
			if (g_proj[i].active && g_proj[i].owner == 0 && g_proj[i].type == shoot) return 0;
	}
	if (shoot == 13 || shoot == 32) {                               // hooks: not while one is in the air
		for (int i = 0; i < PROJ_COUNT; i++)
			if (g_proj[i].active && g_proj[i].owner == 0 && g_proj[i].type == shoot && g_proj[i].ai[0] != 2) return 0;   // one still flying
	}
	if (def->potion) {
		if (has_buff(p, 21)) return 0;                               // Potion Sickness
		player_add_buff(p, 21, 3600);
	}
	if (def->type == 43 || def->type == 70) {                       // boss summons (ItemCheck)
		if (def->type == 43 && npc_world && npc_world->dayTime) return 0;   // Suspicious Looking Eye: night only
		if (def->type == 70 && !g_player[0].zoneEvil) return 0;            // Worm Food: in the corruption
		if (npc_boss_alive(def->type == 43 ? 4 : 13)) return 0;
		sound_play(SND_ROAR, (int)p->px, (int)p->py, 0);
		npc_spawn_boss(def->type == 43 ? 4 : 13);
		Slot *h = &p->inventory[p->selectedItem];
		if (--h->stack <= 0) slot_clear(h);
		return 1;
	}
	if (def->mana > 0 && !(def->type == 127 && p->spaceGun)) {      // (the meteor set: Space Gun for free)
		int cost = (int)((float)def->mana * p->manaCost);
		if (p->statMana < cost) return 0;
		p->statMana -= cost;
		p->manaRegenDelay = (int)((1.0f - (float)p->statMana / (p->statManaMax2 > 0 ? p->statManaMax2 : 1)) * 60 * 4 + 45);
		if (def->buffType > 0) player_add_buff(p, def->buffType, def->buffTime);   // (the Orb of Light)
	}
	if (shoot == 17) {                                              // Dirt Rod: it picks up the block pointed at
		int tx = npc_mouse_x / 16, ty = npc_mouse_y / 16;
		int t = npc_world && tx > 1 && ty > 1 && tx < npc_world->width - 2 && ty < npc_world->height - 2 ?
		        tile_type(world_tile(npc_world, tx, ty)) : TILE_NONE;
		if (t != 0 && t != 2 && t != 23) return 0;
		edit_no_drop = 1;
		int r = edit_kill_tile(npc_world, tx, ty);
		edit_no_drop = 0;
		if (!r || tile_type(world_tile(npc_world, tx, ty)) != TILE_NONE) return 0;
		npc_world_changed = 1;
	}
	if (def->useAmmo > 0) {                                         // nothing to shoot: it can't be used
		int have = 0;
		for (int k = 0; k < 4 && !have; k++) have = p->ammo[k].stack > 0 && item_def(p->ammo[k].id)->ammo == def->useAmmo;
		for (int k = 0; k < PLAYER_INV && !have; k++) have = p->inventory[k].stack > 0 && item_def(p->inventory[k].id)->ammo == def->useAmmo;
		if (!have) return 0;
	}
	if (shoot == 18)                                                // a new orb of light replaces the old one
		for (int i = 0; i < PROJ_COUNT; i++)
			if (g_proj[i].active && g_proj[i].owner == 0 && g_proj[i].type == 18) Projectile_Kill(&g_proj[i]);
	p->attackCD = 0;
	return 1;
}

// Magic Mirror: sparkles, and home half way through (ItemCheck)
static void mirror(Player *p) {
	const Slot *s = &p->inventory[p->selectedItem];
	if (slot_empty(s) || item_def(s->id)->type != 50 || p->itemAnimation <= 0) return;
	int use = item_def(s->id)->useTime;
	if (rand_next(0, 2) == 0) Dust_NewDust(v2(p->px, p->py), p->width, p->height, 15, 0, 0, 150, 0, 1.1);
	if (p->itemTime == 0) p->itemTime = use;
	else if (p->itemTime == use / 2) {
		for (int k = 0; k < 70; k++)
			Dust_NewDust(v2(p->px, p->py), p->width, p->height, 15, p->vx * 0.5f, p->vy * 0.5f, 150, 0, 1.5);
		npc_release_hooks();
		player_spawn(p, npc_world);
		for (int k = 0; k < 70; k++) Dust_NewDust(v2(p->px, p->py), p->width, p->height, 15, 0, 0, 150, 0, 1.5);
	}
}

static void shoot(Player *p) {
	const Slot *s = &p->inventory[p->selectedItem];
	const ItemDef *def = item_def(s->id);
	if (def->shoot <= 0 || p->itemAnimation <= 0 || p->itemTime) return;
	int type = def->shoot, damage = item_damage(p, def);
	float speed = def->shootSpeed, kb = def->knockBack;
	if (def->melee && type != 25 && type != 26 && type != 35) speed /= p->meleeSpeed;   // (not flails)
	if (type == 13 || type == 32) {                                 // a new hook replaces the old ones
		for (int i = 0; i < PROJ_COUNT; i++)
			if (g_proj[i].active && g_proj[i].owner == 0 && g_proj[i].type == 13) Projectile_Kill(&g_proj[i]);
	}
	int can = 1;
	if (def->useAmmo > 0) {
		Slot *ammo = NULL;
		for (int k = 0; k < 4 && !ammo; k++)
			if (p->ammo[k].stack > 0 && item_def(p->ammo[k].id)->ammo == def->useAmmo) ammo = &p->ammo[k];
		for (int k = 0; k < PLAYER_INV && !ammo; k++)
			if (p->inventory[k].stack > 0 && item_def(p->inventory[k].id)->ammo == def->useAmmo) ammo = &p->inventory[k];
		can = ammo != NULL;
		if (ammo) {
			const ItemDef *ad = item_def(ammo->id);
			if (ad->shoot > 0) type = ad->shoot;
			speed += ad->shootSpeed;
			damage += ad->ranged ? (int)((float)ad->damage * p->rangedDamage) : ad->damage;
			if (def->useAmmo == 1 && p->archery) {                  // Archery: faster, harder arrows
				if (speed < 20) { speed *= 1.2f; if (speed > 20) speed = 20; }
				damage = (int)((double)(float)damage * 1.2);
			}
			kb += ad->knockBack;
			int save = def->type == 98 && rand_next(0, 3) == 0;     // Minishark: 1 in 3 shots are free
			if (p->ammoCost80 && rand_next(0, 5) == 0) save = 1;    // the necro set
			if (!save && --ammo->stack <= 0) slot_clear(ammo);
		}
	}
	if (!can) return;
	if (type == 1 && def->type == 120) type = 2;                    // Molten Fury: fire arrows
	p->itemTime = def->useTime;
	p->direction = npc_mouse_x > p->px + p->width * 0.5f ? 1 : -1;
	float sx = p->px + p->width * 0.5f, sy = p->py + p->height * 0.5f;
	if (type == 9) {                                                // Starfury: stars from the sky
		sx = sx + rand_next(0, 601) * -p->direction;
		sy = sy - 300 - rand_next(0, 100);
		kb = 0;
	} else if (type == 51) {
		sy -= 6;
	}
	float dx = npc_mouse_x - sx, dy = npc_mouse_y - sy;
	float len = sqrtf(dx * dx + dy * dy);
	if (len < 0.0001f) len = 0.0001f;
	dx *= speed / len;
	dy *= speed / len;
	if (type == 12) { sx += dx * 3; sy += dy * 3; }
	if (type == 17) { sx = (float)npc_mouse_x; sy = (float)npc_mouse_y; }
	if (def->useStyle == 5)                                           // the gun points where it shoots
		p->itemRotation = atan2f(dy * p->direction, dx * p->direction);
	Projectile_NewProjectile(sx, sy, dx, dy, type, damage, kb, 0);
	if (def->consumable && !(def->ranged && p->ammoCost80 && rand_next(0, 5) == 0)) {   // thrown weapons are used up
		Slot *h = &p->inventory[p->selectedItem];
		if (--h->stack <= 0) slot_clear(h);
	}
}


// Lights the player carries (Lighting.addLight in Player.ItemCheck / UpdatePlayer): torches,
// candles and glowsticks in the hand, the Shine potion, the Mining Helmet.
static void player_lights(const Player *p) {
	if (p->dead) return;
	for (int k = 0; k < 10; k++)
		if (p->buffType[k] == 11 && p->buffTime[k] > 0)           // Shine
			light_add((int)(p->px + p->width / 2) / 16, (int)(p->py + p->height / 2) / 16, 1.0f);
	for (int k = 0; k < 10; k++) {
		if (p->buffTime[k] <= 0) continue;
		if (p->buffType[k] == 12) light_night_vision = 1;            // Night Owl
		if (p->buffType[k] == 22) light_blind = 1;                   // Darkness
	}
	if (!slot_empty(&p->armor[0]) && item_def(p->armor[0].id)->headSlot == 11)   // Mining Helmet
		light_add((int)(p->px + p->width / 2 + 8 * p->direction) / 16, (int)(p->py + 2) / 16, 0.8f);
	const Slot *s = &p->inventory[p->selectedItem];
	if (slot_empty(s)) return;
	const ItemDef *def = item_def(s->id);
	int t = def->type;
	int held = t == 8 || t == 105 || t == 148 || t == 282 || t == 286;
	if (!held || ((t == 8 || t == 105 || t == 148) && p->wet)) return;
	float tw = 32, th = 32;
	if (t > 0 && t < 364 && item_tex_size[t][0]) { tw = item_tex_size[t][0]; th = item_tex_size[t][1]; }
	float lx, ly;
	combat_item_location(p, tw, th, &lx, &ly, NULL);
	float x = p->direction == -1 ? lx - 16 : lx + 6;
	light_add((int)((x + p->vx) / 16), (int)((ly - 14) / 16), 1.0f);
}

// Player.ItemCheck's part before the projectiles move: the use timer, and shooting
void combat_use(Player *p) {
	if (p->dead) return;
	player_lights(p);
	if (p->itemTime > 0) p->itemTime--;
	mirror(p);
	shoot(p);
}

// Player.StatusNPC: what some swords do to what they hit
static void status_npc(int type, NPC *n) {
	if (type == 121 && rand_next(0, 2) == 0) NPC_AddBuff(n, 24, 180, 0);         // Fiery Greatsword: On Fire!
	else if (type == 122 && rand_next(0, 10) == 0) NPC_AddBuff(n, 24, 180, 0);   // Molten Pickaxe
	else if (type == 190 && rand_next(0, 4) == 0) NPC_AddBuff(n, 20, 420, 0);    // Blade of Grass: Poisoned
	else if (type == 217 && rand_next(0, 5) == 0) NPC_AddBuff(n, 24, 180, 0);    // Molten Hamaxe
}

// The sparkles some weapons leave while swinging, and the Phaseblades' light (Player.ItemCheck)
static void swing_dust(const Player *p, int t, int x, int y, int w, int h) {
	float vx = p->vx * 0.2f + p->direction * 3, vy = p->vy * 0.2f;
	V2 at = v2((float)x, (float)y);
	int d = -1;
	float slow = 1;
	switch (t) {
	case 44: case 45: case 46: case 103: case 104:               // demonite
		if (rand_next(0, 15) == 0) Dust_NewDust(at, w, h, 14, p->direction * 2, 0, 150, 0, 1.3);
		return;
	case 273:                                                    // Night's Edge
		if (rand_next(0, 5) == 0) Dust_NewDust(at, w, h, 14, p->direction * 2, 0, 150, 0, 1.4);
		d = Dust_NewDust(at, w, h, 27, vx, vy, 100, 0, 1.2); slow = 0.5f;
		break;
	case 65:                                                     // Starfury
		if (rand_next(0, 5) == 0) Dust_NewDust(at, w, h, 15, 0, 0, 150, 0, 1.2);
		return;
	case 190: case 213: d = Dust_NewDust(at, w, h, 40, vx, vy, 0, 0, 1.2); break;
	case 121:                                                    // Fiery Greatsword
		for (int k = 0; k < 2; k++) {
			d = Dust_NewDust(at, w, h, 6, vx, vy, 100, 0, 2.5);
			if (d >= 0 && d < MAX_DUST) { g_dust[d].noGravity = 1; g_dust[d].velocity.X *= 2; g_dust[d].velocity.Y *= 2; }
		}
		return;
	case 122: case 217: d = Dust_NewDust(at, w, h, 6, vx, vy, 100, 0, 1.9); break;
	case 155: d = Dust_NewDust(at, w, h, 29, vx, vy, 100, 0, 2.0); slow = 0.5f; break;   // Muramasa
	}
	if (d >= 0 && d < MAX_DUST) { g_dust[d].noGravity = 1; g_dust[d].velocity.X *= slow; g_dust[d].velocity.Y *= slow; }
	if (t >= 198 && t <= 203)
		light_add((int)((p->px + p->width / 2 + 6 * p->direction + p->vx) / 16), (int)((p->py + 10) / 16), 0.5f);
}

int combat_update(World *w, Player *p) {
	int changed = 0;
	combat_text_update();
	item_text_update();
	chat_update();
	if (p->dead) {
		if (p->goneForGood) return 0;                // hardcore: no coming back
		if (--p->respawnTimer <= 0) {                // Player.Spawn
			p->dead = 0;
			p->statLife = p->statLifeMax < 100 ? p->statLifeMax : 100;   // (Player.Spawn: back with 100 life)
			p->immune = 1;
			p->immuneTime = 60;
			p->lifeRegenTime = p->lifeRegenCount = 0;
			player_spawn(p, w);
		}
		return 0;
	}
	update_buffs(p);
	if (p->attackCD > 0) p->attackCD--;
	if (p->immune && --p->immuneTime <= 0) p->immune = 0;

	// the swing: cut grass and pots, hit NPCs
	int hx, hy, hw, hh;
	if (combat_item_hitbox(p, &hx, &hy, &hw, &hh)) {
		const ItemDef *def = item_def(p->inventory[p->selectedItem].id);
		swing_dust(p, def->type, hx, hy, hw, hh);
		for (int x = hx / 16; x < (hx + hw) / 16 + 1; x++)
			for (int y = hy / 16; y < (hy + hh) / 16 + 1; y++) {
				if (x < 1 || y < 1 || x >= w->width - 1 || y >= w->height - 1) continue;
				int t = tile_type(world_tile(w, x, y));
				if (t == TILE_NONE) continue;
				for (unsigned k = 0; k < sizeof tile_cut; k++)
					if (t == tile_cut[k] && tile_type(world_tile(w, x, y + 1)) != 78) {
						if (edit_kill_tile(w, x, y)) changed = 1;
						break;
					}
			}
		Rect hit = { hx, hy, hw, hh };
		for (int i = 0; i < NPC_COUNT; i++) {
			NPC *n = &g_npc[i];
			if (!n->active || n->immune[0] || p->attackCD || n->dontTakeDamage) continue;
			if (n->friendly && !(n->type == 22 && p->killGuide)) continue;   // (the Guide, with his Voodoo Doll)
			Rect r = { (int)n->position.X, (int)n->position.Y, n->width, n->height };
			if (!rect_hit(hit, r)) continue;
			if (!n->noTileCollide &&
			    !Collision_CanHit(v2(p->px, p->py), p->width, p->height, n->position, n->width, n->height)) continue;
			int crit = rand_next(1, 101) <= p->meleeCrit;
			int dmg = damage_var((float)(int)((float)def->damage * p->meleeDamage));
			status_npc(def->type, n);
			NPC_StrikeNPC(n, dmg, def->knockBack, p->direction, crit);   // (it shows the damage number)
			n->immune[0] = p->itemAnimation;
			p->attackCD = (int)(p->itemAnimationMax * 0.33);
		}
	}

	// NPCs touching the player (with Thorns hitting back, and what some of them do to you)
	if (!p->immune) {
		Rect me = { (int)p->px, (int)p->py, p->width, p->height };
		for (int i = 0; i < NPC_COUNT && !p->immune; i++) {
			NPC *n = &g_npc[i];
			if (!n->active || n->friendly || n->damage <= 0) continue;
			Rect r = { (int)n->position.X, (int)n->position.Y, n->width, n->height };
			if (!rect_hit(me, r)) continue;
			int dir = n->position.X + n->width / 2 < p->px + p->width / 2 ? 1 : -1;
			int dmg = damage_var((float)n->damage);
			if (p->thorns) NPC_StrikeNPC(n, dmg / 3, 10, -dir, 0);
			if (n->type == 1 && !strcmp(n->name, "Black Slime") && rand_next(0, 4) == 0) player_add_buff(p, 22, 900);   // Darkness
			if ((n->type == 23 || n->type == 25) && rand_next(0, 3) == 0) player_add_buff(p, 24, 420);   // On Fire!
			if (n->type == 34 && rand_next(0, 3) == 0) player_add_buff(p, 23, 240);                     // Cursed
			death_text = death_message(n->name, NULL, -1);
			player_hurt(p, dmg, dir);
			death_text = " was slain...";
		}
	}
	// spikes and other hurting blocks (not hot blocks with the Obsidian Skull)
	if (!p->immune) {
		V2 hurt = Collision_HurtTiles(v2(p->px, p->py), v2(p->vx, p->vy), p->width, p->height, p->fireWalk);
		if (hurt.Y != 0) { death_text = death_message(NULL, NULL, 3); player_hurt(p, damage_var(hurt.Y), 0); death_text = " was slain..."; }
	}
	// lava (Obsidian Skin keeps you safe)
	if (Collision_LavaCollision(v2(p->px, p->py), p->width, p->height - (p->waterWalk ? 6 : 0))) {
		if (!p->lavaImmune && !p->immune) {
			player_add_buff(p, 24, 420);                           // On Fire!
			death_text = death_message(NULL, NULL, 2);
			player_hurt(p, 80, 0);
			death_text = " was slain...";
		}
	}
	// water puts the fire out
	if (p->wet && !p->lavaWet)
		for (int k = 0; k < 10; k++) if (p->buffType[k] == 24) { p->buffType[k] = 0; p->buffTime[k] = 0; }
	// falling (the player physics keeps fallStart up to date); the Lucky Horseshoe saves you
	if (p->vy == 0 && !p->dead) {
		int fell = (int)(p->py / 16) - p->fallStart;
		if (p->gravUp) fell = -fell;                                // falling upwards counts the same
		if (fell > 25 && !p->noFallDmg) {
			p->immune = 0;
			death_text = death_message(NULL, NULL, 0);
			player_hurt(p, (fell - 25) * 10, 0);
			death_text = " was slain...";
		}
		p->fallStart = (int)(p->py / 16);
	}
	// air (Player.UpdatePlayer: Collision.DrownCollision, gills, the Breathing Reed, diving gear)
	if (!p->dead) {
		int drown = collision_drown(npc_world, p->px, p->py, p->width, p->height);
		const ItemDef *head = slot_empty(&p->armor[0]) ? NULL : item_def(p->armor[0].id);
		if (head && head->type == 250) drown = 1;                  // Fish Bowl
		const ItemDef *held = slot_empty(&p->inventory[p->selectedItem]) ? NULL : item_def(p->inventory[p->selectedItem].id);
		if (held && held->type == 186 && drown) {                  // Breathing Reed: the tip above the water
			int tx = (int)((p->px + p->width / 2 + 6 * p->direction) / 16.0f), ty = (int)((p->py - 44.0f) / 16.0f);
			if (tx >= 0 && ty >= 0 && tx < npc_world->width && ty < npc_world->height) {
				Tile t = world_tile(npc_world, tx, ty);
				int tt = tile_type(t);
				int solid = tt != TILE_NONE && (tileSolid[tt] || tileSolidTop[tt]);
				if ((tile_liquid(t) ? world_liquid(npc_world, tx, ty) : 0) < 128 && !solid) drown = 0;
			}
		}
		if (p->gills) drown = !drown;
		if (drown && !p->lavaWet && rand_next(0, 20) == 0) {           // a bubble now and then
			int off = p->gravUp ? p->height - 12 : 0;
			Dust_NewDust(v2(p->px + 12 * p->direction, p->py + off + (p->gravUp ? -4 : 4)), p->width - 8, 8, 34, 0, 0, 0, 0, 1.2);
		}
		if (drown) {
			int rate = 7;
			if (held && held->type == 186) rate *= 2;
			if (head && head->type == 268) rate *= 4;              // Diving Helmet
			if (++p->breathCD >= rate) {
				p->breathCD = 0;
				p->breath--;
				if (p->breath == 0) sound_play(SND_DROWN, -1, -1, 1);
				if (p->breath <= 0) {
					p->lifeRegenTime = 0;
					p->breath = 0;
					p->statLife -= 2;
					if (p->statLife <= 0) { p->statLife = 0; kill_me(p, death_message(NULL, NULL, 1)); }
				}
			}
		} else {
			p->breath += 3;
			if (p->breath > p->breathMax) p->breath = p->breathMax;
			p->breathCD = 0;
		}
	}
	if (!p->dead) { life_regen(p); mana_regen(p); }
	return changed;
}
