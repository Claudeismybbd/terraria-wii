// TerraView - the player, following Terraria 1.0.6.1:
//   movement   Player.UpdatePlayer (run, friction, jump, gravity, water)
//   collision  Collision.TileCollision, Collision.WetCollision
//   animation  Player.PlayerFrame (standing, walking, in the air)
// Items, buffs, damage, grappling, rocket boots etc. come in later milestones.

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include "player.h"
#include "combat.h"
#include "npc.h"
#include "frame_rt.h"
#include "aes.h"
#include "sound.h"
#include "edit.h"

static const RGB8 DEF_HAIR = { 215, 90, 55 }, DEF_SKIN = { 255, 125, 90 }, DEF_EYE = { 105, 90, 75 },
	DEF_SHIRT = { 175, 165, 140 }, DEF_UNDER = { 160, 180, 215 }, DEF_PANTS = { 255, 230, 175 },
	DEF_SHOE = { 160, 105, 60 };

// Platforms and furniture tops you can stand on (Main.tileSolidTop in 1.0.6.1)
static const uint8_t solid_top_list[] = { 14, 16, 18, 19, 87, 88, 101 };

static int tile_solid_top(int type) {
	for (size_t i = 0; i < sizeof solid_top_list; i++) if (solid_top_list[i] == type) return 1;
	return 0;
}

void player_init(Player *p) {
	memset(p, 0, sizeof *p);
	strcpy(p->name, "Player");
	p->male = 1;
	p->statLife = p->statLifeMax = 100;
	p->hairColor = DEF_HAIR; p->skinColor = DEF_SKIN; p->eyeColor = DEF_EYE;
	p->shirtColor = DEF_SHIRT; p->underShirtColor = DEF_UNDER; p->pantsColor = DEF_PANTS;
	p->shoeColor = DEF_SHOE;
	p->width = 20;
	p->height = 42;
	p->direction = 1;
	p->releaseJump = 1;
	p->breath = p->breathMax = 200;
	p->rocketTime = 7;
	p->moveSpeed = p->meleeSpeed = p->meleeDamage = p->rangedDamage = p->magicDamage = p->manaCost = 1;
	p->meleeCrit = p->rangedCrit = p->magicCrit = 4;
	p->setBonus = "";
	// a new character's starting items (Player.SetupStartingItems... in 1.0: shortsword, pickaxe, axe)
	static const char *start[3] = { "Copper Shortsword", "Copper Pickaxe", "Copper Axe" };
	for (int i = 0; i < 3; i++) { p->inventory[i].id = (int16_t)item_find(start[i]); p->inventory[i].stack = 1; }
}

// ---- .plr loading and saving (Player.LoadPlayer / SavePlayer, release 22) ----
static void plr_key(uint8_t key[16]) {
	static const char *pass = "h3y_gUyZ";
	for (int i = 0; i < 8; i++) { key[i * 2] = (uint8_t)pass[i]; key[i * 2 + 1] = 0; }   // UTF-16LE
}

static int slot_count(int release, int which) {    // armor, inventory, ammo, bank, bank2
	switch (which) {
	case 0: return release >= 6 ? 11 : 8;
	case 1: return PLAYER_INV;
	case 2: return release >= 15 ? 4 : 0;
	case 3: return CHEST_ITEMS;
	default: return release >= 20 ? CHEST_ITEMS : 0;
	}
}
static Slot *slot_array(Player *p, int which) {
	Slot *arr[5] = { p->armor, p->inventory, p->ammo, p->bank, p->bank2 };
	return arr[which];
}

