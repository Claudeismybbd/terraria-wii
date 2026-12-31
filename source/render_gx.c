// TerraView - textured drawing with the Wii's GX graphics chip.
//
// Blocks are drawn from Tiles_N textures using the frames worked out by the
// converted TileFrame code; walls from Wall_N textures (frames are stored at
// half size, so they're doubled, the same as the game's wall drawing does).

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <malloc.h>
#include "world.h"
#include <gccore.h>
#include <ogc/lwp_watchdog.h>

#include "items.h"
#include "drops.h"
#include "npc.h"
#include "combat.h"
#include <math.h>
#include "render_gx.h"
#include "frame_rt.h"
#include "colors.h"
#include "player.h"
#include "scene.h"
#include "light.h"

#define FIFO_SIZE (256 * 1024)

static GXRModeObj *mode;
static int efb_w, efb_h;
static GXRModeObj *out_mode;
static int out_half;                       // 240p
int gx_filter;
static void output_setup(void);

typedef struct {
	int loaded;
	int w, h, pw, ph;
	GXTexObj obj;
const void *pixels; } Tex;

static Tex tile_tex[128], wall_tex[32];
static Tex player_tex[16], hair_tex[48];   // player body parts, hairstyles (pak kinds 2 and 3)
static Tex misc_tex[32];                   // liquids, tree tops and branches, mushroom caps, UI (kind 4)
static Tex item_tex[ITEM_ALL];             // item icons (kind 5)
static Tex npc_tex[80];                    // NPC sheets (kind 6)
static Tex proj_tex[64];                   // projectiles (kind 7)
static Tex gore_tex[99];
static Tex ui_tex[96];                     // console-edition menu pictures (kind 9, ui_console.pak)
static int ui_count;                   // gore (kind 8): body pieces
static Tex white_tex;
static char pak_path[256];            // where the pictures came from (to read them back)
static int tex_count;
static u16 white_pixels[16] ATTRIBUTE_ALIGN(32);

// The GPU reads its commands from a queue (FIFO_SIZE). If the CPU got a whole queue ahead it would
// write over commands that aren't read yet, and the GPU would crash on the garbage. So a marker goes
// in every 16 KB, and drawing waits while the last marker the GPU reached is too far behind.
#define MARK_EVERY (16 * 1024)
#define MARKS_AHEAD ((FIFO_SIZE - 96 * 1024) / MARK_EVERY)
static u32 queued;
static u16 mark;
unsigned perf_time[PERF_COUNT];
void perf_mark(int part) {
	static u32 last;
	u32 now = gettick();
	perf_time[part] += now - last;
	last = now;
}

static void begin_quads(int vertices) {
	queued += vertices * 20 + 200;               // 20 bytes a vertex, plus texture and state changes
	while (queued >= MARK_EVERY) {
		queued -= MARK_EVERY;
		mark++;
		if (queued < MARK_EVERY) GX_SetDrawSync(mark);
	}
	while ((u16)(mark - GX_GetDrawSync()) > MARKS_AHEAD && (u16)(mark - GX_GetDrawSync()) < 0x8000) LWP_YieldThread();
	GX_Begin(GX_QUADS, GX_VTXFMT0, vertices);
}


void gx_init(GXRModeObj *rmode, void *first_fb) {
	mode = rmode;
	// The command buffer must be used through uncached memory (K1); with the
	// cache, stale cache lines can be written back over GPU commands.
	void *fifo = MEM_K0_TO_K1(memalign(32, FIFO_SIZE));
	memset(fifo, 0, FIFO_SIZE);
	GX_Init(fifo, FIFO_SIZE);
	GX_SetDrawSync(0);

	GXColor clear = { 0, 0, 0, 255 };
	GX_SetCopyClear(clear, 0x00FFFFFF);
	efb_w = rmode->fbWidth;
	efb_h = rmode->efbHeight;
	GX_SetViewport(0, 0, efb_w, efb_h, 0, 1);
	f32 yscale = GX_GetYScaleFactor(rmode->efbHeight, rmode->xfbHeight);
	u32 xfb_h = GX_SetDispCopyYScale(yscale);
	GX_SetScissor(0, 0, efb_w, efb_h);
	GX_SetDispCopySrc(0, 0, efb_w, efb_h);
	GX_SetDispCopyDst(efb_w, xfb_h);
	GX_SetCopyFilter(rmode->aa, rmode->sample_pattern, GX_TRUE, rmode->vfilter);
	GX_SetFieldMode(rmode->field_rendering,
	                (rmode->viHeight == 2 * rmode->xfbHeight) ? GX_ENABLE : GX_DISABLE);
	GX_SetPixelFmt(GX_PF_RGB8_Z24, GX_ZC_LINEAR);
	GX_SetCullMode(GX_CULL_NONE);
	GX_CopyDisp(first_fb, GX_TRUE);
	GX_SetDispCopyGamma(GX_GM_1_0);
	out_mode = rmode;

	// one vertex format for everything: 2D position, color, texture coordinate
	GX_ClearVtxDesc();
	GX_SetVtxDesc(GX_VA_POS, GX_DIRECT);
	GX_SetVtxDesc(GX_VA_CLR0, GX_DIRECT);
	GX_SetVtxDesc(GX_VA_TEX0, GX_DIRECT);
	GX_SetVtxAttrFmt(GX_VTXFMT0, GX_VA_POS, GX_POS_XY, GX_F32, 0);
	GX_SetVtxAttrFmt(GX_VTXFMT0, GX_VA_CLR0, GX_CLR_RGBA, GX_RGBA8, 0);
	GX_SetVtxAttrFmt(GX_VTXFMT0, GX_VA_TEX0, GX_TEX_ST, GX_F32, 0);

	GX_SetNumChans(1);
	// take color and alpha from each vertex, no lighting
	GX_SetChanCtrl(GX_COLOR0A0, GX_DISABLE, GX_SRC_VTX, GX_SRC_VTX, 0, GX_DF_NONE, GX_AF_NONE);
	GX_SetNumTexGens(1);
	GX_SetTexCoordGen(GX_TEXCOORD0, GX_TG_MTX2x4, GX_TG_TEX0, GX_IDENTITY);
	GX_SetNumTevStages(1);
	GX_SetTevOrder(GX_TEVSTAGE0, GX_TEXCOORD0, GX_TEXMAP0, GX_COLOR0A0);
	GX_SetTevOp(GX_TEVSTAGE0, GX_MODULATE);

	Mtx44 proj;
	guOrtho(proj, 0, efb_h, 0, efb_w, 0, 300);
	GX_LoadProjectionMtx(proj, GX_ORTHOGRAPHIC);
	Mtx view;
	guMtxIdentity(view);
	guMtxTransApply(view, view, 0, 0, -10);
	GX_LoadPosMtxImm(view, GX_PNMTX0);

	GX_SetZMode(GX_FALSE, GX_ALWAYS, GX_FALSE);
	GX_SetBlendMode(GX_BM_BLEND, GX_BL_SRCALPHA, GX_BL_INVSRCALPHA, GX_LO_CLEAR);
	GX_SetAlphaCompare(GX_GREATER, 0, GX_AOP_AND, GX_ALWAYS, 0);
	GX_SetColorUpdate(GX_TRUE);
	GX_SetAlphaUpdate(GX_FALSE);

	// plain white texture for solid-color quads
	for (int i = 0; i < 16; i++) white_pixels[i] = 0xFFFF;
	DCFlushRange(white_pixels, sizeof white_pixels);
	GX_InitTexObj(&white_tex.obj, white_pixels, 4, 4, GX_TF_RGB5A3, GX_CLAMP, GX_CLAMP, GX_FALSE);
	white_tex.loaded = 1;
	white_tex.w = white_tex.h = white_tex.pw = white_tex.ph = 4;
	gx_set_output(rmode, 0);
}

static u32 rd32(const u8 *p) { return ((u32)p[0] << 24) | ((u32)p[1] << 16) | ((u32)p[2] << 8) | p[3]; }
static u16 rd16(const u8 *p) { return (u16)((p[0] << 8) | p[1]); }

// Read a TVPK file into memory (32-byte aligned, flushed for the GPU). NULL if it isn't one.
static u8 *read_pak(const char *path, long *size_out) {
	FILE *f = fopen(path, "rb");
	if (!f) return NULL;
	fseek(f, 0, SEEK_END);
	long size = ftell(f);
	fseek(f, 0, SEEK_SET);
	// Big files (the 16 MB game pictures) go straight into MEM2, keeping the heap in MEM1
	int carved = 0;
	u8 *d = NULL;
	if (size > 4 * 1024 * 1024 && (d = (u8 *)mem2_carve(size))) carved = 1;
	else d = (u8 *)memalign(32, size);
	if (!d || fread(d, 1, size, f) != (size_t)size || memcmp(d, "TVPK", 4)) {
		fclose(f);
		if (!carved) free(d);          // (a carved block can't be given back; it's re-used next time)
		return NULL;
	}
	fclose(f);
	DCFlushRange(d, size);
	*size_out = size;
	return d;
}

// The optional console-edition menu pictures (tools/make_ui_pack.py)
int gx_load_ui_pack(const char *path) {
	static u8 *ui_data;
	if (ui_data) return ui_count;
	long size;
	ui_data = read_pak(path, &size);
	if (!ui_data) return 0;
	u32 count = rd32(ui_data + 4);
	for (u32 i = 0; i < count; i++) {
		const u8 *e = ui_data + 8 + i * 16;
		int kind = e[0], id = e[1] | (rd16(e + 10) << 8);
		if (kind != 9 || id >= 96) continue;
		Tex *t = &ui_tex[id];
		t->w = rd16(e + 2); t->h = rd16(e + 4);
		t->pw = rd16(e + 6); t->ph = rd16(e + 8);
		u32 off = rd32(e + 12);
		if (off + (u32)t->pw * t->ph * 2 > (u32)size) continue;
		t->pixels = ui_data + off;
		GX_InitTexObj(&t->obj, ui_data + off, t->pw, t->ph, GX_TF_RGB5A3, GX_CLAMP, GX_CLAMP, GX_FALSE);
		int smooth = id >= 40;                        // the Wii U button icons are drawn shrunk: filter them
		GX_InitTexObjLOD(&t->obj, smooth ? GX_LINEAR : GX_NEAR, smooth ? GX_LINEAR : GX_NEAR, 0, 0, 0, GX_FALSE, GX_FALSE, GX_ANISO_1);
		t->loaded = 1;
		ui_count++;
	}
	GX_InvalidateTexAll();
	return ui_count;
}

// ---- armor pictures (armor.pak, kind 10: head n, body 100+n, legs 200+n, arm 300+n) ----
// 72 sheets would take 6 MB, so only the pieces being worn are read from the card, when needed.
static char armor_path[96];
static u32 armor_count;
static u8 *armor_dir;                              // the pak's entry table
typedef struct { int key, used; u8 *data; Tex t; } ArmorSlot;
static ArmorSlot armor_cache[8];
static int armor_clock;

int gx_set_armor_pack(const char *path) {
	FILE *f = fopen(path, "rb");
	if (!f) return 0;
	u8 head[8];
	if (fread(head, 1, 8, f) != 8 || memcmp(head, "TVPK", 4)) { fclose(f); return 0; }
	armor_count = rd32(head + 4);
	armor_dir = (u8 *)malloc(armor_count * 16);
	if (!armor_dir || fread(armor_dir, 16, armor_count, f) != armor_count) { fclose(f); free(armor_dir); armor_dir = NULL; return 0; }
	fclose(f);
	snprintf(armor_path, sizeof armor_path, "%s", path);
	return 1;
}

