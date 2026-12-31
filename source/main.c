// TerraView - Terraria 1.0.6.1 for Wii (work in progress)
//
// Picks a world (.wld) and a character (.plr) from the SD card or USB drive,
// then lets you run around, mine and build, and save the world.
//
// Controls (Wii Remote pointed at the screen, Nunchuk recommended; or GameCube controller):
//   Move         Nunchuk stick or D-pad (GC: stick)      Jump        A
//   Aim          point the Wii Remote (GC: C-stick)      Use item    B (trigger)
//   Hotbar       + / -  (GC: R / L)                      Drop down   down
//   Inventory    1  (GC: Y)                              Zoom        2  (GC: Z)
//   Open chests and doors, take one item in the inventory:  C on the Nunchuk, Up on the
//   Wii Remote (GC: X)
//   Pause menu (save, free camera, quit, change time)   HOME  (GC: Start)
//   A Classic Controller works like the GameCube one: + is Start, - is Z, ZR also uses the item, ZL also jumps
#include <stdio.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <dirent.h>
#include <sys/stat.h>
#include <ctype.h>
#include <ogc/lwp_watchdog.h>
#include <gccore.h>
#include <ogc/lwp_watchdog.h>
#include <wiiuse/wpad.h>
#include <fat.h>
#include <unistd.h>

#include "world.h"
#include "sdfast.h"
#include "colors.h"
#include "render_gx.h"
#include "player.h"
#include "light.h"
#include "edit.h"
#include "scene.h"
#include "drops.h"
#include "ui_inv.h"
#include "ui_console.h"
#include "npc.h"
#include "combat.h"
#include "cursor.h"

static int smart_hit, smart_tx, smart_ty;       // the smart cursor's tile (drawn with a box)
// the console cursor works on the world: not while the inventory or a chat is open
static int use_world_cursor(const Player *p) { (void)p; return 1; }
#include "sound.h"
#include "worldgen.h"
#include "menu_pc.h"
static int show_item_text = 1;            // Main.showItemText (Settings: Pickup Text)
static int auto_save = 1;                 // Main.autoSave (Settings: Autosave)
static int autosave_frames;
static int text_entry(const char *title, char *text, int cap);
#include <malloc.h>
#include <math.h>

extern u8 console_font_8x16[];   // the font built into libogc

// ---------------------------------------------------------------- video ----
static GXRModeObj *rmode;
static u32 *xfb[2];
static int  cur_fb;
static int  scr_w, scr_h;          // in pixels
#define EDGE 16                    // TVs hide a strip like this along the bottom: no text there
static u32 *fb;                    // buffer the CPU draws in this frame (2 pixels per u32)
static u32 *gpu_fb;                // where the GPU puts its frames (the same, except in 240p)
static volatile u32 retraces;               // how many times the TV has started a new picture
static void on_retrace(u32 n) { (void)n; retraces++; }
static int  crt240;                // 240p for CRT TVs (Settings: Picture)
static GXRModeObj *base_mode;

static void video_next_buffer(void) {
	gpu_fb = xfb[cur_fb];
	fb = crt240 ? gx_capture_buffer() : gpu_fb;
}

// Switch between the TV's normal mode and 240p
static void video_set_240p(int on) {
	GXRModeObj *low = &TVNtsc240Ds;
	switch (VIDEO_GetCurrentTvMode()) {
	case VI_PAL: low = &TVPal264Ds; break;
	case VI_EURGB60: low = &TVEurgb60Hz240Ds; break;
	case VI_MPAL: low = &TVMpal240Ds; break;
	}
	crt240 = on;
	rmode = on ? low : base_mode;
	VIDEO_SetBlack(true);
	VIDEO_Flush();
	VIDEO_WaitVSync();
	VIDEO_Configure(rmode);
	for (int i = 0; i < 2; i++) VIDEO_ClearFrameBuffer(rmode, xfb[i], COLOR_BLACK);
	gx_set_output(rmode, on);
	VIDEO_SetNextFramebuffer(xfb[0]);
	VIDEO_SetBlack(false);
	VIDEO_Flush();
	VIDEO_WaitVSync();
	VIDEO_WaitVSync();
	cur_fb = 1;
	video_next_buffer();
}

static void video_init(void) {
	VIDEO_Init();
	rmode = VIDEO_GetPreferredMode(NULL);
	if (rmode->efbHeight != rmode->xfbHeight && rmode->xfbHeight > 528) rmode = &TVPal528IntDf;   // 50 Hz: a mode as tall as what's drawn
	base_mode = rmode;
	for (int i = 0; i < 2; i++)
		xfb[i] = (u32 *)MEM_K0_TO_K1(SYS_AllocateFramebuffer(rmode));
	VIDEO_Configure(rmode);
	VIDEO_SetNextFramebuffer(xfb[0]);
	VIDEO_SetBlack(false);
	VIDEO_Flush();
	VIDEO_WaitVSync();
	if (rmode->viTVMode & VI_NON_INTERLACE) VIDEO_WaitVSync();
	scr_w = rmode->fbWidth;
	scr_h = rmode->xfbHeight;
	cur_fb = 1;
	video_next_buffer();
	gx_init(rmode, xfb[0]);
	VIDEO_SetPostRetraceCallback(on_retrace);
}

static unsigned frames_shown;
static void video_present(void) {
	if (!gx_took_frame() && crt240) {              // drawn by the CPU (the map): pairs of lines become one
		int n = scr_w / 2;
		for (int y = 0; y < rmode->xfbHeight; y++) {
			const u32 *a = fb + y * 2 * n, *b = a + n;
			u32 *o = gpu_fb + y * n;
			for (int x = 0; x < n; x++) o[x] = (((a[x] ^ b[x]) & 0xFEFEFEFE) >> 1) + (a[x] & b[x]);
		}
		DCFlushRange(fb, scr_w * scr_h * 2);     // (the GPU uses this memory too)
	}
	VIDEO_SetNextFramebuffer(gpu_fb);
	VIDEO_Flush();
	VIDEO_WaitVSync();
	frames_shown++;
	cur_fb ^= 1;
	video_next_buffer();
}

// The Wii framebuffer is YUV: each u32 holds 2 pixels as Y1 Cb Y2 Cr.
static inline void rgb_to_ycc(u32 c, int *y, int *cb, int *cr) {
	int r = (c >> 16) & 255, g = (c >> 8) & 255, b = c & 255;
	*y  = (( 66 * r + 129 * g +  25 * b + 128) >> 8) + 16;
	*cb = ((-38 * r -  74 * g + 112 * b + 128) >> 8) + 128;
	*cr = ((112 * r -  94 * g -  18 * b + 128) >> 8) + 128;
}
static inline u32 pack_pair(u32 c0, u32 c1) {
	int y0, cb0, cr0, y1, cb1, cr1;
	rgb_to_ycc(c0, &y0, &cb0, &cr0);
	if (c1 == c0) { y1 = y0; cb1 = cb0; cr1 = cr0; }
	else rgb_to_ycc(c1, &y1, &cb1, &cr1);
	return ((u32)y0 << 24) | ((u32)((cb0 + cb1) >> 1) << 16) |
	       ((u32)y1 << 8) | (u32)((cr0 + cr1) >> 1);
}

static int use_gx;   // this frame is drawn by the GPU: overlays must go through GX too

static void fill_rect(int x, int y, int w, int h, u32 rgb) {
	if (use_gx) { gx_overlay_rect(x, y, w, h, rgb); return; }
	u32 pair = pack_pair(rgb, rgb);
	if (x < 0) { w += x; x = 0; }
	if (y < 0) { h += y; y = 0; }
	if (x + w > scr_w) w = scr_w - x;
	if (y + h > scr_h) h = scr_h - y;
	for (int j = y; j < y + h; j++) {
		u32 *row = fb + j * (scr_w / 2);
		for (int i = x / 2; i < (x + w + 1) / 2; i++) row[i] = pair;
	}
}

// Text in white (or any gray level): only touches the brightness of each pixel.
static void draw_text(int x, int y, const char *s, int bright) {
	if (use_gx) { gx_overlay_text(x, y, s, bright); return; }
	int yv = 16 + bright * 219 / 255;
	for (; *s; s++, x += 8) {
		const u8 *g = &console_font_8x16[(u8)*s * 16];
		for (int r = 0; r < 16; r++) {
			int py = y + r;
			if (py < 0 || py >= scr_h) continue;
			u32 *row = fb + py * (scr_w / 2);
			for (int c = 0; c < 8; c++) {
				if (!(g[r] & (0x80 >> c))) continue;
				int px = x + c;
				if (px < 0 || px >= scr_w) continue;
				u32 v = row[px / 2];
				v = (px & 1) ? (v & 0xFFFF00FF) | ((u32)yv << 8)
				             : (v & 0x00FFFFFF) | ((u32)yv << 24);
				// make the pair gray so text stays readable on colored tiles
				v = (v & 0xFF00FF00) | (128 << 16) | 128;
				row[px / 2] = v;
			}
		}
	}
}

static void textf(int x, int y, int bright, const char *fmt, ...) {
	char buf[128];
	va_list ap;
	va_start(ap, fmt);
	vsnprintf(buf, sizeof buf, fmt, ap);
	va_end(ap);
	draw_text(x, y, buf, bright);
}

// ---------------------------------------------------------------- input ----
enum { K_UP = 1, K_DOWN = 2, K_LEFT = 4, K_RIGHT = 8, K_A = 16, K_B = 32,
       K_PLUS = 64, K_MINUS = 128, K_HOME = 256, K_ONE = 512, K_TWO = 1024, K_ALT = 2048,
       K_Z = 4096, K_C = 8192,
       K_GL = 16384, K_GR = 32768, K_GZ = 65536,
       K_START = 131072 };   // K_GL/R/Z: GameCube L / R / Z while the console menu is open; K_START: GameCube Start (it also sets K_HOME)
static int input_menu;                            // the console menu is open: Z doesn't jump
static u32 keys_held, keys_down;
static float cursor_x = 320, cursor_y = 240;   // pointer position on screen
static int   cursor_valid;
static int   ir_ok;                             // the Wii Remote points at the screen this frame
static int   stick_cursor;                      // the GameCube C-stick drives the cursor (console style)
static float cstick_x, cstick_y;                // C-stick, -1..1 (the console's right stick)
static float lstick_x, lstick_y;                // main stick or Nunchuk stick, -1..1 (the left stick)

// The console's Power and Reset buttons (also the Wii Remote's power button, and Dolphin's
// Stop, which presses Power). Set from an interrupt, acted on in input_scan.
static volatile int quit_request;              // 1 reset, 2 power off
static volatile int gen_saving;                // a new world is being written to the card
static void on_reset(u32 irq, void *ctx) { (void)irq; (void)ctx; quit_request = 1; }
static void on_power(void) { quit_request = 2; }
static void on_wpad_power(s32 chan) { (void)chan; quit_request = 2; }

// Turn off cleanly: stop the music (it reads the SD card), then unmount the SD card and USB
// drive so everything written is really on them. Quitting without this can leave the card
// half-written (in Dolphin: "Failed to sync SD card with folder").
static void shutdown_now(int power_off) {
	while (gen_saving) usleep(10000);          // let a new world finish writing (a second or two)
	sound_shutdown();
	fatUnmount("sd:");
	fatUnmount("usb:");
	if (power_off) SYS_ResetSystem(SYS_POWEROFF, 0, 0);
	exit(0);
}

// Free memory, for the menus: never-used space in MEM1 and MEM2 plus free space inside the heap.
static void mem_report(char *out, size_t cap) {
	struct mallinfo mi = mallinfo();
	u32 a1 = (u32)SYS_GetArena1Hi() - (u32)SYS_GetArena1Lo();
	u32 a2 = (u32)SYS_GetArena2Hi() - (u32)SYS_GetArena2Lo();
	snprintf(out, cap, "Free: MEM1 %uK MEM2 %uK heap %uK",
	         (unsigned)(a1 / 1024), (unsigned)(a2 / 1024), (unsigned)(mi.fordblks / 1024));
}

// The Classic Controller works like the GameCube one, which has the same places for most things.
// + is Start and - is Select (zoom); ZR uses the item and ZL jumps, so both thumbs can stay on the
// sticks. In the console menu ZL / ZR change the menu.
static int classic_used;
static void classic_stick(const joystick_t *j, int *x, int *y) {
	float m = j->mag > 1 ? 1 : j->mag, a = j->ang * 3.14159265f / 180.0f;      // 0 = up, 90 = right
	if (!(m > 0.2f)) return;
	*x = (int)(sinf(a) * m * 90);
	*y = (int)(cosf(a) * m * 90);
}
static void classic_as_gc(const classic_ctrl_t *c, u32 *w, u32 *g, u32 *k, int *sx, int *sy, int *csx, int *csy) {
	static const struct { u32 from, to; } same[] = {
		{ WPAD_CLASSIC_BUTTON_A, PAD_BUTTON_A }, { WPAD_CLASSIC_BUTTON_B, PAD_BUTTON_B },
		{ WPAD_CLASSIC_BUTTON_X, PAD_BUTTON_X }, { WPAD_CLASSIC_BUTTON_Y, PAD_BUTTON_Y },
		{ WPAD_CLASSIC_BUTTON_FULL_L, PAD_TRIGGER_L }, { WPAD_CLASSIC_BUTTON_FULL_R, PAD_TRIGGER_R },
		{ WPAD_CLASSIC_BUTTON_UP, PAD_BUTTON_UP }, { WPAD_CLASSIC_BUTTON_DOWN, PAD_BUTTON_DOWN },
		{ WPAD_CLASSIC_BUTTON_LEFT, PAD_BUTTON_LEFT }, { WPAD_CLASSIC_BUTTON_RIGHT, PAD_BUTTON_RIGHT },
		{ WPAD_CLASSIC_BUTTON_PLUS, PAD_BUTTON_START } };
	u32 b = *w & 0xFFFF0000;                      // (the same bits as the Nunchuk's buttons)
	*w &= 0xFFFF;
	int x = *sx, y = *sy, cx = *csx, cy = *csy;
	classic_stick(&c->ljs, sx, sy);
	classic_stick(&c->rjs, csx, csy);
	classic_used = b || x != *sx || y != *sy || cx != *csx || cy != *csy;
	for (size_t i = 0; i < sizeof same / sizeof *same; i++) if (b & same[i].from) *g |= same[i].to;
	if (b & WPAD_CLASSIC_BUTTON_HOME) *k |= K_HOME;
	if (input_menu) {
		if (b & WPAD_CLASSIC_BUTTON_ZL) *k |= K_MINUS;
		if (b & WPAD_CLASSIC_BUTTON_ZR) *k |= K_PLUS;
	} else {
		if (b & WPAD_CLASSIC_BUTTON_ZL) *k |= K_A;
		if (b & WPAD_CLASSIC_BUTTON_ZR) *k |= K_B;
		if (b & WPAD_CLASSIC_BUTTON_MINUS) *g |= PAD_TRIGGER_Z;
	}
}

