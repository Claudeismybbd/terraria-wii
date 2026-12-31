// TerraView - inventory, crafting and chest screen (see ui_inv.h).
#include <stdio.h>
#include <string.h>
#include "ui_inv.h"
#include "light.h"
#include "sound.h"
#include "render_gx.h"
#include "scene.h"
#include "drops.h"
#include "edit.h"
#include "npc.h"
#include "ui_console.h"

#define SC     0.75f                // Main.inventoryScale for the Wii's smaller screen
#define BOX    (52 * SC)            // slot picture size (Inventory_Back is 52 x 52)
#define PITCH  (BOX + 4)
#define SMALL  0.6f                 // coins and ammo slots are drawn smaller, like the game
#define SBOX   (52 * SMALL)
#define SPITCH (SBOX + 3)
#define X0     20
#define Y0     20

enum { A_NONE, A_INV, A_COIN, A_AMMO, A_ARMOR, A_CHEST, A_CRAFT, A_LOOT, A_DEPOSIT, A_PREV, A_NEXT, A_SHOP,
       A_TRASH, A_TAB, A_CAT, A_ROW, A_RECIPE, A_ROW_LEFT, A_ROW_RIGHT, A_UP, A_DOWN };

int ui_console;

typedef struct { int area, index; float x, y, size; } Hit;

// What's in the open chest, piggy bank or safe
static Slot *open_items(const InvUI *ui, const World *w, const Player *p) {
	if (ui->chest == CHEST_PIGGY) return ((Player *)p)->bank;
	if (ui->chest == CHEST_SAFE) return ((Player *)p)->bank2;
	return ui->chest >= 0 ? ((World *)w)->chests[ui->chest].item : NULL;
}
static const char *open_name(const InvUI *ui) {
	return ui->shop > 0 ? "Shop" : ui->chest == CHEST_PIGGY ? "Piggy Bank" : ui->chest == CHEST_SAFE ? "Safe" : "Chest";
}

static float chest_y(void) { return Y0 + 4 * PITCH + 12; }
static int panel_open(const InvUI *ui) { return ui->chest >= 0 || ui->shop > 0; }
static float craft_y(const InvUI *ui) { return panel_open(ui) ? chest_y() + 2 * PITCH + 10 : chest_y(); }
static int craft_rows(const InvUI *ui) { return panel_open(ui) ? 1 : 2; }
static float armor_x(const InvUI *ui) { return ui->scr_w - 20 - BOX; }

static int cui_hit_test(const InvUI *ui, float x, float y, Hit *h);
static void cui_build(InvUI *ui, const Player *p);
static int cui_over(const InvUI *ui, float x, float y);
static void ui_go_section(InvUI *ui, int sec);
static int cui_section_ok(const InvUI *ui, int sec);

// Which slot is at (x, y)? Fills h with its position too.
static int hit_test(const InvUI *ui, float x, float y, Hit *h) {
	h->area = A_NONE;
	if (ui_console) return cui_hit_test(ui, x, y, h);
	for (int i = 0; i < 40; i++) {
		float sx = X0 + (i % 10) * PITCH, sy = Y0 + (i / 10) * PITCH;
		if (x >= sx && y >= sy && x < sx + BOX && y < sy + BOX) { *h = (Hit){ A_INV, i, sx, sy, BOX }; return 1; }
	}
	float cxs = X0 + 10 * PITCH + 6, axs = cxs + SPITCH + 4;
	for (int k = 0; k < 4; k++) {
		float sy = Y0 + 16 + k * SPITCH;
		if (x >= cxs && y >= sy && x < cxs + SBOX && y < sy + SBOX) { *h = (Hit){ A_COIN, k, cxs, sy, SBOX }; return 1; }
		if (x >= axs && y >= sy && x < axs + SBOX && y < sy + SBOX) { *h = (Hit){ A_AMMO, k, axs, sy, SBOX }; return 1; }
	}
	for (int k = 0; k < 11; k++) {
		float sx = k < 8 ? armor_x(ui) : armor_x(ui) - PITCH, sy = Y0 + (k < 8 ? k : k - 8) * PITCH;
		if (x >= sx && y >= sy && x < sx + BOX && y < sy + BOX) { *h = (Hit){ A_ARMOR, k, sx, sy, BOX }; return 1; }
	}
	if (ui->shop > 0) {
		for (int i = 0; i < CHEST_ITEMS; i++) {
			float sx = X0 + (i % 10) * PITCH, sy = chest_y() + (i / 10) * PITCH;
			if (x >= sx && y >= sy && x < sx + BOX && y < sy + BOX) { *h = (Hit){ A_SHOP, i, sx, sy, BOX }; return 1; }
		}
	} else if (ui->chest >= 0) {
		for (int i = 0; i < CHEST_ITEMS; i++) {
			float sx = X0 + (i % 10) * PITCH, sy = chest_y() + (i / 10) * PITCH;
			if (x >= sx && y >= sy && x < sx + BOX && y < sy + BOX) { *h = (Hit){ A_CHEST, i, sx, sy, BOX }; return 1; }
		}
		float bx = X0 + 10 * PITCH + 6;
		if (x >= bx && x < bx + 110 && y >= chest_y() && y < chest_y() + 20) { *h = (Hit){ A_LOOT, 0, bx, chest_y(), 0 }; return 1; }
		if (x >= bx && x < bx + 110 && y >= chest_y() + 24 && y < chest_y() + 44) { *h = (Hit){ A_DEPOSIT, 0, bx, chest_y() + 24, 0 }; return 1; }
	}
	int per = 10 * craft_rows(ui);
	for (int i = 0; i < per; i++) {
		float sx = X0 + (i % 10) * PITCH, sy = craft_y(ui) + (i / 10) * PITCH;
		if (x >= sx && y >= sy && x < sx + BOX && y < sy + BOX) {
			int r = ui->craftScroll + i;
			*h = (Hit){ A_CRAFT, r, sx, sy, BOX };
			return r < ui->craft.count;
		}
	}
	float bx = X0 + 10 * PITCH + 6, by = craft_y(ui);
	if (x >= bx && x < bx + 30 && y >= by && y < by + 24) { *h = (Hit){ A_PREV, 0, bx, by, 0 }; return 1; }
	if (x >= bx + 40 && x < bx + 70 && y >= by && y < by + 24) { *h = (Hit){ A_NEXT, 0, bx + 40, by, 0 }; return 1; }
	return 0;
}

int ui_over(const InvUI *ui, float x, float y) {
	if (!ui->open) return 0;
	if (ui_console) return cui_over(ui, x, y);
	Hit h;
	if (hit_test(ui, x, y, &h)) return 1;
	// the whole panel area counts, so clicks between slots don't swing a pickaxe
	if (x < X0 + 10 * PITCH + 120 && y < craft_y(ui) + craft_rows(ui) * PITCH) return 1;
	if (x > armor_x(ui) - PITCH - 4 && y < Y0 + 8 * PITCH) return 1;
	return 0;
}

void ui_init(InvUI *ui, int scr_w, int scr_h) {
	memset(ui, 0, sizeof *ui);
	ui->chest = -1;
	ui->talk = -1;
	ui->sign = -1;
	ui->scr_w = scr_w;
	ui->scr_h = scr_h;
}

void ui_open(InvUI *ui, const World *w, const Player *p) {
	ui->open = 1;
	ui->craftScroll = 0;
	craft_find(&ui->craft, w, p);
	if (ui->section == CUI_SEC_CHEST) ui->section = CUI_SEC_ITEMS;
}

void ui_close(InvUI *ui, Player *p) {
	ui->open = 0;
	ui->chest = -1;
	ui->shop = 0;
	if (!slot_empty(&ui->held)) {
		ui->held = player_get_item(p, ui->held);
		if (!slot_empty(&ui->held)) drops_throw(p, ui->held);
		slot_clear(&ui->held);
	}
}

void ui_open_chest(InvUI *ui, const World *w, const Player *p, int chest) {
	if (!ui->open) ui_open(ui, w, p);
	ui->chest = chest;
	ui->shop = 0;
	ui->chestX = w->chests[chest].x; ui->chestY = w->chests[chest].y;
	ui->section = CUI_SEC_CHEST;
}

void ui_open_bank(InvUI *ui, const World *w, const Player *p, int which, int x, int y) {
	if (!ui->open) ui_open(ui, w, p);
	ui->chest = which;
	ui->shop = 0;
	ui->chestX = x; ui->chestY = y;
	ui->section = CUI_SEC_CHEST;
}

void ui_update(InvUI *ui, const World *w, const Player *p) {
	if (!ui->open) return;
	craft_find(&ui->craft, w, p);
	int per = 10 * craft_rows(ui);
	if (ui->craftScroll > ui->craft.count - 1) ui->craftScroll = ((ui->craft.count - 1) / per) * per;
	if (ui->craftScroll < 0) ui->craftScroll = 0;
	if (ui->chest >= 0) {
		// walked away, or it was broken (Player.chestX)
		int t = tile_type(world_tile(w, ui->chestX, ui->chestY));
		int gone = ui->chest == CHEST_PIGGY ? t != 29 : ui->chest == CHEST_SAFE ? t != 97 : !w->chests[ui->chest].active;
		if (gone || !edit_in_reach(p, ui->chestX, ui->chestY, 1)) { ui->chest = -1; sound_play(SND_MENU_CLOSE, -1, -1, 1); }
	}
	if (ui->section == CUI_SEC_CHEST && ui->chest < 0 && ui->shop <= 0) ui->section = CUI_SEC_ITEMS;
	if (ui_console) {
		if (!cui_section_ok(ui, ui->section)) ui_go_section(ui, CUI_SEC_ITEMS);   // holding something: no crafting
		cui_build(ui, p);
	}
}

// Which items may go into a slot (armor slots only take armor of that kind, and so on)
static int slot_accepts(int area, int index, int id) {
	if (id <= 0) return 1;
	const ItemDef *d = item_def(id);
	if (area == A_COIN) return id >= 71 && id <= 74;
	if (area == A_AMMO) return d->ammo > 0;
	if (area != A_ARMOR) return 1;
	if (index == 0 || index == 8) return d->headSlot >= 0;
	if (index == 1 || index == 9) return d->bodySlot >= 0;
	if (index == 2 || index == 10) return d->legSlot >= 0;
	return d->accessory != 0;
}

static Slot *slot_at(InvUI *ui, World *w, Player *p, const Hit *h) {
	switch (h->area) {
	case A_INV:   return &p->inventory[h->index];
	case A_COIN:  return &p->inventory[40 + h->index];
	case A_AMMO:  return &p->ammo[h->index];
	case A_ARMOR: return &p->armor[h->index];
	case A_CHEST: return ui->chest >= 0 ? &open_items(ui, w, p)[h->index] : NULL;
	case A_TRASH: return &ui->trash;
	}
	return NULL;
}

// Put as much of src into chest/inventory slots as fits (used by Loot All / Deposit All)
static void move_all(Slot *from, int nfrom, Slot *to, int nto) {
	for (int i = 0; i < nfrom; i++) {
		Slot *s = &from[i];
		if (slot_empty(s)) continue;
		for (int j = 0; j < nto && s->stack > 0; j++) {
			Slot *d = &to[j];
			if (d->id != s->id || d->stack >= item_max_stack(d->id)) continue;
			int room = item_max_stack(d->id) - d->stack, n = s->stack < room ? s->stack : room;
			d->stack += n; s->stack -= n;
		}
		for (int j = 0; j < nto && s->stack > 0; j++)
			if (slot_empty(&to[j])) { to[j] = *s; s->stack = 0; }
		if (s->stack <= 0) slot_clear(s);
	}
}

static int click_sound;          // which sound the click makes (Main.DrawInterface)

static int ui_click_inner(InvUI *ui, World *w, Player *p, float x, float y, int take_one);
static int cui_click(InvUI *ui, World *w, Player *p, const Hit *h);
int ui_click(InvUI *ui, World *w, Player *p, float x, float y, int take_one) {
	click_sound = SND_GRAB;
	int r = ui_click_inner(ui, w, p, x, y, take_one);
	if (r && click_sound >= 0) sound_play(click_sound, -1, -1, 1);
	return r;
}

