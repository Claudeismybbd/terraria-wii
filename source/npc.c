// TerraView - enemies and town NPCs (see npc.h), plus what npc_gen.c needs (npc_rt.h).
#include <stdio.h>
#include <stdarg.h>
#include <string.h>
#include <math.h>
#include "sound.h"
#include "light.h"
#include "npc.h"
#include "frame_rt.h"
#include "edit.h"
#include "combat.h"
int tf_PlaceAlch(int i, int j, int style);

World *npc_world;
int npc_world_changed;
int npc_talk = -1;
char npc_message[96];
int npc_message_time;

extern const short npc_tex_size[74][2];

// ---- npc_rt.h ----
V2 g_scr_v;
Rect g_scr_r;
VTile g_scr_tile;
float g_scr_f, g_scr_af[64];
double g_scr_d;
int g_scr_i, g_scr_ai[64];
unsigned char g_scr_ab[256];
const char *g_scr_ao[64];

GItem g_inv[48], g_shop[40], g_item_dummy;

void item_set_type(GItem *g, int type) {
	memset(g, 0, sizeof *g);
	if (type <= 0 || type >= ITEM_ALL) return;
	const ItemDef *d = item_def(type);
	g->id = type;
	g->type = d->type;
	g->stack = 1;
	g->name = d->name;
	g->pick = d->pick; g->axe = d->axe; g->hammer = d->hammer;
	g->ammo = d->ammo; g->useAmmo = d->useAmmo;
	g->createTile = d->createTile; g->createWall = d->createWall;
	g->damage = d->damage; g->value = d->value; g->maxStack = d->maxStack;
}

void item_set_name(GItem *g, const char *name) { item_set_type(g, item_find(name)); }

static char str_ring[8][256];
static int str_k;
const char *str_cat(int n, ...) {
	char *b = str_ring[str_k++ & 7];
	b[0] = 0;
	va_list ap;
	va_start(ap, n);
	for (int i = 0; i < n; i++) {
		const char *t = va_arg(ap, const char *);
		strncat(b, t ? t : "", 255 - strlen(b));
	}
	va_end(ap);
	return b;
}
const char *str_int(int v) { char *b = str_ring[str_k++ & 7]; snprintf(b, 256, "%d", v); return b; }
const char *str_float(double v) { char *b = str_ring[str_k++ & 7]; snprintf(b, 256, "%g", v); return b; }

double rand_double(void) { return rand_next(0, 1 << 24) / (double)(1 << 24); }

// Main.npcTexture[type] / Main.goreTexture[type - 10000] sizes
extern const short gore_tex_size[99][2];
int npc_tex_w(int type) {
	if (type >= 10000) return type - 10000 < 99 ? gore_tex_size[type - 10000][0] : 16;
	return type >= 0 && type < 74 ? npc_tex_size[type][0] : 16;
}
int npc_tex_h(int type) {
	if (type >= 10000) return type - 10000 < 99 ? gore_tex_size[type - 10000][1] : 16;
	return type >= 0 && type < 74 ? npc_tex_size[type][1] : 16;
}

struct NPC *npc_new_object(void) {
	static NPC tmp[4];
	static int k;
	NPC *n = &tmp[k++ & 3];
	memset(n, 0, sizeof *n);
	NPC_ctor(n);
	return n;
}

// Main.tile[x, y] as the converted code sees it. A small ring of copies, because one line of
// game code can look at several tiles at once. nt_store writes a changed copy back.
VTile *nt_get_slow(VTile *v, int x, int y);
// The game code reads the same tile many times in a row (tile.active, then tile.type...):
// the last one read is remembered until something changes the world.
extern int g_WorldGen_shadowOrbCount, g_WorldGen_shadowOrbSmashed, g_WorldGen_spawnMeteor;
static int orb_count_seen;
static VTile nt_last;
static int nt_last_ok;
void nt_cache_clear(void) { nt_last_ok = 0; }
VTile *nt_get(int x, int y) {
	static VTile ring[16];
	static int k;
	VTile *v = &ring[k++ & 15];
	if (nt_last_ok && nt_last.wx == x && nt_last.wy == y) { *v = nt_last; return v; }
	VTile *r = nt_get_slow(v, x, y);
	if (r->wx >= 0) { nt_last = *r; nt_last_ok = 1; }
	return r;
}
VTile *nt_get_slow(VTile *v, int x, int y) {
	memset(v, 0, sizeof *v);
	v->wx = v->wy = -1;
	const World *w = npc_world;
	if (!w || x < 0 || y < 0 || x >= w->width || y >= w->height) return v;
	v->wx = x; v->wy = y;
	Tile t = world_tile(w, x, y);
	int fl;
	v->liquid = world_liquid_full(w, x, y, t, &fl);
	v->checkingLiquid = (fl & LIQ_CHECKING) != 0;
	v->skipLiquid = (fl & LIQ_SKIP) != 0;
	int type = tile_type(t);
	if (type != TILE_NONE) {
		v->active = 1;
		v->type = type;
		int fx, fy;
		if (tileFrameImportant[type] && world_saved_frame(w, x, y, &fx, &fy)) { v->frameX = fx; v->frameY = fy; }
	}
	v->wall = tile_wall(t);
	v->lava = tile_lava(t) || (fl & LIQ_LAVA);
	return v;
}