static void input_scan(void) {
	classic_used = 0;
	if (quit_request) shutdown_now(quit_request == 2);
	WPAD_ScanPads();
	PAD_ScanPads();
	u32 w = WPAD_ButtonsHeld(0), g = PAD_ButtonsHeld(0);
	int sx = PAD_StickX(0), sy = PAD_StickY(0), csx = PAD_SubStickX(0), csy = PAD_SubStickY(0);
	// Nunchuk stick, if one is plugged in
	float nx = 0, ny = 0;
	WPADData *wd = WPAD_Data(0);
	if (wd && wd->exp.type == WPAD_EXP_NUNCHUK && wd->exp.nunchuk.js.mag > 0.4f) {
		float a = wd->exp.nunchuk.js.ang * 3.14159265f / 180.0f;   // 0 = up, 90 = right
		nx = sinf(a);
		ny = cosf(a);
	}
	u32 k = 0;
	if (wd && wd->exp.type == WPAD_EXP_CLASSIC) classic_as_gc(&wd->exp.classic, &w, &g, &k, &sx, &sy, &csx, &csy);
	if ((w & WPAD_BUTTON_UP)    || (g & PAD_BUTTON_UP)    || sy >  40 || ny >  0.5f) k |= K_UP;
	if ((w & WPAD_BUTTON_DOWN)  || (g & PAD_BUTTON_DOWN)  || sy < -40 || ny < -0.5f) k |= K_DOWN;
	if ((w & WPAD_BUTTON_LEFT)  || (g & PAD_BUTTON_LEFT)  || sx < -40 || nx < -0.5f) k |= K_LEFT;
	if ((w & WPAD_BUTTON_RIGHT) || (g & PAD_BUTTON_RIGHT) || sx >  40 || nx >  0.5f) k |= K_RIGHT;
	if ((w & WPAD_BUTTON_A)     || (g & PAD_BUTTON_A))     k |= K_A;
	if ((w & WPAD_BUTTON_B)     || (g & PAD_BUTTON_B))     k |= K_B;
	// in the console menu the GameCube pad works like the console's: L / R change the crafting
	// category, Z + L / R change the menu, X takes one / drops (the console's X), Z alone does nothing
	if (input_menu) {
		if (g & PAD_TRIGGER_L) k |= K_GL;
		if (g & PAD_TRIGGER_R) k |= K_GR;
		if (g & PAD_TRIGGER_Z) k |= K_GZ;
		if (g & PAD_BUTTON_X) k |= K_TWO;
		g &= ~(PAD_TRIGGER_L | PAD_TRIGGER_R | PAD_TRIGGER_Z | PAD_BUTTON_X);
	}
	if (g & (PAD_BUTTON_A | PAD_BUTTON_B | PAD_BUTTON_X | PAD_BUTTON_Y | PAD_TRIGGER_L | PAD_TRIGGER_R | PAD_TRIGGER_Z |
	         PAD_BUTTON_UP | PAD_BUTTON_DOWN | PAD_BUTTON_LEFT | PAD_BUTTON_RIGHT)) ui_pad = PAD_GC;   // button hints follow
	if (w & (WPAD_BUTTON_A | WPAD_BUTTON_B | WPAD_BUTTON_1 | WPAD_BUTTON_2 | WPAD_BUTTON_PLUS | WPAD_BUTTON_MINUS |
	         WPAD_BUTTON_UP | WPAD_BUTTON_DOWN | WPAD_BUTTON_LEFT | WPAD_BUTTON_RIGHT)) ui_pad = PAD_WII;  // the last pad used
	if (classic_used) ui_pad = PAD_CLASSIC;
	if ((w & WPAD_BUTTON_PLUS)  || (g & PAD_TRIGGER_R))    k |= K_PLUS;
	if ((w & WPAD_BUTTON_MINUS) || (g & PAD_TRIGGER_L))    k |= K_MINUS;
	if (w & WPAD_NUNCHUK_BUTTON_Z) k |= input_menu ? K_Z : (K_A | K_Z);   // Nunchuk Z also jumps
	if (w & WPAD_NUNCHUK_BUTTON_C) k |= K_C;
	if ((w & WPAD_BUTTON_HOME)  || (g & PAD_BUTTON_START)) k |= K_HOME;
	if (g & PAD_BUTTON_START) k |= K_START;
	if ((w & WPAD_BUTTON_1)     || (g & PAD_BUTTON_Y))     k |= K_ONE;
	if ((w & WPAD_BUTTON_2)     || (g & PAD_TRIGGER_Z))    k |= K_TWO;
	if ((w & WPAD_NUNCHUK_BUTTON_C) || (w & WPAD_BUTTON_UP) || (g & PAD_BUTTON_X)) k |= K_ALT;
	keys_down = k & ~keys_held;
	keys_held = k;
	// pointer: Wii Remote infrared, or the GameCube C-stick moving a cursor
	cstick_x = (csx > 15 || csx < -15) ? csx / 90.0f : 0;
	cstick_y = (csy > 15 || csy < -15) ? csy / 90.0f : 0;
	if (cstick_x > 1) cstick_x = 1; if (cstick_x < -1) cstick_x = -1;
	if (cstick_y > 1) cstick_y = 1; if (cstick_y < -1) cstick_y = -1;
	lstick_x = (sx > 15 || sx < -15) ? sx / 90.0f : nx * (wd && wd->exp.type == WPAD_EXP_NUNCHUK ? wd->exp.nunchuk.js.mag : 0);
	lstick_y = (sy > 15 || sy < -15) ? sy / 90.0f : ny * (wd && wd->exp.type == WPAD_EXP_NUNCHUK ? wd->exp.nunchuk.js.mag : 0);
	ir_ok = wd && wd->ir.valid && ui_pad != PAD_CLASSIC;   // (the Wii Remote just hangs there then)
	if (ir_ok) {
		cursor_x = wd->ir.x;
		cursor_y = wd->ir.y;
		cursor_valid = 1;
		stick_cursor = 0;
	} else {
		if (cstick_x || cstick_y) {
			if (!stick_cursor) cursor_console_reset();
			stick_cursor = 1;                         // the C-stick takes over (Player.UpdateMouse)
			cursor_valid = 1;
		}
	}
	if (cursor_x < 0) cursor_x = 0;
	if (cursor_y < 0) cursor_y = 0;
	if (cursor_x > scr_w - 1) cursor_x = scr_w - 1;
	if (cursor_y > scr_h - 1) cursor_y = scr_h - 1;
}

// ------------------------------------------------------------ file lists ----
#define MAX_FILES 64
typedef struct { char path[MAX_FILES][256]; int count; } FileList;
static FileList worlds, players;

static void find_files(FileList *list, const char *ext, const char *const *dirs, int ndirs) {
	list->count = 0;
	for (int d = 0; d < ndirs; d++) {
		DIR *dir = opendir(dirs[d]);
		if (!dir) continue;
		struct dirent *e;
		while ((e = readdir(dir)) && list->count < MAX_FILES) {
			size_t n = strlen(e->d_name);
			if (e->d_name[0] != '.' && n > 4 && strcasecmp(e->d_name + n - 4, ext) == 0)
				snprintf(list->path[list->count++], 256, "%s/%s", dirs[d], e->d_name);
		}
		closedir(dir);
	}
}

// The game's folder is apps/TerrariaWii. It was apps/TerraView up to 0.9's first builds: an old
// folder is renamed at start (move_old_folder), and is still looked in if both are there.
#define APP "/apps/TerrariaWii"
#define OLD_APP "/apps/TerraView"
static void move_old_folder(const char *dev) {
	char from[64], to[64];
	snprintf(from, sizeof from, "%s" OLD_APP, dev);
	snprintf(to, sizeof to, "%s" APP, dev);
	DIR *d = opendir(to);
	if (d) { closedir(d); return; }
	d = opendir(from);
	if (!d) return;
	closedir(d);
	rename(from, to);
}

static const char *world_dirs[] = { "sd:" APP "/worlds", "sd:" APP, "usb:" APP "/worlds", "sd:/apps/TerraView/worlds", "sd:/TerraView", "sd:/apps/TerraView",
                                    "usb:/apps/TerraView/worlds", "usb:/TerraView" };
static const char *player_dirs[] = { "sd:" APP "/players", "usb:" APP "/players", "sd:/apps/TerraView/players", "sd:/TerraView/players",
                                     "usb:/apps/TerraView/players", "usb:/TerraView/players" };

static void draw_header(void) {
	fill_rect(0, 0, scr_w, scr_h, 0x101820);
	textf(40, 30, 255, "Terraria Wii - Terraria 1.0.6.1 for the Wii");
}

static size_t reserved_bytes;
static int menu_music = MUSIC_TITLE;      // what plays while a menu is up (in a world: the world's)

// A list to pick from. Returns the chosen index, or -1 for HOME.
static int pc_list_menu(const char *title, const char *const *items, int count, const char *message);
static void status_frame(const char *text);
static int list_menu(const char *title, const char *const *items, int count,
                     const char *empty1, const char *empty2, const char *message) {
	if (gx_menu_loaded() && count) return pc_list_menu(title, items, count, message);
	int sel = 0;
	for (;;) {
		input_scan();
		sound_music(menu_music);
		if (keys_down & K_HOME) { sound_play(SND_MENU_CLOSE, -1, -1, 1); return -1; }
		if (count) {
			if (keys_down & (K_DOWN | K_UP)) sound_play(SND_MENU_TICK, -1, -1, 1);
			if (keys_down & K_DOWN) sel = (sel + 1) % count;
			if (keys_down & K_UP)   sel = (sel + count - 1) % count;
			if (keys_down & K_A)    { sound_play(SND_MENU_OPEN, -1, -1, 1); return sel; }
		}
		draw_header();
		if (count == 0) {
			textf(40, 80, 255, "%s", empty1);
			textf(40, 110, 200, "%s", empty2);
		} else {
			textf(40, 80, 200, "%s", title);
			int first = sel > 12 ? sel - 12 : 0;
			for (int i = first; i < count && i < first + 14; i++) {
				int y = 110 + (i - first) * 20;
				if (i == sel) fill_rect(30, y - 2, scr_w - 60, 20, 0x2C5A8C);
				textf(40, y, 255, "%s", items[i]);
			}
		}
		if (message) textf(40, scr_h - 70, 255, "%s", message);
		textf(40, scr_h - 46, 150, "World memory: %u MB   Textures: %s",
		      (unsigned)(reserved_bytes / (1024 * 1024)),
		      gx_textures_loaded() ? "loaded" : "not found (colors only)");
		static char memtext[128];
		static int memage;
		if (memage-- <= 0) { mem_report(memtext, sizeof memtext); memage = 120; }
		textf(40, scr_h - 28, 150, "Sound: %s  %s", sound_status(), memtext);
		video_present();
	}
}

static const char *loading_name;
// Every new picture makes the work wait for the TV, so loading and saving only show a few a second
static int progress_due(int pct) {
	static u32 last;
	u32 now = gettick();
	if (pct > 0 && ticks_to_millisecs(now - last) < 200) return 0;
	last = now;
	return 1;
}

static void loading_progress(int pct) {
	if (!progress_due(pct)) return;
	draw_header();
	textf(40, 80, 255, "Loading %s", loading_name);
	fill_rect(40, 120, scr_w - 80, 20, 0x303840);
	fill_rect(40, 120, (scr_w - 80) * pct / 100, 20, 0x3CB371);
	textf(40, 150, 200, "%d%%", pct);
	video_present();
}

// ----------------------------------------------------------------- game ----
// Zoom levels in screen pixels per tile, x256 (so 64 = 4 tiles per pixel).
// 8 px per tile and closer are drawn with the real textures (if terraview.pak loaded).
static const int zoom_levels[] = { 32, 64, 128, 256, 512, 1024, 2048, 4096, 8192 };
#define TEXTURED_FROM 2048
#define ZOOM_COUNT ((int)(sizeof zoom_levels / sizeof *zoom_levels))

static int col_tile[1024];   // tile x for each screen column (-1 = outside the world)
static u32 row_rgb[1024];

static void draw_color_map(const World *w, long cam_x, long cam_y, int ppt) {
	for (int sx = 0; sx < scr_w; sx++) {
		long tx = (cam_x + (long)(sx - scr_w / 2) * 256 * 256 / ppt) >> 8;
		col_tile[sx] = (tx >= 0 && tx < w->width) ? (int)tx : -1;
	}
	int prev_ty = -2;
	for (int sy = 0; sy < scr_h; sy++) {
		long ty = (cam_y + (long)(sy - scr_h / 2) * 256 * 256 / ppt) >> 8;
		int tyi = (ty >= 0 && ty < w->height) ? (int)ty : -1;
		u32 *dst = fb + sy * (scr_w / 2);
		if (tyi == prev_ty && sy > 0) {         // same tile row as the line above
			memcpy(dst, dst - scr_w / 2, scr_w * 2);
			continue;
		}
		prev_ty = tyi;
		int last_tx = -2;
		u32 last_c = 0;
		for (int sx = 0; sx < scr_w; sx++) {
			int tx = col_tile[sx];
			if (tx != last_tx) {
				last_tx = tx;
				last_c = (tx < 0 || tyi < 0) ? 0x000000 : tile_color(w, tx, tyi);
			}
			row_rgb[sx] = last_c;
		}
		for (int sx = 0; sx < scr_w; sx += 2)
			dst[sx / 2] = pack_pair(row_rgb[sx], row_rgb[sx + 1]);
	}
}

// ---- editing runs on its own thread: a falling tree needs a deep call stack ----
#define EDIT_STACK (1024 * 1024)
static u8 *edit_stack;
static struct { World *w; Player *p; EditState *st; int tx, ty, use, door, result; } job;
static void *edit_entry(void *arg) {
	(void)arg;
	if (job.door) job.result = edit_interact(job.w, job.p, job.tx, job.ty);
	else job.result = edit_use(job.w, job.p, job.st, job.tx, job.ty, job.use);
	return NULL;
}
static int run_job(void) {
	lwp_t th;
	if (!edit_stack || LWP_CreateThread(&th, edit_entry, NULL, edit_stack, EDIT_STACK, 64) < 0) {
		edit_entry(NULL);
		return job.result;
	}
	LWP_JoinThread(th, NULL);
	return job.result;
}
static int run_edit(World *w, Player *p, EditState *st, int tx, int ty, int use) {
	if (!use || st->itemTime > 1)
		return edit_use(w, p, st, tx, ty, use);   // nothing deep to do this frame
	job.w = w; job.p = p; job.st = st; job.tx = tx; job.ty = ty; job.use = use; job.door = 0; job.result = 0;
	return run_job();
}
static int run_door(World *w, Player *p, int tx, int ty) {
	job.w = w; job.p = p; job.tx = tx; job.ty = ty; job.door = 1; job.result = 0;
	return run_job();
}

// ---- pause menu ----
enum { PAUSE_RESUME, PAUSE_SAVE, PAUSE_SAVE_QUIT, PAUSE_QUIT, PAUSE_CURSOR, PAUSE_UI, PAUSE_FREECAM, PAUSE_TIME, PAUSE_BOSS, PAUSE_COUNT };
static int dev_options;                   // Settings: free camera, skipping time, boss test, coordinates

// ---- boss test menu: summon each 1.0.6 boss and get gear to fight it ----
static void give(Player *p, const char *name, int stack) {
	Slot s = { (int16_t)item_find(name), (int16_t)stack };
	if (!s.id) return;
	s = player_get_item(p, s);
	if (!slot_empty(&s)) drops_throw(p, s);
}

static void give_gear(Player *p) {
	static const char *armor[3] = { "Molten Helmet", "Molten Breastplate", "Molten Greaves" };
	for (int k = 0; k < 3; k++) {             // armor goes on if the slot is free
		Slot s = { (int16_t)item_find(armor[k]), 1 };
		if (slot_empty(&p->armor[k])) p->armor[k] = s; else give(p, armor[k], 1);
	}
	give(p, "Night's Edge", 1);
	give(p, "Molten Fury", 1);
	give(p, "Hellfire Arrow", 250);
	give(p, "Minishark", 1);
	give(p, "Meteor Shot", 250);
	give(p, "Flamelash", 1);
	give(p, "Sunfury", 1);
	give(p, "Grappling Hook", 1);
	give(p, "Healing Potion", 30);
	give(p, "Mana Potion", 30);
	give(p, "Ironskin Potion", 5);
	give(p, "Regeneration Potion", 5);
	give(p, "Suspicious Looking Eye", 3);
	give(p, "Worm Food", 3);
	if (p->statManaMax < 100) { p->statManaMax = 100; }
	p->statMana = p->statManaMax;
	p->statLife = p->statLifeMax;
}

