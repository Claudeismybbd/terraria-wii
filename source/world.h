// TerraView - Terraria 1.0.6.1 world loader
// Format taken from WorldGen.loadWorld in Terraria 1.0.6.1 (world release 22).
#ifndef TERRAVIEW_WORLD_H
#define TERRAVIEW_WORLD_H

#include <stdint.h>
#include <stdio.h>
#include "items.h"

#define WORLD_RELEASE 22    // the release number 1.0.6.1 writes into world files

// One packed tile = 2 bytes (16 bits). 1.0.6.1 has 107 block types and 21 wall types.
//   bits 0-6   block type (0-106), or TILE_NONE (127) for empty
//   bit  7     liquid is lava (otherwise water)
//   bits 8-12  wall type (0 = no wall, 1-20)
//   bits 13-15 liquid level 0-7 (0 = no liquid; the game stores 0-255)
// A large world (8400 x 2400) packs into about 38.5 MB this way, which fits the Wii.
typedef uint16_t Tile;

#define TILE_NONE 127

static inline int tile_type(Tile t)   { return t & 0x7F; }
static inline int tile_lava(Tile t)   { return (t >> 7) & 1; }
static inline int tile_wall(Tile t)   { return (t >> 8) & 0x1F; }
static inline int tile_liquid(Tile t) { return (t >> 13) & 7; }

#define MAX_CHESTS  1000
#define CHEST_ITEMS 20

typedef struct {
	int  active;
	int  x, y;                      // top-left tile of the 2 x 2 chest
	Slot item[CHEST_ITEMS];
} Chest;

#define MAX_TOWN 32
#define MAX_SIGNS 1000
#define SIGN_TEXT 512

typedef struct {                    // a sign's text (Main.sign): the top-left tile of the sign
	int  x, y;
	char *text;                     // NULL: no sign in this slot
} WSign;

typedef struct {                    // a town NPC as saved in the world (name, where, its home)
	char  name[32];
	float x, y;
	int   homeless, homeX, homeY;
} TownSave;

typedef struct {
	int32_t release;
	char    name[128];
	int32_t worldID;
	int32_t width, height;          // in tiles (maxTilesX, maxTilesY)
	int32_t spawnX, spawnY;
	double  worldSurface, rockLayer;
	double  time;                   // ticks into the current day or night (60 per second)
	int32_t dayTime, bloodMoon;
	int32_t moonPhase, dungeonX, dungeonY;
	uint8_t downedBoss[3];
	uint8_t shadowOrbSmashed, spawnMeteor, shadowOrbCount;   // orbs broken (a meteor comes after)
	WSign  *signs;                  // MAX_SIGNS
	uint8_t *lit;                   // the saved "lighted" flag, 1 bit per tile (x * height + y);
	                                // the lighting code uses it to tell open sky from caves
	// Kept from the file so saving writes everything back unchanged:
	uint8_t *header; long headerLen;   // everything before the tiles
	long     timeOffset;               // where time / dayTime / bloodMoon sit in the header
	uint8_t *tail;   long tailLen;     // chests, signs, NPCs and the closing name/ID
	Chest   *chests;                   // MAX_CHESTS, read from the start of the tail
	long     chestsEnd;                // where the chests end inside tail (signs follow)
	long     npcsStart, npcsEnd;       // the town NPC list inside tail
	TownSave towns[MAX_TOWN];          // town NPCs: read from the file, written back when saving
	int      ntowns;
	Tile   *tiles;                  // width*height, column by column (x major), like the file
	uint32_t frameTiles;            // tiles that had frame data (furniture etc.), not kept yet
	long     tilesEnd;              // file offset right after the tile data
	// Saved frames of furniture-type blocks (chests, doors, trees, plants...),
	// kept in a short list because only a few percent of tiles have them.
	uint32_t *frameIndex;           // x * height + y, in increasing order
	int16_t  *frameXY;              // frameX, frameY pairs
	uint32_t  frameCount, frameCap;
} World;

// Sign.ReadSign: the sign covering tile (x, y) (making one if it has none yet), or -1.
int  world_read_sign(World *w, int x, int y);
void world_set_sign_text(World *w, int i, const char *text);