// The button is still down on (x, y): buy another, or take another from the stack, onto the ones
// already on the cursor (Main.stackSplit). Only ever adds to them.
int ui_repeat(InvUI *ui, World *w, Player *p, float x, float y, int take_one) {
	Hit h;
	if (slot_empty(&ui->held) || !hit_test(ui, x, y, &h)) return 0;
	const Slot *s = NULL;
	if (h.area == A_SHOP) s = &ui->shopItems[h.index];
	else if (take_one && ui->shop <= 0 && (h.area == A_INV || h.area == A_AMMO || h.area == A_COIN || h.area == A_CHEST)) s = slot_at(ui, w, p, &h);
	if (!s || slot_empty(s) || s->id != ui->held.id || ui->held.stack >= item_max_stack(s->id)) return 0;
	return ui_click(ui, w, p, x, y, take_one);
}

static int ui_click_inner(InvUI *ui, World *w, Player *p, float x, float y, int take_one) {
	Hit h;
	if (!hit_test(ui, x, y, &h)) {
		// with something on the cursor, clicking the world throws it (like the game)
		if (!take_one && !slot_empty(&ui->held) && !ui_over(ui, x, y)) {
			drops_throw(p, ui->held);
			slot_clear(&ui->held);
			click_sound = -1;
			return 1;
		}
		return 0;
	}
	int per = 10 * craft_rows(ui);
	switch (h.area) {
	case A_PREV: case A_NEXT: case A_TAB: case A_CAT: case A_ROW: case A_ROW_LEFT: case A_ROW_RIGHT:
	case A_UP: case A_DOWN:
		click_sound = SND_MENU_TICK; break;
	}
	if (h.area >= A_TAB) {
		int r = cui_click(ui, w, p, &h);
		if (r == 2) click_sound = SND_GRAB;            // crafted
		return r != 0;
	}
	switch (h.area) {
	case A_PREV: ui->craftScroll -= per; if (ui->craftScroll < 0) ui->craftScroll = 0; return 1;
	case A_NEXT: if (ui->craftScroll + per < ui->craft.count) ui->craftScroll += per; return 1;
	case A_CRAFT:
		return craft_make(&ui->craft, w, p, ui->craft.list[h.index], &ui->held);
	case A_LOOT:
		if (ui->chest >= 0) {
			Slot *c = open_items(ui, w, p);
			for (int i = 0; i < CHEST_ITEMS; i++)
				if (!slot_empty(&c[i])) c[i] = player_get_item(p, c[i]);
		}
		return 1;
	case A_DEPOSIT:   // backpack only (not the hotbar or coins), like 1.0's Deposit All
		if (ui->chest >= 0) move_all(&p->inventory[10], 30, open_items(ui, w, p), CHEST_ITEMS);
		return 1;
	}
	if (h.area == A_SHOP) {
		Slot *it = &ui->shopItems[h.index];
		click_sound = SND_COINS;
		int more = !slot_empty(&ui->held) && ui->held.id == it->id && ui->held.stack < item_max_stack(it->id);
		if (!slot_empty(&ui->held) && !more) {           // selling what's on the cursor: only on an empty spot
			if (!slot_empty(it)) return 0;
			if (ui->held.id >= 71 && ui->held.id <= 74) return 0;   // (not money itself)
			long v = (long)item_def(ui->held.id)->value / 5 * ui->held.stack;
			if (item_def(ui->held.id)->value > 0) player_give_money(p, v < 1 ? 1 : v);
			slot_clear(&ui->held);
			return 1;
		}
		if (slot_empty(it)) return 0;
		if (!player_pay(p, item_def(it->id)->value)) return 0;   // buying one
		if (!more) { ui->held.id = it->id; ui->held.stack = 0; }
		ui->held.stack++;
		return 1;
	}
	Slot *s = slot_at(ui, w, p, &h);
	if (!s) return 0;
	Slot *m = &ui->held;
	if (take_one && ui->shop > 0 && h.area == A_INV && !slot_empty(s) && !(s->id >= 71 && s->id <= 74)) {
		click_sound = SND_COINS;
		Slot sold = *s;                                          // with a shop open: sell the stack
		slot_clear(s);
		long v = (long)item_def(sold.id)->value / 5 * sold.stack;
		if (item_def(sold.id)->value > 0) player_give_money(p, v < 1 ? 1 : v);
		return 1;
	}
	if (take_one) {                                  // right click: one at a time onto the cursor
		click_sound = SND_MENU_TICK;
		if (slot_empty(s)) return 0;
		if (!slot_empty(m) && (m->id != s->id || m->stack >= item_max_stack(m->id))) return 0;
		if (slot_empty(m)) { m->id = s->id; m->stack = 0; }
		m->stack++;
		if (--s->stack <= 0) slot_clear(s);
		return 1;
	}
	if (!slot_accepts(h.area, h.index, m->id)) return 0;
	if (h.area == A_ARMOR && h.index >= 3 && h.index < 8 && !slot_empty(m))   // one of each accessory (Main.AccCheck)
		for (int k = 3; k < 8; k++) if (k != h.index && p->armor[k].id == m->id) return 0;
	if (!slot_empty(m) && !slot_empty(s) && m->id == s->id && h.area != A_ARMOR) {
		int max = item_max_stack(s->id);
		if (s->stack < max) {                        // merge stacks
			int n = max - s->stack < m->stack ? max - s->stack : m->stack;
			s->stack += n;
			m->stack -= n;
			if (m->stack <= 0) slot_clear(m);
			return 1;
		}
	}
	if (h.area == A_TRASH && !slot_empty(m)) {      // the trash keeps only the last thing thrown in
		*s = *m;
		slot_clear(m);
		return 1;
	}
	Slot t = *s; *s = *m; *m = t;                    // pick up, put down or swap
	if (slot_empty(s)) slot_clear(s);
	if (slot_empty(m)) slot_clear(m);
	return 1;
}

// ---- drawing ----
// "1 gold 20 silver" for a price in copper
static void money_text(long v, char *out, int n) {
	static const char *names[4] = { "platinum", "gold", "silver", "copper" };
	static const long div[4] = { 1000000, 10000, 100, 1 };
	int k = 0;
	out[0] = 0;
	if (v <= 0) { snprintf(out, n, "free"); return; }
	for (int c = 0; c < 4; c++) {
		long q = v / div[c];
		v -= q * div[c];
		if (q) k += snprintf(out + k, n - k, "%s%ld %s", k ? " " : "", q, names[c]);
		if (k >= n) break;
	}
}
static void draw_slot(int back, float x, float y, float scale, const Slot *s, u32 tint) {
	gx_draw_texture(TEX_MISC, back, x, y, scale, tint);
	if (slot_empty(s)) return;
	float box = 52 * scale, ib = box * 0.62f;
	gx_draw_item_icon(s->id, x + (box - ib) / 2, y + (box - ib) / 2, ib, 0xFFFFFFFF);
	if (s->stack > 1) {
		char n[8];
		snprintf(n, sizeof n, "%d", s->stack);
		gx_overlay_text((int)(x + 4), (int)(y + box - 17), n, 255);
	}
}

static int back_for(int area, int index) {
	switch (area) {
	case A_ARMOR: return index < 3 ? MISC_INV_BACK2 + 1 : index < 8 ? MISC_INV_BACK2 + 1 : MISC_INV_BACK2 + 6;   // 3, 3, 8
	case A_CHEST: return MISC_INV_BACK2 + 3;          // Inventory_Back5
	case A_CRAFT: return MISC_INV_BACK2 + 2;          // Inventory_Back4
	case A_AMMO:  return MISC_INV_BACK2 + 7;          // Inventory_Back9
	}
	return MISC_INV_BACK;
}

static const char *slot_label(int area, int index) {
	static const char *armor[11] = { "Helmet", "Shirt", "Pants", "Accessory", "Accessory", "Accessory",
	                                 "Accessory", "Accessory", "Social helmet", "Social shirt", "Social pants" };
	if (area == A_ARMOR) return armor[index];
	if (area == A_COIN) return "Coins";
	if (area == A_AMMO) return "Ammo";
	return NULL;
}

static void cui_draw(const InvUI *ui, const Player *p, const World *w, float cx, float cy);

void ui_draw(const InvUI *ui, const Player *p, const World *w, float cx, float cy) {
	if (ui_console) { cui_draw(ui, p, w, cx, cy); return; }
	const u32 normal = 0xFFFFFFD2, sel = 0xFFFFFFFF;
	for (int i = 0; i < 40; i++)
		draw_slot(MISC_INV_BACK, X0 + (i % 10) * PITCH, Y0 + (i / 10) * PITCH, SC, &p->inventory[i],
		          i == p->selectedItem ? sel : normal);
	for (int i = 0; i < 10; i++) {
		char n[4];
		snprintf(n, sizeof n, "%d", (i + 1) % 10);
		gx_overlay_text((int)(X0 + i * PITCH + 3), Y0 + 1, n, 200);
	}
	float cxs = X0 + 10 * PITCH + 6, axs = cxs + SPITCH + 4;
	gx_overlay_text((int)cxs - 8, Y0 - 2, "Coins", 220);
	gx_overlay_text((int)axs + 2, Y0 - 2, "Ammo", 220);
	for (int k = 0; k < 4; k++) {
		draw_slot(MISC_INV_BACK, cxs, Y0 + 16 + k * SPITCH, SMALL, &p->inventory[40 + k], normal);
		draw_slot(MISC_INV_BACK2 + 7, axs, Y0 + 16 + k * SPITCH, SMALL, &p->ammo[k], normal);
	}
	for (int k = 0; k < 11; k++) {
		float sx = k < 8 ? armor_x(ui) : armor_x(ui) - PITCH, sy = Y0 + (k < 8 ? k : k - 8) * PITCH;
		draw_slot(back_for(A_ARMOR, k), sx, sy, SC, &p->armor[k], normal);
	}
	if (ui->shop > 0) {
		for (int i = 0; i < CHEST_ITEMS; i++)
			draw_slot(MISC_INV_BACK2 + 4, X0 + (i % 10) * PITCH, chest_y() + (i / 10) * PITCH, SC, &ui->shopItems[i], normal);
		float bx = X0 + 10 * PITCH + 6;
		gx_overlay_text((int)bx, (int)chest_y(), "Shop", 255);
		gx_overlay_text((int)bx, (int)chest_y() + 24, "B: buy, hold for more", 170);
		gx_overlay_text((int)bx, (int)chest_y() + 42, "C/Up: sell", 170);
	} else if (ui->chest >= 0) {
		const Slot *items = open_items(ui, w, p);
		for (int i = 0; i < CHEST_ITEMS; i++)
			draw_slot(back_for(A_CHEST, i), X0 + (i % 10) * PITCH, chest_y() + (i / 10) * PITCH, SC, &items[i], normal);
		float bx = X0 + 10 * PITCH + 6;
		gx_overlay_text((int)bx, (int)chest_y(), "Loot All", 255);
		gx_overlay_text((int)bx, (int)chest_y() + 24, "Deposit All", 255);
	}
	int per = 10 * craft_rows(ui);
	for (int i = 0; i < per; i++) {
		int r = ui->craftScroll + i;
		if (r >= ui->craft.count) break;
		const Recipe *rc = &recipes[ui->craft.list[r]];
		Slot s = { (int16_t)rc->createItem, (int16_t)rc->createStack };
		draw_slot(back_for(A_CRAFT, 0), X0 + (i % 10) * PITCH, craft_y(ui) + (i / 10) * PITCH, SC, &s, normal);
	}
	float bx = X0 + 10 * PITCH + 6, by = craft_y(ui);
	char pages[48];
	if (ui->craft.count == 0) snprintf(pages, sizeof pages, "Nothing to craft");
	else snprintf(pages, sizeof pages, "%d-%d of %d", ui->craftScroll + 1,
	              ui->craftScroll + per < ui->craft.count ? ui->craftScroll + per : ui->craft.count, ui->craft.count);
	if (ui->craft.count > per) {
		gx_overlay_text((int)bx + 4, (int)by + 4, "<", ui->craftScroll > 0 ? 255 : 90);
		gx_overlay_text((int)bx + 44, (int)by + 4, ">", ui->craftScroll + per < ui->craft.count ? 255 : 90);
	}
	gx_overlay_text((int)bx, (int)by + 26, "Crafting", 220);
	gx_overlay_text((int)bx, (int)by + 44, pages, 170);

	// what's under the pointer
	Hit h;
	char line[160];
	line[0] = 0;
	if (hit_test(ui, cx, cy, &h)) {
		if (h.area == A_CRAFT) {
			const Recipe *rc = &recipes[ui->craft.list[h.index]];
			int n = snprintf(line, sizeof line, "%s:", item_name(rc->createItem));
			for (int k = 0; k < rc->nreq && n < (int)sizeof line - 30; k++)
				n += snprintf(line + n, sizeof line - n, "%s %d %s", k ? "," : "", rc->req[k].stack, item_name(rc->req[k].item));
			gx_overlay_text(X0, (int)(craft_y(ui) + craft_rows(ui) * PITCH + 2), line, 255);
			line[0] = 0;
			snprintf(line, sizeof line, "%s", item_name(rc->createItem));
		} else if (h.area == A_SHOP) {
			const Slot *it = &ui->shopItems[h.index];
			if (!slot_empty(it)) {
				char price[40];
				money_text(item_def(it->id)->value, price, sizeof price);
				snprintf(line, sizeof line, "%s - %s", item_name(it->id), price);
			}
		} else {
			Slot *s = slot_at((InvUI *)ui, (World *)w, (Player *)p, &h);
			if (s && !slot_empty(s)) {
				if (s->stack > 1) snprintf(line, sizeof line, "%s (%d)", item_name(s->id), s->stack);
				else snprintf(line, sizeof line, "%s", item_name(s->id));
			} else if (s && slot_label(h.area, h.index)) {
				snprintf(line, sizeof line, "%s", slot_label(h.area, h.index));
			}
		}
	}
	// the held item follows the pointer
	if (!slot_empty(&ui->held)) {
		gx_draw_item_icon(ui->held.id, cx + 8, cy + 8, 28, 0xFFFFFFFF);
		if (ui->held.stack > 1) {
			char n[8];
			snprintf(n, sizeof n, "%d", ui->held.stack);
			gx_overlay_text((int)cx + 10, (int)cy + 24, n, 255);
		}
	} else if (line[0]) {
		gx_overlay_text((int)cx + 14, (int)cy + 14, line, 255);
	}
}