// Returns 1 if a boss was summoned (go straight back to the game).
static int boss_menu(World *w, Player *p, char *msg, int n) {
	static const char *items[] = {
		"King Slime",
		"Eye of Cthulhu (makes it night)",
		"Eater of Worlds (stand in the corruption, or it burrows away)",
		"Skeletron (makes it night)",
		"Give me boss-fighting gear (Molten armor, Night's Edge...)",
		"Give me the Zapinator (test weapon, never saved)",
		"Fill my life and mana",
		"Back",
	};
	int pick = list_menu("Boss test (A to choose, HOME to go back):", items, 8, "", "",
	                     "Bosses come in from off-screen. Beating one is saved with the world.");
	if (pick < 0 || pick == 7) return 0;
	if (pick == 4) { give_gear(p); snprintf(msg, n, "Gear added to your inventory."); return 0; }
	if (pick == 5) {
		Slot z = { ITEM_ZAPINATOR, 1 };
		z = player_get_item(p, z);
		if (!slot_empty(&z)) drops_throw(p, z);
		snprintf(msg, n, "Zapinator added. It disappears when you save, so PC Terraria never sees it.");
		return 0;
	}
	if (pick == 6) { p->statLife = p->statLifeMax; p->statMana = p->statManaMax; snprintf(msg, n, "Healed."); return 0; }
	static const int type[4] = { 50, 4, 13, 35 };
	if (npc_boss_alive(type[pick])) { snprintf(msg, n, "That boss is already here."); return 0; }
	if ((pick == 1 || pick == 3) && w->dayTime) { w->dayTime = 0; w->time = 0; }   // these two leave in daylight
	npc_spawn_boss(type[pick]);
	return 1;
}

static const char *saving_name;
static void saving_progress(int pct) {
	if (!progress_due(pct)) return;
	if (gx_menu_loaded()) {
		static char t[64];
		snprintf(t, sizeof t, "Saving world data: %d%%", pct);
		status_frame(t);
		return;
	}
	draw_header();
	textf(40, 80, 255, "Saving %s", saving_name);
	fill_rect(40, 120, scr_w - 80, 20, 0x303840);
	fill_rect(40, 120, (scr_w - 80) * pct / 100, 20, 0x3C8CD8);
	textf(40, 150, 200, "%d%%  (don't turn off the Wii)", pct);
	video_present();
}

static const char *player_path;   // where the character is saved (NULL = can't)

static int save_world(World *w, Player *p, const char *path, char *msg, int n) {
	const char *err = "";
	saving_name = path;
	npc_world_store(w);                        // town NPCs where they are now
	if (world_save(w, path, saving_progress, &err) != 0) {
		snprintf(msg, n, "Save failed: %s", err);
		return 0;
	}
	if (player_path && player_save(p, player_path) != 0) {
		snprintf(msg, n, "The world was saved, but saving %s failed", player_path);
		return 0;
	}
	snprintf(msg, n, "Saved world%s. Previous versions are kept as .bak", player_path ? " and character" : "");
	return 1;
}

// Returns 1 to keep playing, 0 to leave the world.
static int pause_menu(World *w, Player *p, const char *path, int *dirty, int *free_cam) {
	static char msg[200];
	msg[0] = 0;
	for (;;) {
		const char *names[PAUSE_COUNT] = { 0 }, *items[PAUSE_COUNT];
		int ids[PAUSE_COUNT], n = 0;
		static char timeitem[64];
		snprintf(timeitem, sizeof timeitem, "Dev: skip to %s", w->dayTime ? "night" : "morning");
		names[PAUSE_RESUME] = "Back to the game";
		names[PAUSE_SAVE] = "Save the world";
		names[PAUSE_SAVE_QUIT] = "Save and go back to the menu";
		names[PAUSE_QUIT] = *dirty ? "Go back to the menu WITHOUT saving" : "Go back to the menu";
		names[PAUSE_CURSOR] = cursor_smart ? "Cursor: smart (switch to normal)" : "Cursor: normal (switch to smart)";
		if (gx_load_ui_pack("") > 0)                // ui_console.pak installed?
			names[PAUSE_UI] = ui_console ? "Inventory look: console (switch to PC)" : "Inventory look: PC (switch to console)";
		if (dev_options) {
			names[PAUSE_FREECAM] = *free_cam ? "Dev: leave free camera" : "Dev: free camera";
			names[PAUSE_TIME] = timeitem;
			names[PAUSE_BOSS] = "Dev: boss test...";
		}
		for (int i = 0; i < PAUSE_COUNT; i++) if (names[i]) { items[n] = names[i]; ids[n++] = i; }
		int pick = list_menu("Paused (Up/Down, A to choose, HOME to go back):", items, n, "", "", msg[0] ? msg : NULL);
		if (pick >= 0) pick = ids[pick];
		if (pick < 0 || pick == PAUSE_RESUME) return 1;
		if (pick == PAUSE_SAVE) { if (save_world(w, p, path, msg, sizeof msg)) *dirty = 0; continue; }
		if (pick == PAUSE_SAVE_QUIT) {
			if (save_world(w, p, path, msg, sizeof msg)) { *dirty = 0; return 0; }
			continue;
		}
		if (pick == PAUSE_FREECAM) { *free_cam ^= 1; return 1; }
		if (pick == PAUSE_UI) { ui_console ^= 1; continue; }
		if (pick == PAUSE_CURSOR) { cursor_smart ^= 1; cursor_console_reset(); continue; }
		if (pick == PAUSE_BOSS) { if (boss_menu(w, p, msg, sizeof msg)) return 1; continue; }
		if (pick == PAUSE_QUIT) {
			static const char *sure[2] = { "No, keep playing", "Yes, leave without saving" };
			if (*dirty && list_menu("Leave without saving?", sure, 2, "", "", "Everything since the last save will be lost.") != 1) continue;
			return 0;
		}
		if (pick == PAUSE_TIME) {
			// Main.UpdateTime switches day and night on the next frame
			if (w->dayTime) w->time = 54000.0; else w->time = 32400.0;
			snprintf(msg, sizeof msg, "Skipped ahead: it will be %s.", w->dayTime ? "night" : "morning");
		}
	}
}

// ---- cursor (drawn by the GPU, like the game's) ----

// The chest whose 2 x 2 block covers tile (tx, ty), or -1
static int chest_at(const World *w, int tx, int ty) {
	if (tx < 0 || ty < 0 || tx >= w->width || ty >= w->height) return -1;
	if (tile_type(world_tile(w, tx, ty)) != 21) return -1;
	int fx = 0, fy = 0;
	world_saved_frame(w, tx, ty, &fx, &fy);
	return world_find_chest(w, tx - (fx % 36) / 18, ty - fy / 18);
}

// Locked chests (gold in the dungeon, shadow in the underworld) need a key, like Chest.Unlock:
// a Golden Key is used up, a Shadow Key is not. Returns 1 if the chest can be opened.
static int chest_unlock(World *w, Player *p, int ci, char *msg, int n) {
	const Chest *c = &w->chests[ci];
	int fx = 0, fy = 0;
	world_saved_frame(w, c->x, c->y, &fx, &fy);
	int style = fx / 36;
	if (style != 2 && style != 4) return 1;
	int key = style == 2 ? 327 : 329, slot = -1;   // Golden Key, Shadow Key
	for (int i = 0; i < PLAYER_INV; i++) if (p->inventory[i].id == key && p->inventory[i].stack > 0) slot = i;
	if (slot < 0) { snprintf(msg, n, "It's locked. You need a %s.", item_name(key)); return 0; }
	if (key == 327 && --p->inventory[slot].stack <= 0) slot_clear(&p->inventory[slot]);
	sound_play(SND_UNLOCK, c->x * 16, c->y * 16, 1);
	for (int x = c->x; x < c->x + 2; x++)
		for (int y = c->y; y < c->y + 2; y++) {
			int ffx, ffy;
			if (world_saved_frame(w, x, y, &ffx, &ffy)) world_set_saved_frame(w, x, y, ffx - 36, ffy);
		}
	gx_world_changed();
	return 1;
}

static int no_effects;
static void play_world_inner(World *w, Player *p, const char *path);
static void play_world(World *w, Player *p, const char *path) {
	int effects = sound_load_effects();         // (already there, unless the start was short of memory)
	no_effects = !effects;
	play_world_inner(w, p, path);
	sound_free_effects();
}

// Text with a dark edge, readable on anything
static void outlined_text(int x, int y, const char *s) {
	if (!use_gx) {                             // (the GPU's text has its own edge)
		for (int k = 0; k < 4; k++) draw_text(x + (k == 0) - (k == 1), y + (k == 2) - (k == 3), s, 0);
	}
	draw_text(x, y, s, 255);
}

// A button icon drawn by the CPU, for the map view. Returns its width
static int cpu_icon(int id, int x, int y) {
	int w, h;
	if (!gx_texture_size(TEX_UI, id, &w, &h)) return 0;
	int dw = w * 17 / 28, dh = h * 17 / 28;
	y += (17 - dh) / 2;
	for (int j = 0; j < dh; j++) {
		if (y + j < 0 || y + j >= scr_h) continue;
		u32 *row = fb + (y + j) * (scr_w / 2);
		for (int i = 0; i < dw; i++) {
			int px = x + i;
			if (px < 0 || px >= scr_w) continue;
			int a = 0, v = 0;                      // average 2 x 2 of the bigger picture (the icons are gray)
			for (int k = 0; k < 4; k++) {
				u32 c = gx_ui_texel(id, i * 28 / 17 + (k & 1), j * 28 / 17 + (k >> 1));
				a += c & 255;
				v += (int)(c >> 24) * (int)(c & 255) / 255;
			}
			a /= 4; v /= 4;
			if (!a) continue;
			u32 o = row[px / 2];
			int sh = (px & 1) ? 8 : 24, old = (o >> sh) & 255;
			int nv = 16 + v * 219 / 255 + (old - 16) * (255 - a) / 255;
			o = (o & ~(255u << sh)) | (u32)nv << sh;
			if (a > 128) o = (o & 0xFF00FF00) | (128 << 16) | 128;
			row[px / 2] = o;
		}
	}
	return dw;
}

// What the buttons do right now, with the Wii U edition's button icons
static void game_hints(const InvUI *ui, const Player *p, int free_cam) {
	UIHint k[8];
	int n = 0;
	if (ui->talk >= 0) return;                     // the chat box shows its own buttons
	if (ui->open && ui_console) return;            // so does the console inventory
#define H(i0, i1, a, t) do { k[n] = (UIHint){ { i0, i1, 0 }, a, t }; n++; } while (0)
	int use = BY_PAD(CUI_BTN_BTRIG, CUI_GC_B, CUI_BTN_B), a = BY_PAD(CUI_BTN_A, CUI_GC_A, CUI_BTN_A);
	if (free_cam) {
		H(BY_PAD(CUI_BTN_DPAD, CUI_GC_STICK, CUI_BTN_LSTICK), 0, BY_PAD("D-pad", "Stick", "Stick"), "Move");
		H(use, 0, "B", "Fast");
		H(a, 0, "A", "Put player here");
	} else if (ui->open) {
		H(use, 0, "B", "Take / Place / Craft");
		H(BY_PAD(CUI_BTN_C, CUI_GC_X, CUI_BTN_X), 0, BY_PAD("C", "X", "X"), "Take One");
		H(BY_PAD(CUI_BTN_ONE, CUI_GC_Y, CUI_BTN_Y), 0, BY_PAD("1", "Y", "Y"), "Close");
	} else if (!p->dead) {
		if (ui_pad == PAD_CLASSIC) H(CUI_BTN_ZR, 0, "ZR", "Use");
		else H(use, 0, "B", "Use");
		H(a, 0, "A", "Jump");
		H(BY_PAD(CUI_BTN_MINUS, CUI_GC_L, CUI_BTN_LWIDE), BY_PAD(CUI_BTN_PLUS, CUI_GC_R, CUI_BTN_RWIDE), BY_PAD("- +", "L R", "L R"), "Item");
		H(BY_PAD(CUI_BTN_ONE, CUI_GC_Y, CUI_BTN_Y), 0, BY_PAD("1", "Y", "Y"), "Inventory");
		H(BY_PAD(CUI_BTN_C, CUI_GC_X, CUI_BTN_X), 0, BY_PAD("C", "X", "X"), "Open");
		H(BY_PAD(CUI_BTN_TWO, CUI_GC_Z, CUI_BTN_MINUS), 0, BY_PAD("2", "Z", "-"), "Zoom");
	}
	if (!ui->open) H(BY_PAD(CUI_BTN_HOME, CUI_GC_START, CUI_BTN_PLUS), 0, BY_PAD("HOME", "Start", "+"), "Menu");
#undef H
	int y = scr_h - 30 - EDGE;
	if (use_gx) { ui_draw_hints(k, n, 16, y); return; }
	int x = 16;
	for (int i = 0; i < n; i++) {
		if (k[i].icon[0] && gx_texture_size(TEX_UI, k[i].icon[0], &(int){0}, &(int){0})) for (int j = 0; j < 3 && k[i].icon[j]; j++) x += cpu_icon(k[i].icon[j], x, y) + 1;
		else { outlined_text(x, y + 2, k[i].alt); x += (int)strlen(k[i].alt) * 8; }
		x += 4;
		outlined_text(x, y + 2, k[i].text);
		x += (int)strlen(k[i].text) * 8 + 10;
	}
}

// A button held down does its thing again and again, faster and faster (Main.stackSplit, stackDelay)
static int hold_split, hold_delay, hold_counter;
static void hold_start(void) { hold_split = 15; hold_delay = 7; hold_counter = 0; }
static int hold_again(void) {
	if (++hold_counter >= 30) { hold_counter = 0; if (--hold_delay < 2) hold_delay = 2; }
	if (--hold_split > 0) return 0;
	hold_split = hold_delay;
	return 1;
}

// Dev options: how long the parts of a frame take on this machine (averages of the last second)
static int perf_ticks;
static void perf_lines(char *a, char *b, int cap) {
	static u32 since, shown;
	static char one[80], two[80];
	u32 now = gettick(), t = ticks_to_millisecs(now - since);
	if (t >= 1000) {
		int n = frames_shown > shown ? (int)(frames_shown - shown) : 1, k = perf_ticks > 0 ? perf_ticks : 1;
#define MS(p, by) (ticks_to_microsecs(perf_time[p]) / 1000.0 / (by))
		if (t < 3000) {
			snprintf(one, sizeof one, "%d pictures/s, speed %d%%, things: %d", (int)(n * 1000 / t), (int)(k * 100000 / 60 / t), npc_count_things());
			snprintf(two, sizeof two, "ms: rules %.1f light %.1f scene %.1f draw %.1f gpu %.1f",
			         MS(PERF_RULES, k), MS(PERF_LIGHT, n), MS(PERF_SCENE, n), MS(PERF_DRAW, n), MS(PERF_GPU, n));
		}
#undef MS
		memset(perf_time, 0, sizeof perf_time);
		perf_ticks = 0; shown = frames_shown; since = now;
	}
	snprintf(a, cap, "%s", one);
	snprintf(b, cap, "%s", two);
}