int player_load(Player *p, const char *path) {
	FILE *f = fopen(path, "rb");
	if (!f) return -1;
	fseek(f, 0, SEEK_END);
	long size = ftell(f);
	fseek(f, 0, SEEK_SET);
	if (size < 32 || size > 1024 * 1024) { fclose(f); return -2; }
	uint8_t *d = (uint8_t *)malloc(size + 16);
	if (!d || fread(d, 1, size, f) != (size_t)size) { fclose(f); free(d); return -3; }
	fclose(f);
	uint8_t key[16];
	plr_key(key);
	long len = (long)aes128_cbc_decrypt(key, key, d, (size_t)size);

	long pos = 0;
#define FAIL(code) do { free(d); return (code); } while (0)
#define NEED(n) do { if (pos + (n) > len) FAIL(-4); } while (0)
#define I32() (pos += 4, (int32_t)(d[pos - 4] | (d[pos - 3] << 8) | (d[pos - 2] << 16) | ((uint32_t)d[pos - 1] << 24)))
	NEED(5);
	int release = I32();
	if (release < 1 || release > 22) FAIL(-5);
	int n = str_read(d + pos, len - pos, p->name, sizeof p->name);
	if (n < 0) FAIL(-4);
	pos += n;
	if (release >= 10) { NEED(1); p->difficulty = release >= 17 ? d[pos] : (d[pos] ? 2 : 0); pos++; }   // difficulty / hardcore
	NEED(4);
	p->hair = I32();
	if (release > 17) { NEED(1); p->male = d[pos++]; }
	else p->male = !(p->hair == 5 || p->hair == 6 || p->hair == 9 || p->hair == 11);
	NEED(16 + 21);
	p->statLife = I32();
	p->statLifeMax = I32();
	p->statMana = I32();
	p->statManaMax = I32();
	RGB8 *cols[7] = { &p->hairColor, &p->skinColor, &p->eyeColor, &p->shirtColor,
	                  &p->underShirtColor, &p->pantsColor, &p->shoeColor };
	for (int i = 0; i < 7; i++) { cols[i]->r = d[pos++]; cols[i]->g = d[pos++]; cols[i]->b = d[pos++]; }
	if (p->hair < 0 || p->hair > 35) p->hair = 0;

	// items: armor has names only; the rest are name + int32 stack
	p->itemsStart = pos;
	memset(p->inventory, 0, sizeof p->inventory); memset(p->ammo, 0, sizeof p->ammo);
	memset(p->armor, 0, sizeof p->armor); memset(p->bank, 0, sizeof p->bank); memset(p->bank2, 0, sizeof p->bank2);
	for (int which = 0; which < 5; which++) {
		Slot *arr = slot_array(p, which);
		for (int i = 0; i < slot_count(release, which); i++) {
			char name[64];
			n = str_read(d + pos, len - pos, name, sizeof name);
			if (n < 0) FAIL(-4);
			pos += n;
			int stack = 1;
			if (which) { NEED(4); stack = I32(); }
			arr[i].id = (int16_t)item_find(name);
			if (stack > 30000) stack = 30000;
			arr[i].stack = (int16_t)(arr[i].id && stack > 0 ? stack : 0);
			if (!arr[i].stack) arr[i].id = 0;
		}
	}
	p->itemsEnd = pos;
	memset(p->buffType, 0, sizeof p->buffType);
	memset(p->buffTime, 0, sizeof p->buffTime);
	if (release >= 11) {                          // the potions still working when it was saved
		NEED(80);
		for (int k = 0; k < 10; k++) { p->buffType[k] = I32(); p->buffTime[k] = I32(); }
		for (int k = 0; k < 10; k++) if (p->buffType[k] < 0 || p->buffType[k] > 26) p->buffType[k] = p->buffTime[k] = 0;
	}
	p->release = release;
	p->selectedItem = 0;
	free(p->raw);
	p->raw = d;
	p->rawLen = len;
	return 0;
#undef FAIL
#undef NEED
#undef I32
}

static long spawn_list_start(const Player *p);
static long write_spawns(const Player *p, uint8_t *d, long pos, long *raw_after);

int player_save(const Player *p, const char *path) {
	if (!p->raw) return -1;
	long cap = p->rawLen + 100 * 80 + 200 + 32;
	uint8_t *d = (uint8_t *)malloc(cap);
	if (!d) return -2;
	long pos = p->itemsStart;
	memcpy(d, p->raw, pos);
	// life and max life can change in play (Life Crystals): they are the first two
	// int32s after the hairstyle / gender, 16 + 21 bytes before the items
	{
		long lp = p->itemsStart - 21 - 16;      // life, max life, mana, max mana
		int32_t v[4] = { p->statLife, p->statLifeMax, p->statMana, p->statManaMax };
		for (int k = 0; k < 4; k++)
			for (int b = 0; b < 4; b++) d[lp + k * 4 + b] = (uint8_t)(v[k] >> (8 * b));
	}
	for (int which = 0; which < 5; which++) {
		const Slot *arr = slot_array((Player *)p, which);
		for (int i = 0; i < slot_count(p->release, which); i++) {
			int empty = slot_empty(&arr[i]) || arr[i].id == ITEM_ZAPINATOR;   // the test weapon isn't saved
			pos += str_write(d + pos, empty ? "" : item_name(arr[i].id));
			if (which) {
				int32_t st = empty ? 0 : arr[i].stack;
				d[pos++] = (uint8_t)st; d[pos++] = (uint8_t)(st >> 8);
				d[pos++] = (uint8_t)(st >> 16); d[pos++] = (uint8_t)(st >> 24);
			}
		}
	}
	// after the items: the buffs, the spawn list (with a new bed first), the rest
	long bstart = p->itemsEnd, bend = spawn_list_start(p);
	if (bend > p->rawLen) bend = p->rawLen;
	memcpy(d + pos, p->raw + bstart, bend - bstart);
	if (bend - bstart == 80)
		for (int k = 0; k < 10; k++) {
			int32_t v[2] = { p->buffType[k], p->buffTime[k] };
			for (int q = 0; q < 2; q++)
				for (int b = 0; b < 4; b++) d[pos + k * 8 + q * 4 + b] = (uint8_t)(v[q] >> (8 * b));
		}
	pos += bend - bstart;
	long after;
	pos = write_spawns(p, d, pos, &after);
	if (after > p->rawLen) after = p->rawLen;
	memcpy(d + pos, p->raw + after, p->rawLen - after);
	pos += p->rawLen - after;
	uint8_t key[16];
	plr_key(key);
	size_t out = aes128_cbc_encrypt(key, key, d, (size_t)pos);

	char tmp[300], bak[300];
	snprintf(tmp, sizeof tmp, "%s.tmp", path);
	snprintf(bak, sizeof bak, "%s.bak", path);
	FILE *f = fopen(tmp, "wb");
	if (!f) { free(d); return -3; }
	int ok = fwrite(d, 1, out, f) == out;
	if (fclose(f) != 0) ok = 0;
	free(d);
	if (!ok) { remove(tmp); return -4; }
	remove(bak);
	rename(path, bak);
	if (rename(tmp, path) != 0) return -5;
	return 0;
}

