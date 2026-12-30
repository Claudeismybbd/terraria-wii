// TerraView - the PC game's title screens (Main.DrawMenu / Main.Draw's sky of Terraria 1.0.6.1)
//
// The sky with its sun, moon, stars and drifting clouds, the swaying logo, and the menu items
// (the same layout, colors and sizes as the PC game, on an 800 x 600 page). The screens
// themselves (what each menu holds and does) are in main.c, like the game's DrawMenu.
#ifndef TERRAVIEW_MENU_PC_H
#define TERRAVIEW_MENU_PC_H

#include "player.h"

#define MP_MAX 14                       // Main.maxMenuItems

// What the controllers did this frame, on the 800 x 600 page
typedef struct {
	float mx, my;                       // pointer
	int   pointer;                      // the pointer is on the screen
	int   moved;                        // ...and moved (it takes over from the D-pad)
	int   left;                         // A held (the mouse button)
	int   up, down, l, r, a, b, plus, start;   // pressed this frame
	int autofocus;                      // no pointer: something is always chosen
	int   lheld, rheld;                 // Left / Right held (sliders repeat)
} MenuInput;

// One frame's menu, filled in by the screen code (Main.DrawMenu's local arrays)
typedef struct {
	const char *text[MP_MAX];           // NULL: no item
	char  buf[MP_MAX][72];              // room for made-up item text
	unsigned char label[MP_MAX];        // shown bright, can't be picked (array14)
	unsigned char off[MP_MAX];          // can't be picked (array15)
	int   dy[MP_MAX], dx[MP_MAX];       // nudges (array16, array17)
	unsigned char diff[MP_MAX];         // character difficulty color (array18)
	float sc[MP_MAX];                   // size (array19)
	int   count;                        // items (num5)
	int   top, step;                    // y of the first item, spacing (num2, num4)
	int   slider, sliderY;              // 1: color sliders (selColor), 2: volume; their y (num13)
	const Player *player;               // the character drawn beside the menu (num7)
	int   playerX, playerY;             // (num8, num9)
	int   lr_item;                      // Left / Right on this item pick it with "previous" / "next"
	int   keyboard;                     // a name is typed: draw the on-screen keyboard
	int   back_item;                    // the item B picks (-1: none)
	int   first;                        // the item the pad starts on (0: the first that can be picked)
} MenuPage;

typedef struct {
	int   r, g, b;
} MenuColor;

// The engine's own state between frames
typedef struct {
	float scale[MP_MAX];                // menuItemScale
	int   focus, selected, selected2;   // focusMenu, selectedMenu (A / "next"), selectedMenu2 (previous)
	int   pad;                          // item the D-pad is on (-1: the pointer is used)
	int   pad_slider;                   // slider row the D-pad is on (-1: an item)
	int   focusColor, colorDelay;
	MenuColor sel;                      // selColor
	int   *vol[2];                      // what the volume sliders change (0..100)
	int   lastMode;
	// keyboard
	int   kx, ky, kpad, kfocus;
} MenuState;

void menu_sky_init(void);
void menu_sky_update(void);             // Main.UpdateMenu's clock, clouds, stars, wind
void menu_page_clear(MenuPage *pg);
void menu_state_reset(MenuState *st);   // a new screen: items start at their resting size

// Draw the whole frame (sky, logo, items, character, copyright, cursor) and find what the
// player is pointing at / picked: st->selected, st->selected2 are set for the next frame.
// For keyboard pages, returns 1 when Accept was picked, 2 for Back, and types into name.
int  menu_frame(MenuPage *pg, MenuState *st, const MenuInput *in, void *fb, char *name, int namecap,
                int can_accept);

// Main.CursorColor: the pointer's pulsing color, also used in the game. mouse = Main.mouseColor
extern MenuColor menu_mouse_color;
unsigned menu_cursor_rgba(void);        // 0xRRGGBBAA at full strength (for the game's cursor)

#endif