static void play_world_inner(World *w, Player *p, const char *path) {
	int zoom = gx_textures_loaded() ? 7 : 4;  // 16 px per tile with textures, else 2 px
	int free_cam = 0;
	int dirty = 0;
	EditState edit = {0};
	static InvUI ui;
	static char note[96];
	int note_time = 0;
	autosave_frames = 0;
	ui_init(&ui, scr_w, scr_h);
	drops_clear();
	drops_set_world(w);
	npc_world_begin(w);                        // (before spawning: a bed has to be in a proper house)
	player_spawn(p, w);
	p->dead = 0; p->immune = 0;
	if (p->statLife <= 0) p->statLife = p->statLifeMax;
	memset(combat_text, 0, sizeof combat_text);
	memset(item_text, 0, sizeof item_text);
	memset(chat_line, 0, sizeof chat_line);
	if (no_effects) chat_new_text("No sound effects: sounds.pak is missing or damaged (apps/TerrariaWii)", 255, 240, 20);
	// camera = world tile at the screen centre, in 1/256 tiles
	long cam_x = 0, cam_y = 0;
	static const int zoom_cycle[] = { 7, 8, 6, 4, 2 };   // 16 px, 32 px, 8 px, map, far map
	int zc = 0;

	for (;;) {
		input_scan();
		if (keys_down & K_HOME) {
			ui_close(&ui, p);                      // (what's on the cursor goes back, so it's in the save)
			ui.talk = -1;
			if (!pause_menu(w, p, path, &dirty, &free_cam)) return;
			gx_world_changed();
			continue;
		}
		// console screens open: the D-pad, A, +/- and 2 work the menu (UI.UpdateInventoryMenu),
		// the player stands still while the world goes on
		int menu = ui.open && ui_console && !free_cam;
		input_menu = menu;
		if (menu) {
			static int rep_t;
			static float last_cx, last_cy;
			if (cursor_valid && (fabsf(cursor_x - last_cx) > 3 || fabsf(cursor_y - last_cy) > 3)) ui.navOn = 0;   // pointer took over
			last_cx = cursor_x; last_cy = cursor_y;
			u32 dirs = keys_held & (K_UP | K_DOWN | K_LEFT | K_RIGHT);
			int fire = (keys_down & dirs) != 0;
			if (dirs) { if (++rep_t > 18 && (rep_t - 18) % 6 == 0) fire = 1; } else rep_t = 0;
			if (fire) {
				if (dirs & K_UP) ui_nav_move(&ui, p, 0);
				else if (dirs & K_DOWN) ui_nav_move(&ui, p, 1);
				else if (dirs & K_LEFT) ui_nav_move(&ui, p, 2);
				else if (dirs & K_RIGHT) ui_nav_move(&ui, p, 3);
			}
			if (keys_down & K_PLUS) ui_nav_section(&ui, 1);
			if (keys_down & K_MINUS) ui_nav_section(&ui, -1);
			if (keys_down & K_Z) ui_nav_category(&ui, p, -1);
			if (keys_down & K_C) ui_nav_category(&ui, p, 1);
			if (keys_held & K_GZ) {                          // GameCube: Z + L / R change the menu
				if (keys_down & K_GL) ui_nav_section(&ui, -1);
				if (keys_down & K_GR) ui_nav_section(&ui, 1);
			} else {                                         // L / R change the crafting category
				if (keys_down & K_GL) ui_nav_category(&ui, p, -1);
				if (keys_down & K_GR) ui_nav_category(&ui, p, 1);
			}
			if ((keys_down & K_B) || (keys_down & K_ONE)) {          // B closes too, like the console
				ui_close(&ui, p); ui.talk = -1; sound_play(SND_MENU_CLOSE, -1, -1, 1);
				keys_down &= ~(K_B | K_ONE);
				menu = 0;
			}
			// A crafts; holding it keeps crafting, faster and faster (UI.stackSplit / stackDelay)
			// (in a shop it buys more, and the second button takes more from a stack)
			if (menu && (keys_down & K_A)) {
				if (ui_nav_press(&ui, w, p, 0)) dirty = 1;
				hold_start();
			} else if (menu && (keys_held & K_A)) {
				if (hold_again() && (ui_nav_on_recipe(&ui) ? ui_nav_press(&ui, w, p, 0) : ui_repeat(&ui, w, p, ui.navX, ui.navY, 0))) dirty = 1;
			} else if (menu && (keys_down & K_TWO)) {
				if (ui_nav_press(&ui, w, p, 1)) dirty = 1;
				hold_start();
			} else if (menu && (keys_held & K_TWO) && hold_again() && ui_repeat(&ui, w, p, ui.navX, ui.navY, 1)) dirty = 1;
		} else if (p->itemAnimation == 0) {        // the game doesn't switch items mid-swing
			if (keys_down & K_PLUS)  p->selectedItem = (p->selectedItem + 1) % HOTBAR_SIZE;
			if (keys_down & K_MINUS) p->selectedItem = (p->selectedItem + HOTBAR_SIZE - 1) % HOTBAR_SIZE;
			if (keys_down & (K_PLUS | K_MINUS)) sound_play(SND_MENU_TICK, -1, -1, 1);
		}
		if (keys_down & K_ONE) {
			if (ui.open) { ui_close(&ui, p); ui.talk = -1; sound_play(SND_MENU_CLOSE, -1, -1, 1); }
			else if (gx_textures_loaded()) {
				ui_open(&ui, w, p);
				sound_play(SND_MENU_OPEN, -1, -1, 1);
				if (zoom_levels[zoom] < TEXTURED_FROM) { zc = 0; zoom = zoom_cycle[0]; }   // the screen needs textures
			}
		}
		if ((keys_down & K_TWO) && !menu) {
			zc = (zc + 1) % 5;
			if (ui.open && zoom_levels[zoom_cycle[zc]] < TEXTURED_FROM) zc = 0;
			zoom = zoom_cycle[zc];
		}
		// talking to an NPC or reading a sign: A picks its choice, B closes (the console's chat box)
		if (!menu && !free_cam && ui_chat_open(&ui) && !p->dead) {
			int pointed = cursor_valid && ui_chat_over(&ui, cursor_x, cursor_y);
			if (keys_down & K_A) {
				if (ui_chat_press(&ui, w, p, 0)) dirty = 1;
				keys_down &= ~K_A; keys_held &= ~K_A;           // no jump
			} else if ((keys_down & K_B) && !pointed) {
				ui_chat_press(&ui, w, p, 1);
				keys_down &= ~K_B; keys_held &= ~K_B;           // no swing
			}
		}
		int ppt = zoom_levels[zoom];               // pixels per tile x256

		PlayerControls c = {0};
		if (free_cam) {
			long step = (long)(keys_held & K_B ? 24 : 6) * 256 * 256 / ppt;   // in 1/256 tiles
			if (keys_held & K_LEFT)  cam_x -= step;
			if (keys_held & K_RIGHT) cam_x += step;
			if (keys_held & K_UP)    cam_y -= step;
			if (keys_held & K_DOWN)  cam_y += step;
			if (keys_down & K_A) {                 // put the player where the camera is
				p->px = (float)(cam_x * 16 / 256) - p->width / 2;
				p->py = (float)(cam_y * 16 / 256) - p->height / 2;
				p->vx = p->vy = 0;
				free_cam = 0;
			}
		} else if (!p->dead && !ui.open) {         // with the inventory open the player stands still
			c.left = (keys_held & K_LEFT) != 0;
			c.right = (keys_held & K_RIGHT) != 0;
			c.down = (keys_held & K_DOWN) != 0;
			c.up = (keys_held & K_UP) != 0;
			c.jump = (keys_held & K_A) != 0;
		}
		npc_grapple(&c);
		if (!p->dead) player_update(p, w, &c);     // the world keeps running in free-camera mode too
		if (c.releaseHooks) npc_release_hooks();
		// (the clock moves inside npc_update, with Main.UpdateTime)
		if (!free_cam) {                           // camera on the player's centre
			cam_x = (long)((p->px + p->width / 2) * 16.0f);
			cam_y = (long)((p->py + p->height / 2) * 16.0f);
		}
		if (cam_x < 0) cam_x = 0;
		if (cam_y < 0) cam_y = 0;
		if (cam_x > (long)w->width << 8)  cam_x = (long)w->width << 8;
		if (cam_y > (long)w->height << 8) cam_y = (long)w->height << 8;

		if ((crt240 || gx_filter) && ppt >= 4096) cam_y &= ~31L;   // the art's pixels (2 x 2) stay on whole scanlines

		// the console's cursor (Player.UpdateMouse / UpdateMouseSmart): smart cursor snaps to the
		// block, tree, wall or spot the item can use in the aimed direction; the C-stick moves a
		// cursor that stays with the player
		smart_hit = 0;
		if (!free_cam && !ui.open && !p->dead && !menu && use_world_cursor(p)) {
			float pcx = p->px + p->width * 0.5f, pcy = p->py + p->height * 0.5f;
			float twx = 0, twy = 0;
			int set = 0;
			if (cursor_smart) {
				float dx = 0, dy = 0, str = 0;
				if (ir_ok) {
					dx = cam_x / 16.0f + (cursor_x - scr_w / 2) * 4096.0f / ppt - pcx;
					dy = cam_y / 16.0f + (cursor_y - scr_h / 2) * 4096.0f / ppt - pcy;
					str = 1;
				} else if (cstick_x || cstick_y) { dx = cstick_x; dy = -cstick_y; str = sqrtf(dx * dx + dy * dy); }
				else if (lstick_x || lstick_y) { dx = lstick_x; dy = -lstick_y; str = sqrtf(dx * dx + dy * dy); }
				smart_hit = cursor_smart_find(w, p, dx, dy, str, &twx, &twy);
				smart_tx = (int)(twx / 16); smart_ty = (int)(twy / 16);
				set = 1;
			} else if (stick_cursor) {
				cursor_console_move(p, cstick_x, cstick_y, &twx, &twy);
				set = 1;
			}
			if (set) {
				cursor_x = scr_w / 2 + (twx - cam_x / 16.0f) * ppt / 4096.0f;
				cursor_y = scr_h / 2 + (twy - cam_y / 16.0f) * ppt / 4096.0f;
				cursor_valid = 1;
			}
		}
		// the tile under the pointer (Player.tileTargetX / Y)
		// world pixels: the camera centre is cam / 16 (cam is in 1/256 tiles), one screen
		// pixel is 4096 / ppt world pixels (ppt = screen pixels per tile x 256)
		float wx = cam_x / 16.0f + (cursor_x - scr_w / 2) * 4096.0f / ppt;
		float wy = cam_y / 16.0f + (cursor_y - scr_h / 2) * 4096.0f / ppt;
		int tx = (int)(wx / 16.0f), ty = (int)(wy / 16.0f);
		const Slot *held = &p->inventory[p->selectedItem];
		const ItemDef *def = item_def(held->id);
		int in_reach = cursor_valid && !free_cam && edit_in_reach(p, tx, ty, def->tileBoost);
		int over_chat = cursor_valid && ui_chat_over(&ui, cursor_x, cursor_y);
		int over_ui = cursor_valid && (ui_over(&ui, cursor_x, cursor_y) || over_chat);

		// inventory clicks: B picks up / puts down / crafts, the second button takes one
		if (over_chat && (keys_down & K_B) && !free_cam) {
			ui_chat_click(&ui, w, p, cursor_x, cursor_y);
			dirty = 1;
		} else if (ui.open && cursor_valid && !free_cam) {
			if ((keys_down & K_B) && ui_click(&ui, w, p, cursor_x, cursor_y, 0)) dirty = 1;
			if ((keys_down & K_ALT) && !menu && over_ui && ui_click(&ui, w, p, cursor_x, cursor_y, 1)) dirty = 1;
			if (!menu && (keys_down & (K_B | K_ALT))) hold_start();
			else if (!menu && (keys_held & (K_B | K_ALT)) && hold_again() &&
			         ui_repeat(&ui, w, p, cursor_x, cursor_y, !(keys_held & K_B))) dirty = 1;
		}
		// using the selected item in the world
		int using = !free_cam && !p->dead && cursor_valid && !over_ui && !menu && slot_empty(&ui.held) && (keys_held & K_B);
		npc_mouse_x = (int)wx;                   // for aiming shots
		npc_mouse_y = (int)wy;
		p->channel = using && def->channel;
		p->holdingUse = using && def->autoReuse;   // keeps the gun drawn between auto shots
		if (using && p->itemAnimation == 0 && !slot_empty(held) && def->useStyle > 0 &&
		    (def->autoReuse || (keys_down & K_B)) && combat_can_use(p)) {
			p->itemAnimation = p->itemAnimationMax = def->useAnimation > 0 ? def->useAnimation : 20;
			if (def->melee) p->itemAnimation = p->itemAnimationMax = (int)((float)def->useAnimation * p->meleeSpeed) > 0 ? (int)((float)def->useAnimation * p->meleeSpeed) : 1;
			if (def->useSound > 0) sound_play(SND_ITEM, (int)p->px, (int)p->py, def->useSound);
			p->direction = wx < p->px + p->width * 0.5f ? -1 : 1;   // face the pointer
		}
		if (p->itemAnimation > 0) p->itemAnimation--;   // ItemCheck: start, then count down
		if (run_edit(w, p, &edit, tx, ty, using && p->itemAnimation > 0)) {
			dirty = 1;
			gx_world_changed();
		}
		// right click on the world: chests and doors
		int townie = (keys_down & K_ALT) && !menu && cursor_valid && !free_cam && !over_ui ? npc_town_at(p, wx, wy) : -1;
		if (townie >= 0) {
			ui.chest = -1;
			ui_talk(&ui, townie, npc_chat(townie));
		} else if ((keys_down & K_ALT) && !menu && cursor_valid && !free_cam && !over_ui && edit_in_reach(p, tx, ty, 0)) {
			int ci = chest_at(w, tx, ty);
			int tt = tile_type(world_tile(w, tx, ty));
			int fx50 = 0, fy50 = 0;
			if (tt == 50) world_saved_frame(w, tx, ty, &fx50, &fy50);
			if (tt == 4 || tt == 13 || tt == 33 || tt == 49 || (tt == 50 && fx50 == 90)) {
				if (edit_kill_tile(w, tx, ty)) { dirty = 1; gx_world_changed(); }   // torches, bottles, candles: picked up
			} else if (tt == 104) {                      // a Grandfather Clock
				char ct[16], line[40];
				world_time_text(w, ct, sizeof ct);
				snprintf(line, sizeof line, "Time: %s", ct);
				chat_new_text(line, 255, 240, 20);
			} else if (tt == 29 || tt == 97) {           // the piggy bank and the safe
				int fx = 0, fy = 0, which = tt == 29 ? CHEST_PIGGY : CHEST_SAFE;
				world_saved_frame(w, tx, ty, &fx, &fy);
				if (ui.chest == which) { ui.chest = -1; sound_play(SND_MENU_CLOSE, -1, -1, 1); }
				else {
					sound_play(ui.chest >= 0 ? SND_MENU_TICK : SND_MENU_OPEN, -1, -1, 1);
					ui.talk = -1;
					ui_open_bank(&ui, w, p, which, tx - (fx / 18) % 2, ty - fy / 18);
					dirty = 1;
				}
			} else if (tt == 55 || tt == 85) {           // a sign: read it (Sign.ReadSign)
				int si = world_read_sign(w, tx, ty);
				if (si >= 0 && ui.talk == SIGN_TALK && ui.sign == si) {
					ui.talk = -1; ui.sign = -1; sound_play(SND_MENU_CLOSE, -1, -1, 1);
				} else if (si >= 0) {
					sound_play(SND_MENU_OPEN, -1, -1, 1);
					ui_read_sign(&ui, si, w->signs[si].text);
				}
			} else if (tt == 79) {                       // a bed: sleep here next time
				int fx = 0, fy = 0;
				world_saved_frame(w, tx, ty, &fx, &fy);
				int bx = tx - fx / 18 + (fx >= 72 ? 5 : 2), by = ty - fy / 18 + 2;
				if (player_check_spawn(w, bx, by)) {
					player_change_spawn(p, w, bx, by);
					chat_new_text("Spawn point set!", 255, 240, 20);
				}
			} else if (ci >= 0) {
				if (ui.chest == ci) { ui.chest = -1; sound_play(SND_MENU_CLOSE, -1, -1, 1); }
				else if (chest_unlock(w, p, ci, note, sizeof note)) {
					sound_play(ui.chest >= 0 ? SND_MENU_TICK : SND_MENU_OPEN, -1, -1, 1);
					ui.talk = -1;
					ui_open_chest(&ui, w, p, ci);
					dirty = 1;
				}
				else note_time = 180;
			} else if (run_door(w, p, tx, ty)) {
				dirty = 1;
				gx_world_changed();
			}
		}
		npc_set_view(view_x0, view_y0, view_x1, view_y1);
		{   // sounds and music hear the world as the game's 800 x 600 screen around the camera
			float sx = cam_x / 256.0f * 16 - 400, sy = cam_y / 256.0f * 16 - 300;
			sound_set_screen(sx, sy, 800, 600);
			npc_set_screen(sx, sy, 800, 600);
			menu_music = npc_music(sx, sy, 800, 600);
			sound_music(menu_music);
		}
		combat_use(p);
		npc_update(w, p);
		if (combat_update(w, p)) gx_world_changed();
		if (npc_world_changed) { npc_world_changed = 0; gx_world_changed(); dirty = 1; }
		if (npc_liquid_changed) { npc_liquid_changed = 0; gx_liquid_changed(); dirty = 1; }
		if (p->dead && ui.open) ui_close(&ui, p);
		if (p->goneForGood) {                      // hardcore (Player.KillMeForGood): the character is deleted
			if (player_path) {
				char bak[300];
				snprintf(bak, sizeof bak, "%s.bak", player_path);
				remove(player_path);
				remove(bak);
				player_path = NULL;
			}
			if (--p->respawnTimer <= 0) {          // then back to the menu, with the world saved
				char m[200];
				save_world(w, p, path, m, sizeof m);
				return;
			}
		}
		drops_update(w, p);
		ui_update(&ui, w, p);
		ui_talk_update(&ui, w, p);
		if (ui.sign_edit && ui.sign >= 0) {         // the sign's Edit button: type its new text
			ui.sign_edit = 0;
			static char text[SIGN_TEXT];
			snprintf(text, sizeof text, "%s", w->signs[ui.sign].text);
			if (text_entry("Edit Sign:", text, 200)) {
				world_set_sign_text(w, ui.sign, text);
				ui_read_sign(&ui, ui.sign, text);
				dirty = 1;
			}
		}
		// Main.autoSave: the world and character every 10 minutes
		if (auto_save && !p->dead && slot_empty(&ui.held) && ++autosave_frames >= 60 * 60 * 10) {
			autosave_frames = 0;
			static char amsg[200];
			if (save_world(w, p, path, amsg, sizeof amsg)) dirty = 0;
		}

		use_gx = ppt >= TEXTURED_FROM && gx_textures_loaded();
		perf_mark(PERF_RULES);
		perf_ticks++;
		// Too slow for 60 pictures a second here? Then some aren't drawn, and the game itself keeps
		// its speed (XNA does the same on the PC).
		{
			static u32 last_retrace;
			static int behind, skipped;
			u32 now = retraces;
			u32 went = now - last_retrace;
			last_retrace = now;
			behind = went > 5 ? 0 : behind + (int)went - 1;      // (a long stop was a menu or loading)
			if (behind < 0) behind = 0;
			if (behind > 3) behind = 3;
			if (behind > 0 && skipped < 2) { skipped++; use_gx = 0; continue; }
			skipped = 0;
		}
		if (use_gx) {
			gx_draw_world(w, cam_x, cam_y, ppt / 256, gpu_fb);
			gx_draw_npcs(cam_x, cam_y, ppt / 256);
			gx_draw_drops(cam_x, cam_y, ppt / 256);
			gx_draw_projectiles(cam_x, cam_y, ppt / 256);
			gx_draw_player(p, cam_x, cam_y, ppt / 256);
			gx_draw_gore(cam_x, cam_y, ppt / 256);
			gx_draw_dust(cam_x, cam_y, ppt / 256);
			gx_draw_combat_text(cam_x, cam_y, ppt / 256);
			if (show_item_text) gx_draw_item_text(cam_x, cam_y, ppt / 256);
			gx_draw_liquids();
			if (cursor_valid) gx_draw_npc_bars(cam_x, cam_y, ppt / 256, wx, wy);
			else gx_draw_npc_bars(cam_x, cam_y, ppt / 256, -1e9f, -1e9f);
			if (cursor_smart && smart_hit && !ui.open && !free_cam) {   // the console's cursor highlight
				int bx = (int)(scr_w / 2 + (smart_tx * 16 - cam_x / 16.0f) * ppt / 4096.0f);
				int by = (int)(scr_h / 2 + (smart_ty * 16 - cam_y / 16.0f) * ppt / 4096.0f);
				int bs = (int)(16 * ppt / 4096.0f);
				u32 c = 0xFFE650C0;
				gx_overlay_rect_rgba(bx - 1, by - 1, bs + 2, 2, c); gx_overlay_rect_rgba(bx - 1, by + bs - 1, bs + 2, 2, c);
				gx_overlay_rect_rgba(bx - 1, by - 1, 2, bs + 2, c); gx_overlay_rect_rgba(bx + bs - 1, by - 1, 2, bs + 2, c);
			}
		} else {
			draw_color_map(w, cam_x, cam_y, ppt);
			// the player as a small marker on the map
			int mx = scr_w / 2 + (int)(((long)((p->px + p->width / 2) * 16.0f) - cam_x) * ppt / 65536);
			int my = scr_h / 2 + (int)(((long)((p->py + p->height / 2) * 16.0f) - cam_y) * ppt / 65536);
			fill_rect(mx - 3, my - 3, 6, 6, 0xFF2020);
		}

		// messages, then the button hints along the bottom
		int message = 1;
		if (note_time > 0) { note_time--; outlined_text(16, scr_h - 52 - EDGE, note); }
		else if (npc_message_time > 0) outlined_text(16, scr_h - 52 - EDGE, npc_message);
		else if (dev_options) {
			int ptx = (int)((p->px + p->width / 2) / 16), pty = (int)((p->py + p->height) / 16);
			char clock[16], where[80];
			world_time_text(w, clock, sizeof clock);
			snprintf(where, sizeof where, "(%d, %d)  %s  %s", ptx, pty,
			         pty < w->worldSurface ? "Surface" : pty < w->rockLayer ? "Underground" :
			         pty < w->height - 204 ? "Caverns" : "Underworld", clock);
			outlined_text(16, scr_h - 52 - EDGE, where);
			char one[80], two[80];
			perf_lines(one, two, sizeof one);
			outlined_text(16, scr_h - 88 - EDGE, one);
			outlined_text(16, scr_h - 70 - EDGE, two);
		} else message = 0;
		// chat lines (Main.NewText) above them, newest at the bottom, like the game's
		if (use_gx) for (int i = 0; i < CHAT_LINES; i++) {
			if (chat_line[i].showTime <= 0) continue;
			int a = chat_line[i].showTime > 60 ? 255 : chat_line[i].showTime * 4;   // fade the last second
			gx_overlay_text_color(16, scr_h - (dev_options ? 108 : message ? 72 : 52) - EDGE - i * 18, chat_line[i].text, (chat_line[i].color & 0xFFFFFF00) | (u32)a, 255);
		}
		game_hints(&ui, p, free_cam);

		if (use_gx) {
			if (ui.open) {
				if (ui_console && ui.navOn) ui_draw(&ui, p, w, ui.navX, ui.navY);   // the D-pad focus
				else ui_draw(&ui, p, w, cursor_x, cursor_y);
			}
			else ui_draw_hud(&ui, p, w);
			ui_draw_chat(&ui, p, cursor_x, cursor_y);
			if (p->dead) {                         // Main.DrawInterface: "You were slain..."
				const char *t = p->goneForGood ? "You were slain... for good." : "You were slain...";
				gx_overlay_text_color(scr_w / 2 - gx_text_width(t) / 2, scr_h / 2 - 40, t, 0xE11919FF, 255);
			}
			if (free_cam) {                        // crosshair at the centre
				fill_rect(scr_w / 2 - 6, scr_h / 2, 12, 1, 0xFFFFFF);
				fill_rect(scr_w / 2, scr_h / 2 - 6, 2, 12, 0xFFFFFF);
			} else if (cursor_valid && !(ui.open && ui_console && ui.navOn)) {   // no pointer while the D-pad drives the menu
				if (in_reach && !over_ui && !slot_empty(held) && slot_empty(&ui.held) && p->itemAnimation == 0)
					gx_draw_item_icon(held->id, cursor_x + 10, cursor_y + 10, 24, 0xFFFFFFFF);   // like the game
				gx_draw_texture(TEX_MISC, MISC_CURSOR, cursor_x, cursor_y, 1.0f, menu_cursor_rgba());
			}
		} else {
			textf(20, 20, 255, "%s", slot_empty(held) ? "(empty hand)" : item_name(held->id));
			if (cursor_valid && !free_cam) fill_rect((int)cursor_x - 2, (int)cursor_y - 2, 5, 5, 0xFF325F);
		}
		if (use_gx) gx_finish(gpu_fb);
		use_gx = 0;
		video_present();
		perf_mark(PERF_WAIT);
	}
}