int npc_liquid_changed;
static int liq_x0, liq_y0, liq_x1, liq_y1;     // the part of the world that is on screen

// The converted code changed a field of a tile copy: put it back in the world.
void nt_store(VTile *v) {
	World *w = npc_world;
	nt_last_ok = 0;
	if (!w || v->wx < 0) return;
	int x = v->wx, y = v->wy;
	Tile t = world_tile(w, x, y);
	int type = (v->active && v->type >= 0 && v->type < TILE_NONE) ? v->type : TILE_NONE;
	int wall = (v->wall > 0 && v->wall < 32) ? v->wall : 0;
	if (type != tile_type(t) || wall != tile_wall(t)) {
		world_set_tile(w, x, y, (Tile)((t & ~(0x7Fu | (0x1Fu << 8))) | (unsigned)type | ((unsigned)wall << 8)));
		npc_world_changed = 1;
	}
	// frames of furniture, plants and trees are kept (the world-update code sets them)
	if (type != TILE_NONE && tileFrameImportant[type]) {
		int fx, fy;
		if (!world_saved_frame(w, x, y, &fx, &fy) || fx != v->frameX || fy != v->frameY) {
			world_set_saved_frame(w, x, y, v->frameX < 0 ? 0 : v->frameX, v->frameY < 0 ? 0 : v->frameY);
			npc_world_changed = 1;
		}
	} else if (type != tile_type(t)) world_remove_saved_frame(w, x, y);
	int oldfl, old = world_liquid_full(w, x, y, t, &oldfl);
	int lava = v->lava ? 1 : 0;
	if (old != v->liquid || (v->liquid && lava != (tile_lava(t) ? 1 : 0))) {
		world_set_liquid(w, x, y, v->liquid, lava);
		if (x >= liq_x0 && x < liq_x1 && y >= liq_y0 && y < liq_y1) npc_liquid_changed = 1;
	}
	int fl = (v->checkingLiquid ? LIQ_CHECKING : 0) | (v->skipLiquid ? LIQ_SKIP : 0) | (v->lava && !v->liquid ? LIQ_LAVA : 0);
	if (fl != oldfl) world_set_liquid_flags(w, x, y, fl);
}

// WorldGen.SquareTileFrame after the liquid code changed a block (grass that water killed)
void rt_square_frame(int x, int y) {
	nt_last_ok = 0;
	World *w = npc_world;
	if (!w || x < 2 || y < 2 || x >= w->width - 2 || y >= w->height - 2) return;
	static FrameWindow fw;
	frame_edit_begin(&fw, w, x - 3, y - 3, 7, 7);
	tf_SquareTileFrame(x, y, 1);
	frame_edit_end(&fw, w);
	npc_world_changed = 1;
}

void npc_set_view(int x0, int y0, int x1, int y1) { liq_x0 = x0; liq_y0 = y0; liq_x1 = x1; liq_y1 = y1; }

struct Projectile *proj_new_object(void) {
	static Projectile tmp[4];
	static int k;
	Projectile *pr = &tmp[k++ & 3];
	memset(pr, 0, sizeof *pr);
	Projectile_ctor(pr);
	return pr;
}

int npc_mouse_x, npc_mouse_y;
// Main.mouseState: the pointer on the screen. The game adds screenPosition back to it.
int rt_mouse_x(void) { return npc_mouse_x - (int)n_Main_screenPosition.X; }
int rt_mouse_y(void) { return npc_mouse_y - (int)n_Main_screenPosition.Y; }