static const Tex *armor_tex(int key) {
	if (!armor_dir || key <= 0) return NULL;
	armor_clock++;
	for (int i = 0; i < 8; i++)
		if (armor_cache[i].key == key) { armor_cache[i].used = armor_clock; return armor_cache[i].t.loaded ? &armor_cache[i].t : NULL; }
	const u8 *e = NULL;
	for (u32 i = 0; i < armor_count; i++) {
		const u8 *d = armor_dir + i * 16;
		if (d[0] == 10 && (d[1] | (rd16(d + 10) << 8)) == key) { e = d; break; }
	}
	int k = 0;                                         // the least recently used slot
	for (int i = 1; i < 8; i++) if (armor_cache[i].used < armor_cache[k].used) k = i;
	ArmorSlot *c = &armor_cache[k];
	free(c->data);
	memset(c, 0, sizeof *c);
	c->key = key;
	c->used = armor_clock;
	if (!e) return NULL;                               // not in the pak: remembered as missing
	u32 pw = rd16(e + 6), ph = rd16(e + 8), off = rd32(e + 12), n = pw * ph * 2;
	FILE *f = fopen(armor_path, "rb");
	if (!f) return NULL;
	c->data = (u8 *)memalign(32, n);
	if (!c->data || fseek(f, off, SEEK_SET) || fread(c->data, 1, n, f) != n) { fclose(f); free(c->data); c->data = NULL; return NULL; }
	fclose(f);
	DCFlushRange(c->data, n);
	Tex *t = &c->t;
	t->w = rd16(e + 2); t->h = rd16(e + 4); t->pw = pw; t->ph = ph;
	GX_InitTexObj(&t->obj, c->data, pw, ph, GX_TF_RGB5A3, GX_CLAMP, GX_CLAMP, GX_FALSE);
	GX_InitTexObjLOD(&t->obj, GX_NEAR, GX_NEAR, 0, 0, 0, GX_FALSE, GX_FALSE, GX_ANISO_1);
	t->loaded = 1;
	GX_InvalidateTexAll();
	return t;
}

// The game pictures (terraview.pak, 16 MB) are kept outside the heap, taken straight from the
// Wii's memory banks: as much as fits in MEM2 (after the world block), the rest in MEM1, cut
// between two pictures. Through malloc they would push the heap out of MEM1 for good (libogc
// moves the heap to MEM2 when one request doesn't fit and stays there), stranding ~15 MB.
static long pak_size;
static u8 *pakA, *pakB;                  // file bytes [0, pak_split) and [pak_split, pak_size)
static u32 pak_split;
static inline u8 *pak_at(u32 off) { return off < pak_split ? pakA + off : pakB + (off - pak_split); }
static int setup_textures(long size);

static void *carve(int bank, size_t n) {          // take n bytes from the start of a free arena
	uintptr_t lo = ((uintptr_t)(bank == 1 ? SYS_GetArena1Lo() : SYS_GetArena2Lo()) + 31) & ~(uintptr_t)31;
	uintptr_t hi = (uintptr_t)(bank == 1 ? SYS_GetArena1Hi() : SYS_GetArena2Hi());
	n = (n + 31) & ~(size_t)31;
	if (hi < lo || hi - lo < n) return NULL;
	if (bank == 1) SYS_SetArena1Lo((void *)(lo + n)); else SYS_SetArena2Lo((void *)(lo + n));
	return (void *)lo;
}
static size_t arena_free(int bank) {
	uintptr_t lo = ((uintptr_t)(bank == 1 ? SYS_GetArena1Lo() : SYS_GetArena2Lo()) + 31) & ~(uintptr_t)31;
	uintptr_t hi = (uintptr_t)(bank == 1 ? SYS_GetArena1Hi() : SYS_GetArena2Hi());
	return hi > lo ? (hi - lo) & ~(size_t)31 : 0;
}

static int read_range(FILE *f, u8 *dst, long from, long n) {
	if (!n) return 1;
	return fseek(f, from, SEEK_SET) == 0 && fread(dst, 1, (size_t)n, f) == (size_t)n;
}

int gx_load_textures(const char *path) {
	if (pakA || pakB) return tex_count;           // the memory is set aside once
	FILE *f = fopen(path, "rb");
	if (!f) return 0;
	fseek(f, 0, SEEK_END);
	long size = ftell(f);
	u8 head[8];
	if (size < 8 || !read_range(f, head, 0, 8) || memcmp(head, "TVPK", 4)) { fclose(f); return 0; }
	u32 count = rd32(head + 4);
	long dir_end = 8 + (long)count * 16;
	u8 *dir = (u8 *)malloc(dir_end);
	if (!dir || !read_range(f, dir, 0, dir_end)) { free(dir); fclose(f); return 0; }

	const size_t keep2 = 64 * 1024, keep1 = 6 * 1024 * 1024;   // room left for the system / heap
	size_t room2 = arena_free(2) > keep2 ? arena_free(2) - keep2 : 0;
	u32 split = 0;
	if ((size_t)size > room2) {
		// cut at the first picture that starts at or after (size - room2)
		u32 need = (u32)(size - room2), best = (u32)size;
		for (u32 i = 0; i < count; i++) {
			u32 off = rd32(dir + 8 + i * 16 + 12);
			if (off >= need && off < best) best = off;
		}
		split = best;
	}
	free(dir);
	u8 *a = NULL, *b = NULL;
	if (split && arena_free(1) >= split + keep1) a = (u8 *)carve(1, split);
	if (!split || a) b = (u8 *)carve(2, (size_t)size - split);
	if ((split && !a) || (!b && size > split)) {
		// doesn't fit outside the heap: the old way, one block from malloc
		a = (u8 *)memalign(32, size);
		b = NULL;
		split = (u32)size;
		if (!a) { fclose(f); return 0; }
	}
	if (!read_range(f, a, 0, split) || !read_range(f, b, split, size - split)) {
		fclose(f);
		if (split == (u32)size) free(a);
		return 0;
	}
	fclose(f);
	pakA = a; pakB = b; pak_split = split; pak_size = size;
	if (a) DCFlushRange(a, split);
	if (b) DCFlushRange(b, size - split);
	snprintf(pak_path, sizeof pak_path, "%s", path);
	return setup_textures(size);
}

static int setup_textures(long size) {
	u32 count = rd32(pak_at(4));
	for (u32 i = 0; i < count; i++) {
		const u8 *e = pak_at(8 + i * 16);
		int kind = e[0], id = e[1] | (rd16(e + 10) << 8);
		Tex *t = NULL;
		if (kind == 0 && id < 128) t = &tile_tex[id];
		else if (kind == 1 && id < 32) t = &wall_tex[id];
		else if (kind == 2 && id < 16) t = &player_tex[id];
		else if (kind == 3 && id < 48) t = &hair_tex[id];
		else if (kind == 4 && id < 32) t = &misc_tex[id];
		else if (kind == 5 && id < ITEM_ALL) t = &item_tex[id];
		else if (kind == 6 && id < 80) t = &npc_tex[id];
		else if (kind == 7 && id < 64) t = &proj_tex[id];
		else if (kind == 8 && id < 99) t = &gore_tex[id];
		if (!t) continue;
		t->w = rd16(e + 2); t->h = rd16(e + 4);
		t->pw = rd16(e + 6); t->ph = rd16(e + 8);
		u32 off = rd32(e + 12), len = (u32)t->pw * t->ph * 2;
		if (off + len > (u32)size) continue;
		if (off < pak_split && off + len > pak_split) continue;   // (never: the cut is between pictures)
		GX_InitTexObj(&t->obj, pak_at(off), t->pw, t->ph, GX_TF_RGB5A3, GX_CLAMP, GX_CLAMP, GX_FALSE);
		GX_InitTexObjLOD(&t->obj, GX_NEAR, GX_NEAR, 0, 0, 0, GX_FALSE, GX_FALSE, GX_ANISO_1);
		t->loaded = 1;
		tex_count++;
	}
	GX_InvalidateTexAll();
	return tex_count;
}

int gx_textures_loaded(void) { return tex_count; }

// Making a new world needs the memory the game pictures use. The generator borrows their
// block as its workspace (the menus only draw text), then the pictures are read back into
// the very same block, so the memory can't get split up in between.
static void clear_textures(void) {
	GX_DrawDone();                         // the GPU may still be reading them
	memset(tile_tex, 0, sizeof tile_tex); memset(wall_tex, 0, sizeof wall_tex);
	memset(player_tex, 0, sizeof player_tex); memset(hair_tex, 0, sizeof hair_tex);
	memset(misc_tex, 0, sizeof misc_tex); memset(item_tex, 0, sizeof item_tex);
	memset(npc_tex, 0, sizeof npc_tex); memset(proj_tex, 0, sizeof proj_tex);
	memset(gore_tex, 0, sizeof gore_tex);
	tex_count = 0;
}
void *gx_textures_borrow(size_t *size) {
	*size = 0;
	if (!pakA && !pakB) return NULL;
	clear_textures();
	// lend the bigger of the two parts
	size_t na = pakA ? pak_split : 0, nb = pakB ? (size_t)pak_size - pak_split : 0;
	*size = (na >= nb ? na : nb) & ~(size_t)31;
	return na >= nb ? pakA : pakB;
}
int gx_textures_return(void) {
	if ((!pakA && !pakB) || tex_count) return tex_count;
	FILE *f = fopen(pak_path, "rb");
	if (!f) return 0;
	int ok = read_range(f, pakA, 0, pak_split) && read_range(f, pakB, pak_split, pak_size - pak_split);
	fclose(f);
	if (!ok || memcmp(pak_at(0), "TVPK", 4)) return 0;
	if (pakA) DCFlushRange(pakA, pak_split);
	if (pakB) DCFlushRange(pakB, pak_size - pak_split);
	return setup_textures(pak_size);
}

// ---- quad helpers ----
static const Tex *bound;
static void bind(const Tex *t) {
	if (bound == t) return;
	GX_LoadTexObj((GXTexObj *)&t->obj, GX_TEXMAP0);
	bound = t;
}

static inline void quad(f32 x, f32 y, f32 w, f32 h, u32 rgba,
                        f32 s0, f32 t0, f32 s1, f32 t1) {
	u8 r = rgba >> 24, g = rgba >> 16, b = rgba >> 8, a = rgba;
	GX_Position2f32(x, y);         GX_Color4u8(r, g, b, a); GX_TexCoord2f32(s0, t0);
	GX_Position2f32(x + w, y);     GX_Color4u8(r, g, b, a); GX_TexCoord2f32(s1, t0);
	GX_Position2f32(x + w, y + h); GX_Color4u8(r, g, b, a); GX_TexCoord2f32(s1, t1);
	GX_Position2f32(x, y + h);     GX_Color4u8(r, g, b, a); GX_TexCoord2f32(s0, t1);
}

// Part of a sheet (in its pixels). The part is cut a hair smaller than it is: a real Wii rounds
// differently from Dolphin right at the edge, and would take the pink line between the frames.
static inline void sheet_quad(const Tex *t, f32 x, f32 y, f32 w, f32 h, u32 rgba, f32 sx, f32 sy, f32 sw, f32 sh, int flip) {
	f32 ex = w > 0 ? sw / w * 0.125f : 0, ey = h > 0 ? sh / h * 0.125f : 0;    // 1/8 of a screen pixel,
	if (ex < 0.1f) ex = 0.1f;                                                  // at least 1/10 of a picture pixel
	if (ey < 0.1f) ey = 0.1f;
	if (ex > sw * 0.25f) ex = sw * 0.25f;
	if (ey > sh * 0.25f) ey = sh * 0.25f;
#ifdef NO_INSET
	ex = ey = 0;
#endif
	f32 s0 = (sx + ex) / t->pw, s1 = (sx + sw - ex) / t->pw;
	f32 t0 = (sy + ey) / t->ph, t1 = (sy + sh - ey) / t->ph;
	if (flip) quad(x, y, w, h, rgba, s1, t0, s0, t1);
	else quad(x, y, w, h, rgba, s0, t0, s1, t1);
}