// A file layout for a character that didn't come from a .plr file, so it can be saved
// (release 22: everything before the items from the current look, then empty buffs,
// no spawn points, hotbar unlocked).
int player_make_new_file(Player *p) {
	free(p->raw);
	p->raw = (uint8_t *)calloc(1, 256);
	if (!p->raw) return -1;
	uint8_t *d = p->raw;
	long pos = 0;
#define W32(v) do { int32_t v_ = (v); d[pos++] = (uint8_t)v_; d[pos++] = (uint8_t)(v_ >> 8); \
                    d[pos++] = (uint8_t)(v_ >> 16); d[pos++] = (uint8_t)(v_ >> 24); } while (0)
	W32(22);
	pos += str_write(d + pos, p->name);
	d[pos++] = (uint8_t)p->difficulty;              // difficulty
	W32(p->hair);
	d[pos++] = (uint8_t)(p->male != 0);
	W32(p->statLife); W32(p->statLifeMax); W32(p->statMana); W32(p->statManaMax);
	const RGB8 *cols[7] = { &p->hairColor, &p->skinColor, &p->eyeColor, &p->shirtColor,
	                        &p->underShirtColor, &p->pantsColor, &p->shoeColor };
	for (int i = 0; i < 7; i++) { d[pos++] = cols[i]->r; d[pos++] = cols[i]->g; d[pos++] = cols[i]->b; }
	p->itemsStart = p->itemsEnd = pos;
	for (int i = 0; i < 20; i++) W32(0);              // 10 buffs: type, time
	W32(-1);                                         // end of spawn points
	d[pos++] = 0;                                    // hotbar not locked
#undef W32
	p->rawLen = pos;
	p->release = 22;
	return 0;
}

void player_free(Player *p) {
	free(p->raw);
	p->raw = NULL;
}

// ---- tiles as the collision code sees them ----
static int tile_active_type(const World *w, int x, int y, int *type) {
	if (x < 0 || y < 0 || x >= w->width || y >= w->height) return 0;
	int t = tile_type(world_tile(w, x, y));
	if (t == TILE_NONE) return 0;
	*type = t;
	return 1;
}

static int tile_frame_y(const World *w, int x, int y, int type) {
	int fx, fy;
	if (tileFrameImportant[type] && world_saved_frame(w, x, y, &fx, &fy)) return fy;
	return 0;
}

static int tile_liquid_amount(const World *w, int x, int y) {
	if (x < 0 || y < 0 || x >= w->width || y >= w->height) return 0;
	return tile_liquid(world_tile(w, x, y)) ? world_liquid(w, x, y) : 0;
}

static int collision_up, collision_down;

// Collision.WaterCollision: the top of water (and lava) holds you up (Water Walking)
static void collision_water(const World *w, float posX, float posY, float velX, float *velY,
                            int width, int height, int fallThrough) {
	float nx = posX + velX, ny = posY + *velY;
	int x0 = (int)(posX / 16.0f) - 1, x1 = (int)((posX + width) / 16.0f) + 2;
	int y0 = (int)(posY / 16.0f) - 1, y1 = (int)((posY + height) / 16.0f) + 2;
	if (x0 < 0) x0 = 0;
	if (x1 > w->width) x1 = w->width;
	if (y0 < 0) y0 = 0;
	if (y1 > w->height) y1 = w->height;
	for (int x = x0; x < x1; x++)
		for (int y = y0; y < y1; y++) {
			int liq = tile_liquid_amount(w, x, y);
			if (liq <= 0) continue;
			int lh = (int)rint((float)liq / 32.0f) * 2;
			float tx = x * 16, ty = y * 16 + 16 - lh;
			if (nx + width > tx && nx < tx + 16 && ny + height > ty && ny < ty + lh &&
			    posY + height <= ty && !fallThrough)
				*velY = ty - (posY + height);
		}
}

