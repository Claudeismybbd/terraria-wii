// TerraView - what to draw for an area of the world, as a list of sprites.
// The rules follow Terraria 1.0.6.1's Main.DrawWalls / DrawTiles / DrawWater.
// The list doesn't depend on the Wii, so it can also be checked on PC.
#ifndef TERRAVIEW_SCENE_H
#define TERRAVIEW_SCENE_H

#include <stdint.h>
#include "world.h"
#include "frame_rt.h"

// Texture groups, same numbers as the "kind" in terraview.pak
enum { TEX_TILE = 0, TEX_WALL = 1, TEX_PLAYER = 2, TEX_HAIR = 3, TEX_MISC = 4, TEX_COLOR = 255 };
// TEX_MISC ids
enum { MISC_WATER = 0, MISC_LAVA = 1, MISC_TREE_TOPS = 2, MISC_TREE_BRANCHES = 5, MISC_SHROOM_TOPS = 8,
       MISC_CURSOR = 9, MISC_INV_BACK = 10,
       MISC_INV_BACK2 = 11,   // Inventory_Back2..10 are 11..19: 2 bank, 3 armor, 4 crafting, 5 chest, 7 trash, 9 ammo
       MISC_HEART = 20, MISC_TRASH = 21,
       MISC_CHAIN = 22,       // Chain, Chain2..Chain6 are 22..27
       MISC_MANA = 28, MISC_DUST = 29 };

typedef struct {
	uint8_t  kind, id;          // texture (kind TEX_COLOR = plain rectangle in `color`)
	int16_t  sx, sy, sw, sh;    // part of the texture, in pixels
	int32_t  dx, dy;            // where it goes, in world pixels (tile x * 16, ...)
	int16_t  dw, dh;            // size in world pixels (same as sw, sh: the game draws at 1:1)
	uint32_t color;             // tint 0xRRGGBBAA (0xFFFFFFFF = as is)
	int16_t  tx, ty;            // tile whose light it takes (Lighting.GetColor(x, y) in the game)
} Sprite;

typedef struct {
	Sprite *s;
	int count, cap;
} SpriteList;

// Build the sprites for the framed window fw (walls, blocks, tree tops and branches,
// mushroom caps) and, separately, the liquids, which go on top of the player.
void scene_build(const World *w, FrameWindow *fw, SpriteList *back, SpriteList *liquids);
void scene_build_liquids(const World *w, FrameWindow *fw, SpriteList *liquids);

#endif