// WorldGen.PlaceTile / PlaceAlch / RangeFrame from the converted code, on the real world
int rt_wg_place_tile(int x, int y, int type, int mute, int forced, int plr, int style) {
	nt_last_ok = 0;
	World *w = npc_world;
	if (!w || x < 2 || y < 2 || x >= w->width - 2 || y >= w->height - 2) return 0;
	static FrameWindow fw;
	frame_edit_begin(&fw, w, x - 8, y - 8, 17, 17);
	int r = tf_PlaceTile(x, y, type, mute, forced, plr, style);
	if (frame_edit_end(&fw, w) > 0) npc_world_changed = 1;
	return r;
}
int rt_place_alch(int x, int y, int style) {
	nt_last_ok = 0;
	World *w = npc_world;
	if (!w || x < 2 || y < 2 || x >= w->width - 2 || y >= w->height - 2) return 0;
	static FrameWindow fw;
	frame_edit_begin(&fw, w, x - 3, y - 3, 7, 7);
	int r = tf_PlaceAlch(x, y, style);
	if (frame_edit_end(&fw, w) > 0) npc_world_changed = 1;
	return r;
}
void rt_range_frame(int x0, int y0, int x1, int y1) {
	nt_last_ok = 0;
	World *w = npc_world;
	if (!w) return;
	if (x0 < 1) x0 = 1;
	if (y0 < 1) y0 = 1;
	if (x1 > w->width - 2) x1 = w->width - 2;
	if (y1 > w->height - 2) y1 = w->height - 2;
	if (x1 < x0 || y1 < y0) return;
	static FrameWindow fw;
	frame_edit_begin(&fw, w, x0 - 1, y0 - 1, x1 - x0 + 3, y1 - y0 + 3);
	for (int x = x0 - 1; x < x1 + 2; x++)
		for (int y = y0 - 1; y < y1 + 2; y++) { tf_TileFrame(x, y, 0, 0); tf_WallFrame(x, y, 0); }
	if (frame_edit_end(&fw, w) > 0) npc_world_changed = 1;
}

int rt_proj_kill_wall(int x, int y) {
	nt_last_ok = 0;
	if (!npc_world) return 0;
	int r = edit_kill_wall(npc_world, x, y);
	if (r) npc_world_changed = 1;
	return r;
}

static Player *real_player;

// ---- the goblin army (Main.StartInvasion, UpdateInvasion, InvasionWarning) ----
static int invasion_warn;
static void invasion_warning(void) {
	if (!n_Main_invasionType) return;
	if (n_Main_invasionSize <= 0) rt_new_text("The goblin army has been defeated!");
	else if (n_Main_invasionX < n_Main_spawnTileX) rt_new_text("A goblin army is approaching from the west!");
	else if (n_Main_invasionX > n_Main_spawnTileX) rt_new_text("A goblin army is approaching from the east!");
	else rt_new_text("The goblin army has arrived!");
}
void rt_start_invasion(void) {
	if (n_Main_invasionType || n_Main_invasionDelay || !real_player) return;
	if (real_player->statLifeMax < 200) return;          // they only come for players with 200 life
	n_Main_invasionType = 1;
	n_Main_invasionSize = 150;                            // 100 + 50 for each such player
	invasion_warn = 0;
	n_Main_invasionX = rand_next(0, 2) == 0 ? 0 : g_Main_maxTilesX;
}
int npc_invaded(void) { return n_Main_invasionType != 0; }
void npc_goblins(void) {
	if (n_Main_invasionType) return;
	n_Main_invasionDelay = 0;
	rt_start_invasion();
}
static void invasion_update(void) {
	if (n_Main_invasionType <= 0) return;
	if (n_Main_invasionSize <= 0) { invasion_warning(); n_Main_invasionType = 0; n_Main_invasionDelay = 7; }
	if (n_Main_invasionX == n_Main_spawnTileX) return;
	float step = 0.2f;
	if (n_Main_invasionX > n_Main_spawnTileX) {
		n_Main_invasionX -= step;
		if (n_Main_invasionX <= n_Main_spawnTileX) { n_Main_invasionX = n_Main_spawnTileX; invasion_warning(); }
		else invasion_warn--;
	} else {
		n_Main_invasionX += step;
		if (n_Main_invasionX >= n_Main_spawnTileX) { n_Main_invasionX = n_Main_spawnTileX; invasion_warning(); }
		else invasion_warn--;
	}
	if (invasion_warn <= 0) { invasion_warn = 3600; invasion_warning(); }
}