// ----------------------------------------------------------------- main ----
static const char *base_name(const char *path) {
	const char *s = strrchr(path, '/');
	return s ? s + 1 : path;
}


// ------------------------------------------------------------ new world ----
// Typing a name: a grid of letters, D-pad to move, A to type, B to delete, + when done.
// Returns 1 with the name in out, 0 for HOME.
static int keyboard(const char *title, char *out, int cap) {
	static const char *rows[] = { "ABCDEFGHIJKLM", "NOPQRSTUVWXYZ", "abcdefghijklm", "nopqrstuvwxyz", "0123456789 -'", "<    OK     " };
	const int nrows = 6, ncols = 13;
	int cx = 0, cy = 0, len = (int)strlen(out);
	for (;;) {
		input_scan();
		sound_music(menu_music);
		if ((keys_down & K_HOME) && !(keys_down & K_START)) { sound_play(SND_MENU_CLOSE, -1, -1, 1); return 0; }
		int moved = 0;
		if (keys_down & K_LEFT)  { cx = (cx + ncols - 1) % ncols; moved = 1; }
		if (keys_down & K_RIGHT) { cx = (cx + 1) % ncols; moved = 1; }
		if (keys_down & K_UP)    { cy = (cy + nrows - 1) % nrows; moved = 1; }
		if (keys_down & K_DOWN)  { cy = (cy + 1) % nrows; moved = 1; }
		if (moved) sound_play(SND_MENU_TICK, -1, -1, 1);
		int ok = (keys_down & (K_PLUS | K_START)) != 0;
		if (keys_down & K_B) { if (len) out[--len] = 0; sound_play(SND_MENU_TICK, -1, -1, 1); }
		if (keys_down & K_A) {
			if (cy == nrows - 1) {                      // bottom row: delete | OK
				if (cx < 4) { if (len) out[--len] = 0; }
				else ok = 1;
			} else if (len < cap - 1 && len < 24) {
				out[len++] = rows[cy][cx];
				out[len] = 0;
			}
			sound_play(SND_MENU_TICK, -1, -1, 1);
		}
		if (ok) {
			while (len && out[len - 1] == ' ') out[--len] = 0;   // no trailing spaces
			if (len) { sound_play(SND_MENU_OPEN, -1, -1, 1); return 1; }
		}
		draw_header();
		textf(40, 80, 200, "%s", title);
		fill_rect(40, 108, scr_w - 80, 26, 0x203040);
		textf(50, 116, 255, "%s_", out);
		for (int r = 0; r < nrows; r++)
			for (int c = 0; c < ncols; c++) {
				int x = 60 + c * 40, y = 160 + r * 36;
				int sel = r == cy && (r < nrows - 1 ? c == cx : (c < 4) == (cx < 4));
				if (r == nrows - 1) {                     // two wide keys
					if (c == 0 || c == 4) {
						int w = c == 0 ? 150 : 330;
						fill_rect(x - 6, y - 8, w, 28, sel ? 0xC8A028 : 0x2C3E50);
						textf(x + 8, y, 255, c == 0 ? "Delete" : "Done (+)");
					}
					continue;
				}
				fill_rect(x - 6, y - 8, 34, 28, sel ? 0xC8A028 : 0x2C3E50);
				char ch[2] = { rows[r][c], 0 };
				textf(x + 6, y, 255, "%s", ch[0] == ' ' ? "_" : ch);
			}
		textf(40, scr_h - 46, 150, "D-pad: move   A: type   B: delete   +: done   HOME: cancel");
		video_present();
	}
}

// The generator runs on its own thread (it needs a deep stack); this thread shows progress.
static struct {
	int width, height, seed;
	char name[64], path[256];
	volatile int done, ok;
	volatile int stage;
	char status[96];
} gen;
static const char *const gen_stages[] = {
	"Generating world terrain", "Adding sand", "Generating hills", "Puttin dirt behind dirt",
	"Placing rocks in the dirt", "Placing dirt in the rocks", "Adding clay", "Making random holes",
	"Generating small caves", "Generating large caves", "Generating surface caves", "Generating jungle",
	"Generating floating islands", "Adding mushroom patches", "Placing mud in the dirt", "Adding shinies",
	"Adding webs", "Creating underworld", "Adding water bodies", "Creating dungeon", "Making the world evil",
	"Generating mountain caves", "Creating beaches", "Adding gems", "Gravitating sand",
	"Cleaning up dirt backgrounds", "Placing altars", "Settling liquids", "Placing life crystals",
	"Hiding treasure", "Hiding more treasure", "Hiding jungle treasure", "Hiding water treasure",
	"Placing breakables", "Placing hellforges", "Spreading grass", "Growing cacti", "Planting sunflowers",
	"Planting trees", "Planting herbs", "Planting weeds", "Growing vines", "Planting flowers",
	"Planting mushrooms", "Saving world data" };
#define GEN_STAGES ((int)(sizeof gen_stages / sizeof *gen_stages))
static void gen_status(const char *t) {
	snprintf(gen.status, sizeof gen.status, "%s", t);
	for (int i = gen.stage; i < GEN_STAGES; i++)
		if (strncmp(t, gen_stages[i], strlen(gen_stages[i])) == 0) { gen.stage = i; break; }
}
static void *gen_entry(void *arg) {
	(void)arg;
	gen.ok = worldgen_generate(gen.width, gen.height, gen.seed, gen_status) ? 1 : -1;
	if (gen.ok > 0) {
		gen_status("Saving world data: 0%");
		gen_saving = 1;
		gen.ok = worldgen_save(gen.path, gen.name, gen_status) ? 1 : -2;
		gen_saving = 0;
	}
	worldgen_free();
	gen.done = 1;
	return NULL;
}

// Make a new world. Returns 1 and puts the file in path if one was made.
static int run_world_gen(int sz, const char *name, char *path, size_t cap, char *msg, size_t msgcap,
                         void (*draw)(int sz, u64 t0));
static void gen_draw_text(int sz, u64 t0);
static int new_world_menu(char *path, size_t cap, char *msg, size_t msgcap) {
	size_t block_size;
	void *block = world_reserved_block(&block_size);
	static const char *size_items[4];
	static char size_text[4][96];
	for (int i = 0; i < 4; i++) {
		size_t n = (size_t)wg_sizes[i].width * wg_sizes[i].height;
		const char *how = !block || n * 8 <= block_size ? "same world as the PC game"
		                : n * 2 + n + (n + 1) / 2 <= block_size ? "same world as the PC game"
		                : n * 2 <= block_size ? "fits; a little different from the PC game"
		                : "too big for the memory set aside";
		if (i == 0) how = "like the phone version's worlds";
		snprintf(size_text[i], 96, "%-7s %5d x %-5d %s", wg_sizes[i].name, wg_sizes[i].width, wg_sizes[i].height, how);
		size_items[i] = size_text[i];
	}
	int sz = list_menu("New world - pick a size (A to choose, HOME to go back):", size_items, 4, "", "", NULL);
	if (sz < 0) return 0;
	char name[64] = "";
	snprintf(name, sizeof name, "World %d", (int)(gettime() % 90 + 10));
	if (!keyboard("Name your world:", name, sizeof name)) return 0;
	return run_world_gen(sz, name, path, cap, msg, msgcap, gen_draw_text);
}

// The old (text) progress screen
static void gen_draw_text(int sz, u64 t0) {
	input_scan();
	sound_music(menu_music);
	draw_header();
	textf(40, 80, 255, "Making \"%s\" (%s, %d x %d)", gen.name, wg_sizes[sz].name, gen.width, gen.height);
	int pct = gen.stage * 100 / GEN_STAGES;
	fill_rect(40, 120, scr_w - 80, 20, 0x303840);
	fill_rect(40, 120, (scr_w - 80) * pct / 100, 20, 0x3CB371);
	textf(40, 156, 230, "%s", gen.status);
	textf(40, 186, 150, "Step %d of %d   %d s", gen.stage + 1, GEN_STAGES, (int)(ticks_to_millisecs(gettime() - t0) / 1000));
	textf(40, scr_h - 46, 150, "Seed %d", gen.seed);
	video_present();
}