static inline u32 rgb_a(u32 rgb, u8 a) { return (rgb << 8) | a; }

// ---- per-frame state ----
static f32 liq_ox, liq_oy, liq_ts;
static FrameWindow fw;
static int last_x0 = -1, last_y0 = -1, last_w, last_h;
static const World *last_world;

// Lighting for the current view
static LightMap lmap;

static inline u32 lit_color(u32 rgba, float l) {
	if (l >= 1.0f) return rgba;
	if (l <= 0.0f) return rgba & 0xFF;
	u32 r = (u32)(((rgba >> 24) & 255) * l), g = (u32)(((rgba >> 16) & 255) * l), b = (u32)(((rgba >> 8) & 255) * l);
	return (r << 24) | (g << 16) | (b << 8) | (rgba & 255);
}

// Sprite lists for the current area (rebuilt when the area changes)
static SpriteList back_list, liquid_list;
static int scene_dirty = 1, liquid_dirty;
int view_x0, view_y0, view_x1, view_y1;     // tiles drawn last frame

static const Tex *sprite_tex(const Sprite *sp) {
	const Tex *t = NULL;
	switch (sp->kind) {
	case TEX_TILE: t = sp->id < 128 ? &tile_tex[sp->id] : NULL; break;
	case TEX_WALL: t = sp->id < 32 ? &wall_tex[sp->id] : NULL; break;
	case TEX_MISC: t = sp->id < 16 ? &misc_tex[sp->id] : NULL; break;
	}
	return (t && t->loaded) ? t : NULL;
}

// Plain color for sprites whose texture is missing (or TEX_COLOR ones)
static u32 sprite_fallback(const Sprite *sp) {
	if (sp->kind == TEX_COLOR) return sp->id >= 128 ? tile_colors[sp->id - 128] : wall_colors[sp->id & 31];
	if (sp->kind == TEX_TILE) return tile_colors[sp->id & 127];
	if (sp->kind == TEX_WALL) return wall_colors[sp->id & 31];
	if (sp->kind == TEX_MISC) return sp->id == MISC_LAVA ? color_lava : sp->id == MISC_WATER ? color_water : 0x208020;
	return 0xFF00FF;
}

// Main.mouseTextColor: the slow pulse used by glowing things (190..255)
static int mouse_text_color = 255, mouse_text_change = -4;
static const Player *view_player;     // whose potions show (Spelunker, Hunter); set by gx_draw_player

// Spelunker: ores, gems, chests, pots, life crystals and herbs (Main.DrawTiles, findTreasure)
static int treasure_tile(int t) {
	return t == 6 || t == 7 || t == 8 || t == 9 || t == 12 || t == 21 || t == 22 || t == 28 ||
	       (t >= 63 && t <= 68) || t == 82 || t == 83 || t == 84;
}
static u32 treasure_glow(u32 c) {
	u32 r = c >> 24, g = (c >> 16) & 255, b = (c >> 8) & 255;
	if (r < (u32)mouse_text_color / 2) r = mouse_text_color / 2;
	if (g < 70) g = 70;
	if (b < 210) b = 210;
	return (r << 24) | (g << 16) | (b << 8) | (c & 255);
}

// Draw a sprite list: world pixel (x, y) goes to screen (ox + x * scale, oy + y * scale).
static void draw_list(const SpriteList *l, f32 ox, f32 oy, f32 scale) {
	int spelunker = view_player && view_player->findTreasure && !view_player->dead;
	int i = 0;
	while (i < l->count) {
		const Sprite *first = &l->s[i];
		const Tex *t = sprite_tex(first);
		int key = first->kind * 256 + first->id;
		int j = i + 1;
		while (j < l->count && l->s[j].kind * 256 + l->s[j].id == key && j - i < 400) j++;
		bind(t ? t : &white_tex);
		begin_quads(4 * (j - i));
		for (int k = i; k < j; k++) {
			const Sprite *sp = &l->s[k];
			f32 x = ox + sp->dx * scale, y = oy + sp->dy * scale;
			f32 w = sp->dw * scale, h = sp->dh * scale;
			u32 col = lit_color(sp->color, light_at(&lmap, sp->tx, sp->ty));
			if (spelunker && sp->kind == TEX_TILE && treasure_tile(sp->id)) {
				col = treasure_glow(col);
				if (rand() % 150 == 0) {                 // a sparkle now and then
					int d = Dust_NewDust(v2(sp->tx * 16.0f, sp->ty * 16.0f), 16, 16, 15, 0, 0, 150, 0, 0.8);
					if (d >= 0 && d < MAX_DUST) { g_dust[d].velocity.X *= 0.1f; g_dust[d].velocity.Y *= 0.1f; g_dust[d].noLight = 1; }
				}
			}
			if (t) {
				sheet_quad(t, x, y, w, h, col, sp->sx, sp->sy, sp->sw, sp->sh, 0);
			} else {
				u32 a = sp->color & 255;
				f32 qw = sp->kind == TEX_MISC && sp->id >= MISC_TREE_TOPS ? 0 : w;   // skip missing tree art
				quad(x, y, qw, h, lit_color(rgb_a(sprite_fallback(sp), (u8)a), light_at(&lmap, sp->tx, sp->ty)),
				     0, 0, 1, 1);
			}
		}
		GX_End();
		i = j;
	}
}

void gx_draw_world(World *w, long cam_x, long cam_y, int tile_px, void *fb) {
	f32 ts = (f32)tile_px;
	f32 cx = cam_x / 256.0f, cy = cam_y / 256.0f;     // tile at screen centre
	int x0 = (int)(cx - efb_w / 2.0f / ts) - 1;
	int y0 = (int)(cy - efb_h / 2.0f / ts) - 1;
	int tw = efb_w / tile_px + 3, th = efb_h / tile_px + 3;
	if (x0 < 0) x0 = 0;
	if (y0 < 0) y0 = 0;
	if (x0 + tw > w->width)  tw = w->width - x0;
	if (y0 + th > w->height) th = w->height - y0;

	mouse_text_color += mouse_text_change;               // (Main.Update)
	if (mouse_text_color >= 250) mouse_text_change = -4;
	if (mouse_text_color <= 190) mouse_text_change = 4;
	if (x0 != last_x0 || y0 != last_y0 || tw != last_w || th != last_h || w != last_world) {
		// walking along: only the new edge is worked out (a whole new view only after jumps or edits)
		if (!(last_x0 >= 0 && tw == last_w && th == last_h && w == last_world && fw.w == tw && fw.h == th &&
		      frame_window_scroll(&fw, w, x0, y0)))
			frame_window(&fw, w, x0, y0, tw, th);
		scene_dirty = 1;
		last_x0 = x0; last_y0 = y0; last_w = tw; last_h = th; last_world = w;
	}
	if (!fw.v) return;

	light_margin = tile_px < 16 ? 12 : LIGHT_MARGIN;   // zoomed out: less of the off-screen light
	perf_mark(PERF_SCENE);
	light_compute(&lmap, w, x0, y0, x0 + tw, y0 + th);
	perf_mark(PERF_LIGHT);

	// screen position of tile 0, on whole pixels (it lands there anyway: a tile is a whole number of
	// pixels wide), so that no tile edge falls right where the GPU looks, and rows are never doubled
	f32 ox = floorf(efb_w / 2.0f - cx * ts + 0.5f);
	f32 oy = floorf(efb_h / 2.0f - cy * ts + 0.5f);
	if (out_half) oy = 2 * floorf((efb_h / 2.0f - cy * ts) / 2 + 0.5f);
#ifdef EDGE_AT
	ox += EDGE_AT; oy += EDGE_AT;      // (a test: tile edges right where the GPU looks)
#endif
	bound = NULL;
	GX_SetNumChans(1);
	GX_InvVtxCache();

	// background: the sky (tinted by the time of day) above the surface, and below it
	// the underground colors, lit tile by tile like the game's underground backgrounds
	bind(&white_tex);
	float sr, sg, sb;
	light_sky_tint(w, &sr, &sg, &sb);
	int sy0 = (int)(cy - efb_h / 2.0f / ts) - 1, sy1 = (int)(cy + efb_h / 2.0f / ts) + 2;
	int sx0 = (int)(cx - efb_w / 2.0f / ts) - 1, sx1 = (int)(cx + efb_w / 2.0f / ts) + 2;
	int sky_rows = 0, ground_tiles = 0;
	for (int y = sy0; y < sy1; y++) {
		if (y < (int)w->worldSurface) sky_rows++;
		else ground_tiles += sx1 - sx0;
	}
	if (sky_rows) {
		begin_quads(4 * sky_rows);
		for (int y = sy0; y < sy1; y++) {
			if (y >= (int)w->worldSurface) continue;
			u32 c = y < 0 ? 0x000000 : background_color(w, y);
			u32 r = (u32)(((c >> 16) & 255) * sr), g = (u32)(((c >> 8) & 255) * sg), b = (u32)((c & 255) * sb);
			quad(0, oy + y * ts, efb_w, ts, (r << 24) | (g << 16) | (b << 8) | 255, 0, 0, 1, 1);
		}
		GX_End();
	}
	if (ground_tiles) {
		for (int y = sy0; y < sy1; y++) {
			if (y < (int)w->worldSurface) continue;
			u32 c = y >= w->height ? 0 : background_color(w, y);
			begin_quads(4 * (sx1 - sx0));
			for (int x = sx0; x < sx1; x++)
				quad(ox + x * ts, oy + y * ts, ts, ts, lit_color(rgb_a(c, 255), light_at(&lmap, x, y)), 0, 0, 1, 1);
			GX_End();
		}
	}

	if (scene_dirty) {
		scene_build(w, &fw, &back_list, &liquid_list);
		scene_dirty = 0;
		liquid_dirty = 0;
	} else if (liquid_dirty) {
		scene_build_liquids(w, &fw, &liquid_list);
		liquid_dirty = 0;
	}
	perf_mark(PERF_SCENE);
	view_x0 = x0; view_y0 = y0; view_x1 = x0 + tw; view_y1 = y0 + th;
	draw_list(&back_list, ox, oy, ts / 16.0f);
	liq_ox = ox; liq_oy = oy; liq_ts = ts;
}

// Water and lava, drawn after the player so it looks submerged.
void gx_draw_liquids(void) {
	if (!fw.v) return;
	draw_list(&liquid_list, liq_ox, liq_oy, liq_ts / 16.0f);
}

// ---- the player (Main.DrawPlayer without armor or held items) ----
enum { P_HEAD, P_EYE_WHITES, P_EYES, P_PANTS, P_SHIRT, P_UNDERSHIRT, P_HANDS, P_HANDS2,
       P_UNDERSHIRT2, P_SHOES };

static u32 rgb8(RGB8 c) { return ((u32)c.r << 24) | ((u32)c.g << 16) | ((u32)c.b << 8) | 255; }

// One 40 x 56 frame of a player sheet (re-laid out by make_pak as columns of 10 frames).
static void player_layer(const Tex *t, int frameY, f32 x, f32 y, f32 scale, int flip, u32 color) {
	if (!t->loaded) return;
	int f = frameY / 56;
	int col = f / 10, row = f % 10;
	f32 sx = col * 40.0f, sy = row * 56.0f;
	if (sx + 40 > t->w) return;
	bind(t);
	begin_quads(4);
	sheet_quad(t, x, y, 40 * scale, 56 * scale, color, sx, sy, 40, 56, flip);
	GX_End();
}


