// TerraView - looking up items by name (1.0.6.1 saves items by name, not number).
#include <string.h>
#include "items.h"

#define HASH_SIZE 1024
static int16_t hash_tab[HASH_SIZE];
static int hash_ready;

static unsigned name_hash(const char *s) {
	unsigned h = 2166136261u;
	while (*s) h = (h ^ (uint8_t)*s++) * 16777619u;
	return h & (HASH_SIZE - 1);
}

// The real one, from Terraria 1.0.0.0 (item 126 there, Item.SetDefaults; removed by 1.0.6.1),
// with its own picture (Item_126 of 1.0.0.0, packed as item 382).
const ItemDef item_zapinator = {
	.type = ITEM_ZAPINATOR, .name = "Zapinator", .maxStack = 1,
	.createTile = -1, .createWall = -1, .headSlot = -1, .bodySlot = -1, .legSlot = -1,   // (0 is dirt, and real armor)
	.useStyle = 5, .useTime = 8, .useAnimation = 8,
	.autoReuse = 1, .width = 24, .height = 28, .damage = 50, .knockBack = 3, .shoot = 20, .shootSpeed = 12,
	.noMelee = 1, .scale = 0.8f, .rare = 4, .value = 0, .useSound = 12,
};

int item_find(const char *name) {
	if (!name || !name[0]) return 0;
	if (!strcmp(name, item_zapinator.name)) return ITEM_ZAPINATOR;
	if (!hash_ready) {
		memset(hash_tab, 0, sizeof hash_tab);
		for (int i = 1; i < item_def_count; i++) {
			if (!item_defs[i].name || !item_defs[i].name[0]) continue;
			unsigned h = name_hash(item_defs[i].name);
			while (hash_tab[h]) {
				if (!strcmp(item_defs[hash_tab[h]].name, item_defs[i].name)) break;   // first one wins
				h = (h + 1) & (HASH_SIZE - 1);
			}
			if (!hash_tab[h]) hash_tab[h] = (int16_t)i;
		}
		hash_ready = 1;
	}
	unsigned h = name_hash(name);
	while (hash_tab[h]) {
		if (!strcmp(item_defs[hash_tab[h]].name, name)) return hash_tab[h];
		h = (h + 1) & (HASH_SIZE - 1);
	}
	return 0;
}

int str_read(const uint8_t *d, long len, char *out, int outSize) {
	long n = 0, pos = 0;
	int shift = 0;
	for (;;) {
		if (pos >= len || shift > 28) return -1;
		uint8_t c = d[pos++];
		n |= (long)(c & 127) << shift;
		shift += 7;
		if (c < 128) break;
	}
	if (n < 0 || pos + n > len) return -1;
	int k = n < outSize - 1 ? (int)n : outSize - 1;
	memcpy(out, d + pos, k);
	out[k] = 0;
	return (int)(pos + n);
}

int str_write(uint8_t *d, const char *s) {
	unsigned n = (unsigned)strlen(s);
	int pos = 0;
	while (n >= 128) { d[pos++] = (uint8_t)(n | 128); n >>= 7; }
	d[pos++] = (uint8_t)n;
	n = (unsigned)strlen(s);
	memcpy(d + pos, s, n);
	return pos + (int)n;
}