// Make world size sz called name; draw is called each frame while the generator runs.
static int run_world_gen(int sz, const char *name, char *path, size_t cap, char *msg, size_t msgcap,
                         void (*draw)(int sz, u64 t0)) {
	size_t block_size;
	void *block = world_reserved_block(&block_size);
	// file name: the world name with only safe characters, not over an existing file
	char base[64]; int b = 0;
	for (const char *c = name; *c && b < 40; c++)
		base[b++] = (isalnum((unsigned char)*c) || *c == '-') ? *c : '_';
	base[b] = 0;
	mkdir("sd:" APP, 0777);
	mkdir("sd:" APP "/worlds", 0777);
	for (int k = 0; k < 100; k++) {
		if (k) snprintf(gen.path, sizeof gen.path, "sd:" APP "/worlds/%s_%d.wld", base, k);
		else snprintf(gen.path, sizeof gen.path, "sd:" APP "/worlds/%s.wld", base);
		FILE *f = fopen(gen.path, "rb");
		if (!f) break;
		fclose(f);
	}
	snprintf(gen.name, sizeof gen.name, "%s", name);
	gen.width = wg_sizes[sz].width;
	gen.height = wg_sizes[sz].height;
	gen.seed = (int)(gettime() & 0x7FFFFFFF);
	if (gen.seed <= 0) gen.seed = 1;
	gen.done = 0; gen.ok = 0; gen.stage = 0;
	snprintf(gen.status, sizeof gen.status, "Starting...");
	worldgen_set_memory(block, block_size);

	// The game pictures' memory (16 MB) becomes the generator's stack and workspace while it
	// runs; the pictures are read back into it afterwards.
	size_t lent_size;
	u8 *lent = (u8 *)gx_textures_borrow(&lent_size);
	size_t stack_size = 4 * 1024 * 1024;
	u8 *stack = NULL, *own_stack = NULL;
	if (lent && lent_size > stack_size + 4 * 1024 * 1024) {
		stack = lent;
		worldgen_set_scratch(lent + stack_size, lent_size - stack_size);
	} else {
		worldgen_set_scratch(NULL, 0);
		own_stack = stack = (u8 *)memalign(32, stack_size);
		if (!stack) { stack_size = 2 * 1024 * 1024; own_stack = stack = (u8 *)memalign(32, stack_size); }
	}
	lwp_t th;
	if (!stack || LWP_CreateThread(&th, gen_entry, NULL, stack, stack_size, 30) < 0) {
		free(own_stack);
		gx_textures_return();
		snprintf(msg, msgcap, "Not enough memory to make a world.");
		return 0;
	}
	u64 t0 = gettime();
	while (!gen.done) draw(sz, t0);
	LWP_JoinThread(th, NULL);
	free(own_stack);
	worldgen_set_scratch(NULL, 0);
	if (lent && !gx_textures_return()) {
		snprintf(msg, msgcap, "World made, but the game pictures could not be read back: restart the game.");
		return gen.ok > 0;
	}
	int secs = (int)(ticks_to_millisecs(gettime() - t0) / 1000);
	if (gen.ok == -1) { snprintf(msg, msgcap, "Not enough memory for a %s world.", wg_sizes[sz].name); return 0; }
	if (gen.ok == -2) { snprintf(msg, msgcap, "Could not save %s", gen.path); return 0; }
	snprintf(path, cap, "%s", gen.path);
	snprintf(msg, msgcap, "Made \"%s\" in %d s (seed %d)%s", gen.name, secs, gen.seed,
	         wg_lossy ? " - Large: a little different from the PC game's" : "");
	return 1;
}

// ------------------------------------------------------------- PC menus ----
// The title screens of the PC game (Main.DrawMenu), drawn by menu_pc.c: title, characters
// (pick, make, delete), worlds (pick, make, delete), settings. The menu numbers are the
// game's Main.menuMode.
static const char *settings_path = "sd:" APP "/settings.txt";

static void load_settings(void) {
	FILE *f = fopen(settings_path, "r");
	if (!f) f = fopen("sd:" OLD_APP "/settings.txt", "r");
	if (!f) return;
	char line[96];
	int saved_240 = 0;
	while (fgets(line, sizeof line, f)) {
		int a, b, c;
		if (sscanf(line, "cursor %d %d %d", &a, &b, &c) == 3) { menu_mouse_color.r = a & 255; menu_mouse_color.g = b & 255; menu_mouse_color.b = c & 255; }
		else if (sscanf(line, "sound %d", &a) == 1 && a >= 0 && a <= 100) sound_volume = a;
		else if (sscanf(line, "music %d", &a) == 1 && a >= 0 && a <= 100) music_volume = a;
		else if (sscanf(line, "pickuptext %d", &a) == 1) show_item_text = a != 0;
		else if (sscanf(line, "autosave %d", &a) == 1) auto_save = a != 0;
		else if (sscanf(line, "devoptions %d", &a) == 1) dev_options = a != 0;
		else if (sscanf(line, "crt240 %d", &a) == 1) saved_240 = a != 0;
		else if (sscanf(line, "filter %d", &a) == 1 && a >= 0 && a < FILTER_COUNT) gx_filter = a;
	}
	fclose(f);
	input_scan();                              // hold B while starting to get the normal picture back
	if (saved_240 && !(keys_held & K_B)) video_set_240p(1);
}
static void save_settings(void) {                  // Main.SaveSettings
	FILE *f = fopen(settings_path, "w");
	if (!f) return;
	fprintf(f, "cursor %d %d %d\nsound %d\nmusic %d\npickuptext %d\nautosave %d\ncrt240 %d\nfilter %d\ndevoptions %d\n", menu_mouse_color.r, menu_mouse_color.g,
	        menu_mouse_color.b, sound_volume, music_volume, show_item_text, auto_save, crt240, gx_filter, dev_options);
	fclose(f);
}

// characters and worlds on the card
static Player chars[MAX_FILES + 1];
static char char_paths[MAX_FILES + 1][256];
static int nchars;
static char world_names[MAX_FILES][64];

static void load_players(void) {                   // Main.LoadPlayers
	for (int i = 0; i < nchars; i++) player_free(&chars[i]);
	nchars = 0;
	find_files(&players, ".plr", player_dirs, sizeof player_dirs / sizeof *player_dirs);
	for (int i = 0; i < players.count && nchars < MAX_FILES; i++) {
		player_init(&chars[nchars]);
		if (player_load(&chars[nchars], players.path[i]) == 0) {
			snprintf(char_paths[nchars], 256, "%s", players.path[i]);
			nchars++;
		}
	}
}

// the name inside a .wld file (int release, then a .NET string)
static void wld_name(const char *path, char *out, int cap) {
	snprintf(out, cap, "%s", base_name(path));
	FILE *f = fopen(path, "rb");
	if (!f) return;
	u8 h[4 + 5 + 128];
	int n = (int)fread(h, 1, sizeof h, f);
	fclose(f);
	int pos = 4, len = 0, shift = 0;
	while (pos < n && shift < 35) { int b = h[pos++]; len |= (b & 127) << shift; shift += 7; if (!(b & 128)) break; }
	if (len <= 0 || pos + len > n || len >= cap) return;
	memcpy(out, h + pos, len);
	out[len] = 0;
}
static void load_worlds(void) {                    // Main.LoadWorlds
	find_files(&worlds, ".wld", world_dirs, sizeof world_dirs / sizeof *world_dirs);
	for (int i = 0; i < worlds.count; i++) wld_name(worlds.path[i], world_names[i], 64);
}

static MenuState mst;
static int mmode;                         // Main.menuMode
static int list_off;                      // first character / world shown (the PC lists 5)
static int cur_player = -1;               // the character playing
static Player newp;                       // the character being made
static char new_world_name[64];
static int new_size;
static int keep_time;                     // frames left to say 240p works
static char status_text[160];
static char mmessage[200];
static int message_back = 0;
static int blink_count, blink_state;      // textBlinkerCount / State
static int kb_result;                     // the keyboard's answer last frame
static World pc_world;

static float last_mx = -1, last_my = -1;
static void menu_input(MenuInput *in) {
	input_scan();
	memset(in, 0, sizeof *in);
	static int stick_used;                     // the C-stick's cursor only counts once it's moved, until the D-pad is used
	static int ir_seen;
	if (ir_ok) ir_seen = 1;
	if (cstick_x || cstick_y) {
		stick_used = 1;
		cursor_x += cstick_x * 6;
		cursor_y -= cstick_y * 6;
		if (cursor_x < 0) cursor_x = 0;
		if (cursor_y < 0) cursor_y = 0;
		if (cursor_x > scr_w - 1) cursor_x = scr_w - 1;
		if (cursor_y > scr_h - 1) cursor_y = scr_h - 1;
	} else if (keys_down & (K_UP | K_DOWN)) stick_used = 0;
	in->pointer = ir_ok || (stick_cursor && stick_used);
	in->autofocus = !in->pointer && (ui_pad != PAD_WII || !ir_seen);   // (not when a Wii Remote points off the screen for a moment)
	in->mx = cursor_x * 800.0f / scr_w;
	in->my = cursor_y * 600.0f / scr_h;
	if (!in->pointer && last_mx < 0) { last_mx = in->mx; last_my = in->my; }
	if (in->pointer && (fabsf(in->mx - last_mx) > 2 || fabsf(in->my - last_my) > 2)) {
		if (last_mx >= 0) in->moved = 1;
		last_mx = in->mx; last_my = in->my;
	}
	in->left = (keys_held & K_A) != 0;
	in->a = (keys_down & K_A) != 0;
	// in the menus Start (GameCube) goes forward, like A; B and HOME go back; -/+ (L/R) turn list pages
	in->b = (keys_down & K_B) || ((keys_down & K_HOME) && !(keys_down & K_START));
	in->up = (keys_down & K_UP) != 0;
	in->down = (keys_down & K_DOWN) != 0;
	in->l = (keys_down & K_LEFT) != 0;
	in->r = (keys_down & K_RIGHT) != 0;
	in->lheld = (keys_held & K_LEFT) != 0;
	in->rheld = (keys_held & K_RIGHT) != 0;
	in->plus = (keys_down & (K_PLUS | K_START)) != 0;           // (the keyboard's Accept)
	in->start = (keys_down & K_START) != 0;
}

// A screen with one line of text (menu 10: "Loading world data: 45%" and so on)
static void status_page(MenuPage *pg, const char *text) {
	menu_page_clear(pg);
	pg->count = 1;
	pg->text[0] = text;
	pg->label[0] = 1;
	pg->top = 300;
	float w, h;
	gx_menu_measure(0, text, &w, &h);
	if (w * 0.78f > 760) pg->sc[0] = 760 / (w * 0.78f);   // long messages are made smaller to fit
}
static void status_frame(const char *text) {
	MenuInput in;
	menu_input(&in);
	sound_music(menu_music);
	menu_sky_update();
	MenuPage pg;
	status_page(&pg, text);
	use_gx = 1;
	menu_frame(&pg, &mst, &in, gpu_fb, NULL, 0, 0);
	use_gx = 0;
	video_present();
}
// Any other list (the pause menu, boss test...) in the menus' look. Returns the index, -1 for B.
static int pc_list_menu(const char *title, const char *const *items, int count, const char *message) {
	MenuState st;
	memset(&st, 0, sizeof st);
	menu_state_reset(&st);
	menu_sky_init();
	char head[80];                                // the title without the old screen's button hints
	snprintf(head, sizeof head, "%s", title);
	char *cut = strstr(head, " (");
	if (cut) *cut = 0;
	cut = strchr(head, ':');
	if (cut && !cut[1]) *cut = 0;
	title = head;
	for (;;) {
		MenuInput in;
		menu_input(&in);
		sound_music(menu_music);
		menu_sky_update();
		if (in.b || (keys_down & K_START)) { sound_play(SND_MENU_CLOSE, -1, -1, 1); return -1; }   // (Start closes the pause menu it opened)
		int sel = st.selected;
		int first_item = (message && message[0]) ? 2 : 1;
		if (sel >= first_item && sel < first_item + count) { sound_play(SND_MENU_OPEN, -1, -1, 1); return sel - first_item; }
		MenuPage pg;
		menu_page_clear(&pg);
		int n = count < MP_MAX - 2 ? count : MP_MAX - 2;
		int has_msg = message && message[0], first = has_msg ? 2 : 1;
		pg.top = 180;
		pg.step = 360 / (n + first);
		if (pg.step > 56) pg.step = 56;
		pg.text[0] = title;
		pg.label[0] = 1;
		pg.sc[0] = 0.7f;
		if (has_msg) {                                // what just happened, under the title
			pg.text[1] = message;
			pg.label[1] = 1;
			pg.sc[1] = 0.45f;
			pg.dy[1] = -4;
		}
		float small = n > 6 ? 0.72f : 0.85f;
		for (int i = 0; i < n; i++) {
			pg.text[first + i] = items[i];
			pg.sc[first + i] = small;
			pg.dy[first + i] = 10;
		}
		pg.count = n + first;
		for (int i = 0; i < pg.count; i++) {        // long lines are made smaller to fit
			float w, h;
			gx_menu_measure(0, pg.text[i], &w, &h);
			if (w * 0.78f * pg.sc[i] > 740) pg.sc[i] = 740 / (w * 0.78f);
		}
		use_gx = 1;
		menu_frame(&pg, &st, &in, gpu_fb, NULL, 0, 0);
		use_gx = 0;
		video_present();
	}
}

// Typing longer text (a sign) with the on-screen keyboard. Returns 1 with the text, 0 for Back.
static int text_entry(const char *title, char *text, int cap) {
	if (!gx_menu_loaded()) return keyboard(title, text, cap);
	MenuState st;
	memset(&st, 0, sizeof st);
	menu_state_reset(&st);
	menu_sky_init();
	int blink = 0;
	for (;;) {
		MenuInput in;
		menu_input(&in);
		sound_music(menu_music);
		menu_sky_update();
		MenuPage pg;
		menu_page_clear(&pg);
		pg.text[0] = title;
		pg.label[0] = 1;
		blink = (blink + 1) % 40;
		int len = (int)strlen(text);
		const char *tail = len > 36 ? text + len - 36 : text;   // the end of a long text
		snprintf(pg.buf[1], sizeof pg.buf[1], "%s%s%s", len > 36 ? "..." : "", tail, blink < 20 ? "|" : " ");
		pg.text[1] = pg.buf[1];
		pg.label[1] = 1;
		pg.dy[1] = -20;
		pg.count = 2;
		float w, h;
		gx_menu_measure(0, pg.text[1], &w, &h);
		if (w * 0.78f > 740) pg.sc[1] = 740 / (w * 0.78f);
		pg.keyboard = 1;
		use_gx = 1;
		int r = menu_frame(&pg, &st, &in, gpu_fb, text, cap, 1);
		use_gx = 0;
		video_present();
		if (r == 1) { sound_play(SND_MENU_OPEN, -1, -1, 1); return 1; }
		if (r == 2) { sound_play(SND_MENU_CLOSE, -1, -1, 1); return 0; }
	}
}

static void pc_loading_progress(int pct) {
	if (!progress_due(pct)) return;
	snprintf(status_text, sizeof status_text, "Loading world data: %d%%", pct);
	status_frame(status_text);
}
static void pc_gen_draw(int sz, u64 t0) {
	(void)sz; (void)t0;
	snprintf(status_text, sizeof status_text, "%s", gen.status);
	status_frame(status_text);
}

// "Random": a new look (TerraView's extra; the game itself has none)
static void random_look(Player *p) {
	static const u8 skins[][3] = { { 255, 125, 90 }, { 255, 220, 177 }, { 240, 190, 150 }, { 225, 160, 115 },
	                               { 200, 135, 90 }, { 160, 100, 60 }, { 120, 75, 45 }, { 90, 55, 35 } };
	static const u8 hairs[][3] = { { 215, 90, 55 }, { 90, 56, 37 }, { 40, 30, 20 }, { 230, 200, 120 },
	                               { 160, 80, 30 }, { 200, 200, 200 }, { 20, 20, 25 }, { 120, 70, 40 } };
	static const u8 eyes[][3] = { { 105, 90, 75 }, { 60, 120, 200 }, { 60, 150, 80 }, { 130, 90, 50 },
	                              { 90, 90, 100 }, { 140, 70, 160 } };
	u32 r = (u32)gettime();
	#define RND(n) ((int)((r = r * 1103515245u + 12345u) >> 16) % (n))
	p->hair = RND(36);
	p->male = RND(2);
	int k = RND(8);
	p->skinColor = (RGB8){ skins[k][0], skins[k][1], skins[k][2] };
	if (RND(4) == 0) p->hairColor = (RGB8){ (u8)RND(256), (u8)RND(256), (u8)RND(256) };
	else { k = RND(8); p->hairColor = (RGB8){ hairs[k][0], hairs[k][1], hairs[k][2] }; }
	k = RND(6);
	p->eyeColor = (RGB8){ eyes[k][0], eyes[k][1], eyes[k][2] };
	RGB8 *cl[4] = { &p->shirtColor, &p->underShirtColor, &p->pantsColor, &p->shoeColor };
	for (int i = 0; i < 4; i++) {
		int lo = i >= 2 ? 30 : 60, span = i >= 2 ? 170 : 195;   // trousers and shoes a little darker
		*cl[i] = (RGB8){ (u8)(lo + RND(span)), (u8)(lo + RND(span)), (u8)(lo + RND(span)) };
	}
	#undef RND
}