// Item icon textures: variants (Gold Pickaxe...) use their base type's picture.
static const Tex *item_tex_for(int id) {
	int t = item_def(id)->type;
	if (t <= 0 || t >= ITEM_ALL || !item_tex[t].loaded) return NULL;
	return &item_tex[t];
}
// Variants (Gold Pickaxe...) are the base item's picture drawn normally, then drawn again on
// top in Item.GetColor (their color field, darkened by the light) with XNA's premultiplied
// blending: that tints them without making them darker.
static u32 item_color(int id, u32 rgba) { (void)id; return rgba; }
static int item_tint(int id, u32 rgba, u32 *out) {
	u32 c = item_def(id)->color;
	if (!c) return 0;
	int v[4];
	for (int k = 0; k < 4; k++) {
		int sh = 24 - k * 8;
		v[k] = (int)((c >> sh) & 255) - (255 - (int)((rgba >> sh) & 255));
		if (v[k] < 0) v[k] = 0;
	}
	*out = ((u32)v[0] << 24) | ((u32)v[1] << 16) | ((u32)v[2] << 8) | (u32)v[3];
	return 1;
}
static void tint_blend(int on) {
	GX_SetBlendMode(GX_BM_BLEND, on ? GX_BL_ONE : GX_BL_SRCALPHA, GX_BL_INVSRCALPHA, GX_LO_CLEAR);
}

// A texture turned by rot (radians) around (px, py), which is at (ox, oy) inside the
// texture before flipping, like SpriteBatch.Draw with an origin.
static void draw_rotated(const Tex *t, f32 px, f32 py, f32 ox, f32 oy, f32 rot, f32 scale, int flip, u32 rgba) {
	f32 c = cosf(rot), sn = sinf(rot);
	f32 xs[4] = { 0, (f32)t->w, (f32)t->w, 0 }, ys[4] = { 0, 0, (f32)t->h, (f32)t->h };
	f32 s1 = (f32)t->w / t->pw, t1 = (f32)t->h / t->ph;
	f32 us[4] = { 0, s1, s1, 0 }, vs[4] = { 0, 0, t1, t1 };
	if (flip) { us[0] = us[3] = s1; us[1] = us[2] = 0; }
	u8 r = rgba >> 24, g = rgba >> 16, b = rgba >> 8, a = rgba;
	bind(t);
	begin_quads(4);
	for (int k = 0; k < 4; k++) {
		f32 dx = (xs[k] - ox) * scale, dy = (ys[k] - oy) * scale;
		GX_Position2f32(px + dx * c - dy * sn, py + dx * sn + dy * c);
		GX_Color4u8(r, g, b, a);
		GX_TexCoord2f32(us[k], vs[k]);
	}
	GX_End();
}

// Items lying in the world (Main.DrawItems), lit like the tiles around them.
void gx_draw_drops(long cam_x, long cam_y, int tile_px) {
	f32 ts = (f32)tile_px, scale = ts / 16.0f;
	f32 ox = efb_w / 2.0f - cam_x / 256.0f * ts, oy = efb_h / 2.0f - cam_y / 256.0f * ts;
	for (int i = 0; i < MAX_DROPS; i++) {
		const Drop *d = &drops[i];
		if (!d->active) continue;
		const Tex *t = item_tex_for(d->item.id);
		if (!t) continue;
		f32 wx = d->x + d->width * 0.5f - t->w * 0.5f, wy = d->y + d->height - t->h + 2;
		f32 x = ox + wx * scale, y = oy + wy * scale;
		if (x > efb_w || y > efb_h || x + t->w * scale < 0 || y + t->h * scale < 0) continue;
		float l = light_at(&lmap, (int)((d->x + d->width * 0.5f) / 16), (int)((d->y + d->height * 0.5f) / 16));
		bind(t);
		begin_quads(4);
		quad(x, y, t->w * scale, t->h * scale, item_color(d->item.id, lit_color(0xFFFFFFFF, l)),
		     0, 0, (f32)t->w / t->pw, (f32)t->h / t->ph);
		GX_End();
		u32 tc;
		if (item_tint(d->item.id, lit_color(0xFFFFFFFF, l), &tc)) {
			tint_blend(1);
			begin_quads(4);
			quad(x, y, t->w * scale, t->h * scale, tc, 0, 0, (f32)t->w / t->pw, (f32)t->h / t->ph);
			GX_End();
			tint_blend(0);
		}
	}
}

// The item in the player's hand while it's being used, or a held torch (Main.DrawPlayer,
// with itemLocation / itemRotation from Player.ItemCheck: combat_item_location).
static void draw_held_item(const Player *p, f32 ox, f32 oy, f32 scale, float l) {
	const Slot *s = &p->inventory[p->selectedItem];
	if (slot_empty(s)) return;
	const ItemDef *def = item_def(s->id);
	if (def->noUseGraphic || (p->wet && def->noWet)) return;
	int gun_between_shots = p->itemAnimation <= 0 && p->holdingUse && def->useStyle == 5;
	if (p->itemAnimation <= 0 && !(def->holdStyle == 1 && !p->wet) && !gun_between_shots) return;
	const Tex *t = item_tex_for(s->id);
	if (!t) return;
	int dir = p->direction;
	f32 tw = (f32)t->w, th = (f32)t->h, isc = def->scale > 0 ? def->scale : 1;
	f32 lx, ly, rot;
	combat_item_location(p, tw, th, &lx, &ly, &rot);
	if (lx < -900) return;                                 // stab not out yet
	u32 col = item_color(s->id, lit_color(0xFFFFFFFF, l)), tc;
	int tinted = item_tint(s->id, lit_color(0xFFFFFFFF, l), &tc);
	if ((p->itemAnimation > 0 || gun_between_shots) && def->useStyle == 5) {
		// held out from the shoulder, turned toward the aim; per-gun grip offsets
		int off = 10;
		f32 yo = 0;
		switch (def->type) {
		case 95: off = 10; yo = 2; break;                  // Flintlock Pistol
		case 96: off = -5; break;                          // Musket
		case 98: off = -5; yo = -2; break;                 // Minishark
		case 197: off = -5; yo = 4; break;                 // Star Cannon
		case 126: case ITEM_ZAPINATOR: off = 4; yo = 4; break;   // Zapinator (1.0.0.0)
		case 127: off = 4; yo = 2; break;                  // Space Gun
		case 157: off = 6; yo = 2; break;                  // Aqua Scepter
		case 160: off = -8; break;                         // Harpoon
		case 164: case 219: off = 2; yo = 4; break;        // Handgun, Phoenix Blaster
		case 165: case 272: off = 4; yo = 4; break;        // Water Bolt, Demon Scythe
		case 266: off = 0; yo = 2; break;                  // Sandgun
		case 281: off = 6; yo = -6; break;                 // Blowpipe
		}
		f32 orx = dir == -1 ? tw + off : (f32)-off;
		for (int k = 0; k <= tinted; k++) {
			if (k) tint_blend(1);
			draw_rotated(t, ox + (int)(lx + tw * 0.5f) * scale, oy + (int)(ly + th * 0.5f + yo) * scale,
			             orx, th * 0.5f, rot, scale * isc, dir < 0, k ? tc : col);
		}
		if (tinted) tint_blend(0);
		return;
	}
	// everything else turns around the bottom corner on the hand side
	for (int k = 0; k <= tinted; k++) {
		if (k) tint_blend(1);
		draw_rotated(t, ox + (int)lx * scale, oy + (int)ly * scale, dir == 1 ? 0 : tw, th, rot, scale * isc, dir < 0, k ? tc : col);
	}
	if (tinted) tint_blend(0);
}

// Main.DrawPlayer: the layers, top-left of the 40 x 56 frame at (x, y) in screen pixels
static void draw_player_body(const Player *p, f32 x, f32 y, f32 scale, float l, int held, f32 ox, f32 oy) {
	int flip = p->direction < 0;
	int hairFrame = p->bodyFrameY - 336;
	if (hairFrame < 0) hairFrame = 0;
	u32 white = lit_color(0xFFFFFFFF, l);
#define LIT(c) lit_color(rgb8(c), l)
	// what's worn (Player.UpdatePlayer: armor 0-2, the vanity slots 8-10 show over them)
	int head = 0, body = 0, legs = 0;
	for (int k = 0; k < 2; k++) {
		const Slot *a = &p->armor[k ? 8 : 0], *b = &p->armor[k ? 9 : 1], *c = &p->armor[k ? 10 : 2];
		if (!slot_empty(a) && item_def(a->id)->headSlot > 0) head = item_def(a->id)->headSlot;
		if (!slot_empty(b) && item_def(b->id)->bodySlot > 0) body = item_def(b->id)->bodySlot;
		if (!slot_empty(c) && item_def(c->id)->legSlot > 0) legs = item_def(c->id)->legSlot;
	}
	const Tex *aleg = legs > 0 && legs < 16 ? armor_tex(200 + legs) : NULL;
	const Tex *abody = body > 0 && body < 17 ? armor_tex(100 + body) : NULL;
	const Tex *aarm = body > 0 && body < 17 ? armor_tex(300 + body) : NULL;
	const Tex *ahead = head > 0 && head < 29 ? armor_tex(head) : NULL;
	int hands_out = body >= 10 && body <= 16;          // these bodies show the bare hands
	int vis = !p->invis;                               // Invisibility: only the armor shows

	// Main.DrawPlayer, in its order
	if (aleg) player_layer(aleg, p->legFrameY, x, y, scale, flip, white);
	else if (vis) {
		player_layer(&player_tex[P_PANTS], p->legFrameY, x, y, scale, flip, LIT(p->pantsColor));
		player_layer(&player_tex[P_SHOES], p->legFrameY, x, y, scale, flip, LIT(p->shoeColor));
	}
	if (abody) {
		player_layer(abody, p->bodyFrameY, x, y, scale, flip, white);
		if (hands_out && vis) player_layer(&player_tex[P_HANDS], p->bodyFrameY, x, y, scale, flip, LIT(p->skinColor));
	} else if (vis) {
		player_layer(&player_tex[P_UNDERSHIRT], p->bodyFrameY, x, y, scale, flip, LIT(p->underShirtColor));
		player_layer(&player_tex[P_SHIRT], p->bodyFrameY, x, y, scale, flip, LIT(p->shirtColor));
		player_layer(&player_tex[P_HANDS], p->bodyFrameY, x, y, scale, flip, LIT(p->skinColor));
	}
	if (vis) {
		player_layer(&player_tex[P_HEAD], p->bodyFrameY, x, y, scale, flip, LIT(p->skinColor));
		player_layer(&player_tex[P_EYE_WHITES], p->bodyFrameY, x, y, scale, flip, white);
		player_layer(&player_tex[P_EYES], p->bodyFrameY, x, y, scale, flip, LIT(p->eyeColor));
	}
	int h = p->hair + 1;
	if (h < 48 && !hair_tex[h].loaded) h = 1;          // hairstyle image missing: use the first one
	int show_hair = !ahead || head == 10 || head == 12 || head == 23 || head == 28;   // hats that keep the hair
	if (ahead && head == 28) player_layer(ahead, p->bodyFrameY, x, y, scale, flip, white);
	if (show_hair && vis && h < 48) player_layer(&hair_tex[h], hairFrame, x, y, scale, flip, LIT(p->hairColor));
	if (ahead && head == 14) {                         // the Wizard Hat sits 2 pixels higher on some frames
		int f = p->bodyFrameY / 56;
		int up = (f >= 7 && f <= 10) || (f >= 14 && f <= 16);
		player_layer(ahead, p->bodyFrameY, x, y - (up ? 2 * scale : 0), scale, flip, white);
	} else if (ahead && head != 28) player_layer(ahead, p->bodyFrameY, x, y, scale, flip, white);
	if (held) draw_held_item(p, ox, oy, scale, l);
	if (aarm) {
		player_layer(aarm, p->bodyFrameY, x, y, scale, flip, white);
		if (hands_out && vis) player_layer(&player_tex[P_HANDS2], p->bodyFrameY, x, y, scale, flip, LIT(p->skinColor));
	} else if (vis) {
		player_layer(&player_tex[P_UNDERSHIRT2], p->bodyFrameY, x, y, scale, flip, LIT(p->underShirtColor));
		player_layer(&player_tex[P_HANDS2], p->bodyFrameY, x, y, scale, flip, LIT(p->skinColor));
	}
#undef LIT
}

