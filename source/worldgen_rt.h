// TerraView - runtime for the world generator converted from Terraria 1.0.6.1
// (worldgen_gen.c, made by tools/il2c_gen.py). The converted code reaches tiles only
// through the wg_get_* / wg_set_* functions below, so it runs on either tile store:
//   WG_EXACT  every field of every tile, like the game (PC checks against the real game)
//   otherwise the Wii's packed World (2 bytes a tile, plus side tables)
#ifndef TERRAVIEW_WORLDGEN_RT_H
#define TERRAVIEW_WORLDGEN_RT_H
#include <math.h>
#include <stdint.h>
#include <stdlib.h>
#include <setjmp.h>
#include "netrand.h"

typedef struct { float X, Y; } V2;
typedef struct { int X, Y, Width, Height; } GRect;
static inline V2 v2(float x, float y) { V2 v = { x, y }; return v; }
static inline V2 v2add(V2 a, V2 b) { return v2(a.X + b.X, a.Y + b.Y); }
static inline int v2ne(V2 a, V2 b) { return a.X != b.X || a.Y != b.Y; }
static inline GRect grect(int x, int y, int w, int h) { GRect r = { x, y, w, h }; return r; }

// .NET's float -> int: truncate; out of range or NaN gives int.MinValue (x64 cvttsd2si)
static inline int conv_i(double x) {
	if (!(x > -2147483649.0 && x < 2147483648.0)) return (int)0x80000000u;
	return (int)x;
}
static inline int idiv_div(int a, int b) { if (b == 0) return 0; if (b == -1) return (int)(0u - (unsigned)a); return a / b; }
static inline int idiv_rem(int a, int b) { if (b == 0 || b == -1) return 0; return a % b; }
static inline int wg_absi(int a) { return a < 0 ? (int)(0u - (unsigned)a) : a; }

// objects the generator touches
typedef struct { int type, stack; char name[32]; } GenItem;
typedef struct { int x, y; GenItem item[20]; } GenChest;
typedef struct { int active, type, homeless, homeTileX, homeTileY, direction; float x, y; } GenNPC;
typedef struct { int x, y, kill, delay; } GenLiquid;
typedef struct { int x, y; } GenLiqBuf;

#define WG_MAX_CHESTS 1000
#define WG_MAX_NPCS   1001
#define WG_MAX_LIQUID 5000
#define WG_MAX_LIQBUF 10000
extern GenChest *wgg_chest[WG_MAX_CHESTS];
extern GenNPC wgg_npc[WG_MAX_NPCS];
extern GenLiquid wgg_liquid[WG_MAX_LIQUID];
extern GenLiqBuf wgg_liqbuf[WG_MAX_LIQBUF];
extern NetRand wgg_genRand, wgg_mainRand, wgg_rand_dummy;

// dummies for things the world doesn't need
extern GenItem wgg_item_dummy; extern GenNPC wgg_npc_dummy; extern GenLiquid wgg_liquid_dummy; extern GenLiqBuf wgg_liqbuf_dummy;
extern V2 wgg_v2_dummy; extern GRect wgg_rect_dummy; extern float wgg_f_dummy; extern double wgg_d_dummy; extern int wgg_i_dummy;
extern int wgg_ai_dummy[]; extern unsigned char wgg_ab_dummy[]; extern float wgg_af_dummy[]; extern double wgg_ad_dummy[];
extern GenChest *wgg_ac_dummy[]; extern GenItem wgg_am_dummy[]; extern GenNPC wgg_an_dummy[]; extern GenLiquid wgg_aq_dummy[];
extern GenLiqBuf wgg_aB_dummy[]; extern const char *wgg_as_dummy[];

// A tile handle: (x << 12 | y) + 1 (worlds are at most 2400 tall). Tiles outside the world
// are null in the game, so they get the handle 0: "Main.tile[x, y] != null" turns into a
// test of the handle, and touching a null tile throws.
extern int wgg_Main_maxTilesX, wgg_Main_maxTilesY;
static inline int wg_th(int x, int y) {
	if ((unsigned)x >= (unsigned)wgg_Main_maxTilesX || (unsigned)y >= (unsigned)wgg_Main_maxTilesY) return 0;
	return ((x << 12) | y) + 1;
}
#define TH(x, y) wg_th((x), (y))
#define TH_BAD(t) ((t) == 0)

// The game's (float)(maxTilesX / 4200) for 4200 and wider; for narrower worlds (Tiny) the real
// fraction, times a per-place tuning factor (worldgen.c), since the integer division would
// leave them with no jungle or deserts. site: 0 sand, 1-2 jungle, 3 treasure.
extern float wg_tiny_site[4];
static inline float wg_width_scale(int q, int site) {
	return wgg_Main_maxTilesX < 4200 ? (float)wgg_Main_maxTilesX / 4200.0f * wg_tiny_site[site] : (float)q;
}

// C#'s try/catch: a try pushes its jmp_buf; wg_raise jumps to the innermost catch.
// Outside any try the game would have crashed; we carry on (that never happens for the
// worlds checked against the real game).
void wg_try_push(jmp_buf *jb);
void wg_try_pop(jmp_buf *jb);
jmp_buf *wg_try_top(void);
int  wg_in_try(void);
void wg_raise(void);
#define TH_X(t) ((int)((unsigned)((t) - 1) >> 12))
#define TH_Y(t) ((int)((unsigned)((t) - 1) & 4095))

int  wg_get_active(int t);          void wg_set_active(int t, int v);
int  wg_get_type(int t);            void wg_set_type(int t, int v);
int  wg_get_wall(int t);            void wg_set_wall(int t, int v);
int  wg_get_liquid(int t);          void wg_set_liquid(int t, int v);
int  wg_get_lava(int t);            void wg_set_lava(int t, int v);
int  wg_get_frameX(int t);          void wg_set_frameX(int t, int v);
int  wg_get_frameY(int t);          void wg_set_frameY(int t, int v);
int  wg_get_frameNumber(int t);     void wg_set_frameNumber(int t, int v);
int  wg_get_wallFrameX(int t);      void wg_set_wallFrameX(int t, int v);
int  wg_get_wallFrameY(int t);      void wg_set_wallFrameY(int t, int v);
int  wg_get_wallFrameNumber(int t); void wg_set_wallFrameNumber(int t, int v);
int  wg_get_lighted(int t);         void wg_set_lighted(int t, int v);
int  wg_get_checkingLiquid(int t);  void wg_set_checkingLiquid(int t, int v);
int  wg_get_skipLiquid(int t);      void wg_set_skipLiquid(int t, int v);
void wg_tile_reset(int t);                     // Main.tile[x, y] = new Tile()
void wg_tile_copy(int dst, int src);

void wg_status(const char *text);              // Main.statusText
const char *wg_cat(int n, ...);                // String.Concat
const char *wg_itoa(int v);
const char *wg_ftoa(double v);
void wg_item_set(GenItem *m, int type);        // Item.SetDefaults(int)
void wg_item_set_name(GenItem *m, const char *name);   // Item.SetDefaults(string)
int  wg_chest_create(int x, int y);            // Chest.CreateChest
int  wg_chest_destroy(int x, int y);
int  wg_new_npc(int x, int y, int type, int start);    // NPC.NewNPC
int  wg_time_ticks(void);
int           *wg_newarr_i(int n);
unsigned char *wg_newarr_b(int n);
float         *wg_newarr_f(int n);
double        *wg_newarr_d(int n);
void wg_throw(void);
#endif