void ui_draw_hud(const InvUI *ui, const Player *p, const World *w) {
	(void)ui;
	for (int i = 0; i < 10; i++) {
		float x = X0 + i * PITCH, y = Y0;
		draw_slot(MISC_INV_BACK, x, y, SC, &p->inventory[i], i == p->selectedItem ? 0xFFFFFFFF : 0xB4B4B4D2);
		char n[4];
		snprintf(n, sizeof n, "%d", (i + 1) % 10);
		gx_overlay_text((int)x + 3, (int)y + 1, n, 200);
		// bows and guns: how much ammo is left for them, all kinds together (Main.DrawInterface)
		int use = slot_empty(&p->inventory[i]) ? 0 : item_def(p->inventory[i].id)->useAmmo;
		if (use > 0) {
			int total = 0;
			for (int k = 0; k < 4; k++) if (!slot_empty(&p->ammo[k]) && item_def(p->ammo[k].id)->ammo == use) total += p->ammo[k].stack;
			for (int k = 0; k < 40; k++) if (!slot_empty(&p->inventory[k]) && item_def(p->inventory[k].id)->ammo == use) total += p->inventory[k].stack;
			char a[12];
			snprintf(a, sizeof a, "%d", total);
			gx_overlay_text((int)(x + 4), (int)(y + BOX - 17), a, 255);
		}
	}
	const Slot *s = &p->inventory[p->selectedItem];
	gx_overlay_text(X0, (int)(Y0 + BOX + 4), slot_empty(s) ? "" : item_name(s->id), 255);
	// hearts: 20 life each (Main.DrawInterface), a row of up to 10 at the top right
	int hearts = p->statLifeMax / 20;
	if (hearts > 20) hearts = 20;
	// they sit between the hotbar's end and the right edge, smaller if that's tight (no overlap)
	int hk = ui_console ? TEX_UI : TEX_MISC, hid = ui_console ? CUI_HEART : MISC_HEART;
	float hot_end = X0 + 9 * PITCH + BOX + 8, right = ui->scr_w - 20;
	float hpitch = (right - hot_end) / 10;
	if (hpitch > 20) hpitch = 20;
	int hw = 22, hh = 22;
	gx_texture_size(hk, hid, &hw, &hh);
	float hsc = 0.8f;
	if (hw * hsc > hpitch - 1) hsc = (hpitch - 1) / hw;
	for (int i = 0; i < hearts; i++) {
		int row = i / 10, col = i % 10;
		float x = right - (10 - col) * hpitch, y = Y0 + 4 + row * (hh * hsc + 2);
		int life = p->statLife - i * 20;
		if (life <= 0) gx_draw_texture(hk, hid, x, y, hsc, 0xFFFFFF40);
		else gx_draw_texture(hk, hid, x, y, hsc, life >= 20 ? 0xFFFFFFFF : (0xFFFFFF00 | (u32)(64 + life * 9)));
	}
	char lt[48];
	int ly = (int)(Y0 + 4 + ((hearts + 9) / 10) * (hh * hsc + 2) + 2);
	if (p->statManaMax2 > 0) snprintf(lt, sizeof lt, "Life %d/%d  Mana %d/%d", p->statLife, p->statLifeMax, p->statMana, p->statManaMax2);
	else snprintf(lt, sizeof lt, "Life: %d/%d", p->statLife, p->statLifeMax);
	gx_overlay_text(ui->scr_w - 20 - gx_text_width(lt), ly, lt, 230);
	// breath bubbles under water (Main.DrawInterface: 20 breath each, fading as they run out)
	if (p->breath < p->breathMax) {
		for (int i = 1; i <= p->breathMax / 20; i++) {
			int a = 255;
			float sc = 1.0f;
			if (p->breath < i * 20) {
				float f = (float)(p->breath - (i - 1) * 20) / 20;
				a = (int)(30 + 225 * f);
				if (a < 30) a = 30;
				sc = f / 4 + 0.75f;
				if (sc < 0.75f) sc = 0.75f;
			}
			float bx = ui->scr_w - 40 - (10 - (i - 1) % 10) * 20.0f, by2 = ly + 20 + ((i - 1) / 10) * 22 + (16 - 16 * sc) / 2;
			gx_draw_menu_texture(MP_BUBBLE, bx + (16 - 16 * sc) / 2, by2, sc * 0.9f, 0xFFFFFF00 | (u32)a);
		}
	}
	// mana stars down the right edge (Main.DrawInterface: 20 mana each)
	for (int i = 0; i < p->statManaMax2 / 20 && i < 10; i++) {
		int m = p->statMana - i * 20;
		gx_draw_texture(ui_console ? TEX_UI : TEX_MISC, ui_console ? CUI_MANA : MISC_MANA, ui->scr_w - 26, ly + 22 + i * 22, 0.8f,
		                m >= 20 ? 0xFFFFFFFF : m <= 0 ? 0xFFFFFF40 : (0xFFFFFF00 | (u32)(64 + m * 9)));
	}
	// buffs: names and time left
	static const char *bname[27] = { "", "Obsidian Skin", "Regeneration", "Swiftness", "Gills", "Ironskin",
		"Mana Regeneration", "Magic Power", "Featherfall", "Spelunker", "Invisibility", "Shine", "Night Owl",
		"Battle", "Thorns", "Water Walking", "Archery", "Hunter", "Gravitation", "Orb of Light", "Poisoned",
		"Potion Sickness", "Darkness", "Cursed", "On Fire!", "Tipsy", "Well Fed" };
	int by = (int)(Y0 + BOX + 24);
	// a Depth Meter and a watch, when worn (Main.DrawInterface; cheaper watches round the time down)
	if (p->accDepthMeter > 0) {
		int d = (int)((p->py + p->height) * 2.0 / 16.0 - w->worldSurface * 2.0), n = d < 0 ? -d : d;
		char b[48];
		if (d) snprintf(b, sizeof b, "Depth: %d %s %s", n, n == 1 ? "foot" : "feet", d > 0 ? "below" : "above");
		else snprintf(b, sizeof b, "Depth: Level");
		gx_overlay_text(X0, by, b, 230);
		by += 18;
	}
	if (p->accWatch > 0) {
		char ct[16], b[32];
		world_time_text(w, ct, sizeof ct);
		char *m = strchr(ct, ':');
		if (m && p->accWatch < 3) {
			m[1] = p->accWatch == 2 && m[1] >= '3' ? '3' : '0';
			m[2] = '0';
		}
		snprintf(b, sizeof b, "Time: %s", ct);
		gx_overlay_text(X0, by, b, 230);
		by += 18;
	}
	for (int k = 0; k < 10; k++) {
		if (p->buffTime[k] <= 0 || p->buffType[k] <= 0 || p->buffType[k] > 26) continue;
		char b[48];
		int sec = p->buffTime[k] / 60;
		snprintf(b, sizeof b, "%s %d:%02d", bname[p->buffType[k]], sec / 60, sec % 60);
		int bad = p->buffType[k] >= 20 && p->buffType[k] <= 24;
		gx_overlay_text_color(X0, by, b, bad ? 0xFF8080FF : 0xB4FFB4FF, 230);
		by += 18;
	}
}

// ---- talking (Main.DrawChat) ----
#define CHAT_X   90
#define CHAT_Y   100
#define CHAT_W   460
#define CHAT_COLS ((CHAT_W - 16) / 8)

void ui_read_sign(InvUI *ui, int i, const char *text) {
	ui->talk = SIGN_TALK;
	ui->sign = i;
	ui->sign_edit = 0;
	ui->shop = 0;
	snprintf(ui->chat, sizeof ui->chat, "%s", text && text[0] ? text : " ");
}

void ui_talk(InvUI *ui, int i, const char *text) {
	ui->sign = -1;
	if (ui->talk != i) sound_play(SND_CHAT, -1, -1, 1);
	ui->talk = i;
	snprintf(ui->chat, sizeof ui->chat, "%s", text ? text : "");
	ui->shop = 0;
}

static int wrap_lines(const char *t, char lines[12][CHAT_COLS + 1]) {
	int n = 0;
	while (*t && n < 12) {
		int len = (int)strlen(t), take = len < CHAT_COLS ? len : CHAT_COLS;
		if (take < len) { int b = take; while (b > 0 && t[b] != ' ') b--; if (b > 0) take = b; }
		memcpy(lines[n], t, take);
		lines[n][take] = 0;
		n++;
		t += take;
		while (*t == ' ') t++;
	}
	return n;
}

long nurse_cost(const Player *p);

// The buttons each town NPC has (Main.DrawChat)
static const char *button1(const InvUI *ui, const Player *p, char *buf, int n) {
	if (ui->talk == SIGN_TALK) return "Edit";               // a sign (Main.DrawChat)
	int type = g_npc[ui->talk].type;
	if (type == 17 || type == 19 || type == 20 || type == 38 || type == 54) return "Shop";
	if (type == 37) return npc_world && !npc_world->dayTime ? "Curse" : NULL;
	if (type == 22) return "Help";
	if (type == 18) {
		long cost = nurse_cost(p);
		if (cost <= 0) return "Heal";
		char m[40];
		money_text(cost, m, sizeof m);
		snprintf(buf, n, "Heal (%s)", m);
		return buf;
	}
	return NULL;
}

long nurse_cost(const Player *p) {
	long c = p->statLifeMax - p->statLife;
	if (c > 0) { c = (long)(c * 0.75); if (c < 1) c = 1; }
	return c < 0 ? 0 : c;
}

static float chat_h(const InvUI *ui) {
	char lines[12][CHAT_COLS + 1];
	return 16 + wrap_lines(ui->chat, lines) * 18 + 30;
}

int ui_chat_over(const InvUI *ui, float x, float y) {
	return ui->talk >= 0 && ui->chat[0] && x >= CHAT_X && x < CHAT_X + CHAT_W && y >= CHAT_Y && y < CHAT_Y + chat_h(ui);
}

int ui_chat_open(const InvUI *ui) { return ui->talk >= 0 && ui->chat[0]; }

// The console's chat box: each choice has its pad button next to it (A for the NPC's own
// choice, B to close), so it works without pointing. Pointing and clicking still works.
static void cui_rect(int tex, float x, float y, float w, float h, int alpha);
static float hint_icon(int id, float x, float y);
static int chat_icons(void) { int w, h; return gx_texture_size(TEX_UI, BY_PAD(CUI_BTN_A, CUI_GC_A, CUI_BTN_A), &w, &h); }
static int a_icon(void) { return BY_PAD(CUI_BTN_A, CUI_GC_A, CUI_BTN_A); }
static int close_icon(void) { return BY_PAD(CUI_BTN_BTRIG, CUI_GC_B, CUI_BTN_B); }
static float icon_w(int id) { int w, h; return gx_texture_size(TEX_UI, id, &w, &h) ? w * 17.0f / 28 : 0; }