static void set_mode(int m, int snd) {
	mmode = m;
	if (snd >= 0) sound_play(snd, -1, -1, 1);
}

// the 5 names a list screen shows, with "- / +" to see more
static void list_entries(MenuPage *pg, int total, int first_y_item, int is_world) {
	if (list_off > total - 5) list_off = total - 5;
	if (list_off < 0) list_off = 0;
	for (int i = 0; i < 5; i++) {
		int k = list_off + i;
		if (k >= total) continue;
		pg->text[i] = is_world ? world_names[k] : chars[k].name;
		if (!is_world) pg->diff[i] = (u8)chars[k].difficulty;
	}
	(void)first_y_item;
}
// under a long list: which part of it shows, and the buttons that turn the pages
static void list_more(MenuPage *pg, int total, int item) {
	if (total <= 5) return;
	snprintf(pg->buf[item], sizeof pg->buf[item], "%s: more   (%d-%d of %d)", BY_PAD("- / +", "L / R", "L / R"), list_off + 1,
	         list_off + 5 < total ? list_off + 5 : total, total);
	pg->text[item] = pg->buf[item];
	pg->label[item] = 1;
	pg->sc[item] = 0.45f;
	pg->dy[item] = 566 - pg->top - pg->step * item;    // at the bottom, between the version and the copyright
	if (pg->count < item + 1) pg->count = item + 1;
}
static void list_scroll(int total, MenuInput *in) {
	int old = list_off;
	if (keys_down & K_MINUS) list_off -= 5;
	if (keys_down & K_PLUS) list_off += 5;
	// going down past the last name shown (or up past the first) moves the list by one
	if (in->down && mst.pad == 4 && list_off + 5 < total) { list_off++; in->down = 0; }
	else if (in->up && mst.pad == 0 && list_off > 0) { list_off--; in->up = 0; }
	if (list_off > total - 5) list_off = total - 5;
	if (list_off < 0) list_off = 0;
	if (list_off != old) sound_play(SND_MENU_TICK, -1, -1, 1);
}
// the character beside the name being pointed at (menus 1 and 4)
static void list_player(MenuPage *pg) {
	int f = mst.focus;
	if (f < 0 || f > 4 || !pg->text[f] || list_off + f >= nchars) return;
	float w, h;
	gx_menu_measure(0, pg->text[f], &w, &h);
	Player *p = &chars[list_off + f];
	p->bodyFrameY = p->legFrameY = 0;
	p->direction = 1;
	pg->player = p;
	pg->playerX = (int)(400 + w * 0.5 + 10.0);
	pg->playerY = pg->top + pg->step * f + 4;
}

static void creation_player(MenuPage *pg, int y) {
	newp.bodyFrameY = newp.legFrameY = 0;
	newp.direction = 1;
	pg->player = gx_textures_loaded() ? &newp : NULL;
	pg->playerX = 400 - 16;
	pg->playerY = y;
}
static void color_page(MenuPage *pg, RGB8 *target, const char *title, int back_mode, int sel) {
	creation_player(pg, 210);
	pg->slider = 1;
	pg->sliderY = 370;
	pg->top = 240;
	pg->step = 60;
	*target = (RGB8){ (u8)mst.sel.r, (u8)mst.sel.g, (u8)mst.sel.b };
	pg->count = 3;
	pg->text[0] = "";
	pg->text[1] = title;
	pg->label[1] = 1;
	pg->dy[2] = 170;
	pg->dy[1] = 10;
	pg->text[2] = "Back";
	pg->back_item = 2;
	if (sel == 2) set_mode(back_mode, SND_MENU_CLOSE);
}
static void pick_color(RGB8 c, int mode) {
	mst.sel.r = c.r; mst.sel.g = c.g; mst.sel.b = c.b;
	set_mode(mode, SND_MENU_OPEN);
}

static void name_page(MenuPage *pg, const char *title, char *name) {
	pg->text[0] = title;
	pg->label[0] = 1;
	if (++blink_count >= 20) { blink_state = !blink_state; blink_count = 0; }
	snprintf(pg->buf[1], sizeof pg->buf[1], "%s%s", name, blink_state ? "|" : " ");
	pg->text[1] = pg->buf[1];
	if (blink_state) pg->dx[1] = 1;
	pg->label[1] = 1;
	pg->dy[1] = -20;
	pg->count = 2;
	pg->keyboard = 1;
}
static int name_ok(const char *s) {               // not empty, not only spaces
	for (; *s; s++) if (*s != ' ') return 1;
	return 0;
}

// Play: load the world (menu 10's "Loading world data"), then the game.
static void pc_play(int w) {
	const char *err = "";
	int rc = world_load(worlds.path[w], &pc_world, pc_loading_progress, &err);
	if (rc) {
		snprintf(mmessage, sizeof mmessage, "Load failed! %s", err);
		message_back = 6;
		mmode = 200;
		return;
	}
	Player p = chars[cur_player];
	player_path = char_paths[cur_player];
	play_world(&pc_world, &p, worlds.path[w]);
	menu_music = MUSIC_TITLE;
	chars[cur_player] = p;
	world_free(&pc_world);
	mmode = 0;
}

// One frame of the title screens.
static void pc_menu_frame(void) {
	MenuInput in;
	menu_input(&in);
	sound_music(menu_music);
	menu_sky_update();
	int start = mmode, sel = mst.selected, sel2 = mst.selected2;
	MenuPage pg;
	menu_page_clear(&pg);
	char *kname = NULL;
	int kcap = 0, kaccept = 0;
	switch (mmode) {
	case 0:                                       // title
		pg.text[0] = "Single Player"; pg.text[1] = "Settings"; pg.text[2] = "Exit";
		pg.count = 3;
		if (sel == 2) { save_settings(); shutdown_now(0); }
		if (sel == 1) set_mode(11, SND_MENU_OPEN);
		if (sel == 0) { load_players(); list_off = 0; set_mode(1, SND_MENU_OPEN); }
		break;
	case 1:                                       // pick a character
		pg.top = 180; pg.step = 47;
		list_scroll(nchars, &in);
		list_entries(&pg, nchars, 0, 0);
		pg.text[5] = "Create Character";
		pg.text[6] = "Delete";
		if (nchars == 0) { pg.off[6] = 1; pg.text[6] = ""; }
		pg.text[7] = "Back";
		pg.back_item = 7;
		pg.count = 8;
		list_more(&pg, nchars, 8);
		list_player(&pg);
		if (sel == 7) set_mode(0, SND_MENU_CLOSE);
		else if (sel == 5) { player_init(&newp); newp.name[0] = 0; set_mode(2, SND_MENU_OPEN); }
		else if (sel == 6) { list_off = 0; set_mode(4, SND_MENU_OPEN); }
		else if (sel >= 0 && sel < 5 && list_off + sel < nchars) {
			cur_player = list_off + sel;
			load_worlds();
			list_off = 0;
			set_mode(6, SND_MENU_OPEN);
		}
		break;
	case 2: {                                     // make a character
		static const char *diffs[3] = { "Softcore", "Mediumcore", "Hardcore" };
		pg.text[0] = "Hair"; pg.text[1] = "Eyes"; pg.text[2] = "Skin"; pg.text[3] = "Clothes";
		pg.text[4] = newp.male ? "Male" : "Female";
		pg.text[5] = diffs[newp.difficulty % 3];
		pg.diff[5] = (u8)newp.difficulty;
		pg.text[6] = "Random";
		pg.text[7] = "Create";
		pg.text[8] = "Back";
		pg.top = 246; pg.step = 36;
		for (int i = 0; i < 7; i++) pg.sc[i] = 0.8f;
		pg.dy[7] = 14; pg.dy[8] = 20;
		pg.count = 9;
		pg.back_item = 8;
		creation_player(&pg, 200);
		if (sel == 0) pick_color(newp.hairColor, 17);
		else if (sel == 1) pick_color(newp.eyeColor, 18);
		else if (sel == 2) pick_color(newp.skinColor, 19);
		else if (sel == 3) set_mode(20, SND_MENU_OPEN);
		else if (sel == 4) {
			if (newp.male) { sound_play(SND_FEMALE_HIT, -1, -1, 1); newp.male = 0; }
			else { sound_play(SND_PLAYER_HIT, -1, -1, 1); newp.male = 1; }
		} else if (sel == 5) set_mode(222, SND_MENU_OPEN);
		else if (sel == 6) { random_look(&newp); sound_play(SND_MENU_TICK, -1, -1, 1); }
		else if (sel == 7) { newp.name[0] = 0; kb_result = 0; mst.kpad = 0; set_mode(3, SND_MENU_OPEN); }
		else if (sel == 8) set_mode(1, SND_MENU_CLOSE);
		break;
	}
	case 222:                                     // difficulty
		pg.text[0] = mst.focus == 3 ? "Hardcore characters die for good"
		           : mst.focus == 2 ? "Mediumcore characters drop items on death"
		           : mst.focus == 1 ? "Softcore characters drop money on death" : "Select difficulty";
		pg.label[0] = 1;
		pg.step = 50;
		pg.dy[1] = pg.dy[2] = pg.dy[3] = 25;
		pg.text[1] = "Softcore"; pg.text[2] = "Mediumcore"; pg.diff[2] = 1; pg.text[3] = "Hardcore"; pg.diff[3] = 2;
		pg.count = 4;
		{
			float w, h;
			gx_menu_measure(0, pg.text[0], &w, &h);
			if (w * 0.78f > 760) pg.sc[0] = 760 / (w * 0.78f);
		}
		if (sel >= 1 && sel <= 3) { newp.difficulty = sel - 1; set_mode(2, SND_MENU_OPEN); }
		else if (in.b) set_mode(2, SND_MENU_CLOSE);
		break;
	case 20:                                      // clothes
		pg.text[0] = "Shirt"; pg.text[1] = "Undershirt"; pg.text[2] = "Pants"; pg.text[3] = "Shoes";
		pg.top = 260; pg.step = 50;
		pg.dy[5] = 20;
		pg.text[5] = "Back";
		pg.back_item = 5;
		pg.count = 6;
		creation_player(&pg, 210);
		if (sel == 0) pick_color(newp.shirtColor, 21);
		else if (sel == 1) pick_color(newp.underShirtColor, 22);
		else if (sel == 2) pick_color(newp.pantsColor, 23);
		else if (sel == 3) pick_color(newp.shoeColor, 24);
		else if (sel == 5) set_mode(2, SND_MENU_CLOSE);
		break;
	case 17:                                      // hair: style and color
		creation_player(&pg, 210);
		pg.slider = 1; pg.sliderY = 390;
		pg.top = 260; pg.step = 60;
		newp.hairColor = (RGB8){ (u8)mst.sel.r, (u8)mst.sel.g, (u8)mst.sel.b };
		pg.count = 3;
		snprintf(pg.buf[0], sizeof pg.buf[0], "Hair %d", newp.hair + 1);
		pg.text[0] = pg.buf[0];
		pg.lr_item = 0;
		pg.text[1] = "Hair Color"; pg.label[1] = 1;
		pg.dy[2] = 150; pg.dy[1] = 10;
		pg.text[2] = "Back";
		pg.back_item = 2;
		if (sel == 0) { sound_play(SND_MENU_TICK, -1, -1, 1); if (++newp.hair >= 36) newp.hair = 0; }
		else if (sel2 == 0) { sound_play(SND_MENU_TICK, -1, -1, 1); if (--newp.hair < 0) newp.hair = 35; }
		if (sel == 2) set_mode(2, SND_MENU_CLOSE);
		break;
	case 18: color_page(&pg, &newp.eyeColor, "Eye Color", 2, sel); break;
	case 19: color_page(&pg, &newp.skinColor, "Skin Color", 2, sel); break;
	case 21: color_page(&pg, &newp.shirtColor, "Shirt Color", 20, sel); break;
	case 22: color_page(&pg, &newp.underShirtColor, "Undershirt Color", 20, sel); break;
	case 23: color_page(&pg, &newp.pantsColor, "Pants Color", 20, sel); break;
	case 24: color_page(&pg, &newp.shoeColor, "Shoe Color", 20, sel); break;
	case 3:                                       // the character's name
		name_page(&pg, "Enter Character Name:", newp.name);
		kname = newp.name; kcap = 21; kaccept = name_ok(newp.name);
		if (kb_result == 2) set_mode(2, SND_MENU_CLOSE);
		else if (kb_result == 1 && kaccept) {
			// Main.nextLoadPlayer: players/player<n>.plr
			mkdir("sd:" APP, 0777);
			mkdir("sd:" APP "/players", 0777);
			char path[256];
			for (int k = 1; k < 1000; k++) {
				snprintf(path, sizeof path, "sd:" APP "/players/player%d.plr", k);
				FILE *f = fopen(path, "rb");
				if (!f) break;
				fclose(f);
			}
			int len = (int)strlen(newp.name);
			while (len && newp.name[len - 1] == ' ') newp.name[--len] = 0;
			Player np = newp;
			np.raw = NULL;
			player_make_new_file(&np);
			int ok = player_save(&np, path) == 0;
			player_free(&np);
			load_players();
			if (!ok) { snprintf(mmessage, sizeof mmessage, "Could not save %s", path); message_back = 1; mmode = 200; }
			else set_mode(1, SND_MENU_OPEN);
		}
		kb_result = 0;
		break;
	case 4:                                       // delete which character
		pg.top = 220; pg.step = 60;
		list_scroll(nchars, &in);
		list_entries(&pg, nchars, 0, 0);
		pg.text[5] = "Back";
		pg.back_item = 5;
		pg.count = 6;
		list_more(&pg, nchars, 6);
		list_player(&pg);
		if (sel == 5) set_mode(1, SND_MENU_CLOSE);
		else if (sel >= 0 && sel < 5 && list_off + sel < nchars) { cur_player = list_off + sel; set_mode(5, SND_MENU_OPEN); }
		break;
	case 5:                                       // really delete it?
		snprintf(pg.buf[0], sizeof pg.buf[0], "Delete %s?", chars[cur_player].name);
		pg.text[0] = pg.buf[0]; pg.label[0] = 1;
		pg.text[1] = "Yes"; pg.text[2] = "No";
		pg.count = 3;
		pg.first = 2;
		pg.back_item = 2;
		if (sel == 1) {                           // Main.ErasePlayer: the file and its backup
			char bak[270];
			snprintf(bak, sizeof bak, "%s.bak", char_paths[cur_player]);
			remove(char_paths[cur_player]);
			remove(bak);
			load_players();
			set_mode(1, SND_MENU_OPEN);
		} else if (sel == 2) set_mode(1, SND_MENU_CLOSE);
		break;
	case 6:                                       // pick a world
		pg.top = 180; pg.step = 47;
		list_scroll(worlds.count, &in);
		list_entries(&pg, worlds.count, 0, 1);
		pg.text[5] = "Create World";
		pg.text[6] = "Delete";
		if (worlds.count == 0) { pg.off[6] = 1; pg.text[6] = ""; }
		pg.text[7] = "Back";
		pg.back_item = 7;
		pg.count = 8;
		list_more(&pg, worlds.count, 8);
		if (sel == 7) { list_off = 0; set_mode(1, SND_MENU_CLOSE); }
		else if (sel == 5) {
			snprintf(new_world_name, sizeof new_world_name, "World %d", worlds.count + 1);
			set_mode(16, SND_MENU_OPEN);
		} else if (sel == 6) { list_off = 0; set_mode(8, SND_MENU_OPEN); }
		else if (sel >= 0 && sel < 5 && list_off + sel < worlds.count) {
			sound_play(SND_MENU_OPEN, -1, -1, 1);
			pc_play(list_off + sel);
		}
		break;
	case 16:                                      // world size (Tiny is TerraView's: like the phone's)
		pg.top = 190; pg.step = 56;
		pg.text[0] = "Choose world size:"; pg.label[0] = 1;
		pg.text[1] = "Tiny"; pg.text[2] = "Small"; pg.text[3] = "Medium"; pg.text[4] = "Large";
		for (int i = 1; i <= 4; i++) pg.dy[i] = 30;
		pg.dy[5] = 50;
		pg.text[5] = "Back";
		pg.back_item = 5;
		pg.count = 6;
		if (sel == 5) set_mode(6, SND_MENU_CLOSE);
		else if (sel >= 1 && sel <= 4) { new_size = sel - 1; kb_result = 0; mst.kpad = 0; set_mode(7, SND_MENU_OPEN); }
		break;
	case 7:                                       // the world's name, then make it
		name_page(&pg, "Enter World Name:", new_world_name);
		kname = new_world_name; kcap = 21; kaccept = name_ok(new_world_name);
		if (kb_result == 2) set_mode(16, SND_MENU_CLOSE);
		else if (kb_result == 1 && kaccept) {
			char made[256];
			mmessage[0] = 0;
			mmode = 10;
			int len = (int)strlen(new_world_name);
			while (len && new_world_name[len - 1] == ' ') new_world_name[--len] = 0;
			int ok = run_world_gen(new_size, new_world_name, made, sizeof made, mmessage, sizeof mmessage, pc_gen_draw);
			load_worlds();
			list_off = 0;
			if (!ok) { message_back = 6; mmode = 200; }
			else mmode = 6;
		}
		kb_result = 0;
		break;
	case 8:                                       // delete which world
		pg.top = 220; pg.step = 60;
		list_scroll(worlds.count, &in);
		list_entries(&pg, worlds.count, 0, 1);
		pg.text[5] = "Back";
		pg.back_item = 5;
		pg.count = 6;
		list_more(&pg, worlds.count, 6);
		if (sel == 5) set_mode(6, SND_MENU_CLOSE);
		else if (sel >= 0 && sel < 5 && list_off + sel < worlds.count) { new_size = list_off + sel; set_mode(9, SND_MENU_OPEN); }
		break;
	case 9:                                       // really delete it?
		snprintf(pg.buf[0], sizeof pg.buf[0], "Delete %s?", world_names[new_size]);
		pg.text[0] = pg.buf[0]; pg.label[0] = 1;
		pg.text[1] = "Yes"; pg.text[2] = "No";
		pg.count = 3;
		pg.first = 2;
		pg.back_item = 2;
		if (sel == 1) {                           // Main.EraseWorld
			char bak[270];
			snprintf(bak, sizeof bak, "%s.bak", worlds.path[new_size]);
			remove(worlds.path[new_size]);
			remove(bak);
			load_worlds();
			set_mode(6, SND_MENU_OPEN);
		} else if (sel == 2) set_mode(6, SND_MENU_CLOSE);
		break;
	case 11:                                      // settings
		pg.top = 190; pg.step = 50;
		pg.text[0] = "Cursor Color";
		pg.text[1] = "Volume";
		pg.text[2] = auto_save ? "Autosave On" : "Autosave Off";
		pg.text[3] = show_item_text ? "Pickup Text On" : "Pickup Text Off";
		pg.text[4] = "Picture";
		pg.text[5] = dev_options ? "Dev Options On" : "Dev Options Off";
		pg.text[6] = "Back";
		pg.dy[6] = 10;
		pg.back_item = 6;
		pg.count = 7;
		if (sel == 4) set_mode(27, SND_MENU_OPEN);
		else if (sel == 5) { sound_play(SND_MENU_TICK, -1, -1, 1); dev_options = !dev_options; }
		else if (sel == 6) { save_settings(); set_mode(0, SND_MENU_CLOSE); }
		else if (sel == 3) { sound_play(SND_MENU_TICK, -1, -1, 1); show_item_text = !show_item_text; }
		else if (sel == 2) { sound_play(SND_MENU_TICK, -1, -1, 1); auto_save = !auto_save; }
		else if (sel == 1) set_mode(26, SND_MENU_CLOSE);
		else if (sel == 0) { mst.sel.r = menu_mouse_color.r; mst.sel.g = menu_mouse_color.g; mst.sel.b = menu_mouse_color.b; set_mode(25, SND_MENU_OPEN); }
		break;
	case 27: {                                    // the picture: 240p for CRTs, filters for flat screens
		static const char *filters[FILTER_COUNT] = { "Filter: Off", "Filter: Scanlines", "Filter: CRT" };
		pg.top = 220; pg.step = 60;
		pg.text[0] = crt240 ? "TV: 240p (for CRTs)" : "TV: Normal";
		pg.text[1] = crt240 ? "Filter: not in 240p" : filters[gx_filter];
		pg.off[1] = (unsigned char)crt240;
		pg.text[2] = mst.focus == 0 ? "240p is the picture old consoles made: sharp pixels and real scanlines on a CRT"
		           : mst.focus == 1 ? "Makes a flat screen look like an old TV" : " ";
		pg.label[2] = 1; pg.sc[2] = 0.45f;
		pg.text[3] = "Back";
		pg.dy[3] = 10;
		pg.back_item = 3;
		pg.count = 4;
		if (sel == 0) {
			set_mode(28, SND_MENU_OPEN);
			video_set_240p(!crt240);
			keep_time = crt240 ? 60 * 12 : 0;
			if (!crt240) mmode = 27;
		} else if (sel == 1) { sound_play(SND_MENU_TICK, -1, -1, 1); gx_filter = (gx_filter + 1) % FILTER_COUNT; }
		else if (sel == 3) set_mode(11, SND_MENU_CLOSE);
		break;
	}
	case 28:                                      // can you see it? (goes back by itself if not)
		pg.top = 240; pg.step = 60;
		snprintf(pg.buf[0], sizeof pg.buf[0], "Keep 240p?  (back to normal in %d)", keep_time / 60 + 1);
		pg.text[0] = pg.buf[0]; pg.label[0] = 1; pg.sc[0] = 0.8f;
		pg.text[1] = "Yes"; pg.text[2] = "No";
		pg.count = 3;
		pg.back_item = 2;
		pg.first = 1;
		if (sel == 1) { save_settings(); set_mode(27, SND_MENU_OPEN); }
		else if (sel == 2 || --keep_time <= 0) { video_set_240p(0); set_mode(27, SND_MENU_CLOSE); }
		break;
	case 25:                                      // cursor color
		pg.slider = 1; pg.sliderY = 370;
		pg.top = 240; pg.step = 60;
		menu_mouse_color = mst.sel;
		pg.count = 3;
		pg.text[0] = ""; pg.text[1] = "Cursor Color"; pg.label[1] = 1;
		pg.dy[2] = 170; pg.dy[1] = 10;
		pg.text[2] = "Back";
		pg.back_item = 2;
		if (sel == 2) set_mode(11, SND_MENU_CLOSE);
		break;
	case 26:                                      // volume
		pg.slider = 2;
		mst.vol[0] = &sound_volume;
		mst.vol[1] = &music_volume;
		pg.top = 240; pg.step = 60;
		pg.count = 3;
		pg.text[0] = ""; pg.text[1] = "Volume"; pg.label[1] = 1;
		pg.dy[2] = 170; pg.dy[1] = 10;
		pg.text[2] = "Back";
		pg.back_item = 2;
		if (sel == 2) set_mode(11, SND_MENU_CLOSE);
		break;
	case 200:                                     // something went wrong
		status_page(&pg, mmessage);
		pg.top = 220;
		pg.text[1] = "Back";
		pg.dy[1] = 70;
		pg.back_item = 1;
		pg.count = 2;
		if (sel == 1) set_mode(message_back, SND_MENU_CLOSE);
		break;
	default:
		mmode = 0;
		break;
	}
	if (mmode != start) {                         // a new screen: nothing is shown this frame
		menu_state_reset(&mst);
		pg.count = 0;
		pg.player = NULL;
		pg.slider = 0;
		pg.keyboard = 0;
		kname = NULL;
	}
	use_gx = 1;
	int r = menu_frame(&pg, &mst, &in, gpu_fb, kname, kcap, kaccept);
	use_gx = 0;
	if (kname) kb_result = r;
	video_present();
}

