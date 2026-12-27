// TerraView - making new worlds with Terraria 1.0.6.1's own generator (converted to C)
#ifndef TERRAVIEW_WORLDGEN_H
#define TERRAVIEW_WORLDGEN_H
#include <stddef.h>

typedef void (*wg_status_fn)(const char *text);   // "Generating world terrain: 45%"...

typedef struct { const char *name; int width, height; } WorldSize;
extern const WorldSize wg_sizes[4];                // Tiny (the phone version's), Small, Medium, Large

// Generate a world. seed > 0 picks the world (same seed, same world). Returns 0 if out of memory.
int  worldgen_generate(int width, int height, int seed, wg_status_fn status);
// Write the generated world as a 1.0.6.1 .wld file (WorldGen.saveWorld's layout).
int  worldgen_save(const char *path, const char *name, wg_status_fn status);
void worldgen_free(void);

// How the tiles are kept while generating (worldgen_tiles.c):
//   EXACT  8 bytes a tile; the same world as Terraria 1.0.6.1 for the same seed
//   PACKED 3.5 bytes a tile; still the same world (Medium on the Wii)
//   PACKED_LOSSY 2 bytes a tile; a valid world, a little different from the game's (Large)
enum { WG_MODE_EXACT = 0, WG_MODE_PACKED = 1, WG_MODE_PACKED_LOSSY = 2 };
extern int wg_lossy;           // the last world was made with PACKED_LOSSY
extern int wg_mode;
extern long wg_overflow;
int  worldgen_generate_mode(int width, int height, int seed, int mode, wg_status_fn status);  // mode -1: auto
// Wii: generate into this block (the one set aside for the world grid) instead of malloc.
void worldgen_set_memory(void *block, size_t size);
// Wii: memory for the side tables and the game's small arrays (NULL: use malloc).
void worldgen_set_scratch(void *block, size_t size);
#endif
