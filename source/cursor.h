// TerraView - the console edition's cursor (Player.UpdateMouse / UpdateMouseSmart).
// Normal: a stick moves a cursor that stays with the player, inside the item's reach.
// Smart: the stick (or the Wii Remote pointer) only gives a direction; three rays from the
// player's hand find the block to mine, the tree to chop, the wall to hammer or the spot to
// place on, and the cursor snaps there.
#ifndef TERRAVIEW_CURSOR_H
#define TERRAVIEW_CURSOR_H
#include "world.h"
#include "player.h"

extern int cursor_smart;                   // the option in the pause menu

// Normal console cursor: move the offset from the player's centre by the stick (-1..1),
// clamped to reach. Returns the cursor in world pixels.
void cursor_console_move(const Player *p, float sx, float sy, float *wx, float *wy);
void cursor_console_reset(void);

// Smart cursor: (dx, dy) is the aim direction (any length, 0 = none: the facing direction).
// strength 0..1 says how far the aim reaches when nothing is found (the console's stick push).
// Returns 1 if it snapped onto a tile; the world-pixel cursor goes in wx, wy either way.
int  cursor_smart_find(const World *w, const Player *p, float dx, float dy, float strength, float *wx, float *wy);
#endif