static void pc_menus(void) {
	load_settings();
	menu_sky_init();
	menu_state_reset(&mst);
	mmode = 0;
	for (;;) pc_menu_frame();
}

// The Wii's main thread has only a 128 KB stack, and Terraria's code calls deep (tile
// framing, liquids, falling trees...); running out of it corrupts memory and crashes. So the
// whole game runs on its own thread with a 1 MB stack, and main just waits for it.
static int game_main(int argc, char **argv);
static struct { int argc; char **argv; int ret; } game_args;
static void *game_entry(void *arg) {
	// GX pauses the thread that draws when its command queue is full. That's this one, not the one
	// that called GX_Init; without this, big scenes write over commands the GPU hasn't read (a crash).
	GX_SetCurrentGXThread();
	(void)arg;
	game_args.ret = game_main(game_args.argc, game_args.argv);
	return NULL;
}
int main(int argc, char **argv) {
	const size_t game_stack_size = 1024 * 1024;
	u8 *game_stack = (u8 *)memalign(32, game_stack_size);
	lwp_t th;
	game_args.argc = argc; game_args.argv = argv;
	if (game_stack && LWP_CreateThread(&th, game_entry, NULL, game_stack, game_stack_size, 64) >= 0) {
		LWP_JoinThread(th, NULL);
		return game_args.ret;
	}
	return game_main(argc, argv);          // (no memory for the big stack: run here)
}

static int game_main(int argc, char **argv) {
	// Set aside room for the biggest standard world (8400 x 2400) before
	// anything else uses MEM2.
	reserved_bytes = world_reserve_memory((size_t)8400 * 2400 * sizeof(Tile));

	frame_tables_init();
	video_init();
	WPAD_Init();
	SYS_SetResetCallback(on_reset);
	SYS_SetPowerCallback(on_power);
	WPAD_SetPowerButtonCallback(on_wpad_power);
	WPAD_SetDataFormat(0, WPAD_FMT_BTNS_ACC_IR);   // buttons, Nunchuk and the pointer
	WPAD_SetVRes(0, scr_w, scr_h);
	edit_stack = (u8 *)memalign(32, EDIT_STACK);
	PAD_Init();

	if (!sd_mount()) {
		for (;;) {
			input_scan();
			if (keys_down & K_HOME) exit(0);
			draw_header();
			textf(40, 80, 255, "Could not open the SD card or USB drive.");
			textf(40, 110, 200, "Press HOME to quit.");
			video_present();
		}
	}
	move_old_folder("sd:");
	move_old_folder("usb:");
	static const char *sound_dirs[] = { "sd:" APP, "usb:" APP, "sd:/apps/TerraView", "sd:/TerraView", "usb:/apps/TerraView", "usb:/TerraView" };
	sd_fast_begin(0);                          // the pictures and sounds: some 25 MB
	sound_init(sound_dirs, 6);
	find_files(&worlds, ".wld", world_dirs, sizeof world_dirs / sizeof *world_dirs);
	static const char *pak_paths[] = { "sd:" APP "/terraview.pak", "usb:" APP "/terraview.pak", "sd:/apps/TerraView/terraview.pak", "sd:/TerraView/terraview.pak",
	                                   "usb:/apps/TerraView/terraview.pak", "usb:/TerraView/terraview.pak" };
	for (size_t i = 0; i < sizeof pak_paths / sizeof *pak_paths && !gx_textures_loaded(); i++)
		gx_load_textures(pak_paths[i]);
	static const char *ui_paths[] = { "sd:" APP "/ui_console.pak", "usb:" APP "/ui_console.pak", "sd:/apps/TerraView/ui_console.pak", "sd:/TerraView/ui_console.pak",
	                                  "usb:/apps/TerraView/ui_console.pak", "usb:/TerraView/ui_console.pak" };
	for (size_t i = 0; i < sizeof ui_paths / sizeof *ui_paths && !gx_load_ui_pack(ui_paths[i]); i++) {}
	ui_console = gx_load_ui_pack("") > 0;      // on when the console pictures are installed
	static const char *armor_paths[] = { "sd:" APP "/armor.pak", "usb:" APP "/armor.pak", "sd:/apps/TerraView/armor.pak", "sd:/TerraView/armor.pak",
	                                     "usb:/apps/TerraView/armor.pak", "usb:/TerraView/armor.pak" };
	for (size_t i = 0; i < sizeof armor_paths / sizeof *armor_paths && !gx_set_armor_pack(armor_paths[i]); i++) {}

	// the PC game's title screens (menu.pak); without it, the plain lists below
	static const char *menu_paths[] = { "sd:" APP "/menu.pak", "usb:" APP "/menu.pak", "sd:/apps/TerraView/menu.pak", "sd:/TerraView/menu.pak",
	                                    "usb:/apps/TerraView/menu.pak", "usb:/TerraView/menu.pak" };
	for (size_t i = 0; i < sizeof menu_paths / sizeof *menu_paths && !gx_load_menu_pack(menu_paths[i]); i++) {}
	if (!gx_menu_loaded()) gx_load_menu_pack(NULL);   // not on the card: the built-in copy
	sd_fast_end();
	if (gx_menu_loaded()) pc_menus();
	load_settings();

	// character names for the player menu
	static char char_names[MAX_FILES + 1][64];
	static const char *char_items[MAX_FILES + 1];
	load_players();
	for (int i = 0; i < nchars; i++) {
		snprintf(char_names[i], 64, "%s   (%s)", chars[i].name, base_name(char_paths[i]));
		char_items[i] = char_names[i];
	}
	if (nchars == 0) {                         // no characters: use the game's default look
		player_init(&chars[0]);
		player_make_new_file(&chars[0]);       // saved as players/player.plr
		mkdir("sd:" APP, 0777);
		mkdir("sd:" APP "/players", 0777);
		snprintf(char_paths[0], 256, "sd:" APP "/players/player.plr");
		snprintf(char_names[0], 64, "Player (default look)");
		char_items[0] = char_names[0];
		nchars = 1;
	}
	static const char *world_items[MAX_FILES + 1];
	const char *message = NULL;
	static char msgbuf[256];
	static World world;
	for (;;) {
		world_items[0] = "[ Make a new world ]";
		for (int i = 0; i < worlds.count; i++) world_items[i + 1] = worlds.path[i];
		int pick = list_menu("Pick a world (Up/Down, A to load, HOME to quit):", world_items, worlds.count + 1,
		                     "", "", message);
		if (pick < 0) break;
		if (pick == 0) {
			static char made[256];
			message = NULL;
			msgbuf[0] = 0;
			if (new_world_menu(made, sizeof made, msgbuf, sizeof msgbuf)) {
				find_files(&worlds, ".wld", world_dirs, sizeof world_dirs / sizeof *world_dirs);
			}
			if (msgbuf[0]) message = msgbuf;
			continue;
		}
		pick--;
		int who = 0;
		if (nchars > 1) {
			who = list_menu("Pick a character (Up/Down, A to play, HOME to go back):", char_items, nchars,
			                "", "", NULL);
			if (who < 0) continue;
		}
		const char *err = "";
		loading_name = worlds.path[pick];
		int rc = world_load(worlds.path[pick], &world, loading_progress, &err);
		if (rc) {
			snprintf(msgbuf, sizeof msgbuf, "Could not load: %s", err);
			message = msgbuf;
			continue;
		}
		message = NULL;
		Player p = chars[who];
		player_path = char_paths[who];
		play_world(&world, &p, worlds.path[pick]);
		menu_music = MUSIC_TITLE;
		chars[who] = p;                        // keep the inventory for the next world this session
		world_free(&world);
	}
	shutdown_now(0);
	return 0;
}
