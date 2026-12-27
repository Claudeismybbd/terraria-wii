// TerraView - sound effects and music (Main.PlaySound and Main.UpdateMusic of Terraria 1.0.6.1).
//
// Sound effects come from sounds.pak (tools/make_sfx.py) and play on ASND voices 1-15.
// Music is music/music_1.mp3 .. music_8.mp3 (the game's Wave Bank, tools/make_music.sh),
// streamed from the SD card by libogc's MP3 player on voice 0, looping.
#ifndef TERRAVIEW_SOUND_H
#define TERRAVIEW_SOUND_H

// Music numbers, as Main.curMusic
enum { MUSIC_NONE, MUSIC_DAY, MUSIC_EERIE, MUSIC_NIGHT, MUSIC_UNDERGROUND, MUSIC_BOSS, MUSIC_TITLE,
       MUSIC_JUNGLE, MUSIC_CORRUPTION };

// Sound types, as the first argument of Main.PlaySound
enum { SND_DIG, SND_PLAYER_HIT, SND_ITEM, SND_NPC_HIT, SND_NPC_KILLED, SND_PLAYER_KILLED, SND_GRASS,
       SND_GRAB, SND_DOOR_OPEN, SND_DOOR_CLOSED, SND_MENU_OPEN, SND_MENU_CLOSE, SND_MENU_TICK,
       SND_SHATTER, SND_ZOMBIE, SND_ROAR, SND_DOUBLE_JUMP, SND_RUN, SND_COINS, SND_SPLASH,
       SND_FEMALE_HIT, SND_TINK, SND_UNLOCK, SND_DROWN, SND_CHAT, SND_MAX_MANA };

// Start the sound hardware and load the sound effects. Paths are tried in order.
void sound_init(const char *const *dirs, int ndirs);

// Load / free the sound effects (only while a world is open: memory). 0 = couldn't load.
int  sound_load_effects(void);
const char *sound_status(void);           // for the menus
void sound_free_effects(void);

// Main.PlaySound(type, x, y, style). x, y are world pixels, or -1 for "no place" (full volume).
void sound_play(int type, int x, int y, int style);

// Where the screen is, in world pixels (top left and size), for volume and panning.
void sound_set_screen(float x, float y, float w, float h);

// Call once per frame with the music the game wants (0 = none). Fades between tracks.
void sound_music(int want);

// Stop all sound and close the music file (before turning off).
void sound_shutdown(void);

// Volumes 0..100 (Terraria's defaults: sound 100, music 75)
extern int sound_volume, music_volume;

#endif