// Where the two choices sit: [icon] label, then [icon] Close
static void chat_buttons(const InvUI *ui, const char *b1, float *x1, float *w1, float *x2, float *w2, int *by) {
	*by = (int)(CHAT_Y + chat_h(ui) - 24);
	float x = CHAT_X + 8;
	int ic = chat_icons();
	*x1 = x; *w1 = 0;
	if (b1) {
		*w1 = (ic ? icon_w(a_icon()) + 4 : gx_text_width("A") + 5) + gx_text_width(b1);
		x += *w1 + 28;
	}
	*x2 = x;
	*w2 = (ic ? icon_w(close_icon()) + 4 : gx_text_width("B") + 5) + gx_text_width("Close");
}

void ui_draw_chat(const InvUI *ui, const Player *p, float cx, float cy) {
	if (ui->talk < 0 || !ui->chat[0]) return;
	char lines[12][CHAT_COLS + 1];
	int n = wrap_lines(ui->chat, lines);
	float h = chat_h(ui);
	int panel = 0, pw, ph;
	if (gx_texture_size(TEX_UI, CUI_INVENTORY_BACK, &pw, &ph)) panel = 1;
	if (panel) cui_rect(CUI_INVENTORY_BACK, CHAT_X, CHAT_Y, CHAT_W, h, 200);
	else gx_overlay_rect_rgba(CHAT_X, CHAT_Y, CHAT_W, (int)h, 0x2A3A80D8);
	for (int i = 0; i < n; i++) gx_overlay_text(CHAT_X + 8, CHAT_Y + 8 + i * 18, lines[i], 255);
	char buf[64];
	const char *b1 = button1(ui, p, buf, sizeof buf);
	float x1, w1, x2, w2;
	int by;
	chat_buttons(ui, b1, &x1, &w1, &x2, &w2, &by);
	int ic = chat_icons();
	for (int k = 0; k < 2; k++) {
		const char *t = k ? "Close" : b1;
		if (!t) continue;
		float x = k ? x2 : x1, bw = k ? w2 : w1;
		int hot = cy >= by && cy < by + 18 && cx >= x && cx < x + bw;
		if (ic) x += hint_icon(k ? close_icon() : a_icon(), x, by - 1) + 4;
		else {
			gx_overlay_text_color((int)x, by, k ? "B" : "A", 0xFFE650FF, 255);
			x += gx_text_width("A") + 5;
		}
		gx_overlay_text_color((int)x, by, t, hot ? 0xFFF08CFF : 0xFFFFFFFF, 255);
	}
}

// Press a choice: 0 = the NPC's own (Shop, Help, Heal, Curse, Edit), 1 = Close
int ui_chat_press(InvUI *ui, World *w, Player *p, int which) {
	if (!ui_chat_open(ui)) return 0;
	char buf[64];
	const char *b1 = button1(ui, p, buf, sizeof buf);
	if (which == 0 && b1) {
		sound_play(SND_MENU_TICK, -1, -1, 1);
		if (ui->talk == SIGN_TALK) { ui->sign_edit = 1; return 1; }
		int type = g_npc[ui->talk].type;
		if (!strcmp(b1, "Shop")) {
			int shop = type == 17 ? 1 : type == 19 ? 2 : type == 20 ? 3 : type == 38 ? 4 : 5;
			npc_shop(shop, ui->shopItems);
			if (!ui->open) ui_open(ui, w, p);
			ui->chest = -1;
			ui->shop = shop;
			ui->section = CUI_SEC_CHEST;
			ui->chat[0] = 0;
		} else if (type == 22) {
			snprintf(ui->chat, sizeof ui->chat, "%s", npc_help());
		} else if (type == 37) {
			npc_curse();
			ui->talk = -1;
			npc_talk = -1;
		} else if (type == 18) {
			long cost = nurse_cost(p);
			if (cost <= 0) {
				static const char *no[3] = { "I don't give happy endings.", "I can't do anymore for you without plastic surgery.", "Quit wasting my time." };
				snprintf(ui->chat, sizeof ui->chat, "%s", no[rand_next(0, 3)]);
			} else if (player_pay(p, cost)) {
				float f = (float)p->statLife / p->statLifeMax;
				snprintf(ui->chat, sizeof ui->chat, "%s", f < 0.25f ? "I managed to sew your face back on. Be more careful next time." :
				         f < 0.5f ? "That's probably going to leave a scar." :
				         f < 0.75f ? "All better. I don't want to see you jumping off anymore cliffs." : "That didn't hurt too bad, now did it?");
				p->statLife = p->statLifeMax;
				sound_play(SND_ITEM, -1, -1, 4);
			} else {
				static const char *poor[3] = { "I'm sorry, but you can't afford me.", "I'm gonna need more gold than that.", "I don't work for free you know." };
				snprintf(ui->chat, sizeof ui->chat, "%s", poor[rand_next(0, 3)]);
			}
		}
		return 1;
	}
	if (which == 1) {
		ui->talk = -1; ui->sign = -1; npc_talk = -1;
		sound_play(SND_MENU_CLOSE, -1, -1, 1);
		return 1;
	}
	return 0;
}

int ui_chat_click(InvUI *ui, World *w, Player *p, float x, float y) {
	if (!ui_chat_over(ui, x, y)) return 0;
	char buf[64];
	const char *b1 = button1(ui, p, buf, sizeof buf);
	float x1, w1, x2, w2;
	int by;
	chat_buttons(ui, b1, &x1, &w1, &x2, &w2, &by);
	if (y < by || y >= by + 18) return 1;
	if (b1 && x >= x1 && x < x1 + w1) return ui_chat_press(ui, w, p, 0), 1;
	if (x >= x2 && x < x2 + w2) ui_chat_press(ui, w, p, 1);
	return 1;
}

void ui_talk_update(InvUI *ui, World *w, Player *p) {
	if (ui->talk == SIGN_TALK) {                     // a sign: close it when walking away or it's gone
		const WSign *sg = (w && w->signs && ui->sign >= 0) ? &w->signs[ui->sign] : NULL;
		float sx = sg ? sg->x * 16.0f + 16 : 0, sy = sg ? sg->y * 16.0f + 16 : 0;
		float dx = p->px + p->width / 2 - sx, dy = p->py + p->height / 2 - sy;
		int t = sg && sg->text ? tile_type(world_tile(w, sg->x, sg->y)) : -1;
		if (!sg || !sg->text || (t != 55 && t != 85) || dx * dx + dy * dy > 16 * 16 * 12 * 12) {
			ui->talk = -1;
			ui->sign = -1;
		}
		npc_talk = -1;
		return;
	}
	if (ui->talk >= 0 && (!g_npc[ui->talk].active || !npc_in_talk_range(p, ui->talk))) {
		ui->talk = -1;
		ui->shop = 0;
	}
	if (ui->shop > 0 && ui->talk < 0 && !ui->open) ui->shop = 0;
	if (ui->shop > 0 && ui->talk < 0) ui->shop = 0;
	npc_talk = ui->talk;
}

// ======================================================================================
// Console-edition screens (Terraria for consoles, UI.DrawInventoryMenu and friends).
// Used when ui_console.pak is installed: one panel with section tabs on top (crafting,
// items, chest or shop, equipment), and the console's crafting menu (category tabs,
// rows of recipes, ingredients, a tooltip box). Positions are the console's 864 x 446
// panel units, scaled to the Wii screen.
// ======================================================================================
#include "ui_console.h"

#define CK      0.70f                              // console units -> Wii pixels
#define CW      864                                // UI.INVENTORY_W
#define CH      446                                // UI.INVENTORY_H
#define CLIENT  80                                 // UI.INVENTORY_CLIENT_Y_OFFSET
#define TIPW    322                                // UI.TOOLTIP_W
#define ISC     (149.0f / 160.0f)                  // inventoryScale in the items section

extern const unsigned char recipe_cat[][2];

static float cox(const InvUI *ui) { return (ui->scr_w - CW * CK) / 2; }
static float coy(void) { return 12; }
static float px_(const InvUI *ui, float x) { return cox(ui) + x * CK; }
static float py_(float y) { return coy() + y * CK; }

// ---- recipes of the open category, in rows (Recipe.FindRecipes) ----
#define CUI_MAX_ROWS 64
typedef struct { int first, count, canCraft; } CRow;
static CRow c_rows[CUI_MAX_ROWS];
static int c_nrows;
static short c_list[MAX_AVAILABLE];
static unsigned char c_can[512];                   // recipe r can be made now

static int has_any_ingredient(const Player *p, const Recipe *r) {
	for (int k = 0; k < r->nreq; k++)
		for (int i = 0; i < PLAYER_INV; i++)
			if (p->inventory[i].id == r->req[k].item && p->inventory[i].stack > 0) return 1;
	return 0;
}

static void cui_build(InvUI *ui, const Player *p) {
	memset(c_can, 0, sizeof c_can);
	for (int i = 0; i < ui->craft.count; i++)
		if (ui->craft.list[i] < (int)sizeof c_can) c_can[ui->craft.list[i]] = 1;
	// rows: one per subcategory (or per recipe when it has none), craftable rows first
	int rowsub[CUI_MAX_ROWS], nrows = 0, n = 0;
	static short tmp[CUI_MAX_ROWS][48];
	static int tcount[CUI_MAX_ROWS];
	for (int r = 0; r < recipe_count; r++) {
		if (recipe_cat[r][0] != ui->cat) continue;
		if (!c_can[r] && !has_any_ingredient(p, &recipes[r])) continue;    // not "found" yet
		int sub = recipe_cat[r][1], k = -1;
		if (sub) for (int j = 0; j < nrows; j++) if (rowsub[j] == sub) { k = j; break; }
		if (k < 0) {
			if (nrows >= CUI_MAX_ROWS) continue;
			k = nrows++;
			rowsub[k] = sub ? sub : -1 - r;
			tcount[k] = 0;
		}
		if (tcount[k] < 48) tmp[k][tcount[k]++] = (short)r;
	}
	c_nrows = 0;
	for (int pass = 0; pass < 2; pass++)
		for (int k = 0; k < nrows; k++) {
			int can = 0;
			for (int j = 0; j < tcount[k]; j++) can |= c_can[tmp[k][j]];
			if (can != (pass == 0)) continue;
			CRow *row = &c_rows[c_nrows++];
			row->first = n;
			row->count = 0;
			row->canCraft = can;
			for (int j = 0; j < tcount[k] && n < MAX_AVAILABLE; j++) { c_list[n++] = tmp[k][j]; row->count++; }
		}
	if (ui->row >= c_nrows) ui->row = c_nrows ? c_nrows - 1 : 0;
	if (ui->row < 0) ui->row = 0;
	if (c_nrows && ui->col >= c_rows[ui->row].count) ui->col = 0;
	ui->rowTop = ui->row > 0 ? ui->row - 1 : 0;    // one recipe stays visible above the chosen one, like the console
}

static int cui_selected_recipe(const InvUI *ui) {
	if (!c_nrows || ui->row >= c_nrows) return -1;
	const CRow *r = &c_rows[ui->row];
	return r->count ? c_list[r->first + (ui->col % r->count)] : -1;
}

// ---- layout ----
static int cui_tabs(const InvUI *ui, int tabs[4]) {
	int n = 0;
	tabs[n++] = CUI_SEC_CRAFT;
	tabs[n++] = CUI_SEC_ITEMS;
	if (ui->chest >= 0 || ui->shop > 0) tabs[n++] = CUI_SEC_CHEST;
	tabs[n++] = CUI_SEC_EQUIP;
	return n;
}

// UI.IsInventorySectionAvailable: no crafting while something is on the cursor, and the
// equipment screen only for something you could wear
static int cui_section_ok(const InvUI *ui, int sec) {
	if (slot_empty(&ui->held)) return 1;
	if (sec == CUI_SEC_CRAFT) return 0;
	if (sec == CUI_SEC_EQUIP) {
		const ItemDef *d = item_def(ui->held.id);
		return d->headSlot >= 0 || d->bodySlot >= 0 || d->legSlot >= 0 || d->accessory;
	}
	return 1;
}

