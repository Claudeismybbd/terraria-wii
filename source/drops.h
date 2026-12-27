// TerraView - items lying in the world (Main.item[200]): Item.NewItem, Item.UpdateItem,
// and the player picking them up (Player.UpdatePlayer's grab loop, Player.GetItem).
#ifndef TERRAVIEW_DROPS_H
#define TERRAVIEW_DROPS_H

#include "world.h"
#include "player.h"

#define MAX_DROPS 200

typedef struct {
	int   active;
	float x, y, vx, vy;        // top-left, pixels
	int   width, height;
	Slot  item;
	int   wet, lavaWet, beingGrabbed;
	int   spawnTime, noGrabDelay;
} Drop;

extern Drop drops[MAX_DROPS];

void drops_clear(void);
void drops_set_world(const World *w);      // also hooks the converted KillTile's drops
// Item.NewItem: (x, y, w, h) is the area it comes out of, in pixels. Returns its index.
int  drops_new(int x, int y, int w, int h, int id, int stack);
// Throw an item out of the player's hands (noGrabDelay 100 like the game).
void drops_throw(const Player *p, Slot it);
// One frame: item physics, then the player pulling in and picking up items.
void drops_update(const World *w, Player *p);

// Player.ItemSpace / GetItem / DoCoins. Returns what is left of the item (stack 0 = all taken).
int  player_item_space(const Player *p, int id);
Slot player_get_item(Player *p, Slot it);

// Money: all coins in the inventory counted in copper; paying gives change like the game.
long player_money(const Player *p);
int  player_pay(Player *p, long price);          // 0 if there isn't enough
void player_give_money(Player *p, long amount);

#endif
