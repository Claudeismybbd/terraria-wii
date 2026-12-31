// TerraView - enemies and town NPCs. The game's own NPC code (tools/il2c_npc.py ->
// npc_gen.c) does the work; this file connects it to the world, the player and the Wii.
#ifndef TERRAVIEW_NPC_H
#define TERRAVIEW_NPC_H

#include "world.h"
#include "player.h"
#include "npc_gen.h"

#define PROJ_COUNT 1000        // Main.projectile has 1001 entries too
#define NPC_COUNT 1000         // Main.npc has 1001 entries in 1.0.6.1, the last one is a spare

// Entering a world: game settings from the world header, town NPCs from the file.
void npc_world_begin(World *w);
// Before saving: put the town NPCs (where they are, their homes) back into w->towns.
void npc_world_store(World *w);
// One game frame: spawn enemies, then run every NPC (Main.Update -> NPC.SpawnNPC, UpdateNPC).
void npc_update(World *w, Player *p);
// Grappling hooks holding on (from the projectiles): fills c->grappling / grapX / grapY
// before player_update. npc_release_hooks lets go (after jumping, c->releaseHooks).
void npc_grapple(PlayerControls *c);
void npc_release_hooks(void);
// Set when the NPC code changed blocks (doors opened and closed), so the screen is redrawn.
extern int npc_world_changed;
// The pointer in world pixels, for projectiles that follow it (Magic Missile)
extern int npc_mouse_x, npc_mouse_y;
// Messages for the player ("The Eye of Cthulhu has awoken!")
extern char npc_message[96];
extern int npc_message_time;

// Bosses: 4 Eye of Cthulhu, 13 Eater of Worlds, 35 Skeletron (NPC.SpawnOnPlayer)
int  npc_boss_alive(int type);
void npc_spawn_boss(int type);

// ---- talking (Main.DrawChat) ----
extern int npc_talk;                      // the town NPC being talked to, or -1
int  npc_town_at(const Player *p, float wx, float wy);   // town NPC under the pointer and in reach
int  npc_in_talk_range(const Player *p, int i);
const char *npc_chat(int i);              // start talking: NPC.GetChat
const char *npc_help(void);               // the Guide's Help button (Main.HelpText)
int  npc_invaded(void);
void npc_goblins(void);                   // the Goblin Battle Standard (Main.StartInvasion)
// Buckets (205 empty, 206 water, 207 lava) used on tile (x, y): returns the bucket it becomes, or 0
int  npc_bucket(int bucket, int x, int y);
void npc_curse(void);                     // the Old Man's Curse (NPC.SpawnSkeletron)
// Chest.SetupShop: 1 Merchant, 2 Arms Dealer, 3 Dryad, 4 Demolitionist, 5 Clothier
int  npc_shop(int type, Slot out[CHEST_ITEMS]);

// Main.UpdateMusic: the music for the player's place (screen in world pixels)
int npc_music(float sx, float sy, float sw, float sh);
// where the screen is (Main.screenPosition, world pixels): dust off screen goes away
void npc_set_screen(float x, float y, int w, int h);
// flowing liquid
extern int npc_liquid_changed;                       // liquid moved on screen: redraw it
void npc_set_view(int x0, int y0, int x1, int y1);   // tiles on screen
int npc_count_things(void);
#endif