static float tabs_scale_of(const InvUI *ui, int i, int n);
static void tab_box(const InvUI *ui, int i, int n, float *x, float *y, float *s) {
	float tx = (CW - (n * 43 + 56)) / 2.0f;
	for (int k = 0; k < i; k++) tx += (tabs_scale_of(ui, k, n) * 52 + 4);
	*s = tabs_scale_of(ui, i, n);
	*x = tx;
	*y = 22 * (1 - *s);
}

static float tabs_scale_of(const InvUI *ui, int i, int n) {
	int tabs[4];
	cui_tabs(ui, tabs);
	(void)n;
	return tabs[i] == ui->section ? 1.0f : 0.75f;
}

// items section: grid, coins, ammo, trash (UI.DrawInventory)
static void items_slot(int area, int index, float *x, float *y) {
	if (area == A_INV) { *x = (index % 10) * 52.15f; *y = CLIENT + (index / 10) * 52.15f; }
	else if (area == A_COIN) { *x = (6 + index) * 52.15f; *y = CLIENT + 260; }
	else if (area == A_AMMO) { *x = (6 + index) * 52.15f; *y = CLIENT + 208; }
	else { *x = 469; *y = CLIENT + 312; }      // trash
}

// equipment section (UI.DrawEquip): armor column, accessories, social armor
static void equip_slot(int k, float *x, float *y) {
	if (k < 3) { *x = 112; *y = CLIENT + 56 + k * 56; }
	else if (k < 8) { *x = 112 + 112 + ((k - 3) / 3) * 56; *y = CLIENT + 56 + ((k - 3) % 3) * 56; }
	else { *x = 112 + 280; *y = CLIENT + 56 + (k - 8) * 56; }
}

// chest / shop section (UI.DrawStorage / DrawShop): 5 x 4 grid
static void chest_slot(int i, float *x, float *y) { *x = 112 + (i % 5) * 56; *y = CLIENT + 56 + (i / 5) * 56; }

#define ROWS_SHOWN 5
// first recipe shown in the open row: 8 fit, so a long row slides to keep the chosen one in view
static int row_scroll(const InvUI *ui, const CRow *row) {
	int col = row->count ? ui->col % row->count : 0;
	return row->count <= 8 || col < 8 ? 0 : col - 7;
}
static float craft_x0(void) { return 20; }
static float craft_y0(void) { return CLIENT + 60; }

static int in_box(const InvUI *ui, float x, float y, float bx, float by, float bw, float bh) {
	float X = px_(ui, bx), Y = py_(by);
	return x >= X && y >= Y && x < X + bw * CK && y < Y + bh * CK;
}

static int cui_hit_test(const InvUI *ui, float x, float y, Hit *h) {
	h->area = A_NONE;
	int tabs[4], n = cui_tabs(ui, tabs);
	for (int i = 0; i < n; i++) {
		float tx, ty, s;
		tab_box(ui, i, n, &tx, &ty, &s);
		if (in_box(ui, x, y, tx, ty, 52 * s, 52 * s)) { *h = (Hit){ A_TAB, tabs[i], px_(ui, tx), py_(ty), 52 * s * CK }; return 1; }
	}
	float sx, sy, box;
	switch (ui->section) {
	case CUI_SEC_ITEMS:
		box = 52 * ISC;
		for (int i = 0; i < 40; i++) {
			items_slot(A_INV, i, &sx, &sy);
			if (in_box(ui, x, y, sx, sy, box, box)) { *h = (Hit){ A_INV, i, px_(ui, sx), py_(sy), box * CK }; return 1; }
		}
		for (int k = 0; k < 4; k++) {
			items_slot(A_COIN, k, &sx, &sy);
			if (in_box(ui, x, y, sx, sy, box, box)) { *h = (Hit){ A_COIN, k, px_(ui, sx), py_(sy), box * CK }; return 1; }
			items_slot(A_AMMO, k, &sx, &sy);
			if (in_box(ui, x, y, sx, sy, box, box)) { *h = (Hit){ A_AMMO, k, px_(ui, sx), py_(sy), box * CK }; return 1; }
		}
		items_slot(A_TRASH, 0, &sx, &sy);
		if (in_box(ui, x, y, sx, sy, box, box)) { *h = (Hit){ A_TRASH, 0, px_(ui, sx), py_(sy), box * CK }; return 1; }
		break;
	case CUI_SEC_EQUIP:
		for (int k = 0; k < 11; k++) {
			equip_slot(k, &sx, &sy);
			if (in_box(ui, x, y, sx, sy, 52, 52)) { *h = (Hit){ A_ARMOR, k, px_(ui, sx), py_(sy), 52 * CK }; return 1; }
		}
		break;
	case CUI_SEC_CHEST:
		for (int i = 0; i < CHEST_ITEMS; i++) {
			chest_slot(i, &sx, &sy);
			if (in_box(ui, x, y, sx, sy, 52, 52)) {
				*h = (Hit){ ui->shop > 0 ? A_SHOP : A_CHEST, i, px_(ui, sx), py_(sy), 52 * CK };
				return 1;
			}
		}
		if (ui->shop <= 0) {
			if (in_box(ui, x, y, 0, CLIENT + 56, 104, 40)) { *h = (Hit){ A_LOOT, 0, 0, 0, 0 }; return 1; }
			if (in_box(ui, x, y, 0, CLIENT + 104, 104, 40)) { *h = (Hit){ A_DEPOSIT, 0, 0, 0, 0 }; return 1; }
		}
		break;
	case CUI_SEC_CRAFT: {
		for (int i = 0; i < 6; i++)
			if (in_box(ui, x, y, 3 + 146 * i, CLIENT + 8, 127, 32)) { *h = (Hit){ A_CAT, i, 0, 0, 0 }; return 1; }
		float x0 = craft_x0(), y0 = craft_y0();
		for (int k = 0; k < ROWS_SHOWN; k++) {
			int r = ui->rowTop + k;
			if (r >= c_nrows) break;
			float ry = y0 + k * 56;
			if (r != ui->row) {
				if (in_box(ui, x, y, x0, ry, 52, 52)) { *h = (Hit){ A_ROW, r, px_(ui, x0), py_(ry), 52 * CK }; return 1; }
				continue;
			}
			// the chosen row opens sideways (8 at a time, turning like the console's carousel)
			const CRow *row = &c_rows[r];
			int shown = row->count < 8 ? row->count : 8, scr = row_scroll(ui, row);
			for (int j = 0; j < shown; j++) {
				float cx2 = x0 + j * 56;
				if (in_box(ui, x, y, cx2, ry, 52, 52)) {
					*h = (Hit){ A_RECIPE, scr + j, px_(ui, cx2), py_(ry), 52 * CK };
					return 1;
				}
			}
			if (row->count > 8) {
				if (in_box(ui, x, y, x0 - 18, ry, 18, 52)) { *h = (Hit){ A_ROW_LEFT, 0, 0, 0, 0 }; return 1; }
				if (in_box(ui, x, y, x0 + 8 * 56 - 4, ry, 18, 52)) { *h = (Hit){ A_ROW_RIGHT, 0, 0, 0, 0 }; return 1; }
			}
		}
		if (ui->row > 0 && in_box(ui, x, y, x0, y0 - 18, 52, 16)) { *h = (Hit){ A_UP, 0, 0, 0, 0 }; return 1; }
		if (ui->row + 1 < c_nrows && in_box(ui, x, y, x0, y0 + ROWS_SHOWN * 56, 52, 16)) {
			*h = (Hit){ A_DOWN, 0, 0, 0, 0 };
			return 1;
		}
		break;
	}
	}
	return 0;
}

static int cui_over(const InvUI *ui, float x, float y) {
	return x >= cox(ui) && y >= coy() && x < cox(ui) + CW * CK && y < coy() + CH * CK;
}

// returns 1 = did something, 2 = crafted
static int cui_click(InvUI *ui, World *w, Player *p, const Hit *h) {
	switch (h->area) {
	case A_TAB: if (cui_section_ok(ui, h->index)) ui_go_section(ui, h->index); return 1;
	case A_CAT:
		if (ui->cat != h->index) { ui->cat = h->index; ui->row = ui->col = ui->rowTop = 0; cui_build(ui, p); }
		return 1;
	case A_ROW: ui->row = h->index; ui->col = 0; cui_build(ui, p); return 1;
	case A_UP: if (ui->row > 0) { ui->row--; ui->col = 0; cui_build(ui, p); } return 1;
	case A_DOWN: if (ui->row + 1 < c_nrows) { ui->row++; ui->col = 0; cui_build(ui, p); } return 1;
	case A_ROW_LEFT: case A_ROW_RIGHT: {
		const CRow *row = &c_rows[ui->row];
		ui->col = (ui->col + (h->area == A_ROW_LEFT ? row->count - 1 : 1)) % row->count;
		return 1;
	}
	case A_RECIPE: {
		const CRow *row = &c_rows[ui->row];
		int idx = h->index % row->count;
		if (ui->col % row->count != idx) { ui->col = idx; sound_play(SND_MENU_TICK, -1, -1, 1); return 3; }
		int r = c_list[row->first + idx];               // clicking the chosen recipe makes it
		// the console puts what you make straight into the inventory (Player.GetItem); what doesn't fit drops
		// (UI.UpdateCraftButtonInput: made onto the cursor, then Player.GetItem; what doesn't fit stays
		// on the cursor and, since you can't craft while holding something, the items screen opens)
		if (!slot_empty(&ui->held)) return 0;
		Slot made = { 0 };
		if (craft_make(&ui->craft, w, p, r, &made)) {
			made = player_get_item(p, made);
			if (!slot_empty(&made)) {
				ui->held = made;
				ui_go_section(ui, CUI_SEC_ITEMS);
			}
			sound_play(SND_GRAB, -1, -1, 1);
			craft_find(&ui->craft, w, p); cui_build(ui, p); return 2;
		}
		return 0;
	}
	}
	return 0;
}

// ---- drawing ----
// UI.DrawRect: a 52 x 52 back stretched with 8-pixel corners
static void cui_rect(int tex, float x, float y, float w, float h, int alpha) {
	u32 c = 0xFFFFFF00 | (u32)alpha;
	float e = 8 * CK;
	gx_draw_texture_part(TEX_UI, tex, 8, 8, 36, 36, x, y, w, h, c);                       // middle
	gx_draw_texture_part(TEX_UI, tex, 9, 0, 34, 8, x, y - e, w, e, c);                    // top
	gx_draw_texture_part(TEX_UI, tex, 9, 44, 34, 8, x, y + h, w, e, c);                   // bottom
	gx_draw_texture_part(TEX_UI, tex, 0, 9, 8, 34, x - e, y, e, h, c);                    // left
	gx_draw_texture_part(TEX_UI, tex, 44, 9, 8, 34, x + w, y, e, h, c);                   // right
	gx_draw_texture_part(TEX_UI, tex, 0, 0, 8, 8, x - e, y - e, e, e, c);                 // corners
	gx_draw_texture_part(TEX_UI, tex, 44, 0, 8, 8, x + w, y - e, e, e, c);
	gx_draw_texture_part(TEX_UI, tex, 0, 44, 8, 8, x - e, y + h, e, e, c);
	gx_draw_texture_part(TEX_UI, tex, 44, 44, 8, 8, x + w, y + h, e, e, c);
}

// a slot back and its item (UI.DrawInventoryItem): picture fitted, stack count
int ui_pad;
static int g_count_color;                          // stack count colour for the next cui_slot (0 = white)
static int g_focus_on;                             // D-pad focus: that slot gets the yellow back
static float g_focus_x, g_focus_y;
static void cui_slot(const InvUI *ui, int back, float bx, float by, float scale, const Slot *s, u32 tint, u32 itint) {
	float X = px_(ui, bx), Y = py_(by), box = 52 * scale * CK;
	if (g_focus_on && fabsf(X - g_focus_x) < 1 && fabsf(Y - g_focus_y) < 1) { back = CUI_INVENTORY_BACK10; tint = 0xFFFFFFFF; }
	gx_draw_texture(TEX_UI, back, X, Y, scale * CK, tint);
	if (!s || slot_empty(s)) return;
	float ib = box * 0.66f;
	gx_draw_item_icon(s->id, X + (box - ib) / 2, Y + (box - ib) / 2, ib, itint);
	if (s->stack > 1) {
		char n[8];
		snprintf(n, sizeof n, "%d", s->stack);
		if (g_count_color) gx_overlay_text_color((int)(X + 3), (int)(Y + box - 14), n, (u32)g_count_color, 255);
		else gx_overlay_text((int)(X + 3), (int)(Y + box - 14), n, 255);  // bottom-left, as on the console
	}
}