void gx_draw_player(const Player *p, long cam_x, long cam_y, int tile_px) {
	view_player = p;
	if (p->dead || (p->immune && (p->immuneTime & 4))) return;   // gone, or blinking after a hit

	f32 ts = (f32)tile_px, scale = ts / 16.0f;
	f32 cx = cam_x / 256.0f, cy = cam_y / 256.0f;
	f32 ox = efb_w / 2.0f - cx * ts, oy = efb_h / 2.0f - cy * ts;
	// top-left of the 40 x 56 frame: position - (bodyFrame.Width/2) + width/2, + height - 56 + 4
	f32 wx = (int)(p->px - 20 + p->width / 2), wy = (int)(p->py + p->height - 56 + 4);
	f32 x = ox + wx * scale, y = oy + wy * scale;
	// Lighting.GetColor at the player's centre, a quarter of the way down
	float l = light_at(&lmap, (int)((p->px + p->width * 0.5f) / 16), (int)((p->py + p->height * 0.25f) / 16.0f));
	if (p->gravUp) {                                    // Gravitation: drawn upside down about the middle
		f32 mid = oy + (p->py + p->height * 0.5f) * scale;
		Mtx m;
		guMtxIdentity(m);
		m[1][1] = -1; m[1][3] = 2 * mid; m[2][3] = -10;
		GX_LoadPosMtxImm(m, GX_PNMTX0);
		draw_player_body(p, x, y, scale, l, 1, ox, oy);
		guMtxIdentity(m);
		m[2][3] = -10;
		GX_LoadPosMtxImm(m, GX_PNMTX0);
	} else
		draw_player_body(p, x, y, scale, l, 1, ox, oy);
}

// ---- overlay (info bar, crosshair) drawn by the GPU too ----
// Writing pixels straight into the framebuffer after a GPU copy confuses Dolphin
// when "Store XFB Copies to Texture Only" is on, so in textured mode everything
// on screen goes through GX.
extern u8 console_font_8x16[];
static u16 *font_pixels;          // 128 x 256 RGB5A3, 16 x 16 glyphs of 8 x 16
static GXTexObj font_obj;
static Tex font_tex;

static void font_init(void) {
	if (font_pixels) return;
	font_pixels = (u16 *)memalign(32, 128 * 256 * 2);
	if (!font_pixels) return;
	for (int ty = 0; ty < 256 / 4; ty++)
		for (int tx = 0; tx < 128 / 4; tx++)
			for (int py = 0; py < 4; py++)
				for (int px = 0; px < 4; px++) {
					int x = tx * 4 + px, y = ty * 4 + py;
					int ch = (y / 16) * 16 + x / 8;
					int on = console_font_8x16[ch * 16 + (y % 16)] & (0x80 >> (x % 8));
					font_pixels[((ty * 32 + tx) * 16) + py * 4 + px] = on ? 0xFFFF : 0x0FFF;
				}
	DCFlushRange(font_pixels, 128 * 256 * 2);
	GX_InitTexObj(&font_obj, font_pixels, 128, 256, GX_TF_RGB5A3, GX_CLAMP, GX_CLAMP, GX_FALSE);
	GX_InitTexObjLOD(&font_obj, GX_NEAR, GX_NEAR, 0, 0, 0, GX_FALSE, GX_FALSE, GX_ANISO_1);
	font_tex.obj = font_obj;
	font_tex.loaded = 1;
	font_tex.w = font_tex.pw = 128;
	font_tex.h = font_tex.ph = 256;
}

void gx_overlay_rect(int x, int y, int w, int h, u32 rgb) {
	bind(&white_tex);
	begin_quads(4);
	quad(x, y, w, h, rgb_a(rgb, 255), 0, 0, 1, 1);
	GX_End();
}

void gx_overlay_rect_rgba(int x, int y, int w, int h, u32 rgba) {
	bind(&white_tex);
	begin_quads(4);
	quad(x, y, w, h, rgba, 0, 0, 1, 1);
	GX_End();
}

void gx_overlay_text(int x, int y, const char *s, int bright) {
	gx_overlay_text_color(x, y, s, 0xFFFFFFFF, bright);
}

// ---- the console edition's font (ui_console.pak), used for all text when installed ----
#include "font_gen.h"
#define CFONT_SCALE 0.8f
static const Tex *console_font(void) { return (ui_tex[30].loaded) ? &ui_tex[30] : NULL; }

// Width of text in screen pixels (XNA SpriteFont.MeasureString on the console font)
int gx_text_width(const char *s) {
	if (!console_font()) return (int)strlen(s) * 8;
	const TVFont *f = &font_small;
	float x = 0, best = 0;
	int first = 1;
	for (; *s; s++) {
		int ch = (u8)*s;
		if (ch == '\n') { if (x > best) best = x; x = 0; first = 1; continue; }
		if (ch < 32 || ch > 126) ch = '?';
		const TVGlyph *g = &f->g[ch - 32];
		if (first) { x = g->ka > 0 ? g->ka : 0; first = 0; }
		else x += f->spacing + g->ka;
		x += g->kb + g->kc;
	}
	if (x > best) best = x;
	return (int)(best * CFONT_SCALE + 0.5f);
}

static void console_text(const Tex *t, const TVFont *f, float x0, float y0, const char *s, u32 col, float sc) {
	bind(t);
	float x = 0;
	int first = 1;
	for (; *s; s++) {
		int ch = (u8)*s;
		if (ch < 32 || ch > 126) ch = '?';
		const TVGlyph *g = &f->g[ch - 32];
		if (first) { x = g->ka > 0 ? g->ka : 0; first = 0; }
		else x += f->spacing + g->ka;
		if (ch != ' ') {
			begin_quads(4);
			quad(x0 + (x + g->cx) * sc, y0 + g->cy * sc, g->w * sc, g->h * sc, col,
			     (f32)g->x / t->pw, (f32)g->y / t->ph, (f32)(g->x + g->w) / t->pw, (f32)(g->y + g->h) / t->ph);
			GX_End();
		}
		x += g->kb + g->kc;
	}
}

void gx_overlay_text_color(int x, int y, const char *s, u32 rgba, int bright);
void gx_overlay_text_scaled(int cx, int cy, const char *s, u32 rgba, float scale) {
	const Tex *cf = console_font();
	if (!cf || (scale >= 0.999f && scale <= 1.001f)) {
		gx_overlay_text_color(cx - gx_text_width(s) / 2, cy - 6, s, rgba, 255);
		return;
	}
	float sc = CFONT_SCALE * scale;
	float w = gx_text_width(s) * scale, x = cx - w / 2, y = cy - 10 * scale;
	u32 shadow = (rgba & 255) * 3 / 4;
	static const int ox[4] = { -1, 1, 0, 0 }, oy[4] = { 0, 0, -1, 1 };
	for (int k = 0; k < 4; k++) console_text(cf, &font_small, x + ox[k], y + oy[k], s, shadow, sc);
	console_text(cf, &font_small, x, y, s, rgba, sc);
}

void gx_overlay_text_color(int x, int y, const char *s, u32 rgba, int bright) {
	const Tex *cf = console_font();
	if (cf) {
		u32 col = (((rgba >> 24) * bright / 255) << 24) | ((((rgba >> 16) & 255) * bright / 255) << 16) |
		          ((((rgba >> 8) & 255) * bright / 255) << 8) | (rgba & 255);
		u32 shadow = (rgba & 255) * 3 / 4;
		float fy = y - 4;                                  // the old 8 x 16 font's top
		static const int ox[4] = { -1, 1, 0, 0 }, oy[4] = { 0, 0, -1, 1 };
		for (int k = 0; k < 4; k++) console_text(cf, &font_small, x + ox[k], fy + oy[k], s, shadow, CFONT_SCALE);
		console_text(cf, &font_small, x, fy, s, col, CFONT_SCALE);
		return;
	}
	font_init();
	if (!font_pixels) return;
	int n = 0;
	for (const char *c = s; *c; c++) if (*c != ' ') n++;
	if (!n) return;
	bind(&font_tex);
	u32 col = (((rgba >> 24) * bright / 255) << 24) | ((((rgba >> 16) & 255) * bright / 255) << 16) |
	          ((((rgba >> 8) & 255) * bright / 255) << 8) | (rgba == 0xFFFFFFFF ? 255 : (u32)bright);
	begin_quads(4 * n);
	for (; *s; s++, x += 8) {
		if (*s == ' ') continue;
		int ch = (u8)*s;
		f32 u = (ch % 16) * 8 / 128.0f, v = (ch / 16) * 16 / 256.0f;
		quad(x, y, 8, 16, col, u, v, u + 8 / 128.0f, v + 16 / 256.0f);
	}
	GX_End();
}

// ---- 240p and picture filters (see render_gx.h) ----
static u16 capture[640 * 528] ATTRIBUTE_ALIGN(32);     // the finished frame, as a texture
static u16 mask_px[2][16] ATTRIBUTE_ALIGN(32);         // scanlines; scanlines with colored columns
static GXTexObj cap_tex, mask_tex[2];
static int took_frame;

u32 *gx_capture_buffer(void) { return (u32 *)capture; }
int gx_took_frame(void) { int t = took_frame; took_frame = 0; return t; }

static u16 rgb565(int r, int g, int b) { return (u16)((r >> 3) << 11 | (g >> 2) << 5 | (b >> 3)); }

static void output_setup(void) {
	GXRModeObj *m = out_mode;
	int lines = out_half ? m->efbHeight : efb_h;
	GX_SetDispCopySrc(0, 0, efb_w, lines);
	GX_SetDispCopyYScale(out_half ? 1.0f : GX_GetYScaleFactor(m->efbHeight, m->xfbHeight));
	GX_SetDispCopyDst(efb_w, m->xfbHeight);
	GX_SetCopyFilter(m->aa, m->sample_pattern, GX_TRUE, m->vfilter);
	GX_SetFieldMode(m->field_rendering, (m->viHeight == 2 * m->xfbHeight) ? GX_ENABLE : GX_DISABLE);
}
void gx_set_output(GXRModeObj *out, int half) {
	GX_DrawDone();
	out_mode = out;
	out_half = half;
	output_setup();
	// the masks multiply the picture by up to 2: 128 leaves it as it is
	int interlaced = (out->viTVMode & 3) == VI_INTERLACE;       // thicker lines there, or they would flicker
	for (int k = 0; k < 2; k++) {
		for (int y = 0; y < 4; y++)
			for (int x = 0; x < 4; x++) {
				int dark = interlaced ? y >= 2 : y & 1;
				int v = dark ? (k ? 92 : 84) : (k ? 156 : 146);
				int a = k ? ((x & 1) ? v * 88 / 100 : v) : v, b = k ? ((x & 1) ? v : v * 88 / 100) : v;
				mask_px[k][y * 4 + x] = rgb565(a, b, a);
			}
		GX_InitTexObj(&mask_tex[k], mask_px[k], 4, 4, GX_TF_RGB565, GX_REPEAT, GX_REPEAT, GX_FALSE);
		GX_InitTexObjLOD(&mask_tex[k], GX_NEAR, GX_NEAR, 0, 0, 0, GX_FALSE, GX_FALSE, GX_ANISO_1);
	}
	DCFlushRange(mask_px, sizeof mask_px);
	GX_InvalidateTexAll();
	bound = NULL;
}