// Tombstones: the sign under them (Projectile.AI style 17)
int rt_read_sign(int x, int y) { return npc_world ? world_read_sign(npc_world, x, y) : -1; }
void rt_text_sign(int i, const char *text) { if (npc_world && text) world_set_sign_text(npc_world, i, text); }

// Player.ItemCheck: buckets. An empty one scoops up a tile's liquid (topped up from the tiles
// around it), a full one pours a full tile.
int npc_bucket(int bucket, int x, int y) {
	const World *w = npc_world;
	if (!w || x < 2 || y < 2 || x >= w->width - 2 || y >= w->height - 2) return 0;
	nt_last_ok = 0;
	VTile *t = nt_get(x, y);
	if (bucket == 205) {
		int lava = t->lava, sum = 0, have = t->liquid;
		for (int i = x - 1; i <= x + 1; i++)
			for (int j = y - 1; j <= y + 1; j++) { VTile *n = nt_get(i, j); if (n->lava == lava) sum += n->liquid; }
		if (have <= 0 || sum <= 100) return 0;
		t = nt_get(x, y);
		t->liquid = 0; t->lava = 0;
		nt_store(t);
		Liquid_AddWater(x, y);
		for (int i = x - 1; i <= x + 1; i++)
			for (int j = y - 1; j <= y + 1; j++) {
				if (have >= 256) continue;
				VTile *n = nt_get(i, j);
				if (n->lava != lava || n->liquid <= 0) continue;
				int take = n->liquid;
				if (take + have > 255) take = 255 - have;
				have += take;
				n->liquid -= take;
				n->lava = n->liquid ? lava : 0;
				nt_store(n);
				Liquid_AddWater(i, j);
			}
		npc_liquid_changed = 1;
		return lava ? 207 : 206;
	}
	int lava = bucket == 207;
	if (t->liquid >= 200) return 0;
	if (t->active && tileSolid[t->type] && !tileSolidTop[t->type]) return 0;
	if (t->liquid && (t->lava != 0) != lava) return 0;
	t->liquid = 255; t->lava = lava;
	nt_store(t);
	Liquid_AddWater(x, y);
	npc_liquid_changed = 1;
	return 205;
}

int rt_player_hurt(struct GPlayer *pl, int damage, int hitDirection, int pvp, int quiet, const char *deathText, int crit) {
	(void)pvp; (void)quiet; (void)deathText; (void)crit;
	if (pl != &g_player[0] || !real_player) return 0;
	int d = player_hurt(real_player, damage, hitDirection);
	pl->statLife = real_player->statLife;
	pl->dead = real_player->dead;
	pl->immune = real_player->immune;
	return d;
}

void rt_player_add_buff(struct GPlayer *pl, int type, int time) {
	if (pl == &g_player[0] && real_player) player_add_buff(real_player, type, time);
}

int rt_npc_door(int open, int x, int y, int direction) {
	nt_last_ok = 0;
	if (!npc_world) return 0;
	int r = edit_door(npc_world, open, x, y, direction);
	if (r) npc_world_changed = 1;
	return r;
}

int rt_npc_kill_tile(int x, int y, int fail) {
	nt_last_ok = 0;
	if (!npc_world || fail) return 0;
	int r = edit_kill_tile(npc_world, x, y);
	if (r) npc_world_changed = 1;
	return r;
}

// CombatText.NewText from NPC.StrikeNPC: the damage number over the NPC that was hit
void rt_combat_text(Rect r, int color, const char *text, int crit) {
	combat_text_new((float)r.X, (float)r.Y, (float)r.Width, (float)r.Height, (unsigned int)color, text ? text : "", crit);
}

// Main.NewText from the converted code (which drops the colour argument): the colours the game uses
static int ends(const char *t, size_t n, const char *suf) { size_t k = strlen(suf); return n >= k && !strcmp(t + n - k, suf); }
void rt_new_text(const char *text) {
	if (!text) return;
	size_t n = strlen(text);
	if (ends(text, n, " has awoken!") || ends(text, n, " has been defeated!") || strstr(text, "goblin army")) chat_new_text(text, 175, 75, 255);
	else if (ends(text, n, " was slain...")) chat_new_text(text, 255, 25, 25);           // a town NPC
	else if (ends(text, n, " has arrived!")) chat_new_text(text, 50, 125, 255);           // moved in
	else chat_new_text(text, 50, 255, 130);              // the evil presence, the Blood Moon
}
void rt_add_light(int x, int y, double light) { light_add(x, y, (float)light); }
void rt_sound(int type, int x, int y, int style) { sound_play(type, x, y, style); }