static void text_c(float x, float y, const char *t, int bright) { gx_overlay_text((int)(x - gx_text_width(t) / 2), (int)y, t, bright); }
static void text_r(float x, float y, const char *t, int bright) { gx_overlay_text((int)(x - gx_text_width(t)), (int)y, t, bright); }

static const u32 rare_color[] = { 0xFFFFFFFF, 0x9696FFFF, 0x96FF96FF, 0xFFC896FF, 0xFF9696FF, 0xFF96FFFF, 0xD2A0FFFF };

// a hollow square bullet and the text, wrapped by the console font's width
static void tip_line(float x, float *y, float ylim, int wmax, const char *t) {
	int first = 1;
	while (*t && *y < ylim) {
		int len = (int)strlen(t), cut = len;
		char part[160];
		for (;;) {
			snprintf(part, sizeof part, "%.*s", cut, t);
			if (gx_text_width(part) <= wmax - 12 || cut <= 1) break;
			int c = cut - 1;
			while (c > 0 && t[c] != ' ') c--;
			cut = c > 0 ? c : cut - 1;
		}
		if (first) {                                      // the bullet
			float bx = x + 1, by = *y + 5;
			gx_overlay_rect_rgba((int)bx, (int)by, 6, 1, 0xFFFFFFFF); gx_overlay_rect_rgba((int)bx, (int)by + 5, 6, 1, 0xFFFFFFFF);
			gx_overlay_rect_rgba((int)bx, (int)by, 1, 6, 0xFFFFFFFF); gx_overlay_rect_rgba((int)bx + 5, (int)by, 1, 6, 0xFFFFFFFF);
		}
		gx_overlay_text((int)x + 12, (int)*y, part, 255);
		*y += 15;
		t += cut;
		while (*t == ' ') t++;
		first = 0;
	}
}

// UI.DrawToolTip: the item's name and what it does, in a box on the right, laid out like the
// console: "Torch (3)", "(16 in your inventory)" when crafting, then a bullet per line
static const Player *g_tip_player;
static void cui_tooltip(const InvUI *ui, const Slot *s, const char *extra) {
	float bx = CW - TIPW - 8, by = CLIENT + 8, bh = 344;
	if (ui->section == CUI_SEC_CRAFT) { by = CLIENT + 68; bh = 286; }    // under the category tabs
	cui_rect(CUI_INVENTORY_BACK, px_(ui, bx), py_(by), TIPW * CK, bh * CK, 235);   // the console's solid blue info box
	if (!s || slot_empty(s)) return;
	const ItemDef *d = item_def(s->id);
	float x = px_(ui, bx) + 6, y = py_(by) + 6, ylim = py_(by + bh) - 14;
	int wmax = (int)(TIPW * CK - 14);
	char line[128];
	int rare = d->rare < 0 ? 0 : d->rare > 6 ? 6 : d->rare;
	if (s->stack > 1) snprintf(line, sizeof line, "%s (%d)", d->name, s->stack);
	else snprintf(line, sizeof line, "%s", d->name);
	gx_overlay_text_color((int)x, (int)y, line, rare_color[rare], 255);
	y += 17;
	if (ui->section == CUI_SEC_CRAFT && g_tip_player) {
		int have = 0;
		for (int i = 0; i < PLAYER_INV; i++) if (g_tip_player->inventory[i].id == s->id) have += g_tip_player->inventory[i].stack;
		snprintf(line, sizeof line, "(%d in your inventory)", have);
		gx_overlay_text((int)x, (int)y, line, 255);
		y += 17;
	}
	// one bullet line, wrapped to the box (the console's hollow square bullet)
	char buf[160];
#define TIP(...) do { snprintf(buf, sizeof buf, __VA_ARGS__); tip_line(x, &y, ylim, wmax, buf); } while (0)
	if (d->headSlot >= 0 || d->bodySlot >= 0 || d->legSlot >= 0 || d->accessory) TIP("Equipable");
	if (d->vanity) TIP("Vanity item");
	if (d->material) TIP("Material");
	int placed = d->createTile >= 0 || d->createWall >= 0;
	if (d->ammo > 0 && !placed) TIP("Ammo");          // sand is the Sandgun's ammo, but the console doesn't say so
	if (d->consumable && !placed) TIP("Consumable");
	if (placed) TIP("Can be placed");
	if (d->damage > 0) {
		TIP("%d %s damage", d->damage, d->melee ? "melee" : d->ranged ? "ranged" : d->magic ? "magic" : "");
		TIP("4%% critical strike chance");
		if (d->useAnimation > 0)
			TIP("%s speed", d->useAnimation <= 8 ? "Insanely fast" : d->useAnimation <= 20 ? "Very fast" :
			    d->useAnimation <= 25 ? "Fast" : d->useAnimation <= 30 ? "Average" : d->useAnimation <= 35 ? "Slow" :
			    d->useAnimation <= 45 ? "Very slow" : "Extremely slow");
		float kb = d->knockBack;
		TIP("%s knockback", kb == 0 ? "No" : kb <= 1.5f ? "Extremely weak" : kb <= 3 ? "Very weak" : kb <= 4 ? "Weak" :
		    kb <= 6 ? "Average" : kb <= 7 ? "Strong" : kb <= 9 ? "Very strong" : kb <= 11 ? "Extremely strong" : "Insane");
	}
	if (d->pick > 0) TIP("%d%% pickaxe power", d->pick);
	if (d->axe > 0) TIP("%d%% axe power", d->axe * 5);
	if (d->hammer > 0) TIP("%d%% hammer power", d->hammer);
	if (d->defense > 0) TIP("%d defense", d->defense);
	if (d->healLife > 0) TIP("Restores %d life", d->healLife);
	if (d->healMana > 0) TIP("Restores %d mana", d->healMana);
	if (d->mana > 0) TIP("Uses %d mana", d->mana);
	if (d->toolTip && *d->toolTip) TIP("%s", d->toolTip);
	if (d->toolTip2 && *d->toolTip2) TIP("%s", d->toolTip2);
	if (ui->section == CUI_SEC_CHEST && ui->shop > 0 && d->value > 0) {   // prices only matter in a shop
		char price[48];
		money_text(d->value / 5 * (s->stack > 0 ? s->stack : 1), price, sizeof price);
		TIP("Sell %s", price);
	}
	if (extra && *extra) TIP("%s", extra);
#undef TIP
}

// The button line under the panel (UI.DrawControlsInventory / DrawControlsCrafting), with the Wii U
// edition's button icons (Wii Remote + Nunchuk, or GameCube pad when that was used last). What A and
// 2 / X do depends on what's under the focus and what's on the cursor.
typedef UIHint Hint;

static float hint_icon(int id, float x, float y) {          // returns the width drawn
	int w, h;
	if (!gx_texture_size(TEX_UI, id, &w, &h)) return 0;
	float sc = 17.0f / 28;                                  // icons are ~28 px tall in the 1080p font
	gx_draw_texture(TEX_UI, id, x, y + (17 - h * sc) / 2, sc, 0xFFFFFFFF);
	return w * sc;
}

// A row of button hints: icons (or yellow letters without the icons), each followed by what it does
void ui_draw_hints(const UIHint *k, int n, float x, float y) {
	for (int i = 0; i < n; i++) {
		if (k[i].icon[0] && gx_texture_size(TEX_UI, k[i].icon[0], &(int){0}, &(int){0})) {
			for (int j = 0; j < 3 && k[i].icon[j]; j++) x += hint_icon(k[i].icon[j], x, y) + 1;
			x += 3;
		} else {
			gx_overlay_text_color((int)x, (int)y + 2, k[i].alt, 0xFFE650FF, 255);
			x += gx_text_width(k[i].alt) + 5;
		}
		gx_overlay_text((int)x, (int)y + 2, k[i].text, 255);
		x += gx_text_width(k[i].text) + 14;
	}
}

static void cui_hints(const InvUI *ui, const Player *p, const Hit *h, const Slot *tip) {
	Hint k[8];
	int n = 0;
#define H(i0, i1, i2, a, t) do { k[n].icon[0] = i0; k[n].icon[1] = i1; k[n].icon[2] = i2; k[n].alt = a; k[n].text = t; n++; } while (0)
	int two = BY_PAD(CUI_BTN_TWO, CUI_GC_X, CUI_BTN_X), a = a_icon();
	const char *two_s = BY_PAD("2", "X", "X");
	H(close_icon(), 0, 0, "B", "Close");
	if (ui_pad == PAD_GC) H(CUI_GC_Z, CUI_GC_L, CUI_GC_R, "Z+L R", "Switch Menu");
	else if (ui_pad == PAD_CLASSIC) H(CUI_BTN_ZL, CUI_BTN_ZR, 0, "ZL ZR", "Switch Menu");
	else H(CUI_BTN_MINUS, CUI_BTN_PLUS, 0, "- +", "Switch Menu");
	int held = !slot_empty(&ui->held);
	const Slot *under = tip && !slot_empty(tip) ? tip : NULL;
	if (ui->section == CUI_SEC_CRAFT) {
		if (ui_pad != PAD_WII) H(BY_PAD(0, CUI_GC_L, CUI_BTN_LWIDE), BY_PAD(0, CUI_GC_R, CUI_BTN_RWIDE), 0, "L R", "Switch Category");
		else H(CUI_BTN_Z, CUI_BTN_C, 0, "Z C", "Switch Category");
		int sel = cui_selected_recipe(ui);
		if (sel >= 0 && c_can[sel] && !held) H(a, 0, 0, "A", "Craft");
	} else if (ui->section == CUI_SEC_CHEST && ui->shop > 0) {
		if (under && h && h->area == A_SHOP) {
			if (!held) H(a, 0, 0, "A", item_max_stack(under->id) > 1 ? "Buy (hold for more)" : "Buy");
			else if (under->id == ui->held.id && ui->held.stack < item_max_stack(under->id)) H(a, 0, 0, "A", "Buy more");
		}
		else if (held && !under) H(a, 0, 0, "A", "Sell");
	} else if (h && (h->area == A_INV || h->area == A_COIN || h->area == A_AMMO || h->area == A_CHEST ||
	                 h->area == A_ARMOR || h->area == A_TRASH)) {
		if (!held && under) {
			H(a, 0, 0, "A", "Take");
			if (under->stack > 1) H(two, 0, 0, two_s, "Take One");
		} else if (held) {
			if (h->area == A_TRASH) H(a, 0, 0, "A", "Trash");
			else if (under && (under->id != ui->held.id || under->stack >= item_max_stack(under->id))) H(a, 0, 0, "A", "Swap");
			else H(a, 0, 0, "A", "Place");
		}
	} else if (h) H(a, 0, 0, "A", "Select");
	if (held) H(two, 0, 0, two_s, "Drop");
#undef H
	ui_draw_hints(k, n, cox(ui), coy() + CH * CK + 12);
	(void)p;
}