// Collision.TileCollision(Position, Velocity, Width, Height, fallThrough, fall2)
void collision_tile(const World *w, float posX, float posY, float *velX, float *velY,
                           int width, int height, int fallThrough, int fall2) {
	collision_up = collision_down = 0;
	float resX = *velX, resY = *velY;        // loc0
	float origX = *velX, origY = *velY;      // loc1
	float nextX = posX + *velX, nextY = posY + *velY;
	int x0 = (int)(posX / 16.0f) - 1, x1 = (int)((posX + width) / 16.0f) + 2;
	int y0 = (int)(posY / 16.0f) - 1, y1 = (int)((posY + height) / 16.0f) + 2;
	int hitX = -1, hitY = -1, landX = -1, landY = -1;   // loc9..loc12
	if (x0 < 0) x0 = 0;
	if (x1 > w->width) x1 = w->width;
	if (y0 < 0) y0 = 0;
	if (y1 > w->height) y1 = w->height;
	for (int i = x0; i < x1; i++) {
		for (int j = y0; j < y1; j++) {
			int type;
			if (!tile_active_type(w, i, j, &type)) continue;
			int top = tile_solid_top(type);
			if (!tileSolid[type] && !(top && tile_frame_y(w, i, j, type) == 0)) continue;
			float tx = (float)(i * 16), ty = (float)(j * 16);
			if (nextX + width <= tx || nextX >= tx + 16.0f || nextY + height <= ty || nextY >= ty + 16.0f)
				continue;
			if (posY + height <= ty) {                         // landing on top
				collision_down = 1;
				// holding down drops through platforms only while still falling slowly
				if (top && fallThrough && (origY <= 1.0f || fall2)) continue;
				landX = i; landY = j;
				if (landX != hitX) resY = ty - (posY + height);
			} else if (posX + width <= tx && !top) {           // hitting a wall on the right
				hitX = i; hitY = j;
				if (hitY != landY) resX = tx - (posX + width);
				if (landX == hitX) resY = origY;
			} else if (posX >= tx + 16.0f && !top) {           // hitting a wall on the left
				hitX = i; hitY = j;
				if (hitY != landY) resX = tx + 16.0f - posX;
				if (landX == hitX) resY = origY;
			} else if (posY >= ty + 16.0f && !top) {           // bumping the head
				collision_up = 1;
				landX = i; landY = j;
				resY = ty + 16.0f - posY;
				if (landY == hitY) resX = origX;
			}
		}
	}
	*velX = resX;
	*velY = resY;
}

// Collision.WetCollision(Position, Width, Height)
int collision_wet(const World *w, float posX, float posY, int width, int height, int *lava) {
	float cx = posX + width / 2, cy = posY + height / 2;
	int bw = 10, bh = height / 2;
	if (bw > width) bw = width;
	if (bh > height) bh = height;
	cx -= bw / 2; cy -= bh / 2;
	int x0 = (int)(posX / 16.0f) - 1, x1 = (int)((posX + width) / 16.0f) + 2;
	int y0 = (int)(posY / 16.0f) - 1, y1 = (int)((posY + height) / 16.0f) + 2;
	if (x0 < 0) x0 = 0;
	if (x1 > w->width) x1 = w->width;
	if (y0 < 0) y0 = 0;
	if (y1 > w->height) y1 = w->height;
	for (int i = x0; i < x1; i++)
		for (int j = y0; j < y1; j++) {
			int amount = tile_liquid_amount(w, i, j);
			if (amount <= 0) continue;
			float tx = (float)(i * 16), ty = (float)(j * 16);
			float gap = (256 - amount) / 32.0f;
			ty += gap * 2.0f;
			int th = 16 - (int)(gap * 2.0f);
			if (cx + bw > tx && cx < tx + 16.0f && cy + bh > ty && cy < ty + th) {
				if (lava) *lava = tile_lava(world_tile(w, i, j));
				return 1;
			}
		}
	return 0;
}

static int collides(const World *w, float px, float py, int width, int height) {
	int x0 = (int)(px / 16), x1 = (int)((px + width - 1) / 16);
	int y0 = (int)(py / 16), y1 = (int)((py + height - 1) / 16);
	for (int x = x0; x <= x1; x++)
		for (int y = y0; y <= y1; y++) {
			int type;
			if (tile_active_type(w, x, y, &type) && tileSolid[type]) return 1;
		}
	return 0;
}

// ---- beds (Player.FindSpawn / CheckSpawn / ChangeSpawn) ----
// The spawn list in the .plr file, after the items: 10 buffs (release 11+: type, time), then
// up to 200 { int32 x, int32 y, int32 worldID, string worldName } ending with -1.
static long spawn_list_start(const Player *p) {
	if (!p->raw) return -1;
	return p->itemsEnd + (p->release >= 11 ? 80 : 0);
}
static int32_t rd32le(const uint8_t *d) { return (int32_t)(d[0] | d[1] << 8 | d[2] << 16 | (uint32_t)d[3] << 24); }

static int find_bed(const Player *p, const World *w, int *x, int *y) {
	if (p->bedSet && p->bedWorldID == w->worldID && !strcmp(p->bedWorld, w->name)) { *x = p->bedX; *y = p->bedY; return 1; }
	long pos = spawn_list_start(p);
	if (pos < 0) return 0;
	const uint8_t *d = p->raw;
	for (int k = 0; k < 200; k++) {
		if (pos + 4 > p->rawLen) return 0;
		int32_t sx = rd32le(d + pos);
		if (sx == -1) return 0;
		if (pos + 12 > p->rawLen) return 0;
		int32_t sy = rd32le(d + pos + 4), id = rd32le(d + pos + 8);
		char name[128];
		int n = str_read(d + pos + 12, p->rawLen - pos - 12, name, sizeof name);
		if (n < 0) return 0;
		if (id == w->worldID && !strcmp(name, w->name)) { *x = sx; *y = sy; return 1; }
		pos += 12 + n;
	}
	return 0;
}

int player_check_spawn(const World *w, int x, int y) {
	if (x < 10 || x > w->width - 10 || y < 10 || y > w->width - 10) return 0;   // (maxTilesX twice, as the game)
	if (y - 1 >= w->height || tile_type(world_tile(w, x, y - 1)) != 79) return 0;
	for (int i = x - 1; i <= x + 1; i++)
		for (int j = y - 3; j < y; j++) {
			int t = tile_type(world_tile(w, i, j));
			if (t != TILE_NONE && tileSolid[t] && !tileSolidTop[t]) return 0;
		}
	return WorldGen_StartRoomCheck(x, y - 1) != 0;
}