// ---- dust (Dust.NewDust from the block code, which passes the position separately) ----
double rt_vx, rt_vy;
int rt_new_dust(double x, double y, int w, int h, int type, double sx, double sy, int alpha, const void *color,
                double scale) {
	(void)color;
	return Dust_NewDust(v2(x, y), w, h, type, sx, sy, alpha, 0, scale);
}

// Lighting.GetColor as a gray rgba (the renderer knows the light; PC tests see full light)
float (*rt_light_fn)(int x, int y);
int rt_light_color(int x, int y) {
	float l = rt_light_fn ? rt_light_fn(x, y) : 1.0f;
	int v = (int)(l * 255);
	if (v < 0) v = 0;
	if (v > 255) v = 255;
	return (int)rgba(v, v, v, 255);
}

void npc_set_screen(float x, float y, int w, int h) {
	n_Main_screenPosition = v2(x, y);
	n_Main_screenWidth = w;
	n_Main_screenHeight = h;
}

// Main.UpdateMusic: which music fits where the player is
int npc_music(float sx, float sy, float sw, float sh) {
	const GPlayer *pl = &g_player[0];
	const World *w = npc_world;
	if (!w) return MUSIC_TITLE;
	for (int i = 0; i < NPC_COUNT; i++) {             // a boss within 5000 pixels of the screen
		const NPC *n = &g_npc[i];
		if (!n->active) continue;
		if (!(n->boss || (n->type >= 13 && n->type <= 15) || (n->type >= 26 && n->type <= 29))) continue;
		float cx = n->position.X + n->width / 2, cy = n->position.Y + n->height / 2;
		if (cx + 5000 > sx && cx - 5000 < sx + sw && cy + 5000 > sy && cy - 5000 < sy + sh) return MUSIC_BOSS;
	}
	if (pl->position.Y > (w->height - 200) * 16) return MUSIC_EERIE;          // the underworld
	if (pl->zoneEvil) return MUSIC_CORRUPTION;
	if (pl->zoneMeteor || pl->zoneDungeon) return MUSIC_EERIE;
	if (pl->zoneJungle) return MUSIC_JUNGLE;
	if (pl->position.Y > w->worldSurface * 16.0 + sh) return MUSIC_UNDERGROUND;
	if (w->dayTime) return MUSIC_DAY;
	return w->bloodMoon ? MUSIC_EERIE : MUSIC_NIGHT;
}

// ---- connecting to the world and player ----
static void sync_player(const World *w, const Player *p) {
	GPlayer *g = &g_player[0];
	g->active = 1;
	g->dead = p->dead;
	g->position = v2(p->px, p->py);
	g->velocity = v2(p->vx, p->vy);
	g->width = p->width;
	g->height = p->height;
	g->direction = p->direction;
	g->statLife = p->statLife;
	g->statLifeMax = p->statLifeMax;
	g->wet = p->wet;
	g->whoAmi = 0;
	g->itemAnimation = p->itemAnimation;
	g->itemAnimationMax = p->itemAnimationMax;
	g->itemTime = p->itemTime;
	g->channel = p->channel;
	g->selectedItem = p->selectedItem;
	g->statMana = p->statMana;
	g->statManaMax = p->statManaMax2;
	g->immune = p->immune;
	g->meleeSpeed = p->meleeSpeed;
	g->meleeCrit = p->meleeCrit;
	g->rangedCrit = p->rangedCrit;
	g->magicCrit = p->magicCrit;
	g->enemySpawns = p->enemySpawns;                // Battle potion: more enemies
	g->killGuide = p->killGuide;
	g->head = slot_empty(&p->armor[0]) ? 0 : item_def(p->armor[0].id)->headSlot;
	g->hostile = 0;
	g->team = 0;
	g->name = p->name;
	g->statDefense = p->statDefense;
	g->talkNPC = npc_talk;
	// the inventory, as the Guide's help and the shops look at it
	for (int i = 0; i < PLAYER_INV; i++) {
		item_set_type(&g_inv[i], slot_empty(&p->inventory[i]) ? 0 : p->inventory[i].id);
		g_inv[i].stack = slot_empty(&p->inventory[i]) ? 0 : p->inventory[i].stack;
	}
	// biomes from the blocks around the player (Main.Draw counts them on screen)
	static int counter;
	if (counter-- <= 0) {
		counter = 30;
		int evil = 0, meteor = 0, jungle = 0, dungeon = 0;
		int cx = (int)(p->px / 16), cy = (int)(p->py / 16);
		for (int x = cx - 50; x <= cx + 50; x += 1)
			for (int y = cy - 34; y <= cy + 34; y += 1) {
				if (x < 0 || y < 0 || x >= w->width || y >= w->height) continue;
				int t = tile_type(world_tile(w, x, y));
				if (t == 23 || t == 24 || t == 25 || t == 32) evil++;
				else if (t == 37) meteor++;
				else if (t == 60 || t == 61 || t == 62 || t == 74) jungle++;
				else if (t == 41 || t == 43 || t == 44) dungeon++;
			}
		g->zoneEvil = evil >= 200;          // Main.evilTiles >= 200 ...
		g->zoneMeteor = meteor >= 50;
		g->zoneJungle = jungle >= 80;
		g->zoneDungeon = dungeon >= 250 && p->py / 16 > w->worldSurface;
	}
}