// Chest whose top-left tile is (x, y), or -1.
int world_find_chest(const World *w, int x, int y);

static inline Tile world_tile(const World *w, int x, int y) {
	return w->tiles[(size_t)x * w->height + y];
}

static inline int world_lit(const World *w, int x, int y) {
	size_t i = (size_t)x * w->height + y;
	return (w->lit[i >> 3] >> (i & 7)) & 1;
}
static inline void world_set_lit(World *w, int x, int y) {
	size_t i = (size_t)x * w->height + y;
	w->lit[i >> 3] |= (uint8_t)(1 << (i & 7));
}

// Saved frame of the tile at (x, y), if it has one. Returns 1 if found.
int world_saved_frame(const World *w, int x, int y, int *fx, int *fy);
// Change or remove the saved frame of (x, y). Returns 0 if out of memory.
int  world_set_saved_frame(World *w, int x, int y, int fx, int fy);
void world_remove_saved_frame(World *w, int x, int y);
static inline void world_set_tile(World *w, int x, int y, Tile t) {
	w->tiles[(size_t)x * w->height + y] = t;
}


// Optional progress callback: called with 0..100 while loading.
typedef void (*world_progress_fn)(int percent);

// Loads a 1.0.6.1 world file. Returns 0 on success, or a negative error code.
// On error, *err gets a short message.
int  world_load(const char *path, World *w, world_progress_fn progress, const char **err);
void world_free(World *w);

// Save in the 1.0.6.1 format: writes path.tmp, keeps the old file as path.bak,
// then puts the new file in place. Returns 0 on success.
int world_save(const World *w, const char *path, world_progress_fn progress, const char **err);

// Wii: set aside memory for the tile grid. Call once at startup, before anything else
// allocates. Returns how many bytes were set aside. On PC it does nothing.
size_t world_reserve_memory(size_t want);
// The block set aside above (NULL on PC). Free while no world is loaded: making a new
// world uses it for the generator's tiles.
void *world_reserved_block(size_t *size);
// A block taken straight from MEM2 for the rest of the run (NULL if no room, and on PC).
void *mem2_carve(size_t n);

// ---- exact liquid amounts ----
// The packed tile keeps only a level 0-7. The game's flowing water needs the real amount
// (0-255), so amounts that don't fit a level, and the two flags Liquid uses while a tile is
// in its update list, live in a hash table beside the tiles.
#define LIQ_CHECKING 1      // Tile.checkingLiquid
#define LIQ_SKIP     2      // Tile.skipLiquid
#define LIQ_LAVA     4      // Tile.lava on a tile with no liquid (the game keeps it; the packed tile can't)
static inline int liquid_level(int amount) { return amount <= 0 ? 0 : amount >= 255 ? 7 : 1 + amount * 6 / 255; }
static inline int liquid_canon(int level)  { return level <= 0 ? 0 : level >= 7 ? 255 : level * 36 + 3; }
int  world_liquid(const World *w, int x, int y);                  // amount 0-255
int  world_liquid_flags(const World *w, int x, int y);
// both at once (one lookup): returns the amount, puts the flags in *flags
int  world_liquid_full(const World *w, int x, int y, Tile t, int *flags);
void world_set_liquid(World *w, int x, int y, int amount, int lava);
void world_set_liquid_flags(World *w, int x, int y, int flags);
void world_liquid_clear(void);                                    // when a world is loaded or freed

// Writing a big file fast (see world.c). One at a time: they share a buffer.
typedef struct { int fd; uint8_t *buf; size_t n, cap; int bad; } Writer;
int  wr_open(Writer *o, const char *path);
void wr_flush(Writer *o);
int  wr_close(Writer *o);                     // 1 if everything was written
static inline void wr_u8(Writer *o, uint8_t v) {
	if (o->n == o->cap) wr_flush(o);
	o->buf[o->n++] = v;
}
void wr_i32(Writer *o, int32_t v);
void wr_bytes(Writer *o, const uint8_t *p, long len);

#endif
