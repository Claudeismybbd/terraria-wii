// TerraView - fighting: the player's swings hitting NPCs (Player.ItemCheck), NPCs touching
// the player, lava and falls (Player.Hurt / KillMe), life regeneration, dying and respawning,
// and the damage numbers that float up (CombatText).
#ifndef TERRAVIEW_COMBAT_H
#define TERRAVIEW_COMBAT_H

#include "world.h"
#include "player.h"

#define MAX_COMBAT_TEXT 40
typedef struct {
	int   active;
	float x, y, vx, vy;
	int   life;          // frames left
	int   crit;          // a critical hit: bigger, orange, flies further
	uint32_t color;
	char  text[12];
} CombatText;
extern CombatText combat_text[MAX_COMBAT_TEXT];
// CombatText.NewText: a number popping out of a rectangle (an NPC or the player)
int  has_buff(const Player *p, int type);
void combat_text_new(float rx, float ry, float rw, float rh, uint32_t color, const char *text, int crit);

// The rectangle the held item's swing covers (ItemCheck's hitbox), or 0 if it isn't swinging.
int  combat_item_hitbox(const Player *p, int *x, int *y, int *w, int *h);
// Where the held item is drawn (itemLocation) for its use style.
void combat_item_location(const Player *p, float tw, float th, float *lx, float *ly, float *rot);

// One frame after the player moved: swings hit NPCs and cut grass, NPCs and lava hurt the
// player, life regenerates, the dead respawn. Returns 1 if blocks changed (grass cut).
int  combat_update(World *w, Player *p);
// Player.UpdatePlayer's stats from buffs, armor, accessories and armor sets (call each frame).
void player_stats(Player *p);
// Player.Hurt: returns the damage taken.
int  player_hurt(Player *p, int damage, int hitDirection);
void combat_text_update(void);

// ItemText: "Wood (5)" floating up from the player when something is picked up
#define MAX_ITEM_TEXT 20
typedef struct {
	int   active, stack, lifeTime, alphaDir, id;
	float x, y, vx, vy, scale, alpha;
	uint32_t color;
} ItemTextT;
extern ItemTextT item_text[MAX_ITEM_TEXT];
void item_text_new(const Player *p, int id, int stack);   // ItemText.NewText
void item_text_update(void);                              // ItemText.UpdateItemText
const char *item_text_string(const ItemTextT *t);         // "Wood (5)"

// Main.NewText: the chat lines at the bottom left (boss messages, deaths, the Blood Moon...)
#define CHAT_LINES 7
typedef struct { char text[96]; uint32_t color; int showTime; } ChatLine;
extern ChatLine chat_line[CHAT_LINES];
void chat_new_text(const char *text, int r, int g, int b);
void chat_update(void);
// Starting to use the held item (ItemCheck): pays mana, potion sickness, buffs from potions.
// Returns 0 if it can't be used right now.
int  combat_can_use(Player *p);

#endif// Call before npc_update each frame (ItemCheck runs before the projectiles in Main.Update).
void combat_use(Player *p);