void npc_world_begin(World *w) {
	npc_world = w;
	memset(g_npc, 0, sizeof g_npc);
	memset(g_player, 0, sizeof g_player);
	memset(g_proj, 0, sizeof g_proj);
	for (int i = 0; i < MAX_PROJ; i++) { Projectile_ctor(&g_proj[i]); g_proj[i].whoAmI = i; }
	for (int i = 0; i < MAX_PLAYERS; i++) g_player[i].grappling[0] = -1;
	NPC_cctor();
	Liquid_cctor();
	for (int i = 0; i < MAX_DUST; i++) Dust_ctor(&g_dust[i]);
	for (int i = 0; i < MAX_GORE; i++) Gore_ctor(&g_gore[i]);
	memset(g_liquid, 0, sizeof g_liquid);
	memset(g_liqbuf, 0, sizeof g_liqbuf);
	n_Liquid_numLiquid = 0;
	n_LiquidBuffer_numLiquidBuffer = 0;
	{ int x, y; while (rt_take_water(&x, &y)) {} }
	for (int i = 0; i < MAX_NPCS; i++) { NPC_ctor(&g_npc[i]); g_npc[i].whoAmI = i; }
	g_Main_maxTilesX = w->width;
	g_Main_maxTilesY = w->height;
	n_Main_worldSurface = w->worldSurface;
	n_Main_rockLayer = w->rockLayer;
	n_Main_spawnTileX = w->spawnX;
	n_WorldGen_lastMaxTilesY = w->height;     // (set by WorldGen.loadWorld: the room checks need it)
	n_Main_dungeonX = w->dungeonX;
	n_Main_dungeonY = w->dungeonY;
	n_Main_moonPhase = w->moonPhase;
	n_Main_invasionType = n_Main_invasionSize = n_Main_invasionDelay = invasion_warn = 0;
	n_Main_invasionX = 0;
	npc_talk = -1;
	n_NPC_downedBoss1 = w->downedBoss[0];
	n_NPC_downedBoss2 = w->downedBoss[1];
	n_NPC_downedBoss3 = w->downedBoss[2];
	// shadow orbs broken so far, and whether a meteor is due (the block code and the NPC
	// code each have their own copy of these)
	n_WorldGen_shadowOrbSmashed = g_WorldGen_shadowOrbSmashed = w->shadowOrbSmashed;
	n_WorldGen_spawnMeteor = g_WorldGen_spawnMeteor = w->spawnMeteor;
	g_WorldGen_shadowOrbCount = orb_count_seen = w->shadowOrbCount;
	// town NPCs saved in the world (WorldGen.loadWorld)
	for (int i = 0; i < w->ntowns && i < NPC_COUNT; i++) {
		NPC *n = &g_npc[i];
		NPC_SetDefaults_o(n, w->towns[i].name);
		n->position = v2(w->towns[i].x, w->towns[i].y);
		n->homeless = w->towns[i].homeless;
		n->homeTileX = w->towns[i].homeX;
		n->homeTileY = w->towns[i].homeY;
	}
}

