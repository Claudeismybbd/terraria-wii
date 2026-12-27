// TerraView - runtime for the block-shaping code converted from Terraria 1.0.6.1.
//
// Terraria doesn't save how plain blocks (dirt, stone...) join their neighbors;
// the game works it out after loading (WorldGen.TileFrame / WallFrame).
// tileframe_gen.c is that code converted to C. It works on "VTile"s: full-size
// copies of the packed tiles around the area being drawn.
#ifndef TERRAVIEW_FRAME_RT_H
#define TERRAVIEW_FRAME_RT_H

#include <stdlib.h>
#include "world.h"

typedef struct {
	int active, type, frameX, frameY, frameNumber;
	int wall, wallFrameX, wallFrameY, wallFrameNumber;
	int liquid, lava, lighted, checkingLiquid, skipLiquid;
	int wx, wy;                 // which world tile this is (game code that writes back)
} VTile;

typedef struct { int X, Y, Width, Height; } Rect;

#define TF_MAX_DEPTH 256   // KillTile -> SquareTileFrame -> TileFrame -> KillTile ... (falling trees)
extern int tf_depth;
extern VTile g_dummy_tile;

VTile *vt_get(int x, int y);
int  rand_next(int lo, int hi);
void rand_seed_tile(int x, int y);

// Converted game functions (tileframe_gen.c), all returning int (0 for the game's void ones)
int tf_TileFrame(int i, int j, int resetFrame, int noBreak);
int tf_WallFrame(int i, int j, int resetFrame);
int tf_KillTile(int i, int j, int fail, int effectOnly, int noItem);
int tf_PlaceTile(int i, int j, int type, int mute, int forced, int plr, int style);
int tf_KillWall(int i, int j, int fail);
int tf_PlaceWall(int i, int j, int type, int mute);
int tf_SquareTileFrame(int i, int j, int resetFrame);
int tf_OpenDoor(int i, int j, int direction);
int tf_CloseDoor(int i, int j, int forced);

// Hooks the converted code calls instead of the game's projectile and collision code
int rt_new_projectile(double x, double y, double vx, double vy, int type, int damage, double knockBack, int owner);
int rt_empty_tile(int i, int j, int ignoreTiles);
// Item.NewItem: called when a block or furniture drops an item (pixel coords). Goes to rt_item_hook.
int rt_new_item(int x, int y, int w, int h, int type, int stack, int noBroadcast);
extern int (*rt_item_hook)(int x, int y, int w, int h, int type, int stack);
// Chest.CreateChest / DestroyChest on the world being edited
int rt_create_chest(int x, int y);
// Liquid.AddWater from block changes: queued, and handed to the liquid code after the edit
void rt_add_water(int x, int y);
// Dust.NewDust from the block code (position kept in rt_vx / rt_vy by "new Vector2")
extern double rt_vx, rt_vy;
int rt_new_dust(double x, double y, int w, int h, int type, double sx, double sy, int alpha, const void *color,
                double scale);
void rt_sound(int type, int x, int y, int style);   // Main.PlaySound
int  rt_take_water(int *x, int *y);
int rt_destroy_chest(int x, int y);
// Rectangle (in pixels) that blocks placing solid tiles: the player's hitbox
extern float rt_block_x, rt_block_y, rt_block_w, rt_block_h;

// Fill the block property tables (call once at startup)
void frame_tables_init(void);

// Block property tables from Main.Initialize in 1.0.6.1
extern unsigned char tileSolid[256], tileNoAttach[256], tileStone[256],
	tileMergeDirt[256], tileFrameImportant[256], tileAlch[256], tileSolidTop[256], tileTable[256];

// Frames the converted code works out for one area of the world.
typedef struct {
	int x0, y0, w, h;        // area in tiles
	VTile *v;                // (w + 2*FRAME_MARGIN) x (h + 2*FRAME_MARGIN)
	int cap;
} FrameWindow;

#define FRAME_MARGIN 3

// Work out block and wall frames for the tiles in [x0, x0+w) x [y0, y0+h).
// Results: frame_at(fw, x, y) for any tile in that area.
int  frame_window_scroll(FrameWindow *fw, const World *world, int x0, int y0);
void frame_window(FrameWindow *fw, const World *world, int x0, int y0, int w, int h);
// Editing: copy an area of the world into the window, let the converted
// KillTile / PlaceTile etc. change it, then write the changes back.
void frame_edit_begin(FrameWindow *fw, World *world, int x0, int y0, int w, int h);
int  frame_edit_end(FrameWindow *fw, World *world);   // returns how many tiles changed

static inline VTile *frame_at(FrameWindow *fw, int x, int y) {
	int W = fw->w + 2 * FRAME_MARGIN;
	return &fw->v[(y - fw->y0 + FRAME_MARGIN) * W + (x - fw->x0 + FRAME_MARGIN)];
}

#endif