void player_change_spawn(Player *p, const World *w, int x, int y) {
	p->bedSet = 1;
	p->bedX = x;
	p->bedY = y;
	p->bedWorldID = w->worldID;
	snprintf(p->bedWorld, sizeof p->bedWorld, "%s", w->name);
}

// player_save: the spawn list with this world's bed first (the others after it, as the game keeps them)
static long write_spawns(const Player *p, uint8_t *d, long pos, long *raw_after) {
	long rp = spawn_list_start(p);
	const uint8_t *r = p->raw;
	int written = 0;
	if (p->bedSet) {
		uint8_t b[4];
		int32_t v[3] = { p->bedX, p->bedY, p->bedWorldID };
		for (int k = 0; k < 3; k++) { for (int i = 0; i < 4; i++) b[i] = (uint8_t)(v[k] >> (8 * i)); memcpy(d + pos, b, 4); pos += 4; }
		pos += str_write(d + pos, p->bedWorld);
		written++;
	}
	for (int k = 0; k < 200; k++) {
		if (rp + 4 > p->rawLen) break;
		int32_t sx = rd32le(r + rp);
		if (sx == -1) { rp += 4; break; }
		char name[128];
		int n = str_read(r + rp + 12, p->rawLen - rp - 12, name, sizeof name);
		if (n < 0) break;
		int same = p->bedSet && rd32le(r + rp + 8) == p->bedWorldID && !strcmp(name, p->bedWorld);
		if (!same && written < 200) { memcpy(d + pos, r + rp, 12 + n); pos += 12 + n; written++; }
		rp += 12 + n;
	}
	d[pos++] = 0xFF; d[pos++] = 0xFF; d[pos++] = 0xFF; d[pos++] = 0xFF;   // the end of the list
	*raw_after = rp;
	return pos;
}

void player_spawn(Player *p, const World *w) {
	// Player.Spawn: at the bed set in this world (if it's still a bed in a house), else the
	// world's spawn point, feet on the tile's top edge
	int bx, by;
	if (find_bed(p, w, &bx, &by) && player_check_spawn(w, bx, by)) {
		p->px = (float)(bx * 16 + 8 - p->width / 2);
		p->py = (float)(by * 16 - p->height);
	} else {
		p->px = (float)(w->spawnX * 16 + 8 - p->width / 2);
		p->py = (float)(w->spawnY * 16 - p->height);
		// If the spawn point is buried, move up to the first free spot
		for (int i = 0; i < 200 && p->py > 16 && collides(w, p->px, p->py, p->width, p->height); i++)
			p->py -= 16;
	}
	p->vx = p->vy = 0;
	p->jump = 0;
	p->releaseJump = 1;
	p->breath = p->breathMax;
	p->fallStart = (int)(p->py / 16);
	p->legFrameY = p->bodyFrameY = 0;
}

// Player.PlayerFrame, the parts without items, armor and grappling
static void player_frame(Player *p) {
	const int H = 56;
	if (p->vy != 0.0f) {
		p->bodyFrameCounter = 0;
		p->bodyFrameY = H * 5;
	} else if (p->vx != 0.0f) {
		p->bodyFrameCounter += fabsf(p->vx) * 1.5f;
		p->bodyFrameY = p->legFrameY;
	} else {
		p->bodyFrameCounter = 0;
		p->bodyFrameY = 0;
	}
	if (p->vy != 0.0f) {
		p->legFrameCounter = 0;
		p->legFrameY = H * 5;
	} else if (p->vx != 0.0f) {
		p->legFrameCounter += fabsf(p->vx) * 1.3f;
		while (p->legFrameCounter > 8.0f) {
			p->legFrameCounter -= 8.0f;
			p->legFrameY += H;
		}
		if (p->legFrameY < H * 7) p->legFrameY = H * 19;
		else if (p->legFrameY > H * 19) p->legFrameY = H * 7;
	} else {
		p->legFrameCounter = 0;
		p->legFrameY = 0;
	}
	// arms while using or holding an item (PlayerFrame's itemAnimation part)
	const ItemDef *it = item_def(p->inventory[p->selectedItem].id);
	if ((p->itemAnimation > 0 || (p->holdingUse && it->useStyle == 5)) && p->inventory[p->selectedItem].id) {
		float a = (float)p->itemAnimation / (p->itemAnimationMax > 0 ? p->itemAnimationMax : 1);
		if (it->useStyle == 1) p->bodyFrameY = a < 0.333f ? H * 3 : a < 0.666f ? H * 2 : H;
		else if (it->useStyle == 2) p->bodyFrameY = a > 0.5f ? H * 3 : H * 2;
		else if (it->useStyle == 3) p->bodyFrameY = H * 3;
		else if (it->useStyle == 4) p->bodyFrameY = H * 2;
		else if (it->useStyle == 5) {                    // arm follows the aim
			float r = p->itemRotation * p->direction;
			p->bodyFrameY = it->type == 281 ? H * 2 : r < -0.75f ? H * 2 : r > 0.6f ? H * 4 : H * 3;
		}
	} else if (it->holdStyle == 1 && p->inventory[p->selectedItem].id && !p->wet) {
		p->bodyFrameY = H * 3;
	}
}