void npc_world_store(World *w) {
	w->shadowOrbSmashed = (uint8_t)(n_WorldGen_shadowOrbSmashed != 0);
	w->spawnMeteor = (uint8_t)(n_WorldGen_spawnMeteor != 0);
	w->shadowOrbCount = (uint8_t)g_WorldGen_shadowOrbCount;
	w->downedBoss[0] = (uint8_t)(n_NPC_downedBoss1 != 0);
	w->downedBoss[1] = (uint8_t)(n_NPC_downedBoss2 != 0);
	w->downedBoss[2] = (uint8_t)(n_NPC_downedBoss3 != 0);
	int k = 0;
	for (int i = 0; i < NPC_COUNT && k < MAX_TOWN; i++) {
		const NPC *n = &g_npc[i];
		if (!n->active || !n->townNPC) continue;
		TownSave *t = &w->towns[k++];
		snprintf(t->name, sizeof t->name, "%s", n->name ? n->name : "");
		t->x = n->position.X;
		t->y = n->position.Y;
		t->homeless = n->homeless;
		t->homeX = n->homeTileX;
		t->homeY = n->homeTileY;
	}
	w->ntowns = k;
}

void npc_grapple(PlayerControls *c) {
	const GPlayer *g = &g_player[0];
	c->grappling = 0;
	if (g->grapCount <= 0 || g->grappling[0] < 0) return;
	float x = 0, y = 0;
	int n = 0;
	for (int k = 0; k < g->grapCount && k < 20; k++) {
		int i = g->grappling[k];
		if (i < 0 || i >= MAX_PROJ) continue;
		x += g_proj[i].position.X + g_proj[i].width / 2;
		y += g_proj[i].position.Y + g_proj[i].height / 2;
		n++;
	}
	if (!n) return;
	c->grappling = 1;
	c->grapX = x / n;
	c->grapY = y / n;
}

void npc_release_hooks(void) {
	for (int i = 0; i < PROJ_COUNT; i++)
		if (g_proj[i].active && g_proj[i].owner == 0 && g_proj[i].aiStyle == 7) Projectile_Kill(&g_proj[i]);
	g_player[0].grapCount = 0;
	g_player[0].grappling[0] = -1;
}

// WorldGen.CheckOrb (in the block code) after a shadow orb broke: the warnings, and the
// Eater of Worlds when the third one goes
static void orb_check(void) {
	int now = g_WorldGen_shadowOrbCount;
	if (g_WorldGen_shadowOrbSmashed) n_WorldGen_shadowOrbSmashed = 1;
	if (g_WorldGen_spawnMeteor) n_WorldGen_spawnMeteor = 1;
	if (now == orb_count_seen) return;
	if (now == 1) rt_new_text("A horrible chill goes down your spine...");
	else if (now == 2) rt_new_text("Screams echo around you...");
	else if (now == 0 && orb_count_seen == 2 && !npc_boss_alive(13)) npc_spawn_boss(13);
	orb_count_seen = now;
}

void npc_update(World *w, Player *p) {
	nt_last_ok = 0;
	orb_check();
	npc_world = w;
	real_player = p;
	sync_player(w, p);
	// Main.UpdateTime: the clock, blood moons, the Eye of Cthulhu, town NPCs moving in
	n_Main_time = w->time;
	n_Main_dayTime = w->dayTime;
	n_Main_bloodMoon = w->bloodMoon;
	n_Main_moonPhase = w->moonPhase;
	invasion_update();
	Main_UpdateTime();
	g_WorldGen_spawnMeteor = n_WorldGen_spawnMeteor;   // (UpdateTime drops the meteor at night)
	w->time = n_Main_time;
	w->dayTime = n_Main_dayTime;
	w->bloodMoon = n_Main_bloodMoon;
	w->moonPhase = n_Main_moonPhase;
	// Main.Update: spawning uses last frame's counts, then every NPC
	NPC_SpawnNPC();
	g_player[0].activeNPCs = 0;
	g_player[0].townNPCs = 0;
	for (int i = 0; i < NPC_COUNT; i++) NPC_UpdateNPC(&g_npc[i], i);
	// projectiles after the NPCs (hooks report where they hold again)
	g_player[0].grappling[0] = -1;
	g_player[0].grapCount = 0;
	for (int i = 0; i < PROJ_COUNT; i++) if (g_proj[i].active) Projectile_Update(&g_proj[i], i);
	Dust_UpdateDust();
	for (int i = 0; i < 200; i++) if (g_gore[i].active) Gore_Update(&g_gore[i]);
	// what projectile code changed on the player (flails and hooks hold the swing)
	p->itemAnimation = g_player[0].itemAnimation;
	p->itemTime = g_player[0].itemTime;
	// WorldGen.UpdateWorld: liquid moves every other frame; grass spreads, trees and plants
	// grow, the corruption spreads, and town NPCs move into empty houses
	{
		int x, y;
		while (rt_take_water(&x, &y)) Liquid_AddWater(x, y);
	}
	WorldGen_UpdateWorld();
	if (npc_message_time > 0) npc_message_time--;
}

