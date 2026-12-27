// TerraView - map colors for Terraria 1.0.6.1 blocks, walls and backgrounds.
// Block names come from the items that place them in 1.0.6.1; colors are picked
// to look like the in-game blocks. Change any value here to taste.

#include "colors.h"

#define RGB(r, g, b) (((uint32_t)(r) << 16) | ((uint32_t)(g) << 8) | (uint32_t)(b))

// Index = block type (0-106)
const uint32_t tile_colors[128] = {
	[0]   = RGB(151, 107,  75),  // Dirt
	[1]   = RGB(128, 128, 128),  // Stone
	[2]   = RGB( 28, 216,  94),  // Grass
	[3]   = RGB( 27, 197, 109),  // Small plants
	[4]   = RGB(253, 221,   3),  // Torch
	[5]   = RGB(151, 107,  75),  // Tree trunk (drawn like wood)
	[6]   = RGB(140, 101,  80),  // Iron Ore
	[7]   = RGB(150,  67,  22),  // Copper Ore
	[8]   = RGB(185, 164,  23),  // Gold Ore
	[9]   = RGB(185, 194, 195),  // Silver Ore
	[10]  = RGB(119, 105,  79),  // Closed door
	[11]  = RGB(119, 105,  79),  // Open door
	[12]  = RGB(174,  24,  69),  // Heart crystal
	[13]  = RGB(133, 213, 247),  // Bottle
	[14]  = RGB(191, 142, 111),  // Table
	[15]  = RGB(191, 142, 111),  // Chair
	[16]  = RGB(140, 130, 116),  // Anvil
	[17]  = RGB(144, 148, 144),  // Furnace
	[18]  = RGB(191, 142, 111),  // Work bench
	[19]  = RGB(191, 142, 111),  // Wood platform
	[20]  = RGB(163, 116,  81),  // Sapling
	[21]  = RGB(233, 207,  94),  // Chest
	[22]  = RGB( 98,  95, 167),  // Demonite Ore
	[23]  = RGB(141, 137, 223),  // Corrupt grass
	[24]  = RGB(122, 116, 218),  // Corrupt plants
	[25]  = RGB(109,  90, 128),  // Ebonstone
	[26]  = RGB(119, 101, 125),  // Demon altar
	[27]  = RGB(226, 196,  49),  // Sunflower
	[28]  = RGB(151,  79,  80),  // Pot
	[29]  = RGB(175, 105, 128),  // Piggy bank
	[30]  = RGB(170, 120,  84),  // Wood
	[31]  = RGB(141, 120, 168),  // Shadow orb
	[32]  = RGB(151, 135, 183),  // Corruption thorns
	[33]  = RGB(253, 221,   3),  // Candle
	[34]  = RGB(235, 166, 135),  // Copper chandelier
	[35]  = RGB(197, 216, 219),  // Silver chandelier
	[36]  = RGB(230, 89,   92),  // Gold chandelier
	[37]  = RGB(104,  86,  84),  // Meteorite
	[38]  = RGB(144, 148, 144),  // Gray brick
	[39]  = RGB(181,  62,  59),  // Red brick
	[40]  = RGB(146,  81,  68),  // Clay
	[41]  = RGB( 66,  84, 109),  // Blue brick (dungeon)
	[42]  = RGB(251, 235, 127),  // Chain lantern
	[43]  = RGB( 84, 100,  63),  // Green brick (dungeon)
	[44]  = RGB(107,  68,  99),  // Pink brick (dungeon)
	[45]  = RGB(185, 164,  23),  // Gold brick
	[46]  = RGB(185, 194, 195),  // Silver brick
	[47]  = RGB(150,  67,  22),  // Copper brick
	[48]  = RGB(128, 128, 128),  // Spike
	[49]  = RGB( 89, 201, 255),  // Water candle
	[50]  = RGB(170,  48, 114),  // Book
	[51]  = RGB(192, 202, 203),  // Cobweb
	[52]  = RGB( 23, 177,  76),  // Vines
	[53]  = RGB(255, 218,  56),  // Sand
	[54]  = RGB(200, 246, 254),  // Glass
	[55]  = RGB(191, 142, 111),  // Sign
	[56]  = RGB( 43,  40,  84),  // Obsidian
	[57]  = RGB( 68,  68,  76),  // Ash
	[58]  = RGB(142,  66,  66),  // Hellstone
	[59]  = RGB( 92,  68,  73),  // Mud
	[60]  = RGB(143, 215,  29),  // Jungle grass
	[61]  = RGB(135, 196,  26),  // Jungle plants
	[62]  = RGB(121, 176,  24),  // Jungle vines
	[63]  = RGB( 42, 130, 250),  // Sapphire
	[64]  = RGB(250,  41,  41),  // Ruby
	[65]  = RGB( 46, 239, 121),  // Emerald
	[66]  = RGB(240, 186,  29),  // Topaz
	[67]  = RGB(184,  69, 255),  // Amethyst
	[68]  = RGB(227, 245, 252),  // Diamond
	[69]  = RGB(190, 150,  92),  // Jungle thorns
	[70]  = RGB( 93, 127, 255),  // Mushroom grass
	[71]  = RGB(182, 175, 130),  // Glowing mushroom
	[72]  = RGB(182, 175, 130),  // Giant glowing mushroom
	[73]  = RGB( 27, 197, 109),  // Tall grass
	[74]  = RGB( 96, 197,  27),  // Tall jungle grass
	[75]  = RGB( 36,  36,  36),  // Obsidian brick
	[76]  = RGB(142,  66,  66),  // Hellstone brick
	[77]  = RGB(238,  85,  70),  // Hellforge
	[78]  = RGB(121, 110,  97),  // Clay pot
	[79]  = RGB(191, 142, 111),  // Bed
	[80]  = RGB( 73, 120,  17),  // Cactus
	[81]  = RGB(245, 133, 191),  // Coral
	[82]  = RGB(255, 120,   0),  // Herb (sprout)
	[83]  = RGB(255, 120,   0),  // Herb (grown)
	[84]  = RGB(255, 120,   0),  // Herb (blooming)
	[85]  = RGB(192, 192, 192),  // Tombstone
	[86]  = RGB(144, 148, 144),  // Loom
	[87]  = RGB(191, 142, 111),  // Piano
	[88]  = RGB(191, 142, 111),  // Dresser
	[89]  = RGB(191, 142, 111),  // Bench
	[90]  = RGB(144, 148, 144),  // Bathtub
	[91]  = RGB( 13,  88, 130),  // Banner
	[92]  = RGB(213, 229, 237),  // Lamp post
	[93]  = RGB(253, 221,   3),  // Tiki torch
	[94]  = RGB(191, 142, 111),  // Keg
	[95]  = RGB(255, 162,  31),  // Chinese lantern
	[96]  = RGB(144, 148, 144),  // Cooking pot
	[97]  = RGB(144, 148, 144),  // Safe
	[98]  = RGB(253, 221,   3),  // Skull lantern
	[99]  = RGB(144, 148, 144),  // Trash can
	[100] = RGB(253, 221,   3),  // Candelabra
	[101] = RGB(191, 142, 111),  // Bookcase
	[102] = RGB(229, 212,  73),  // Throne
	[103] = RGB(141,  98,  77),  // Bowl
	[104] = RGB(191, 142, 111),  // Grandfather clock
	[105] = RGB(144, 148, 144),  // Statue
	[106] = RGB(191, 142, 111),  // Sawmill
};