// Take the frame out of the GPU's own memory, to draw it again as a picture
static void take_frame(void) {
	GX_SetCopyFilter(GX_FALSE, NULL, GX_FALSE, NULL);
	GX_SetTexCopySrc(0, 0, efb_w, efb_h);
	GX_SetTexCopyDst(efb_w, efb_h, GX_TF_RGB565, GX_FALSE);
	GX_CopyTex(capture, GX_TRUE);
	GX_PixModeSync();
	GX_InvalidateTexAll();
	output_setup();
	GX_InitTexObj(&cap_tex, capture, efb_w, efb_h, GX_TF_RGB565, GX_CLAMP, GX_CLAMP, GX_FALSE);
	GX_InitTexObjLOD(&cap_tex, GX_LINEAR, GX_LINEAR, 0, 0, 0, GX_FALSE, GX_FALSE, GX_ANISO_1);
	GX_LoadTexObj(&cap_tex, GX_TEXMAP0);
	bound = NULL;
}

// a bulging tube: points move in toward the middle near the edges, and the corners are darker
static void tube_vertex(int i, int j) {
	f32 u = i / 16.0f, v = j / 12.0f, x = u * 2 - 1, y = v * 2 - 1;
	f32 px = x * (1 - 0.022f * y * y), py = y * (1 - 0.03f * x * x);
	f32 dim = 1 - 0.28f * x * x * x * x * y * y - 0.05f * (x * x + y * y);
	u8 c = (u8)(255 * dim);
	GX_Position2f32((px + 1) * 0.5f * efb_w, (py + 1) * 0.5f * efb_h);
	GX_Color4u8(c, c, c, 255);
	GX_TexCoord2f32(u, v);
}

static void post_process(void) {
	if (out_half) {                                     // each output line is the average of a pair
		take_frame();
		GX_SetBlendMode(GX_BM_NONE, GX_BL_ONE, GX_BL_ZERO, GX_LO_COPY);
		GX_SetViewport(0, 0, efb_w, out_mode->efbHeight, 0, 1);
		begin_quads(4);
		quad(0, 0, efb_w, efb_h, 0xFFFFFFFF, 0, 0, 1, 1);
		GX_End();
		GX_SetViewport(0, 0, efb_w, efb_h, 0, 1);
	} else {
		if (gx_filter == FILTER_CRT) {
			take_frame();
			GX_SetBlendMode(GX_BM_NONE, GX_BL_ONE, GX_BL_ZERO, GX_LO_COPY);
			for (int j = 0; j < 12; j++) {
				GX_Begin(GX_TRIANGLESTRIP, GX_VTXFMT0, 17 * 2);
				for (int i = 0; i <= 16; i++) { tube_vertex(i, j); tube_vertex(i, j + 1); }
				GX_End();
			}
		}
		// picture x mask x 2
		GX_LoadTexObj(&mask_tex[gx_filter == FILTER_CRT], GX_TEXMAP0);
		GX_SetBlendMode(GX_BM_BLEND, GX_BL_DSTCLR, GX_BL_SRCCLR, GX_LO_CLEAR);
		begin_quads(4);
		quad(0, 0, efb_w, efb_h, 0xFFFFFFFF, 0, 0, efb_w / 4.0f, efb_h / 4.0f);
		GX_End();
		bound = NULL;
	}
	GX_SetBlendMode(GX_BM_BLEND, GX_BL_SRCALPHA, GX_BL_INVSRCALPHA, GX_LO_CLEAR);
}

void gx_finish(void *fb) {
	GX_SetZMode(GX_FALSE, GX_ALWAYS, GX_FALSE);
	GX_SetColorUpdate(GX_TRUE);
	took_frame = 1;
	if (out_half || gx_filter) post_process();
	GX_CopyDisp(fb, GX_TRUE);
	perf_mark(PERF_DRAW);
	GX_DrawDone();
	perf_mark(PERF_GPU);
}

// ---- UI helpers ----
static const Tex *tex_by(int kind, int id) {
	const Tex *t = NULL;
	if (kind == 0 && id < 128) t = &tile_tex[id];
	else if (kind == 1 && id < 32) t = &wall_tex[id];
	else if (kind == 4 && id < 32) t = &misc_tex[id];
	else if (kind == 5 && id >= 0 && id < ITEM_ALL) t = &item_tex[id];
	else if (kind == 6 && id >= 0 && id < 80) t = &npc_tex[id];
	else if (kind == 7 && id >= 0 && id < 64) t = &proj_tex[id];
	else if (kind == 8 && id >= 0 && id < 99) t = &gore_tex[id];
	else if (kind == 9 && id >= 0 && id < 96) t = &ui_tex[id];
	return (t && t->loaded) ? t : NULL;
}

// Part (sx, sy, sw, sh) of a picture, stretched onto (dx, dy, dw, dh) on the screen
void gx_draw_texture_part(int kind, int id, float sx, float sy, float sw, float sh,
                          float dx, float dy, float dw, float dh, u32 rgba) {
	const Tex *t = tex_by(kind, id);
	if (!t || dw <= 0 || dh <= 0) return;
	bind(t);
	begin_quads(4);
	sheet_quad(t, dx, dy, dw, dh, rgba, sx, sy, sw, sh, 0);
	GX_End();
}

// One pixel of a console menu picture as RGBA, for the map view (drawn by the CPU). 0: nothing there
u32 gx_ui_texel(int id, int x, int y) {
	if (id < 0 || id >= 96 || !ui_tex[id].loaded) return 0;
	const Tex *t = &ui_tex[id];
	if (x < 0 || y < 0 || x >= t->w || y >= t->h) return 0;
	const u16 *d = (const u16 *)t->pixels;                    // RGB5A3 in 4 x 4 blocks
	u16 c = d[((y >> 2) * (t->pw >> 2) + (x >> 2)) * 16 + (y & 3) * 4 + (x & 3)];
	if (c & 0x8000) return (u32)((c >> 10) & 31) * 255 / 31 << 24 | (u32)((c >> 5) & 31) * 255 / 31 << 16 | (u32)(c & 31) * 255 / 31 << 8 | 255;
	return (u32)((c >> 8) & 15) * 17 << 24 | (u32)((c >> 4) & 15) * 17 << 16 | (u32)(c & 15) * 17 << 8 | (u32)((c >> 12) & 7) * 255 / 7;
}
int gx_texture_size(int kind, int id, int *w, int *h) {
	const Tex *t = tex_by(kind, id);
	if (!t) return 0;
	*w = t->w; *h = t->h;
	return 1;
}

void gx_draw_texture(int kind, int id, float x, float y, float scale, u32 rgba) {
	const Tex *t = tex_by(kind, id);
	if (!t) return;
	bind(t);
	begin_quads(4);
	quad(x, y, t->w * scale, t->h * scale, rgba, 0, 0, (f32)t->w / t->pw, (f32)t->h / t->ph);
	GX_End();
}

void gx_draw_item_icon(int id, float x, float y, float box, u32 rgba) {
	const Tex *t = item_tex_for(id);
	if (!t) return;
	float sc = 1.0f;
	if (t->w > box || t->h > box) sc = box / (t->w > t->h ? t->w : t->h);
	bind(t);
	begin_quads(4);
	quad(x + (box - t->w * sc) / 2, y + (box - t->h * sc) / 2, t->w * sc, t->h * sc, item_color(id, rgba),
	     0, 0, (f32)t->w / t->pw, (f32)t->h / t->ph);
	GX_End();
	u32 tc;
	if (item_tint(id, rgba, &tc)) {
		tint_blend(1);
		begin_quads(4);
		quad(x + (box - t->w * sc) / 2, y + (box - t->h * sc) / 2, t->w * sc, t->h * sc, tc,
		     0, 0, (f32)t->w / t->pw, (f32)t->h / t->ph);
		GX_End();
		tint_blend(0);
	}
}

// A source rectangle of a texture, turned and scaled around (ox, oy) inside that rectangle.
static void draw_part(const Tex *t, int sx, int sy, int sw, int sh, f32 px, f32 py, f32 ox, f32 oy,
                      f32 rot, f32 scale, int flip, u32 rgba) {
	f32 c = cosf(rot), sn = sinf(rot);
	f32 xs[4] = { 0, (f32)sw, (f32)sw, 0 }, ys[4] = { 0, 0, (f32)sh, (f32)sh };
	f32 u0 = (sx + 0.1f) / t->pw, u1 = (sx + sw - 0.1f) / t->pw, v0 = (sy + 0.1f) / t->ph, v1 = (sy + sh - 0.1f) / t->ph;
	f32 us[4] = { u0, u1, u1, u0 }, vs[4] = { v0, v0, v1, v1 };
	if (flip) { us[0] = us[3] = u1; us[1] = us[2] = u0; }
	u8 r = rgba >> 24, g = rgba >> 16, b = rgba >> 8, a = rgba;
	bind(t);
	begin_quads(4);
	for (int k = 0; k < 4; k++) {
		f32 dx = (xs[k] - ox) * scale, dy = (ys[k] - oy) * scale;
		GX_Position2f32(px + dx * c - dy * sn, py + dx * sn + dy * c);
		GX_Color4u8(r, g, b, a);
		GX_TexCoord2f32(us[k], vs[k]);
	}
	GX_End();
}

static int clamp255(int v) { return v < 0 ? 0 : v > 255 ? 255 : v; }

// Main.DrawNPCs: each NPC's current frame, lit, with NPC.GetAlpha and (for tinted ones
// like slimes) a second pass with NPC.GetColor.
void gx_overlay_text_color(int x, int y, const char *s, u32 rgba, int bright);
void gx_draw_npcs(long cam_x, long cam_y, int tile_px) {
	static const struct { short type, off; } yoff[] = {
		{ 6, 26 }, { 7, 13 }, { 8, 13 }, { 9, 13 }, { 10, 8 }, { 11, 8 }, { 12, 8 }, { 13, 26 }, { 14, 26 },
		{ 15, 26 }, { 48, 32 }, { 49, 4 }, { 51, 4 }, { 60, 10 }, { 62, 14 }, { 66, 14 }, { 63, 4 }, { 64, 4 },
		{ 65, 14 }, { 69, 4 }, { 70, -4 }, { 72, -2 }, { 39, 26 }, { 40, 26 }, { 41, 26 } };
	f32 ts = (f32)tile_px, sc = ts / 16.0f;
	f32 ox = efb_w / 2.0f - cam_x / 256.0f * ts, oy = efb_h / 2.0f - cam_y / 256.0f * ts;
	for (int i = NPC_COUNT - 1; i >= 0; i--) {
		const NPC *n = &g_npc[i];
		if (!n->active || n->type <= 0 || n->type >= 80) continue;
		const Tex *t = &npc_tex[n->type];
		if (!t->loaded) continue;
		int fc = n->type < 74 ? n_Main_npcFrameCount[n->type] : 1;
		if (fc < 1) fc = 1;
		f32 fh = (f32)t->h / fc, ns = n->scale > 0 ? n->scale : 1;
		f32 orx = t->w / 2.0f, ory = fh / 2.0f, off = 0;
		if (n->type == 4) { orx = 55; ory = 107; }
		for (unsigned k = 0; k < sizeof yoff / sizeof yoff[0]; k++) if (yoff[k].type == n->type) off = yoff[k].off;
		if (n->type == 69) ory += 8;
		off *= ns;
		f32 wx = n->position.X + n->width / 2 - t->w * ns / 2 + orx * ns;
		f32 wy = n->position.Y + n->height - t->h * ns / fc + 4 + ory * ns + off;
		f32 x = ox + wx * sc, y = oy + wy * sc;
		if (x < -300 || y < -300 || x > efb_w + 300 || y > efb_h + 300) continue;
		float l = light_at(&lmap, (int)((n->position.X + n->width * 0.5f) / 16), (int)((n->position.Y + n->height * 0.5f) / 16));
		int L = (n->aiStyle == 10 || n->type == 72) ? 255 : (int)(255 * (l > 1 ? 1 : l < 0 ? 0 : l));
		int bright = n->type == 25 || n->type == 30 || n->type == 33 || n->type == 72;
		int rgb = bright ? L : clamp255(L - n->alpha);
		u32 c1 = ((u32)rgb << 24) | ((u32)rgb << 16) | ((u32)rgb << 8) | (u32)clamp255(255 - n->alpha);
		if (view_player && view_player->detectCreature && n->lifeMax > 1) {   // Hunter: creatures glow green
			u32 r = c1 >> 24, g = (c1 >> 16) & 255, b = (c1 >> 8) & 255, a = c1 & 255;
			if (r < 150) a = (u32)mouse_text_color;
			if (r < 50) r = 50;
			if (g < 200) g = 200;
			if (b < 100) b = 100;
			c1 = (r << 24) | (g << 16) | (b << 8) | a;
			if (rand() % 50 == 0) {
				int d = Dust_NewDust(v2(n->position.X, n->position.Y), n->width, n->height, 15, 0, 0, 150, 0, 0.8);
				if (d >= 0 && d < MAX_DUST) { g_dust[d].velocity.X *= 0.1f; g_dust[d].velocity.Y *= 0.1f; g_dust[d].noLight = 1; }
			}
		}
		int sx = n->frame.X, sy = n->frame.Y, sw = n->frame.Width ? n->frame.Width : t->w, sh = n->frame.Height ? n->frame.Height : (int)fh;
		int flip = n->spriteDirection == 1;
		draw_part(t, sx, sy, sw, sh, x, y, orx, ory, n->rotation, sc * ns, flip, c1);
		if (n->color) {
			u32 col = (u32)n->color;
			int cr = clamp255(L - (255 - (int)(col >> 24))), cg = clamp255(L - (255 - (int)((col >> 16) & 255)));
			int cb = clamp255(L - (255 - (int)((col >> 8) & 255))), ca = clamp255(255 - (255 - (int)(col & 255)));
			draw_part(t, sx, sy, sw, sh, x, y, orx, ory, n->rotation, sc * ns, flip,
			          ((u32)cr << 24) | ((u32)cg << 16) | ((u32)cb << 8) | (u32)ca);
		}
	}
}