// ---- talking to town NPCs (Main.DrawChat) ----
int npc_town_at(const Player *p, float wx, float wy) {
	for (int i = 0; i < NPC_COUNT; i++) {
		const NPC *n = &g_npc[i];
		if (!n->active || !n->townNPC) continue;
		if (wx < n->position.X || wy < n->position.Y || wx > n->position.X + n->width || wy > n->position.Y + n->height) continue;
		if (!npc_in_talk_range(p, i)) continue;
		return i;
	}
	return -1;
}

int npc_in_talk_range(const Player *p, int i) {
	const NPC *n = &g_npc[i];
	if (i < 0 || i >= NPC_COUNT || !n->active) return 0;
	float px = p->px + p->width * 0.5f, py = p->py + p->height * 0.5f;
	float nx = n->position.X + n->width * 0.5f, ny = n->position.Y + n->height * 0.5f;
	return fabsf(px - nx) < 5 * 16 + n->width && fabsf(py - ny) < 4 * 16 + n->height;   // Player.tileRangeX / Y
}

static char chat_buf[512];
static void keep_chat(void) {
	snprintf(chat_buf, sizeof chat_buf, "%s", n_Main_npcChatText ? n_Main_npcChatText : "");
}

const char *npc_chat(int i) {
	npc_talk = i;
	g_player[0].talkNPC = i;
	n_Main_npcChatText = NPC_GetChat(&g_npc[i]);
	keep_chat();
	return chat_buf;
}

const char *npc_help(void) {
	Main_HelpText();
	keep_chat();
	return chat_buf;
}

void npc_curse(void) { NPC_SpawnSkeletron(); }

int npc_shop(int type, Slot out[CHEST_ITEMS]) {
	memset(g_shop, 0, sizeof g_shop);
	Chest_SetupShop(0, type);
	int n = 0;
	for (int i = 0; i < CHEST_ITEMS; i++) {
		out[i].id = (int16_t)(g_shop[i].id > 0 ? g_shop[i].id : 0);
		out[i].stack = (int16_t)(out[i].id ? 1 : 0);
		n += out[i].id != 0;
	}
	return n;
}

int npc_count_things(void) {                  // how much is moving (for Dev options)
	int n = 0;
	for (int i = 0; i < NPC_COUNT; i++) n += g_npc[i].active != 0;
	for (int i = 0; i < PROJ_COUNT; i++) n += g_proj[i].active != 0;
	for (int i = 0; i < MAX_DUST; i++) n += g_dust[i].active != 0;
	return n;
}

int npc_boss_alive(int type) {
	for (int i = 0; i < NPC_COUNT; i++)
		if (g_npc[i].active && (g_npc[i].type == type || (type == 13 && (g_npc[i].type == 14 || g_npc[i].type == 15)) ||
		                        (type == 35 && g_npc[i].type == 36))) return 1;
	return 0;
}

void npc_spawn_boss(int type) {
	if (type == 35) {
		// the Old Man's curse turns him into Skeletron; without him, Skeletron comes like the others
		// (only if he is close by: far away, Skeletron would leave before reaching the player)
		const GPlayer *pl = &g_player[0];
		for (int i = 0; i < NPC_COUNT; i++)
			if (g_npc[i].active && g_npc[i].type == 37 &&
			    fabsf(g_npc[i].position.X - pl->position.X) < 1500 && fabsf(g_npc[i].position.Y - pl->position.Y) < 1000) {
				NPC_SpawnSkeletron();
				return;
			}
		// NPC.SpawnOnPlayer would put him out past his 2000-pixel leash (he only ever came from
		// the Old Man), so he comes in from the sky about 40 blocks away instead
		int dir = rand_next(0, 2) ? 1 : -1;
		NPC_NewNPC((int)(pl->position.X + dir * 40 * 16), (int)(pl->position.Y - 25 * 16), 35, 0);
		rt_new_text("Skeletron has awoken!");
		return;
	}
	if (type == 50) {
		// King Slime only turns up by himself in the game. From off-screen he hops so slowly that he
		// gives up before arriving, so the boss test drops him in about 40 blocks away
		const GPlayer *pl = &g_player[0];
		int dir = rand_next(0, 2) ? 1 : -1;
		NPC_NewNPC((int)(pl->position.X + dir * 40 * 16), (int)(pl->position.Y - 25 * 16), 50, 0);
		return;
	}
	NPC_SpawnOnPlayer(0, type);
}
