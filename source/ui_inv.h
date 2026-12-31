// TerraView - the inventory screen (hotbar, backpack, coins, ammo, armor, crafting, chests),
// laid out like Terraria 1.0.6.1's Main.DrawInterface and used with the Wii Remote pointer.
// Everything is drawn through GX, so call these between gx_draw_* and gx_finish.
#ifndef TERRAVIEW_UI_INV_H
#define TERRAVIEW_UI_INV_H

#include "world.h"
#include "player.h"
#include "craft.h"

typedef struct {
	int  open;               // inventory screen showing
	int  chest;              // open chest (index in world->chests), CHEST_PIGGY / CHEST_SAFE, or -1
	int  chestX, chestY;     // where it stands (Player.chestX / Y)
	Slot held;               // item on the cursor (Main.mouseItem)
	CraftState craft;
	int  craftScroll;
	int  scr_w, scr_h;
	// talking to a town NPC (Main.DrawChat) and its shop
	int  talk;               // NPC index, or -1
	char chat[512];
	int  sign;               // reading a sign (Main.sign index), or -1; talk is SIGN_TALK then
	int  sign_edit;          // the sign's Edit button was picked (main.c types the new text)
	int  shop;               // Chest.SetupShop type, 0 = no shop open
	Slot shopItems[CHEST_ITEMS];
	// console-edition screens (ui_console.pak installed)
	int  section;            // CUI_SEC_*: crafting, items, chest/shop, equipment
	int  cat;                // crafting category tab (Recipe.Category)
	int  row, col;           // selected crafting row and recipe in it
	int  rowTop;             // first row shown
	Slot trash;              // the console's trash slot
	float navX, navY;        // D-pad focus (screen pixels), used instead of the pointer
	int  navOn;
	float navMemX[4], navMemY[4];   // where the focus was in each section (0 = not yet)
} InvUI;

// The console-edition look for these screens: set when ui_console.pak is installed.
extern int ui_console;
enum { CUI_SEC_CRAFT, CUI_SEC_ITEMS, CUI_SEC_CHEST, CUI_SEC_EQUIP };
// Moving through the console screens without the pointer
void ui_nav_reset(InvUI *ui);
void ui_nav_move(InvUI *ui, Player *p, int dir);          // 0 up, 1 down, 2 left, 3 right
void ui_nav_section(InvUI *ui, int delta);     // next / previous tab
int  ui_nav_press(InvUI *ui, World *w, Player *p, int take_one);
// The controller used last: the button hints are for that one
enum { PAD_WII, PAD_GC, PAD_CLASSIC };
extern int ui_pad;
#define BY_PAD(wii, gc, classic) (ui_pad == PAD_GC ? (gc) : ui_pad == PAD_CLASSIC ? (classic) : (wii))
void ui_nav_category(InvUI *ui, Player *p, int delta);   // previous / next crafting category
int  ui_nav_on_recipe(const InvUI *ui);                  // the focus is on the chosen recipe (hold A to keep crafting)

void ui_init(InvUI *ui, int scr_w, int scr_h);
void ui_open(InvUI *ui, const World *w, const Player *p);
// Close (puts the held item back into the inventory, or throws it if there's no room).
void ui_close(InvUI *ui, Player *p);
// The piggy bank and the safe hold the character's own things (Player.bank, bank2)
#define CHEST_PIGGY 100000
#define CHEST_SAFE  100001
void ui_open_bank(InvUI *ui, const World *w, const Player *p, int which, int x, int y);
void ui_open_chest(InvUI *ui, const World *w, const Player *p, int chest);
// Every frame while open: refresh the recipe list, close a chest the player walked away from.
void ui_update(InvUI *ui, const World *w, const Player *p);
// Is (x, y) on part of the screen the inventory uses (so B there doesn't use the item)?
int  ui_over(const InvUI *ui, float x, float y);
// A click at (x, y): take_one = 0 for B (pick up / put down / swap / craft),
// 1 for the second button (take one item from a stack). Returns 1 if it did something.
int  ui_click(InvUI *ui, World *w, Player *p, float x, float y, int take_one);
// The same while the button stays down: buys or takes more of what's on the cursor.
int  ui_repeat(InvUI *ui, World *w, Player *p, float x, float y, int take_one);
void ui_draw(const InvUI *ui, const Player *p, const World *w, float cx, float cy);
// When the inventory is closed: hotbar with stack counts, and hearts.
void ui_draw_hud(const InvUI *ui, const Player *p, const World *w);
// Button hints: up to 3 button icons (CUI_BTN_*; 0 = none), the same in letters, and what they do
typedef struct { int icon[3]; const char *alt; const char *text; } UIHint;
void ui_draw_hints(const UIHint *k, int n, float x, float y);

#define SIGN_TALK 100000      // ui.talk while a sign is being read
// Read sign i (Main.npcChatText = its text).
void ui_read_sign(InvUI *ui, int i, const char *text);
// Start talking to town NPC i (its first words in text).
void ui_talk(InvUI *ui, int i, const char *text);
// Every frame: stop talking when the player walks away.
void ui_talk_update(InvUI *ui, World *w, Player *p);
// The chat box: is (x, y) on it, and clicks on its buttons.
int  ui_chat_over(const InvUI *ui, float x, float y);
int  ui_chat_click(InvUI *ui, World *w, Player *p, float x, float y);
int  ui_chat_open(const InvUI *ui);
// A pad button on the chat box: 0 = the NPC's choice (A), 1 = Close (B)
int  ui_chat_press(InvUI *ui, World *w, Player *p, int which);
void ui_draw_chat(const InvUI *ui, const Player *p, float cx, float cy);

#endif
