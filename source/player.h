// TerraView - the player: movement, collision and animation from Terraria 1.0.6.1
// (Player.UpdatePlayer, Collision.TileCollision / WetCollision, Player.PlayerFrame).
#ifndef TERRAVIEW_PLAYER_H
#define TERRAVIEW_PLAYER_H

#include <stdint.h>
#include "world.h"
#include "items.h"

typedef struct { uint8_t r, g, b; } RGB8;

#define PLAYER_INV 44

typedef struct {
	// from the .plr file
	char name[32];
	int  hair;                       // hairstyle 0-35 (texture Player_Hair_<hair+1>)
	int  male;
	int  statLife, statLifeMax;
	int  difficulty;                 // 0 softcore, 1 mediumcore, 2 hardcore
	// health (Player.Hurt / KillMe / life regen)
	int  dead, respawnTimer;
	int  immune, immuneTime;
	int  lifeRegen, lifeRegenTime, lifeRegenCount;
	int  statDefense;
	int  attackCD;
	int  statMana, statManaMax;
	int  manaRegen, manaRegenDelay, manaRegenCount;
	int  itemTime;                   // frames until the held item can shoot again
	int  channel;                    // holding the button for flails, Magic Missile...
	int  buffType[10], buffTime[10]; // potions, On Fire!, Poisoned...
	RGB8 hairColor, skinColor, eyeColor, shirtColor, underShirtColor, pantsColor, shoeColor;
	Slot inventory[PLAYER_INV];      // 0-9 hotbar, 10-39 backpack, 40-43 coins
	Slot ammo[4];
	Slot armor[11];                  // 0-2 armor, 3-7 accessories, 8-10 vanity
	Slot bank[CHEST_ITEMS];          // piggy bank
	Slot bank2[CHEST_ITEMS];         // safe
	int  selectedItem;               // hotbar slot in use
	int  itemAnimation, itemAnimationMax;   // frames of the current swing / use
	float itemRotation;
	int  holdingUse;                 // the use button is held on an auto-reuse item (drawing only)              // how the item in the hand is turned (guns: toward the aim)
	// Player.UpdatePlayer's stats for this frame, from buffs, armor and accessories (player_stats)
	float moveSpeed, meleeSpeed, meleeDamage, rangedDamage, magicDamage, manaCost;
	int  meleeCrit, rangedCrit, magicCrit, statManaMax2;
	int  doubleJump, jumpAgain, rocketBoots, rocketTime, rocketDelay, rocketDelay2, canRocket, rocketRelease;
	int  noKnockback, jumpBoost, noFallDmg, accFlipper, swimTime, fireWalk, lavaImmune, gills, slowFall;
	int  findTreasure, invis, nightVision, enemySpawns, thorns, waterWalk, archery, detectCreature;
	int  gravControl, gravUp;
	int  goneForGood;                 // a hardcore character that died: its file is deleted
	int  stickyBreak;                 // frames spent struggling in a cobweb         // Gravitation potion; gravUp = falling upwards (gravDir -1)
	int  manaRegenBuff, spaceGun, ammoCost80, killGuide, accWatch, accDepthMeter, accRunFast;
	int  poisoned, onFire, blind, noItems, lightOrb;
	int  breath, breathMax, breathCD, runSoundDelay;
	const char *setBonus;
	// a bed set as the spawn point in this world this session (Player.ChangeSpawn): saved first
	int  bedSet, bedX, bedY, bedWorldID;
	char bedWorld[128];
	// the decrypted file, so saving writes the fields TerraView doesn't use back unchanged
	uint8_t *raw; long rawLen;
	int  release;
	long itemsStart, itemsEnd;       // armor..safe sit between these offsets

	// movement state (same names as the game)
	float px, py;                    // position: top-left of the 20 x 42 hitbox, in pixels
	float vx, vy;                    // velocity, pixels per frame
	int   width, height;
	int   direction;                 // 1 = facing right, -1 = left
	int   jump;                      // frames of jump lift left
	int   releaseJump;
	int   wet, lavaWet, wetCount;
	int   fallStart;

	// animation (frames are 40 x 56; Y in pixels like the game)
	float legFrameCounter, bodyFrameCounter;
	int   legFrameY, bodyFrameY;
} Player;

typedef struct {
	int left, right, up, down, jump;
	int   grappling;                 // hooks are holding on: pulled towards (grapX, grapY)
	float grapX, grapY;
	int   releaseHooks;              // set by player_update: jumped off the hooks
} PlayerControls;

// Default look (the game's new-character colors).
void player_init(Player *p);
// Read a 1.0.6.1 .plr file (look, inventory, bank...). Returns 0 on success.
int  player_load(Player *p, const char *path);
// Write it back (encrypted like the game, old file kept as .bak). Returns 0 on success.
int  player_save(const Player *p, const char *path);
void player_free(Player *p);
// Player.AddBuff: start (or refresh) a buff for time frames.
void player_add_buff(Player *p, int type, int time);
// Give a character that has no .plr file a file layout, so player_save can write one.
int  player_make_new_file(Player *p);
// Player.CheckSpawn: is there a bed at (x, y - 1) in a proper house, room to stand?
int  player_check_spawn(const World *w, int x, int y);
// Player.ChangeSpawn: this bed is where the player comes back in this world.
void player_change_spawn(Player *p, const World *w, int x, int y);
// Place the player at their bed in this world (if it's still there), else the world's spawn point.
void player_spawn(Player *p, const World *w);
// One game frame (1/60 s).
void player_update(Player *p, const World *w, PlayerControls *c);

// Collision.TileCollision / WetCollision, also used for dropped items.
void collision_tile(const World *w, float posX, float posY, float *velX, float *velY,
                    int width, int height, int fallThrough, int fall2);
int  collision_wet(const World *w, float posX, float posY, int width, int height, int *lava);

#endif