// Index = wall type (0-20). 0 means no wall.
const uint32_t wall_colors[32] = {
	[1]  = RGB( 52,  52,  52),  // Stone wall
	[2]  = RGB( 88,  61,  46),  // Dirt wall (natural)
	[3]  = RGB( 61,  58,  78),  // Ebonstone wall
	[4]  = RGB( 73,  51,  36),  // Wood wall
	[5]  = RGB( 52,  52,  52),  // Gray brick wall
	[6]  = RGB( 91,  30,  30),  // Red brick wall
	[7]  = RGB( 27,  31,  42),  // Blue dungeon wall
	[8]  = RGB( 31,  39,  26),  // Green dungeon wall
	[9]  = RGB( 41,  28,  36),  // Pink dungeon wall
	[10] = RGB( 74,  62,  12),  // Gold brick wall
	[11] = RGB( 46,  56,  59),  // Silver brick wall
	[12] = RGB( 75,  32,  11),  // Copper brick wall
	[13] = RGB( 67,  37,  37),  // Hellstone brick wall
	[14] = RGB( 15,  15,  15),  // Obsidian wall
	[15] = RGB( 52,  43,  45),  // Mud wall
	[16] = RGB( 88,  61,  46),  // Dirt wall
	[17] = RGB( 27,  31,  42),  // Blue brick wall
	[18] = RGB( 31,  39,  26),  // Green brick wall
	[19] = RGB( 41,  28,  36),  // Pink brick wall
	[20] = RGB( 15,  15,  15),  // Obsidian brick wall
};

const uint32_t color_water = RGB(  9,  61, 191);
const uint32_t color_lava  = RGB(253,  32,   3);

// Background behind empty tiles, by depth
uint32_t background_color(const World *w, int y) {
	if (y < (int)w->worldSurface) {
		// sky: lighter near the ground
		int t = (int)(y * 255 / (w->worldSurface > 1 ? w->worldSurface : 1));
		return RGB(50 + t * 82 / 255, 120 + t * 70 / 255, 200 + t * 40 / 255);
	}
	if (y < (int)w->rockLayer)  return RGB( 88,  61,  46);   // underground dirt
	if (y < w->height - 204)    return RGB( 74,  67,  60);   // caverns
	return RGB( 51,   0,   0);                               // underworld
}

static uint32_t blend(uint32_t a, uint32_t b, int amount /*0-256*/) {
	int ar = (a >> 16) & 255, ag = (a >> 8) & 255, ab = a & 255;
	int br = (b >> 16) & 255, bg = (b >> 8) & 255, bb = b & 255;
	return RGB(ar + ((br - ar) * amount >> 8),
	           ag + ((bg - ag) * amount >> 8),
	           ab + ((bb - ab) * amount >> 8));
}

uint32_t tile_color(const World *w, int x, int y) {
	Tile t = world_tile(w, x, y);
	int type = tile_type(t);
	if (type != TILE_NONE) return tile_colors[type];
	uint32_t c = tile_wall(t) ? wall_colors[tile_wall(t)] : background_color(w, y);
	int level = tile_liquid(t);
	if (level) c = blend(c, tile_lava(t) ? color_lava : color_water, 120 + level * 18);
	return c;
}