static void cui_draw(const InvUI *ui, const Player *p, const World *w, float cx, float cy) {
	const u32 back_c = 0xFFFFFFFF;
	int panel;
	switch (ui->section) {
	case CUI_SEC_CRAFT: panel = CUI_INVENTORY_BACK2; break;
	case CUI_SEC_EQUIP: panel = CUI_INVENTORY_BACK3; break;
	case CUI_SEC_CHEST: panel = ui->shop > 0 ? CUI_INVENTORY_BACK6 : CUI_INVENTORY_BACK5; break;
	default: panel = CUI_INVENTORY_BACK;
	}
	cui_rect(panel, cox(ui), coy(), CW * CK, CH * CK, 96);
	// section tabs
	int tabs[4], n = cui_tabs(ui, tabs);
	for (int i = 0; i < n; i++) {
		float tx, ty, s;
		tab_box(ui, i, n, &tx, &ty, &s);
		int on = tabs[i] == ui->section;
		gx_draw_texture(TEX_UI, on ? CUI_INVENTORY_BACK10 : CUI_INVENTORY_BACK, px_(ui, tx), py_(ty), s * CK,
		                on ? 0xFFFFFFC8 : 0xFFFFFF64);
		int icon = tabs[i] == CUI_SEC_CRAFT ? CUI_CRAFT : tabs[i] == CUI_SEC_ITEMS ? CUI_INVENTORY :
		           tabs[i] == CUI_SEC_EQUIP ? CUI_EQUIP : CUI_ITEM_48;
		int iw, ih;
		float box = 52 * s * CK;
		if (tabs[i] == CUI_SEC_CHEST && ui->shop > 0) {
			gx_draw_item_icon(73, px_(ui, tx) + box * 0.2f, py_(ty) + box * 0.2f, box * 0.6f, on ? 0xFFFFFFFF : 0xFFFFFFA0);
		} else if (gx_texture_size(TEX_UI, icon, &iw, &ih)) {
			float sc = s * CK;
			gx_draw_texture(TEX_UI, icon, px_(ui, tx) + (box - iw * sc) / 2, py_(ty) + (box - ih * sc) / 2, sc,
			                on ? 0xFFFFFFFF : 0xFFFFFFA0);
		}
	}
	static const char *titles[4] = { "Crafting", "Inventory", "Chest", "Equipment" };
	const char *title = ui->section == CUI_SEC_CHEST ? open_name(ui) : titles[ui->section];
	text_c(px_(ui, 432), py_(44) + 4, title, 255);

	g_tip_player = p;
	Hit hov;
	int has_hov = cui_hit_test(ui, cx, cy, &hov);
	g_focus_on = ui->navOn && has_hov && hov.size > 0;
	g_focus_x = hov.x; g_focus_y = hov.y;
	const Slot *tip = NULL;
	char extra[64];
	extra[0] = 0;
	float sx, sy;
	switch (ui->section) {
	case CUI_SEC_ITEMS:
		for (int i = 0; i < 40; i++) {
			items_slot(A_INV, i, &sx, &sy);
			int back = i < 10 ? CUI_INVENTORY_BACK9 : CUI_INVENTORY_BACK;
			cui_slot(ui, back, sx, sy, ISC, &p->inventory[i], i == p->selectedItem ? 0xFFFFFFFF : 0xFFFFFFD2, 0xFFFFFFFF);
		}
		for (int k = 0; k < 4; k++) {
			items_slot(A_COIN, k, &sx, &sy);
			cui_slot(ui, CUI_INVENTORY_BACK, sx, sy, ISC, &p->inventory[40 + k], 0xFFFFFFD2, 0xFFFFFFFF);
			items_slot(A_AMMO, k, &sx, &sy);
			cui_slot(ui, CUI_INVENTORY_BACK, sx, sy, ISC, &p->ammo[k], 0xFFFFFFD2, 0xFFFFFFFF);
		}
		text_r(px_(ui, 312) - 6, py_(CLIENT + 286) - 8, "Coins", 230);
		text_r(px_(ui, 312) - 6, py_(CLIENT + 234) - 8, "Ammo", 230);
		items_slot(A_TRASH, 0, &sx, &sy);
		cui_slot(ui, CUI_INVENTORY_BACK7, sx, sy, ISC, &ui->trash, 0xFFFFFFD2, 0xFFFFFFFF);
		if (slot_empty(&ui->trash)) {
			float box = 52 * ISC * CK;
			gx_draw_texture(TEX_UI, CUI_TRASH, px_(ui, sx) + box * 0.2f, py_(sy) + box * 0.2f, ISC * CK * 0.8f, 0xFFFFFF64);
		}
		text_r(px_(ui, 469) - 6, py_(CLIENT + 338) - 8, "Trash", 230);
		break;
	case CUI_SEC_EQUIP: {
		static const char *names[3] = { "Armor", "Accessories", "Social" };
		for (int k = 0; k < 11; k++) {
			equip_slot(k, &sx, &sy);
			cui_slot(ui, CUI_INVENTORY_BACK3, sx, sy, 1.0f, &p->armor[k], 0xFFFFFFD2, 0xFFFFFFFF);
		}
		text_c(px_(ui, 112 + 26), py_(CLIENT + 56 - 22), names[0], 230);
		text_c(px_(ui, 224 + 54), py_(CLIENT + 56 - 22), names[1], 230);
		text_c(px_(ui, 392 + 26), py_(CLIENT + 56 - 22), names[2], 230);
		char def[24];
		snprintf(def, sizeof def, "%d Defense", p->statDefense);
		gx_overlay_text_color((int)px_(ui, 112), (int)py_(CLIENT + 232), def, 0x64FFC8FF, 255);
		break;
	}
	case CUI_SEC_CHEST:
		for (int i = 0; i < CHEST_ITEMS; i++) {
			chest_slot(i, &sx, &sy);
			const Slot *s = ui->shop > 0 ? &ui->shopItems[i] : (ui->chest >= 0 ? &open_items(ui, w, p)[i] : NULL);
			cui_slot(ui, ui->shop > 0 ? CUI_INVENTORY_BACK6 : CUI_INVENTORY_BACK5, sx, sy, 1.0f, s, 0xFFFFFFD2, 0xFFFFFFFF);
		}
		if (ui->shop <= 0) {
			cui_rect(CUI_INVENTORY_BACK5, px_(ui, 8), py_(CLIENT + 60), 92 * CK, 30 * CK, 160);
			cui_rect(CUI_INVENTORY_BACK5, px_(ui, 8), py_(CLIENT + 108), 92 * CK, 30 * CK, 160);
			text_c(px_(ui, 54), py_(CLIENT + 66), "Loot all", 255);
			text_c(px_(ui, 54), py_(CLIENT + 114), "Deposit", 255);
		} else {
			gx_overlay_text((int)px_(ui, 8), (int)py_(CLIENT + 60), "To sell,", 200);
			gx_overlay_text((int)px_(ui, 8), (int)py_(CLIENT + 76), "use an", 200);
			gx_overlay_text((int)px_(ui, 8), (int)py_(CLIENT + 92), "empty box", 200);
		}
		break;
	case CUI_SEC_CRAFT: {
		static const char *catname[6] = { "Structures", "Tools", "Weapons", "Armor", "Potions", "Misc" };
		cui_rect(CUI_INVENTORY_BACK2, px_(ui, 0), py_(CLIENT + 48), CW * CK, 318 * CK, 192);
		for (int i = 0; i < 6; i++) {
			float tx = px_(ui, 3 + 146 * i), ty = py_(CLIENT + 8);
			int on = i == ui->cat;
			cui_rect(CUI_INVENTORY_BACK2, tx, ty, 127 * CK, (on ? 40 : 32) * CK, on ? 192 : 110);
			int iw, ih;
			if (gx_texture_size(TEX_UI, CUI_CRAFTCATEGORY_1 + i, &iw, &ih)) {
				float sc = CK * 0.8f;
				gx_draw_texture(TEX_UI, CUI_CRAFTCATEGORY_1 + i, tx + (127 * CK - iw * sc) / 2, ty + (32 * CK - ih * sc) / 2, sc,
				                on ? 0xFFFFFFFF : 0xFFFFFF90);
			}
			if (has_hov && hov.area == A_CAT && hov.index == i) snprintf(extra, sizeof extra, "%s", catname[i]);
		}
		float x0 = craft_x0(), y0 = craft_y0();
		if (!c_nrows) gx_overlay_text((int)px_(ui, x0), (int)py_(y0) + 8, "Nothing you can make here yet", 200);
		for (int k = 0; k < ROWS_SHOWN; k++) {
			int r = ui->rowTop + k;
			if (r >= c_nrows) break;
			const CRow *row = &c_rows[r];
			float ry = y0 + k * 56;
			if (r != ui->row) {
				int first = c_list[row->first];
				Slot s0 = { (int16_t)recipes[first].createItem, (int16_t)recipes[first].createStack };
				cui_slot(ui, CUI_INVENTORY_BACK4, x0, ry, 1.0f, &s0, row->canCraft ? 0xFFFFFFC0 : 0xFFFFFF60,
				         c_can[first] ? 0xFFFFFFFF : 0x40404080);
				continue;
			}
			int shown = row->count < 8 ? row->count : 8, scr = row_scroll(ui, row);
			for (int j = 0; j < shown; j++) {
				int idx = scr + j, on = idx == ui->col % row->count;   // the chosen one stays where it is
				int rr = c_list[row->first + idx];
				Slot s = { (int16_t)recipes[rr].createItem, (int16_t)recipes[rr].createStack };
				cui_slot(ui, on ? CUI_INVENTORY_BACK10 : CUI_INVENTORY_BACK4, x0 + j * 56, ry, 1.0f, &s,
				         on ? 0xFFFFFFFF : (c_can[rr] ? 0xFFFFFFC0 : 0xFFFFFF60), c_can[rr] ? 0xFFFFFFFF : 0x40404080);
			}
			if (row->count > 8) {
				gx_draw_texture_part(TEX_UI, CUI_ARROWR, 7, 0, -7, 13, px_(ui, x0 - 14), py_(ry + 18), 7 * CK * 1.4f, 13 * CK * 1.4f, 0xFFFFFFFF);
				gx_draw_texture(TEX_UI, CUI_ARROWR, px_(ui, x0 + 8 * 56 - 2), py_(ry + 18), CK * 1.4f, 0xFFFFFFFF);
			}
		}
		if (ui->rowTop > 0 || ui->row > 0) {               // the down arrow turned over
			int aw, ah;
			if (gx_texture_size(TEX_UI, CUI_ARROWD, &aw, &ah))
				gx_draw_texture_part(TEX_UI, CUI_ARROWD, 0, ah, aw, -ah, px_(ui, x0 + 20), py_(y0 - 14), aw * CK * 1.2f, ah * CK * 1.2f, 0xFFFFFFFF);
		}
		if (ui->row + 1 < c_nrows)
			gx_draw_texture(TEX_UI, CUI_ARROWD, px_(ui, x0 + 20), py_(y0 + ROWS_SHOWN * 56 + 2), CK * 1.2f, 0xFFFFFFFF);
		// ingredients of the chosen recipe (4 x 3 grid) and the "Required" label
		int sel = cui_selected_recipe(ui);
		float gx0 = x0 + 64, gy0 = y0 + (ui->row - ui->rowTop) * 56 + 64;   // under the chosen row
		if (sel >= 0) {
			const Recipe *rc = &recipes[sel];
			float bw = 4 * 50 + 4, bh = 3 * 50 + 24;
			cui_rect(CUI_INVENTORY_BACK2, px_(ui, gx0), py_(gy0), bw * CK, bh * CK, 96);
			for (int k = 0; k < 12; k++) {
				float ix = gx0 + 2 + (k % 4) * 50, iy = gy0 + 2 + (k / 4) * 50;
				Slot s = { 0, 0 };
				if (k < rc->nreq) { s.id = (int16_t)rc->req[k].item; s.stack = (int16_t)rc->req[k].stack; }
				int have = 0;                                  // not enough of it: the count goes red
				for (int i = 0; i < PLAYER_INV && s.id; i++) if (p->inventory[i].id == s.id) have += p->inventory[i].stack;
				g_count_color = (s.id && have < s.stack) ? (int)0xFF3C3CFF : 0;
				cui_slot(ui, CUI_INVENTORY_BACK4, ix, iy, 0.9f, &s, 0xFFFFFF80, 0xFFFFFFFF);
				g_count_color = 0;
			}
			text_c(px_(ui, gx0 + bw / 2), py_(gy0 + 3 * 50 + 4), "Ingredients", 230);
			// the crafting station it needs (white when near, red when not)
			if ((rc->ntiles > 0 && rc->tiles[0] >= 0) || rc->needWater) {
				int t = rc->ntiles > 0 ? rc->tiles[0] : -1, item = 0;
				const char *name = "Water";
				static const struct { int tile, item; const char *name; } st[] = {
					{ 18, 36, "Work Bench" }, { 16, 35, "Anvil" }, { 17, 33, "Furnace" }, { 13, 31, "Bottle" },
					{ 26, 0, "Demon Altar" }, { 77, 221, "Hellforge" }, { 86, 332, "Loom" }, { 94, 345, "Keg" },
					{ 96, 345, "Cooking Pot" }, { 101, 354, "Bookcase" }, { 106, 363, "Sawmill" },
					{ 14, 32, "Table" }, { 15, 34, "Chair" }, { 114, 0, "Tinkerer's Workshop" } };
				for (unsigned k = 0; k < sizeof st / sizeof *st; k++)
					if (st[k].tile == t) { item = st[k].item; name = st[k].name; }
				if (t == 96) item = 346;
				int near = t >= 0 ? (t < 128 && ui->craft.adjTile[t]) : ui->craft.adjWater;
				float sx2 = gx0 + bw + 24, sy2 = gy0 + 20;
				cui_rect(CUI_INVENTORY_BACK3, px_(ui, sx2), py_(sy2), 68 * CK, 68 * CK, 192);
				if (item) gx_draw_item_icon(item, px_(ui, sx2) + 4, py_(sy2) + 4, 60 * CK, 0xFFFFFFFF);
				gx_overlay_text_color((int)(px_(ui, sx2 + 34) - gx_text_width(name) / 2), (int)py_(sy2 + 80), name,
				                      near ? 0xFFFFFFFF : 0xFF4040FF, 255);
			}
		}
		static Slot tsel;
		if (sel >= 0) {
			tsel.id = (int16_t)recipes[sel].createItem;
			tsel.stack = (int16_t)recipes[sel].createStack;
			tip = &tsel;
			(void)0;
		}
		break;
	}
	}
	// what the pointer is on goes in the tooltip box
	if (has_hov && ui->section != CUI_SEC_CRAFT) {
		static Slot shown;
		if (hov.area == A_SHOP) {
			shown = ui->shopItems[hov.index];
			if (!slot_empty(&shown)) {
				char price[40];
				money_text(item_def(shown.id)->value, price, sizeof price);
				snprintf(extra, sizeof extra, "Buy for %s", price);
			}
			tip = &shown;
		} else {
			Slot *s = slot_at((InvUI *)ui, (World *)w, (Player *)p, &hov);
			if (s && !slot_empty(s)) tip = s;
			else if (s && slot_label(hov.area, hov.index)) snprintf(extra, sizeof extra, "%s", slot_label(hov.area, hov.index));
		}
		if (hov.area == A_TAB) snprintf(extra, sizeof extra, "%s", titles[hov.index]);
	}
	if (has_hov && ui->section == CUI_SEC_CRAFT && hov.area == A_RECIPE) {
		static Slot hs;
		int rr = c_list[c_rows[ui->row].first + hov.index];
		hs.id = (int16_t)recipes[rr].createItem;
		hs.stack = (int16_t)recipes[rr].createStack;
		tip = &hs;
	}
	cui_tooltip(ui, tip, extra);
	if (!tip && extra[0]) gx_overlay_text((int)px_(ui, CW - TIPW), (int)py_(CLIENT + 16), extra, 230);
	// pointer highlight (UI.DrawInventoryCursor) and the held item
	if (has_hov && hov.size > 0 && !ui->navOn)
		gx_draw_texture(TEX_UI, CUI_INVENTORY_BACK10, hov.x, hov.y, hov.size / 52, 0xFFFFFF60);
	g_focus_on = 0;
	if (!slot_empty(&ui->held)) {
		gx_draw_item_icon(ui->held.id, cx + 8, cy + 8, 28, 0xFFFFFFFF);
		if (ui->held.stack > 1) {
			char nn[8];
			snprintf(nn, sizeof nn, "%d", ui->held.stack);
			gx_overlay_text((int)cx + 10, (int)cy + 24, nn, 255);
		}
	}
	cui_hints(ui, p, has_hov ? &hov : NULL, tip);
	(void)back_c;
}