// Main.DrawProj: chains for hooks and flails, then the projectile turned by its rotation
void gx_draw_projectiles(long cam_x, long cam_y, int tile_px) {
	f32 ts = (f32)tile_px, sc = ts / 16.0f;
	f32 ox = efb_w / 2.0f - cam_x / 256.0f * ts, oy = efb_h / 2.0f - cam_y / 256.0f * ts;
	for (int i = 0; i < PROJ_COUNT; i++) {
		const Projectile *pr = &g_proj[i];
		if (!pr->active || pr->type <= 0 || pr->type >= 64) continue;
		const Tex *t = &proj_tex[pr->type];
		if (!t->loaded) continue;
		f32 cx = pr->position.X + pr->width * 0.5f, cy = pr->position.Y + pr->height * 0.5f;
		if (ox + cx * sc < -400 || oy + cy * sc < -400 || ox + cx * sc > efb_w + 400 || oy + cy * sc > efb_h + 400) continue;
		const GPlayer *own = &g_player[pr->owner >= 0 && pr->owner < MAX_PLAYERS ? pr->owner : 0];
		// the chain back to the player (hooks: Chain / Chain5, flails: Chain2 / Chain3 / Chain6)
		int chain = -1;
		if (pr->type == 32) chain = MISC_CHAIN + 4;
		else if (pr->aiStyle == 7 || pr->aiStyle == 13) chain = MISC_CHAIN;
		else if (pr->aiStyle == 15) chain = pr->type == 25 ? MISC_CHAIN + 1 : pr->type == 35 ? MISC_CHAIN + 5 : MISC_CHAIN + 2;
		if (chain >= 0 && misc_tex[chain].loaded && own->active) {
			const Tex *ct = &misc_tex[chain];
			f32 px = own->position.X + own->width * 0.5f, py = own->position.Y + own->height * 0.5f;
			f32 dx = px - cx, dy = py - cy, len = sqrtf(dx * dx + dy * dy);
			f32 rot = atan2f(dy, dx) - 1.57f;
			int n = (int)(len / ct->h);
			for (int k = 0; k < n && k < 200; k++) {
				f32 sx = cx + dx * (k + 0.5f) * ct->h / len, sy = cy + dy * (k + 0.5f) * ct->h / len;
				float l = light_at(&lmap, (int)(sx / 16), (int)(sy / 16));
				draw_part(ct, 0, 0, ct->w, ct->h, ox + sx * sc, oy + sy * sc, ct->w / 2.0f, ct->h / 2.0f,
				          rot, sc, 0, lit_color(0xFFFFFFFF, l));
			}
		}
		float l = light_at(&lmap, (int)(cx / 16), (int)(cy / 16));
		if (pr->hide) l = light_at(&lmap, (int)((own->position.X + own->width * 0.5f) / 16), (int)((own->position.Y + own->height * 0.5f) / 16));
		int L = pr->type == 14 ? 255 : (int)(255 * (l > 1 ? 1 : l < 0 ? 0 : l));
		// Projectile.GetAlpha: most fade with alpha; glowing ones (stars, fire, magic) ignore the light
		int glow = pr->type == 9 || pr->type == 12 || pr->type == 15 || pr->type == 16 || pr->type == 19 ||
		           pr->type == 20 || pr->type == 22 || pr->type == 27 || pr->type == 34 || pr->type == 35 ||
		           pr->type == 2 || pr->type == 41 || pr->type == 44 || pr->type == 45 || pr->type == 17;
		if (glow) L = 255;
		int a = clamp255(255 - pr->alpha), c = clamp255(L * a / 255);
		u32 col = ((u32)c << 24) | ((u32)c << 16) | ((u32)c << 8) | (u32)a;
		f32 ps = pr->scale > 0 ? pr->scale : 1;
		if (pr->aiStyle == 19) {                         // spears: turned around their tip
			draw_part(t, 0, 0, t->w, t->h, ox + cx * sc, oy + cy * sc, 0, 0, pr->rotation, sc * ps, 0, col);
			continue;
		}
		int off1 = 0, off2 = 0;
		switch (pr->type) {
		case 16: off1 = 6; break;
		case 17: case 31: off1 = 2; break;
		case 25: case 26: case 35: off1 = 6; off2 = -6; break;
		case 28: case 37: off1 = 8; break;
		case 29: off1 = 11; break;
		case 43: off1 = 4; break;
		case 50: case 53: off2 = -8; break;
		}
		f32 l3 = (t->w - pr->width) * 0.5f + pr->width * 0.5f;
		f32 px = pr->position.X + l3 + off2, py = pr->position.Y + pr->height / 2;
		draw_part(t, 0, 0, t->w, t->h, ox + px * sc, oy + py * sc, l3, pr->height / 2 + off1, pr->rotation, sc * ps, 0, col);
	}
}

// Gore (Main.DrawGore): body pieces, lit at their middle, turned around it.
void gx_draw_gore(long cam_x, long cam_y, int tile_px) {
	f32 ts = (f32)tile_px, sc = ts / 16.0f;
	f32 ox = efb_w / 2.0f - cam_x / 256.0f * ts, oy = efb_h / 2.0f - cam_y / 256.0f * ts;
	for (int i = 0; i < MAX_GORE; i++) {
		Gore *g = &g_gore[i];
		if (!g->active || g->type <= 0 || g->type >= 99) continue;
		const Tex *t = &gore_tex[g->type];
		if (!t->loaded) continue;
		f32 w = (f32)t->w, h = (f32)t->h;
		f32 px = ox + (g->position.X + w * 0.5f) * sc, py = oy + (g->position.Y + h * 0.5f) * sc;
		if (px < -100 || py < -100 || px > efb_w + 100 || py > efb_h + 100) continue;
		float l = light_at(&lmap, (int)(g->position.X + w * 0.5f) / 16, (int)(g->position.Y + h * 0.5f) / 16);
		int L = (int)(l * 255);
		if (L < 0) L = 0;
		if (L > 255) L = 255;
		u32 c = (u32)Gore_GetAlpha(g, rgba(L, L, L, 255));
		draw_part(t, 0, 0, t->w, t->h, px, py, w * 0.5f, h * 0.5f, g->rotation, sc * g->scale, 0, c);
	}
}

// Dust (Main.DrawDust): 8 x 8 frames of Dust.png turned around their middle, lit unless
// they glow; a tinted second pass for dust with a color; dark or off-screen dust goes away.
static float light_for_dust(int x, int y) { return light_at(&lmap, x, y); }
void gx_draw_dust(long cam_x, long cam_y, int tile_px) {
	rt_light_fn = light_for_dust;
	const Tex *t = &misc_tex[MISC_DUST];
	if (!t->loaded) return;
	f32 ts = (f32)tile_px, sc = ts / 16.0f;
	f32 ox = efb_w / 2.0f - cam_x / 256.0f * ts, oy = efb_h / 2.0f - cam_y / 256.0f * ts;
	for (int i = 0; i < MAX_DUST; i++) {
		Dust *d = &g_dust[i];
		if (!d->active) continue;
		f32 px = ox + d->position.X * sc, py = oy + d->position.Y * sc;
		if (px < -64 || py < -64 || px > efb_w + 64 || py > efb_h + 64) continue;
		int L;
		if (d->type == 6 || d->type == 15 || d->noLight) L = 255;
		else {
			float l = light_at(&lmap, (int)(d->position.X + 4) / 16, (int)(d->position.Y + 4) / 16);
			L = (int)(l * 255);
			if (L < 0) L = 0;
			if (L > 255) L = 255;
		}
		int lc = rgba(L, L, L, 255);
		u32 c = (u32)Dust_GetAlpha(d, lc);
		draw_part(t, d->frame.X, d->frame.Y, d->frame.Width, d->frame.Height, px, py, 4, 4, d->rotation,
		          sc * d->scale, 0, c);
		if (d->color) {
			u32 c2 = (u32)Dust_GetColor(d, (int)c);
			draw_part(t, d->frame.X, d->frame.Y, d->frame.Width, d->frame.Height, px, py, 4, 4, d->rotation,
			          sc * d->scale, 0, c2);
		}
		if ((c & 0xFFFFFF00) == 0) d->active = 0;          // black: gone
	}
}

// Damage numbers floating up (CombatText)
void gx_draw_combat_text(long cam_x, long cam_y, int tile_px) {
	f32 ts = (f32)tile_px, sc = ts / 16.0f;
	f32 ox = efb_w / 2.0f - cam_x / 256.0f * ts, oy = efb_h / 2.0f - cam_y / 256.0f * ts;
	for (int i = 0; i < MAX_COMBAT_TEXT; i++) {
		const CombatText *c = &combat_text[i];
		if (!c->active) continue;
		int a = c->life > 20 ? 255 : c->life * 12;
		u32 col = (c->color & 0xFFFFFF00) | (u32)a;
		gx_overlay_text_scaled((int)(ox + c->x * sc), (int)(oy + c->y * sc) - 10, c->text, col, c->crit ? 1.5f : 1.0f);
	}
}

// Pickup text (Main.DrawItemText): centred on its position, growing in and shrinking out
void gx_draw_item_text(long cam_x, long cam_y, int tile_px) {
	f32 ts = (f32)tile_px, sc = ts / 16.0f;
	f32 ox = efb_w / 2.0f - cam_x / 256.0f * ts, oy = efb_h / 2.0f - cam_y / 256.0f * ts;
	for (int i = 0; i < MAX_ITEM_TEXT; i++) {
		const ItemTextT *t = &item_text[i];
		if (!t->active || t->scale <= 0.05f) continue;
		const char *s = item_text_string(t);
		float cx = ox + t->x * sc + gx_text_width(s) * 0.5f, cy = oy + t->y * sc;
		u32 c = t->color;
		u32 a = (u32)(255 * t->alpha);
		u32 col = ((((c >> 24) * a / 255)) << 24) | ((((c >> 16) & 255) * a / 255) << 16) | ((((c >> 8) & 255) * a / 255) << 8) | a;
		gx_overlay_text_scaled((int)cx, (int)cy, s, col, t->scale);
	}
}

