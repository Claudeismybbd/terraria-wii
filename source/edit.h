// TerraView - mining and building, following Terraria 1.0.6.1's Player.ItemCheck
// (tool damage, reach, placing rules). The actual changes to the world are made by
// the converted WorldGen.KillTile / PlaceTile / KillWall / PlaceWall.
#ifndef TERRAVIEW_EDIT_H
#define TERRAVIEW_EDIT_H

#include "world.h"
#include "player.h"

#define HOTBAR_SIZE 10

typedef struct {
	int hitTile, hitTileX, hitTileY;   // damage on the block being mined (0-100)
	int itemTime;                      // frames until the tool can be used again
} EditState;

// Player.tileRangeX / tileRangeY = 5 / 4, plus the item's tileBoost: can the player reach (tx, ty)?
int edit_in_reach(const Player *p, int tx, int ty, int boost);
int edit_tile_hammer(int type);                     // Main.tileHammer: broken with a hammer

// Use the selected hotbar item (p->inventory[p->selectedItem]) on tile (tx, ty).
// Call every frame with use = 1 while the button is held. Blocks and walls placed are
// taken from the stack. Returns 1 if the world changed.
int edit_use(World *w, Player *p, EditState *st, int tx, int ty, int use);

// Right click on (tx, ty): opens or closes doors. Returns 1 if the world changed.
int edit_interact(World *w, Player *p, int tx, int ty);

// For the NPC code: open (open = 1) or close a door at (x, y), or break a block.
int edit_door(World *w, int open, int x, int y, int direction);
int edit_kill_tile(World *w, int x, int y);
extern int edit_no_drop;                            // set: edit_kill_tile leaves no item (WorldGen.KillTile's noItem)
// For projectiles: sand balls landing, bombs breaking walls
int edit_place_tile(World *w, int x, int y, int type);
int edit_kill_wall(World *w, int x, int y);

#endif