// ---- moving through the console screens with the D-pad / stick (no pointer) ----
// The focus is a point on the screen; moving it jumps to the nearest thing in that direction
// that can be clicked (slots, tabs, recipes, buttons), found by asking hit_test.
typedef struct { int area, index; float x, y; } NavTarget;

static int nav_targets(const InvUI *ui, NavTarget *t, int max) {
	int n = 0;
	float x0 = cox(ui), y0 = coy(), x1 = x0 + CW * CK, y1 = y0 + CH * CK;
	static float sx[256], sy[256], cnt[256];
	for (float y = y0; y < y1; y += 5)
		for (float x = x0; x < x1; x += 5) {
			Hit h;
			if (!cui_hit_test(ui, x, y, &h)) continue;
			if (h.area == A_CAT || h.area == A_TAB) continue;   // those change with the buttons, like the console
			int k;
			for (k = 0; k < n; k++) if (t[k].area == h.area && t[k].index == h.index) break;
			if (k == n) {
				if (n >= max) continue;
				t[n].area = h.area; t[n].index = h.index;
				sx[n] = sy[n] = cnt[n] = 0;
				n++;
			}
			sx[k] += x; sy[k] += y; cnt[k]++;
		}
	for (int k = 0; k < n; k++) { t[k].x = sx[k] / cnt[k]; t[k].y = sy[k] / cnt[k]; }
	return n;
}

// Put the focus on something sensible in the current section
void ui_nav_reset(InvUI *ui) {
	NavTarget t[256];
	int n = nav_targets(ui, t, 256), best = -1;
	int want = ui->section == CUI_SEC_CRAFT ? A_RECIPE : ui->section == CUI_SEC_EQUIP ? A_ARMOR :
	           ui->section == CUI_SEC_CHEST ? (ui->shop > 0 ? A_SHOP : A_CHEST) : A_INV;
	for (int k = 0; k < n; k++) if (t[k].area == want) { best = k; break; }
	if (best < 0) for (int k = 0; k < n; k++) if (t[k].area != A_TAB) { best = k; break; }
	if (best < 0 && n) best = 0;
	if (best >= 0) { ui->navX = t[best].x; ui->navY = t[best].y; }
	ui->navOn = 1;
}

// the focus on the chosen recipe (the first of its open row)
static void nav_to_chosen(InvUI *ui) {
	int j = 0;
	if (c_nrows) { const CRow *row = &c_rows[ui->row]; j = ui->col % (row->count ? row->count : 1) - row_scroll(ui, row); }
	ui->navX = px_(ui, craft_x0() + j * 56 + 26);
	ui->navY = py_(craft_y0() + (ui->row - ui->rowTop) * 56 + 26);
}

// Switch section, remembering where the focus was in each one
static void ui_go_section(InvUI *ui, int sec) {
	if (ui->section >= 0 && ui->section < 4) { ui->navMemX[ui->section] = ui->navX; ui->navMemY[ui->section] = ui->navY; }
	ui->section = sec;
	int on = ui->navOn;
	if (sec == CUI_SEC_CRAFT || ui->navMemX[sec] == 0) ui_nav_reset(ui);
	else { ui->navX = ui->navMemX[sec]; ui->navY = ui->navMemY[sec]; }
	ui->navOn = on;
}

// where a tab / category is after the layout changed
static void nav_find(InvUI *ui, int area, int index) {
	NavTarget t[256];
	int n = nav_targets(ui, t, 256);
	for (int k = 0; k < n; k++) if (t[k].area == area && t[k].index == index) { ui->navX = t[k].x; ui->navY = t[k].y; return; }
}

// dir: 0 up, 1 down, 2 left, 3 right
void ui_nav_move(InvUI *ui, Player *p, int dir) {
	NavTarget t[256];
	int n = nav_targets(ui, t, 256);
	if (!n) return;
	Hit cur;
	int have = cui_hit_test(ui, ui->navX, ui->navY, &cur);
	if (!ui->navOn || !have) { ui_nav_reset(ui); return; }
	// crafting: up/down in the recipe column picks the next recipe (the chosen one is always the top line)
	if (ui->section == CUI_SEC_CRAFT && (dir == 0 || dir == 1) &&
	    (cur.area == A_ROW || cur.area == A_UP || cur.area == A_DOWN || cur.area == A_RECIPE)) {
		int nr = ui->row + (dir == 1 ? 1 : -1);
		if (nr >= 0 && nr < c_nrows) {
			ui->row = nr; ui->col = 0; cui_build(ui, p);
			nav_to_chosen(ui);
			sound_play(SND_MENU_TICK, -1, -1, 1);
			return;
		}
		if (dir == 1) return;                          // the last recipe: stay
	}
	float dx = dir == 2 ? -1 : dir == 3 ? 1 : 0, dy = dir == 0 ? -1 : dir == 1 ? 1 : 0;
	int best = -1;
	float bs = 1e9f;
	for (int k = 0; k < n; k++) {
		if (t[k].area == cur.area && t[k].index == cur.index) continue;
		float vx = t[k].x - ui->navX, vy = t[k].y - ui->navY;
		float along = vx * dx + vy * dy, side = vx * dy - vy * dx;
		if (along < 6) continue;
		if (side < 0) side = -side;
		float score = along + side * 2.5f;
		if (score < bs) { bs = score; best = k; }
	}
	if (best < 0) return;
	ui->navX = t[best].x; ui->navY = t[best].y;
	sound_play(SND_MENU_TICK, -1, -1, 1);
	// landing on another recipe of the open row chooses it, and landing on a tab or category opens it,
	// like the console
	Hit h;
	if (!cui_hit_test(ui, ui->navX, ui->navY, &h)) return;
	if (h.area == A_RECIPE) ui->col = h.index % c_rows[ui->row].count;
	else if (h.area == A_CAT && ui->cat != h.index) { ui->cat = h.index; ui->row = ui->col = ui->rowTop = 0; cui_build(ui, p); }
	else if (h.area == A_TAB && h.index != ui->section && cui_section_ok(ui, h.index)) {
		float mx = ui->navX, my = ui->navY;
		ui_go_section(ui, h.index);
		if (ui->section == CUI_SEC_CRAFT) cui_build(ui, p);
		ui->navX = mx; ui->navY = my;
		nav_find(ui, A_TAB, h.index);                  // stay on the tab (it grows when chosen)
	}
}

// Previous / next crafting category (Nunchuk Z / C, the console's triggers)
void ui_nav_category(InvUI *ui, Player *p, int delta) {
	if (ui->section != CUI_SEC_CRAFT) return;
	ui->cat = (ui->cat + delta + 6) % 6;
	ui->row = ui->col = ui->rowTop = 0;
	cui_build(ui, p);
	sound_play(SND_MENU_TICK, -1, -1, 1);
	if (ui->navOn) nav_to_chosen(ui);
}

int ui_nav_on_recipe(const InvUI *ui) {
	if (ui->section != CUI_SEC_CRAFT || !ui->navOn) return 0;
	Hit h;
	return cui_hit_test(ui, ui->navX, ui->navY, &h) && h.area == A_RECIPE && h.index % c_rows[ui->row].count == ui->col % c_rows[ui->row].count;
}

// Next / previous section tab (+ and -)
void ui_nav_section(InvUI *ui, int delta) {
	int tabs[4], n = cui_tabs(ui, tabs), i = 0;
	for (int k = 0; k < n; k++) if (tabs[k] == ui->section) i = k;
	for (int tries = 0; tries < n; tries++) {          // skip what can't be used with the cursor item
		i = (i + delta + n) % n;
		if (cui_section_ok(ui, tabs[i])) break;
	}
	ui_go_section(ui, tabs[i]);
	sound_play(SND_MENU_TICK, -1, -1, 1);
}

// A on the focus: same as clicking there. Keeps the focus on the chosen recipe after crafting.
int ui_nav_press(InvUI *ui, World *w, Player *p, int take_one) {
	if (!ui->navOn) { ui_nav_reset(ui); return 0; }
	if (take_one && !slot_empty(&ui->held)) {          // 2 with something on the cursor drops it (the console's X)
		drops_throw(p, ui->held);
		slot_clear(&ui->held);
		sound_play(SND_GRAB, -1, -1, 1);
		return 1;
	}
	Hit h;
	int had = cui_hit_test(ui, ui->navX, ui->navY, &h);
	int sec = ui->section;
	int r = ui_click(ui, w, p, ui->navX, ui->navY, take_one);
	if (ui->section != sec) return r;                  // crafted with no room: now on the items screen
	if (had && (h.area == A_TAB || h.area == A_CAT)) { if (h.area == A_TAB) nav_find(ui, A_TAB, h.index); }
	else if (had && (h.area == A_RECIPE || h.area == A_ROW || h.area == A_UP || h.area == A_DOWN))
		nav_to_chosen(ui);                             // the chosen recipe moves to the first place in its row
	return r;
}
#ifdef PC_TEST
int ui_dbg_selected(const InvUI *ui) { return cui_selected_recipe(ui); }
#endif