void player_update(Player *p, const World *w, PlayerControls *c) {
	player_stats(p);                  // buffs, armor and accessories for this frame
	// UpdatePlayer: movement constants (locals 0-5 and the static jump values)
	float maxFallSpeed = 10.0f, gravity = 0.4f;
	int jumpHeight = 15;
	float jumpSpeed = 5.01f;
	if (p->wet) {
		gravity = 0.2f;
		maxFallSpeed = 5.0f;
		jumpHeight = 30;
		jumpSpeed = 6.01f;
	}
	float maxRunSpeed = 3.0f, runAcceleration = 0.08f, runSlowdown = 0.2f;
	float accRunSpeed = maxRunSpeed;
	if (p->accRunFast) accRunSpeed = 6.0f;                     // Hermes Boots
	if (p->runSoundDelay > 0) p->runSoundDelay--;

	// fall start (combat.c checks how far the player fell)
	if (p->vy == 0.0f) p->fallStart = (int)(p->py / 16.0f);
	if (p->jump > 0 || p->rocketDelay > 0 || p->wet || p->slowFall) p->fallStart = (int)(p->py / 16.0f);

	runAcceleration *= p->moveSpeed;
	maxRunSpeed *= p->moveSpeed;
	if (p->jumpBoost) { jumpHeight = 20; jumpSpeed = 6.51f; }   // Shiny Red Balloon
	if (!p->doubleJump) p->jumpAgain = 0;
	else if (p->vy == 0.0f) p->jumpAgain = 1;

	// the Gravitation potion: up flips gravity, down puts it back
	if (p->gravControl) {
		if ((c->up && !p->gravUp) || (c->down && p->gravUp)) {
			p->gravUp = !p->gravUp;
			p->fallStart = (int)(p->py / 16.0f);
			p->jump = 0;
			sound_play(SND_ITEM, (int)p->px, (int)p->py, 8);
		}
	} else p->gravUp = 0;
	float g = p->gravUp ? -1.0f : 1.0f;                         // gravDir

	// running (not while hanging on hooks)
	if (c->grappling) {
	} else if (c->left && p->vx > -maxRunSpeed) {
		if (p->vx > runSlowdown) p->vx -= runSlowdown;
		p->vx -= runAcceleration;
		p->direction = -1;
	} else if (c->right && p->vx < maxRunSpeed) {
		if (p->vx < -runSlowdown) p->vx += runSlowdown;
		p->vx += runAcceleration;
		p->direction = 1;
	} else if (c->left && p->vx > -accRunSpeed) {
		p->direction = -1;
		if (p->vy == 0.0f) {
			if (p->vx > runSlowdown) p->vx -= runSlowdown;
			p->vx -= runAcceleration * 0.2f;
		}
		if (p->vx < -(accRunSpeed + maxRunSpeed) / 2.0f && p->vy == 0.0f && !p->runSoundDelay) {
			sound_play(SND_RUN, (int)p->px, (int)p->py, 1);    // Hermes Boots running
			p->runSoundDelay = 9;
		}
	} else if (c->right && p->vx < accRunSpeed) {
		p->direction = 1;
		if (p->vy == 0.0f) {
			if (p->vx < -runSlowdown) p->vx += runSlowdown;
			p->vx += runAcceleration * 0.2f;
		}
		if (p->vx > (accRunSpeed + maxRunSpeed) / 2.0f && p->vy == 0.0f && !p->runSoundDelay) {
			sound_play(SND_RUN, (int)p->px, (int)p->py, 1);
			p->runSoundDelay = 9;
		}
	} else if (p->vy == 0.0f) {
		if (p->vx > runSlowdown) p->vx -= runSlowdown;
		else if (p->vx < -runSlowdown) p->vx += runSlowdown;
		else p->vx = 0.0f;
	} else {
		if ((double)p->vx > (double)runSlowdown * 0.5) p->vx -= runSlowdown * 0.5f;
		else if ((double)p->vx < (double)-runSlowdown * 0.5) p->vx += runSlowdown * 0.5f;
		else p->vx = 0.0f;
	}

	// jumping, the Cloud in a Bottle's second jump, Flipper swimming (hooks handle their own)
	if (!c->grappling) {
		if (c->jump) {
			if (p->jump > 0) {
				if (p->vy == 0.0f) p->jump = 0;
				else { p->vy = -jumpSpeed * g; p->jump--; }
			} else if ((p->vy == 0.0f || p->jumpAgain || (p->wet && p->accFlipper)) && p->releaseJump) {
				int swim = 0;
				if (p->wet && p->accFlipper) { if (!p->swimTime) p->swimTime = 30; swim = 1; }
				p->jumpAgain = 0;
				p->canRocket = 0;
				p->rocketRelease = 0;
				if (p->vy == 0.0f && p->doubleJump) p->jumpAgain = 1;
				if (p->vy == 0.0f || swim) {
					p->vy = -jumpSpeed * g;
					p->jump = jumpHeight;
				} else {                                    // the second jump, from the bottle
					sound_play(SND_DOUBLE_JUMP, (int)p->px, (int)p->py, 1);
					p->vy = -jumpSpeed * g;
					p->jump = jumpHeight / 2;
				}
			}
			p->releaseJump = 0;
		} else {
			p->jump = 0;
			p->releaseJump = 1;
			p->rocketRelease = 1;
		}
		// Rocket Boots: after jumping, holding jump again flies for a moment
		if (p->vy * g > -jumpSpeed && p->vy != 0.0f) p->canRocket = 1;
		if (p->vy == 0.0f) p->rocketTime = 7;                  // rocketTimeMax
		if (p->rocketBoots && c->jump && !p->rocketDelay && p->canRocket && p->rocketRelease && !p->jumpAgain) {
			if (p->rocketTime > 0) {
				p->rocketTime--;
				p->rocketDelay = 10;
				if (p->rocketDelay2 <= 0) {
					sound_play(SND_ITEM, (int)p->px, (int)p->py, 13);
					p->rocketDelay2 = 30;
				}
			} else p->canRocket = 0;
		}
		if (p->rocketDelay2 > 0) p->rocketDelay2--;
	}

	// gravity (rockets push up instead; Featherfall floats)
	if (!c->grappling && p->rocketDelay > 0) {
		for (int k = 0; k < 2; k++) {                          // flames from both boots
			V2 at = v2(k ? p->px + p->width - 4.0f : p->px - 4.0f, p->py + p->height - 10.0f);
			int d = Dust_NewDust(at, 8, 8, 6, 0, 0, 100, 0, 2.5);
			if (d < 0 || d >= MAX_DUST) continue;
			g_dust[d].noGravity = 1;
			g_dust[d].velocity.X = g_dust[d].velocity.X * 1.0f + (k ? 2.0f : -2.0f) - p->vx * 0.3f;
			g_dust[d].velocity.Y = g_dust[d].velocity.Y * 1.0f + 2.0f * g - p->vy * 0.3f;
		}
		if (!p->rocketDelay) p->releaseJump = 1;
		p->rocketDelay--;
		p->vy -= 0.1f * g;
		if (!p->gravUp) {
			if (p->vy > 0) p->vy -= 0.5f;
			else if ((double)p->vy > (double)-jumpSpeed * 0.5) p->vy -= 0.1f;
			if (p->vy < -jumpSpeed * 1.5f) p->vy = -jumpSpeed * 1.5f;
		} else {
			if (p->vy < 0) p->vy += 0.5f;
			else if ((double)p->vy < (double)jumpSpeed * 0.5) p->vy += 0.1f;
			if (p->vy > jumpSpeed * 1.5f) p->vy = jumpSpeed * 1.5f;
		}
	} else if (p->slowFall) {
		// "down" and "up" are the way gravity pulls and against it
		int with = p->gravUp ? c->up : c->down, against = p->gravUp ? c->down : c->up;
		if (with) p->vy += gravity * g;
		else if (against) p->vy += gravity / 10.0f * g;
		else p->vy += gravity / 3.0f * g;
	} else {
		p->vy += gravity * g;
	}
	if (!p->gravUp) {
		if (p->vy > maxFallSpeed) p->vy = maxFallSpeed;
		if (p->slowFall && p->vy > maxFallSpeed / 3.0f && !c->down) p->vy = maxFallSpeed / 3.0f;
		if (p->slowFall && p->vy > maxFallSpeed / 5.0f && c->up) p->vy = maxFallSpeed / 10.0f;
	} else {
		if (p->vy < -maxFallSpeed) p->vy = -maxFallSpeed;
		if (p->slowFall && p->vy < -maxFallSpeed / 3.0f && !c->up) p->vy = -maxFallSpeed / 3.0f;
		if (p->slowFall && p->vy < -maxFallSpeed / 5.0f && c->down) p->vy = -maxFallSpeed / 10.0f;
	}

	// hooks pull the player towards where they hold (max 11 px a frame); jumping lets go
	if (c->grappling) {
		p->fallStart = (int)(p->py / 16.0f);
		float dx = c->grapX - (p->px + p->width * 0.5f), dy = c->grapY - (p->py + p->height * 0.5f);
		float len = sqrtf(dx * dx + dy * dy), k = len > 11.0f ? 11.0f / len : 1.0f;
		p->vx = dx * k;
		p->vy = dy * k;
		if (!p->itemAnimation) { if (p->vx > 0) p->direction = 1; if (p->vx < 0) p->direction = -1; }
		if (c->jump) {
			if (p->releaseJump) {
				if ((p->vy == 0 || (p->wet && p->vy > -0.02f && p->vy < 0.02f)) && !c->down) {
					p->vy = -jumpSpeed;
					p->jump = jumpHeight / 2;
				} else {
					p->vy += 0.01f;
				}
				p->releaseJump = 0;
				if (p->doubleJump) p->jumpAgain = 1;       // the bottle's jump is ready again
				c->releaseHooks = 1;
			}
		} else {
			p->releaseJump = 1;
		}
	}

	// cobwebs (Collision.StickyTiles): they hold you, and struggling breaks them
	{
		int sx = -1, sy = -1;
		int x0 = (int)(p->px / 16.0f) - 1, x1 = (int)((p->px + p->width) / 16.0f) + 2;
		int y0 = (int)(p->py / 16.0f) - 1, y1 = (int)((p->py + p->height) / 16.0f) + 2;
		if (x0 < 0) x0 = 0;
		if (x1 > w->width) x1 = w->width;
		if (y0 < 0) y0 = 0;
		if (y1 > w->height) y1 = w->height;
		for (int x = x0; x < x1 && sx < 0; x++)
			for (int y = y0; y < y1; y++) {
				if (tile_type(world_tile(w, x, y)) != 51) continue;
				float tx = x * 16.0f, ty = y * 16.0f;
				if (p->px + p->width > tx && p->px < tx + 16 && p->py + p->height > ty && (double)p->py < (double)ty + 16.01) {
					if (fabsf(p->vx) + fabsf(p->vy) > 0.7f && rand_next(0, 30) == 0)
						Dust_NewDust(v2(tx, ty), 16, 16, 30, 0, 0, 0, 0, 1.0);
					sx = x; sy = y;
					break;
				}
			}
		if (sx >= 0) {
			if (p->vx != 0 || p->vy != 0) {
				if (++p->stickyBreak > rand_next(20, 100)) {
					p->stickyBreak = 0;
					if (edit_kill_tile((World *)w, sx, sy)) npc_world_changed = 1;   // (the world is the game's own)
				}
			}
			p->fallStart = (int)(p->py / 16.0f);
			p->jump = 0;
			if (p->vx > 1) p->vx = 1;
			if (p->vx < -1) p->vx = -1;
			if (p->vy > 1) p->vy = 1;
			if (p->vy < -5) p->vy = -5;
			if (p->vx > 0.75f || p->vx < -0.75f) p->vx *= 0.85f;
			else p->vx *= 0.6f;
			if (p->vy < 0) p->vy *= 0.96f;
			else p->vy *= 0.3f;
		} else p->stickyBreak = 0;
	}

	// water
	int lava = 0, splash = 0;
	if (collision_wet(w, p->px, p->py, p->width, p->height, &lava)) {
		if (lava) p->lavaWet = 1;
		if (!p->wet && !p->wetCount) {
			p->wetCount = 10;
			splash = 1;
			sound_play(SND_SPLASH, (int)p->px, (int)p->py, p->lavaWet ? 1 : 0);
		}
		p->wet = 1;
	} else if (p->wet) {
		p->wet = 0;
		if (p->jump > jumpHeight / 5) p->jump = jumpHeight / 5;
		if (!p->wetCount) {
			p->wetCount = 10;
			splash = 1;
			sound_play(SND_SPLASH, (int)p->px, (int)p->py, p->lavaWet ? 1 : 0);
		}
	}
	for (int k = 0; splash && k < (p->lavaWet ? 20 : 50); k++) {   // drops fly up, diving in and coming out
		int d = Dust_NewDust(v2(p->px - 6.0f, p->py + p->height / 2 - 8.0f), p->width + 12, 24, p->lavaWet ? 35 : 33, 0, 0, 0, 0, 1.0);
		if (d < 0 || d >= MAX_DUST) break;
		g_dust[d].velocity.Y -= p->lavaWet ? 1.5f : 4.0f;
		g_dust[d].velocity.X *= 2.5f;
		g_dust[d].scale = 1.3f;
		g_dust[d].alpha = 100;
		g_dust[d].noGravity = 1;
	}
	if (!p->wet) p->lavaWet = 0;
	if (p->wetCount > 0) p->wetCount--;

	// move with collision
	if (p->wet) {
		float oldX = p->vx, oldY = p->vy;
		collision_tile(w, p->px, p->py, &p->vx, &p->vy, p->width, p->height, c->down, 0);
		float mx = p->vx * 0.5f, my = p->vy * 0.5f;
		if (p->vx != oldX) mx = p->vx;
		if (p->vy != oldY) my = p->vy;
		p->px += mx;
		p->py += my;
	} else {
		collision_tile(w, p->px, p->py, &p->vx, &p->vy, p->width, p->height, c->down, 0);
		if (p->waterWalk) collision_water(w, p->px, p->py, p->vx, &p->vy, p->width, p->height, c->down);
		p->px += p->vx;
		p->py += p->vy;
	}
	if (p->vy == 0.0f && (p->gravUp ? collision_down : collision_up)) {   // bumped the head
		p->vy = 0.01f * g;
		p->jump = 0;
	}

	// world edges (leftWorld/rightWorld/topWorld/bottomWorld)
	float left = 0, right = (float)w->width * 16, top = 0, bottom = (float)w->height * 16;
	if (p->px < left + 336.0f + 16.0f) { p->px = left + 336.0f + 16.0f; p->vx = 0; }
	if (p->px + p->width > right - 336.0f - 32.0f) { p->px = right - 336.0f - 32.0f - p->width; p->vx = 0; }
	if (p->py < top + 336.0f + 16.0f) { p->py = top + 336.0f + 16.0f; if (p->vy < -0.1f) p->vy = -0.1f; }
	if (p->py > bottom - 336.0f - 32.0f - p->height) { p->py = bottom - 336.0f - 32.0f - p->height; p->vy = 0; }

	player_frame(p);
}