// Health bars under hurt enemies, and the name with the bar for the one under the pointer
// (the console edition's NPC.DrawInfo: a 52 x 10 frame, 48 x 6 bar easing toward the
// current life, green to red).
void gx_draw_npc_bars(long cam_x, long cam_y, int tile_px, float mouse_x, float mouse_y) {
	static int bar_life[MAX_NPCS], bar_type[MAX_NPCS];
	f32 ts = (f32)tile_px, sc = ts / 16.0f;
	f32 ox = efb_w / 2.0f - cam_x / 256.0f * ts, oy = efb_h / 2.0f - cam_y / 256.0f * ts;
	for (int i = 0; i < NPC_COUNT; i++) {
		const NPC *n = &g_npc[i];
		if (!n->active) { bar_type[i] = 0; continue; }
		if (bar_type[i] != n->type) { bar_type[i] = n->type; bar_life[i] = n->life; }
		int d = n->life - bar_life[i];                       // ease toward the real value
		if (d) bar_life[i] += d / 4 ? d / 4 : d;
		int hover = mouse_x >= n->position.X && mouse_x < n->position.X + n->width &&
		            mouse_y >= n->position.Y && mouse_y < n->position.Y + n->height;
		int hurt = n->life < n->lifeMax || bar_life[i] != n->life;
		if (!hover && !hurt) continue;
		int x = (int)(ox + (n->position.X + n->width * 0.5f) * sc);
		int y = (int)(oy + (n->position.Y + n->height) * sc) + 4;
		if (x < -60 || y < -40 || x > efb_w + 60 || y > efb_h + 40) continue;
		if (hover && n->name) {
			gx_overlay_text_color(x - gx_text_width(n->name) / 2, y, n->name, 0xFFFFFFFF, 255);
			y += 18;
		}
		if (n->lifeMax <= 1 || n->dontTakeDamage) continue;
		int bx = x - 22, by = y;
		u32 edge = 0x0C1818FF;                              // UI.WINDOW_OUTLINE
		gx_overlay_rect_rgba(bx + 2, by, 48, 2, edge);       // frame without corners
		gx_overlay_rect_rgba(bx + 2, by + 8, 48, 2, edge);
		gx_overlay_rect_rgba(bx, by + 2, 2, 6, edge);
		gx_overlay_rect_rgba(bx + 50, by + 2, 2, 6, edge);
		int life = bar_life[i] < 0 ? 0 : bar_life[i] > n->lifeMax ? n->lifeMax : bar_life[i];
		int w = life * 48 / n->lifeMax;
		u32 r = (u32)((48 - w) * 5), g = (u32)(w * 5);
		if (w > 0) gx_overlay_rect_rgba(bx + 2, by + 2, w, 6, (r << 24) | (g << 16) | (16 << 8) | 0xE0);
		if (w < 48) gx_overlay_rect_rgba(bx + 2 + w, by + 2, 48 - w, 6, 0x00000080);
	}
}

void gx_liquid_changed(void) { liquid_dirty = 1; }

void gx_world_changed(void) {
	last_x0 = -1;           // rebuild frames and sprites next frame
	lmap.counter = 1;       // and relight right away
}

// ---- the PC title screens (menu.pak: kind 11 pictures, kind 12 fonts) ----
// Menus are drawn on an 800 x 600 page (the PC game's layout), stretched to the screen, with
// premultiplied blending and smooth filtering like XNA's SpriteBatch.
#include "menu_font.h"
static Tex menu_tex[32];
static u8 *menu_data;

extern const unsigned char menu_pak_data[];
extern const unsigned int menu_pak_size;
int gx_load_menu_pack(const char *path) {
	if (menu_data) return 1;
	long size;
	if (path) menu_data = read_pak(path, &size);
	else {                                         // the copy built into the program
		menu_data = (u8 *)menu_pak_data;
		size = menu_pak_size;
		DCFlushRange(menu_data, size);
	}
	if (!menu_data) return 0;
	u32 count = rd32(menu_data + 4);
	for (u32 i = 0; i < count; i++) {
		const u8 *e = menu_data + 8 + i * 16;
		int kind = e[0], id = e[1];
		if ((kind != 11 && kind != 12) || id >= 32) continue;
		Tex *t = &menu_tex[id];
		t->w = rd16(e + 2); t->h = rd16(e + 4);
		t->pw = rd16(e + 6); t->ph = rd16(e + 8);
		u32 off = rd32(e + 12);
		if (off + (u32)t->pw * t->ph * 2 > (u32)size) continue;
		GX_InitTexObj(&t->obj, menu_data + off, t->pw, t->ph, kind == 12 ? GX_TF_IA8 : GX_TF_RGB5A3,
		              GX_CLAMP, GX_CLAMP, GX_FALSE);
		GX_InitTexObjLOD(&t->obj, GX_LINEAR, GX_LINEAR, 0, 0, 0, GX_FALSE, GX_FALSE, GX_ANISO_1);
		t->loaded = 1;
	}
	GX_InvalidateTexAll();
	bound = NULL;
	return menu_tex[20].loaded;
}
int gx_menu_loaded(void) { return menu_data && menu_tex[20].loaded; }
int gx_menu_tex_size(int id, int *w, int *h) {
	if (id < 0 || id >= 32 || !menu_tex[id].loaded) return 0;
	*w = menu_tex[id].w; *h = menu_tex[id].h;
	if (id == 1) *h *= 2;                 // the sky is stored at half height
	return 1;
}

static void blend_premul(int on) {
	GX_SetBlendMode(GX_BM_BLEND, on ? GX_BL_ONE : GX_BL_SRCALPHA, GX_BL_INVSRCALPHA, GX_LO_CLEAR);
}
void gx_menu_begin(void) {
	Mtx44 proj;
	guOrtho(proj, 0, 600, 0, 800, 0, 300);
	GX_LoadProjectionMtx(proj, GX_ORTHOGRAPHIC);
	blend_premul(1);
	GX_SetAlphaCompare(GX_ALWAYS, 0, GX_AOP_AND, GX_ALWAYS, 0);   // stars are drawn with alpha 0 (added on)
	bound = NULL;
}
void gx_menu_end(void *fb) {
	Mtx44 proj;
	guOrtho(proj, 0, efb_h, 0, efb_w, 0, 300);
	GX_LoadProjectionMtx(proj, GX_ORTHOGRAPHIC);
	blend_premul(0);
	GX_SetAlphaCompare(GX_GREATER, 0, GX_AOP_AND, GX_ALWAYS, 0);
	gx_finish(fb);
}

// SpriteBatch.Draw(texture, position, source, color, rotation, origin, scale, effects)
void gx_menu_sprite(int id, int sx, int sy, int sw, int sh, float x, float y, u32 rgba,
                    float rot, float ox, float oy, float scale, int flip) {
	if (id < 0 || id >= 32 || !menu_tex[id].loaded) return;
	const Tex *t = &menu_tex[id];
	if (sw <= 0) { sx = 0; sy = 0; sw = t->w; sh = t->h; }
	draw_part(t, sx, sy, sw, sh, x, y, ox, oy, rot, scale, flip, rgba);
}
// SpriteBatch.Draw(texture, destination rectangle, color): the whole picture stretched
void gx_menu_stretch(int id, float x, float y, float w, float h, u32 rgba) {
	if (id < 0 || id >= 32 || !menu_tex[id].loaded) return;
	const Tex *t = &menu_tex[id];
	bind(t);
	begin_quads(4);
	quad(x, y, w, h, rgba, 0, 0, (f32)t->w / t->pw, (f32)t->h / t->ph);
	GX_End();
}
void gx_menu_fill(float x, float y, float w, float h, u32 rgba) {
	bind(&white_tex);
	begin_quads(4);
	quad(x, y, w, h, rgba, 0, 0, 1, 1);
	GX_End();
}

static const MFont *mfont(int font) { return font ? &mfont_Mouse_Text : &mfont_Death_Text; }
static const MFGlyph *mglyph(const MFont *f, int code) {
	int lo = 0, hi = f->count - 1;
	while (lo <= hi) {
		int m = (lo + hi) / 2;
		if (f->g[m].code == code) return &f->g[m];
		if (f->g[m].code < code) lo = m + 1; else hi = m - 1;
	}
	return code == '?' ? NULL : mglyph(f, '?');
}
static int utf8_next(const char **s) {
	const u8 *p = (const u8 *)*s;
	int c = *p++;
	if (c >= 0xC0 && c < 0xE0 && (*p & 0xC0) == 0x80) c = ((c & 0x1F) << 6) | (*p++ & 0x3F);
	else if (c >= 0x80 && c < 0xC0) c = '?';
	*s = (const char *)p;
	return c;
}
// SpriteFont.MeasureString
void gx_menu_measure(int font, const char *s, float *w, float *h) {
	const MFont *f = mfont(font);
	float x = 0, width = 0, y = 0, lineH = f->line;
	int first = 1;
	while (*s) {
		int c = utf8_next(&s);
		if (c == '\r') continue;
		if (c == '\n') { lineH = f->line; x = 0; y += f->line; first = 1; continue; }
		const MFGlyph *g = mglyph(f, c);
		if (!g) continue;
		if (first) { x = g->kl > 0 ? g->kl : 0; first = 0; } else x += f->spacing + g->kl;
		x += g->kw;
		float prop = x + (g->kr > 0 ? g->kr : 0);
		if (prop > width) width = prop;
		x += g->kr;
		if (g->ch > lineH) lineH = g->ch;
	}
	*w = width; *h = y + lineH;
}
// SpriteBatch.DrawString(font, text, position, color, rotation, origin, scale)
void gx_menu_text(int font, const char *s, float x, float y, u32 rgba, float rot, float ox, float oy, float scale) {
	const MFont *f = mfont(font);
	const Tex *t = &menu_tex[20 + (font ? 1 : 0)];
	if (!t->loaded) return;
	float cx = 0, cy = 0;
	int first = 1;
	while (*s) {
		int c = utf8_next(&s);
		if (c == '\r') continue;
		if (c == '\n') { cx = 0; cy += f->line; first = 1; continue; }
		const MFGlyph *g = mglyph(f, c);
		if (!g) continue;
		if (first) { cx = g->kl > 0 ? g->kl : 0; first = 0; } else cx += f->spacing + g->kl;
		float gx = cx + g->cx, gy = cy + g->cy;
		if (g->bw > 1 || g->bh > 1)
			draw_part(t, g->bx, g->by, g->bw, g->bh, x, y, ox - gx, oy - gy, rot, scale, 0, rgba);
		cx += g->kw + g->kr;
	}
}

// A character as on the PC's character screens: Main.DrawPlayer with the player's position
// at (x, y) (top-left of the 20 x 42 body) on the menu page, in full light, nothing held.
void gx_menu_player(const Player *p, float x, float y) {
	blend_premul(0);
	f32 fx = (int)(x - 20 + p->width / 2), fy = (int)(y + p->height - 56 + 4);
	draw_player_body(p, fx, fy, 1.0f, 1.0f, 0, 0, 0);
	blend_premul(1);
	bound = NULL;
}

// A menu.pak picture drawn in the game (screen pixels): the breath bubbles
void gx_draw_menu_texture(int id, float x, float y, float scale, u32 rgba) {
	if (id < 0 || id >= 32 || !menu_tex[id].loaded) return;
	const Tex *t = &menu_tex[id];
	bind(t);
	begin_quads(4);
	quad(x, y, t->w * scale, t->h * scale, rgba, 0, 0, (f32)t->w / t->pw, (f32)t->h / t->ph);
	GX_End();
}
