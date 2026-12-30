// TerraView - what the NPC code converted by tools/il2c_npc.py needs: Vector2 and
// Rectangle helpers, reading world tiles, and hooks for things the Wii version
// does differently (items, doors, sounds, messages).
#ifndef TERRAVIEW_NPC_RT_H
#define TERRAVIEW_NPC_RT_H

#include <math.h>
#include <string.h>
#include "frame_rt.h"

typedef struct { float X, Y; } V2;

static inline V2 v2(double x, double y) { V2 v = { (float)x, (float)y }; return v; }
static inline V2 v2add(V2 a, V2 b) { return v2(a.X + b.X, a.Y + b.Y); }
static inline V2 v2sub(V2 a, V2 b) { return v2(a.X - b.X, a.Y - b.Y); }
static inline V2 v2mul(V2 a, double s) { return v2(a.X * s, a.Y * s); }
static inline V2 v2mul2(V2 a, V2 b) { return v2(a.X * b.X, a.Y * b.Y); }
static inline double v2len(V2 a) { return sqrtf(a.X * a.X + a.Y * a.Y); }
static inline void v2normalize(V2 *a) {
	float l = sqrtf(a->X * a->X + a->Y * a->Y);
	if (l > 0) { a->X /= l; a->Y /= l; }
}
static inline Rect rect4(int x, int y, int w, int h) { Rect r = { x, y, w, h }; return r; }
static inline int rect_hit(Rect a, Rect b) {
	return b.X < a.X + a.Width && a.X < b.X + b.Width && b.Y < a.Y + a.Height && a.Y < b.Y + b.Height;
}
static inline int imax(int a, int b) { return a > b ? a : b; }
static inline int imin(int a, int b) { return a < b ? a : b; }
static inline int sign(double a) { return a > 0 ? 1 : a < 0 ? -1 : 0; }
static inline double fclamp(double v, double lo, double hi) { return v < lo ? lo : v > hi ? hi : v; }
static inline double round_even(double v) { return rint(v); }
static inline int conv_i(double v) {          // (int) of a float, without C's undefined cases
	if (v != v) return 0;
	if (v >= 2147483647.0) return 2147483647;
	if (v <= -2147483648.0) return (int)-2147483647 - 1;
	return (int)v;
}
static inline int rgba(int r, int g, int b, int a) {
	return (int)(((unsigned)(r & 255) << 24) | ((g & 255) << 16) | ((b & 255) << 8) | (a & 255));
}
static inline int str_eq(const char *a, const char *b) { return !strcmp(a ? a : "", b ? b : ""); }
double rand_double(void);

// scratch places for writes the port doesn't keep (dust velocities and so on)
extern V2 g_scr_v;
extern Rect g_scr_r;
extern VTile g_scr_tile;
extern float g_scr_f, g_scr_af[64];
extern double g_scr_d;
extern int g_scr_i, g_scr_ai[64];
extern unsigned char g_scr_ab[256];
extern const char *g_scr_ao[64];

struct NPC;
struct GPlayer;

// An item as the converted code sees it (Player.inventory, shop slots)
typedef struct GItem {
	int type, stack, pick, axe, hammer, ammo, useAmmo, createTile, createWall, damage, value, maxStack;
	const char *name;
	int id;                 // TerraView's item id (variants are separate ids)
} GItem;
extern GItem g_inv[48], g_shop[40], g_item_dummy;
void item_set_name(GItem *g, const char *name);
void item_set_type(GItem *g, int type);

// strings built by the game code (String.Concat): kept in a small ring of buffers
const char *str_cat(int n, ...);
const char *str_int(int v);
const char *str_float(double v);

// The world the NPC code looks at (set by npc_set_world)
extern World *npc_world;
VTile *nt_get(int x, int y);
void  nt_store(VTile *v);                  // write a changed tile copy back to the world
void  rt_square_frame(int x, int y);       // WorldGen.SquareTileFrame
int   rt_light_color(int x, int y);        // Lighting.GetColor (gray rgba)
extern float (*rt_light_fn)(int x, int y);

// NPC texture sizes (frames are stacked vertically: height / Main.npcFrameCount)
int npc_tex_w(int type);
int npc_tex_h(int type);
struct NPC *npc_new_object(void);

// hooks
struct Projectile *proj_new_object(void);
// the pointer, in world pixels (Main.mouseState + Main.screenPosition, which stays 0, 0)
int  rt_mouse_x(void);
int  rt_mouse_y(void);
int  rt_wg_place_tile(int x, int y, int type, int mute, int forced, int plr, int style);
int  rt_place_alch(int x, int y, int style);
void rt_range_frame(int x0, int y0, int x1, int y1);
int  rt_proj_kill_wall(int x, int y);
int  rt_player_hurt(struct GPlayer *pl, int damage, int hitDirection, int pvp, int quiet, const char *deathText, int crit);
void rt_player_add_buff(struct GPlayer *pl, int type, int time);
int  rt_npc_door(int open, int x, int y, int direction);
int  rt_npc_kill_tile(int x, int y, int fail);   // fail = only hit it, like a hook landing
void rt_new_text(const char *text);
void rt_start_invasion(void);                         // Main.StartInvasion
int  rt_read_sign(int x, int y);                      // Sign.ReadSign / TextSign (tombstones)
void rt_text_sign(int i, const char *text);
void rt_combat_text(Rect r, int color, const char *text, int crit);
void rt_add_light(int x, int y, double light);
void rt_sound(int type, int x, int y, int style);   // Main.PlaySound

#endif
