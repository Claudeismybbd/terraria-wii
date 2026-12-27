// TerraView - crafting (Recipe.FindRecipes / Recipe.Create, Player.AdjTiles) from Terraria 1.0.6.1.
#ifndef TERRAVIEW_CRAFT_H
#define TERRAVIEW_CRAFT_H

#include "world.h"
#include "player.h"

#define MAX_AVAILABLE 300

typedef struct {
	int list[MAX_AVAILABLE];   // recipe numbers the player can make right now
	int count;
	uint8_t adjTile[128];      // crafting stations near the player
	int adjWater;
} CraftState;

// Look at the stations around the player and the inventory, like Recipe.FindRecipes.
void craft_find(CraftState *cs, const World *w, const Player *p);
// Make recipe r if it is still possible: takes the ingredients and puts the result
// on the cursor (held), like clicking a recipe in the game. Returns 1 if made.
int  craft_make(CraftState *cs, const World *w, Player *p, int r, Slot *held);

#endif
