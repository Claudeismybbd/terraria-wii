// TerraView - textured drawing with the Wii's GX graphics chip.
#ifndef TERRAVIEW_RENDER_GX_H
#define TERRAVIEW_RENDER_GX_H

#include <gccore.h>
#include "world.h"

// Set up GX for the given video mode. Call once after VIDEO_Init.
void gx_init(GXRModeObj *rmode, void *first_fb);

// Load terraview.pak (block and wall textures). Returns how many textures
// were loaded, or 0 if the file wasn't found / couldn't be read.
int  gx_load_textures(const char *path);
// Optional console-edition menu pictures (ui_console.pak, kind 9). Returns how many loaded.
int  gx_load_ui_pack(const char *path);
void gx_draw_texture_part(int kind, int id, float sx, float sy, float sw, float sh,
                          float dx, float dy, float dw, float dh, u32 rgba);
int  gx_textures_loaded(void);
// Where the time of a frame goes (shown with Dev options): perf_mark(k) adds the time since the
// last mark to part k.
enum { PERF_RULES, PERF_LIGHT, PERF_SCENE, PERF_DRAW, PERF_GPU, PERF_WAIT, PERF_COUNT };
extern unsigned perf_time[PERF_COUNT];        // in timer ticks
void perf_mark(int part);
// Lend the game pictures' memory (about 16 MB) while making a new world; NULL if none.
void *gx_textures_borrow(size_t *size);
int   gx_textures_return(void);       // read the pictures back into it

// Draw the world with textures (call gx_finish afterwards to show it).
// cam_x, cam_y: world tile at the screen centre, in 1/256 tiles.
// tile_px: size of one tile on screen in pixels (8, 16 or 32).
void gx_draw_world(World *w, long cam_x, long cam_y, int tile_px, void *fb);

// Draw the player on top of the world (call after gx_draw_world, before gx_finish).
#include "player.h"
void gx_draw_player(const Player *p, long cam_x, long cam_y, int tile_px);
// Water and lava for the area gx_draw_world just drew (call after the player).
void gx_draw_liquids(void);

// Overlay drawn by the GPU on top of the world, then gx_finish copies the
// finished picture to framebuffer fb.
void gx_overlay_rect(int x, int y, int w, int h, u32 rgb);
void gx_overlay_rect_rgba(int x, int y, int w, int h, u32 rgba);   // see-through boxes
u32 gx_ui_texel(int id, int x, int y);          // one pixel of a console menu picture (RGBA), for the CPU-drawn map
void gx_overlay_text(int x, int y, const char *s, int bright);
void gx_finish(void *fb);

// Whole texture (kind/id as in terraview.pak) at screen (x, y), scaled. 0 if missing.
void gx_draw_texture(int kind, int id, float x, float y, float scale, u32 rgba);
int  gx_texture_size(int kind, int id, int *w, int *h);
// Text in a color (rgba), faded by bright (0-255)
// width of text in pixels (the console font is narrower than the built-in one)
int  gx_text_width(const char *s);
void gx_overlay_text_scaled(int cx, int cy, const char *s, u32 rgba, float scale);   // centred, console font
int  gx_set_armor_pack(const char *path);     // armor.pak: pieces are read from the card when worn
void gx_draw_item_text(long cam_x, long cam_y, int tile_px);                         // pickup text
void gx_overlay_text_color(int x, int y, const char *s, unsigned int rgba, int bright);
// Enemies and town NPCs (call after gx_draw_world)
void gx_draw_npcs(long cam_x, long cam_y, int tile_px);
// Arrows, bullets, magic, hooks and flails with their chains
void gx_draw_projectiles(long cam_x, long cam_y, int tile_px);
// Damage numbers (call last, before the overlays)
void gx_draw_combat_text(long cam_x, long cam_y, int tile_px);
// Items lying in the world (call after gx_draw_world, before the player).
void gx_draw_drops(long cam_x, long cam_y, int tile_px);
// Inventory icon for item id (variants tinted), fitted into a box x box square at (x, y).
void gx_draw_item_icon(int id, float x, float y, float box, u32 rgba);
// Call after the world changed (mining, building), so the next frame redraws it.
void gx_world_changed(void);
void gx_draw_dust(long cam_x, long cam_y, int tile_px);
void gx_draw_gore(long cam_x, long cam_y, int tile_px);
// Health bars (and the name under the pointer) for NPCs; mouse in world pixels
void gx_draw_npc_bars(long cam_x, long cam_y, int tile_px, float mouse_x, float mouse_y);
// Only water or lava moved: redraw just the liquid.
void gx_liquid_changed(void);
extern int view_x0, view_y0, view_x1, view_y1;

// ---- 240p and picture filters ----
// 240p: everything is still drawn at full height, then each pair of lines becomes one. The art's
// pixels are 2 x 2, so every one of them lands on exactly one line of a CRT.
enum { FILTER_OFF, FILTER_SCANLINES, FILTER_CRT, FILTER_COUNT };
extern int gx_filter;                      // for flat screens; not used in 240p
void gx_set_output(GXRModeObj *out, int half);   // the mode the TV is in; half = 240p
u32 *gx_capture_buffer(void);              // a full-size frame in normal memory (the map is drawn there in 240p)
int  gx_took_frame(void);                  // 1 once after a frame the GPU made
#endif

// ---- the PC title screens (menu.pak) ----
// All drawn on an 800 x 600 page between gx_menu_begin and gx_menu_end (which shows the frame).
// Colors are XNA colors (premultiplied: 0xRRGGBBAA).
enum { MP_LOGO, MP_SKY, MP_CLOUD0, MP_SUN = 6, MP_MOON, MP_STAR0, MP_CURSOR = 13, MP_BUBBLE = 14 };
void gx_draw_menu_texture(int id, float x, float y, float scale, u32 rgba);   // in the game, screen pixels
int  gx_load_menu_pack(const char *path);
int  gx_menu_loaded(void);
int  gx_menu_tex_size(int id, int *w, int *h);
void gx_menu_begin(void);
void gx_menu_end(void *fb);
void gx_menu_sprite(int id, int sx, int sy, int sw, int sh, float x, float y, u32 rgba,
                    float rot, float ox, float oy, float scale, int flip);
void gx_menu_stretch(int id, float x, float y, float w, float h, u32 rgba);
void gx_menu_fill(float x, float y, float w, float h, u32 rgba);
// font 0 = Death_Text (the big menu font), 1 = Mouse_Text (small)
void gx_menu_measure(int font, const char *s, float *w, float *h);
void gx_menu_text(int font, const char *s, float x, float y, u32 rgba, float rot, float ox, float oy, float scale);
void gx_menu_player(const Player *p, float x, float y);
