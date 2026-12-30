// TerraView - sound effects and music. See sound.h.
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <malloc.h>
#ifdef GEKKO
#include <gccore.h>
#include <asndlib.h>
#include <mp3player.h>
#endif
#include "sound.h"

int sound_volume = 100, music_volume = 75;

// ---- sound effects (same order as SFX_NAMES in tools/make_sfx.py) ----
#define SFX_COUNT 64
enum { S_DIG = 0, S_PLAYER_HIT = 3, S_ITEM = 5 /* + style 1..21 */, S_NPC_HIT = 26 /* + 1..3 */,
       S_NPC_KILLED = 29 /* + 1..5 */, S_PLAYER_KILLED = 35, S_GRASS, S_GRAB, S_DOOR_OPEN, S_DOOR_CLOSED,
       S_MENU_OPEN, S_MENU_CLOSE, S_MENU_TICK, S_SHATTER, S_ZOMBIE /* 3 */, S_ROAR = 47 /* 2 */,
       S_DOUBLE_JUMP = 49, S_RUN, S_COINS, S_SPLASH /* 2 */, S_FEMALE_HIT = 54 /* 3 */, S_TINK = 57 /* 3 */,
       S_UNLOCK = 60, S_DROWN, S_CHAT, S_MAX_MANA };

typedef struct { int rate, samples; const short *pcm; } Sfx;
static Sfx sfx[SFX_COUNT];
static int sfx_voice[SFX_COUNT];       // voice it last played on (0 = none)
static int voice_sfx[16];              // what each voice is playing (-1 = nothing of ours)
static unsigned char *sfx_data;
static int ready, sfx_failed;
static char base_dir[128];
static float scr_x, scr_y, scr_w = 800, scr_h = 600;

static unsigned rng = 12345;
static int rnd(int lo, int hi) {           // lo .. hi-1, like Random.Next
	rng = rng * 1103515245u + 12345u;
	return lo + (int)((rng >> 8) % (unsigned)(hi - lo));
}

static unsigned rd32(const unsigned char *p) { return (unsigned)p[0] << 24 | p[1] << 16 | p[2] << 8 | p[3]; }

static int load_pak(const char *path) {
	FILE *f = fopen(path, "rb");
	if (!f) return 0;
	fseek(f, 0, SEEK_END);
	long size = ftell(f);
	fseek(f, 0, SEEK_SET);
	unsigned char *d = (unsigned char *)memalign(32, (size_t)size);
	if (!d || fread(d, 1, (size_t)size, f) != (size_t)size || memcmp(d, "TVSF", 4)) {
		fclose(f);
		free(d);
		return 0;
	}
	fclose(f);
	unsigned n = rd32(d + 4);
	for (unsigned i = 0; i < n && i < SFX_COUNT; i++) {
		const unsigned char *e = d + 8 + i * 12;
		unsigned off = rd32(e + 8);
		sfx[i].rate = (int)rd32(e);
		sfx[i].samples = (int)rd32(e + 4);
		sfx[i].pcm = (off && off < (unsigned)size) ? (const short *)(d + off) : NULL;
		if (!sfx[i].pcm) sfx[i].samples = 0;
	}
#ifdef GEKKO
	DCFlushRange(d, (u32)size);
#endif
	sfx_data = d;
	return 1;
}

// ---- music: one MP3 at a time, streamed from the card and looped by the reader ----
static FILE *music_file;
static int music_cur;          // track playing (0 = none)
static float music_fade;       // 0..1

#ifdef GEKKO
static s32 music_reader(void *cb, void *buf, s32 len) {
	FILE *f = (FILE *)cb;
	s32 got = (s32)fread(buf, 1, (size_t)len, f);
	if (got < len) {                           // end of the song: start again from the top
		fseek(f, 0, SEEK_SET);
		got += (s32)fread((char *)buf + got, 1, (size_t)(len - got), f);
	}
	return got;
}
#endif

static void music_stop(void) {
#ifdef GEKKO
	if (MP3Player_IsPlaying()) MP3Player_Stop();
#endif
	if (music_file) fclose(music_file);
	music_file = NULL;
	music_cur = 0;
}

// Before the console turns off: stop the music player (it reads the SD card on its own thread).
void sound_shutdown(void) {
	music_stop();
#ifdef GEKKO
	ASND_End();
#endif
}

static void music_start(int track) {
	music_stop();
	if (track <= 0 || !base_dir[0]) return;
	char path[192];
	// The files are the game's Wave Bank in order, and its Sound Bank doesn't number them the
	// same way: Music_4 comes first, then 3, 2 and 1 (then 5 to 8).
	static const int file_of[9] = { 0, 4, 3, 2, 1, 5, 6, 7, 8 };
	if (track > 8) return;
	snprintf(path, sizeof path, "%s/music/music_%d.mp3", base_dir, file_of[track]);
	music_file = fopen(path, "rb");
	if (!music_file) return;
	music_cur = track;
#ifdef GEKKO
	MP3Player_Volume(0);
	MP3Player_PlayFile(music_file, music_reader, NULL);
#endif
}

static int exists(const char *dir, const char *name) {
	char path[192];
	snprintf(path, sizeof path, "%s/%s", dir, name);
	FILE *f = fopen(path, "rb");
	if (f) fclose(f);
	return f != NULL;
}

int sound_load_effects(void);
void sound_init(const char *const *dirs, int ndirs) {
	for (int i = 0; i < 16; i++) voice_sfx[i] = -1;
	for (int i = 0; i < ndirs && !base_dir[0]; i++)
		if (exists(dirs[i], "sounds.pak") || exists(dirs[i], "music/music_1.mp3"))
			snprintf(base_dir, sizeof base_dir, "%s", dirs[i]);
#ifdef GEKKO
	ASND_Init();
	MP3Player_Init();                          // the MP3 player uses voice 0
	ASND_Pause(0);
#endif
	ready = 1;
	sound_load_effects();
}

// The effects take about 2 MB. They're loaded once, at the start, and stay: loading them again for
// each world failed after opening large worlds a few times, when the free memory was in small pieces.
const char *sound_status(void) {
	if (!base_dir[0]) return "no sounds.pak / music found";
	if (sfx_data) return "on";
	return sfx_failed ? "music only (not enough memory for effects)" : "on";
}

int sound_load_effects(void) {
	if (sfx_data) return 1;
	if (!base_dir[0]) return 0;
	char path[192];
	snprintf(path, sizeof path, "%s/sounds.pak", base_dir);
	if (!load_pak(path)) { sfx_failed = 1; return 0; }
	sfx_failed = 0;
	// Item_20 (the fire spells) may be missing: borrow the other magic sound
	if (!sfx[S_ITEM + 20].samples) sfx[S_ITEM + 20] = sfx[S_ITEM + 8];
	return 1;
}

// Leaving a world: stop what's still playing
void sound_free_effects(void) {
	if (!sfx_data) return;
#ifdef GEKKO
	for (int i = 1; i < 16; i++) ASND_StopVoice(i);
#endif
	for (int i = 0; i < 16; i++) voice_sfx[i] = -1;
	memset(sfx_voice, 0, sizeof sfx_voice);
}

void sound_set_screen(float x, float y, float w, float h) { scr_x = x; scr_y = y; scr_w = w; scr_h = h; }

// Play sample s. stop_old: stop it if it is still playing (SoundEffectInstance.Stop);
// only_if_quiet: don't play it if it still is (roars, splashes).
static void play(int s, float vol, float pan, float pitch, int stop_old, int only_if_quiet) {
	if (s < 0 || s >= SFX_COUNT || !sfx[s].samples) return;
#ifdef GEKKO
	int v = sfx_voice[s];
	int playing = v > 0 && voice_sfx[v] == s && ASND_StatusVoice(v) != SND_UNUSED;
	if (playing && only_if_quiet) return;
	if (playing && stop_old) { ASND_StopVoice(v); voice_sfx[v] = -1; }
	// a free voice (1-15); if none, cut the one after the last we used
	static int next = 1;
	int voice = -1;
	for (int i = 1; i < 16; i++)
		if (ASND_StatusVoice(i) == SND_UNUSED) { voice = i; break; }
	if (voice < 0) {
		voice = next;
		next = next % 15 + 1;
		ASND_StopVoice(voice);
	}
	float l = vol * (pan > 0 ? 1 - pan : 1), r = vol * (pan < 0 ? 1 + pan : 1);
	int vl = (int)(l * 255 * sound_volume / 100), vr = (int)(r * 255 * sound_volume / 100);
	int rate = (int)(sfx[s].rate * powf(2.0f, pitch));
	if (rate < 1000) rate = 1000;
	if (rate > 144000) rate = 144000;
	ASND_SetVoice(voice, VOICE_MONO_16BIT, rate, 0, (void *)sfx[s].pcm, sfx[s].samples * 2,
	              vl > 255 ? 255 : vl, vr > 255 ? 255 : vr, NULL);
	voice_sfx[voice] = s;
	sfx_voice[s] = voice;
#else
	(void)vol; (void)pan; (void)pitch; (void)stop_old; (void)only_if_quiet;
#endif
}

int sound_count[32];             // how often each type was asked for (for the PC tests)

void sound_play(int type, int x, int y, int style) {
	if (type >= 0 && type < 32) sound_count[type]++;
	if (!ready || !sfx_data || sound_volume <= 0) return;
	float vol = 1, pan = 0;
	if (x != -1 && y != -1) {
		// heard only within two screens of the view (Main.PlaySound)
		if (x < scr_x - scr_w * 2 || y < scr_y - scr_h * 2 || x > scr_x + scr_w * 3 || y > scr_y + scr_h * 3) return;
		float cx = scr_x + scr_w * 0.5f, cy = scr_y + scr_h * 0.5f;
		pan = (x - cx) / (scr_w * 0.5f);
		float dx = x - cx, dy = y - cy;
		vol = 1 - sqrtf(dx * dx + dy * dy) / (scr_w * 1.5f);
	}
	if (pan < -1) pan = -1;
	if (pan > 1) pan = 1;
	if (vol > 1) vol = 1;
	if (vol <= 0) return;
	switch (type) {
	case SND_DIG: play(S_DIG + rnd(0, 3), vol, pan, rnd(-10, 11) * 0.01f, 1, 0); break;
	case SND_PLAYER_HIT: play(S_PLAYER_HIT + rnd(0, 3), vol, pan, 0, 1, 0); break;
	case SND_ITEM: {
		if (style == 1) {                      // swings have three versions
			int k = rnd(0, 3);
			if (k == 1) style = 18;
			if (k == 2) style = 19;
		}
		if (style < 1 || style > 21) break;
		play(S_ITEM + style, vol, pan, rnd(-6, 7) * 0.01f, style != 9 && style != 10, 0);
		break;
	}
	case SND_NPC_HIT: if (style >= 1 && style <= 3) play(S_NPC_HIT + style, vol, pan, rnd(-10, 11) * 0.01f, 1, 0); break;
	case SND_NPC_KILLED: if (style >= 1 && style <= 5) play(S_NPC_KILLED + style, vol, pan, rnd(-10, 11) * 0.01f, 0, 0); break;
	case SND_PLAYER_KILLED: play(S_PLAYER_KILLED, vol, pan, 0, 1, 0); break;
	case SND_GRASS: play(S_GRASS, vol, pan, rnd(-30, 31) * 0.01f, 1, 0); break;
	case SND_GRAB: play(S_GRAB, vol, pan, rnd(-10, 11) * 0.01f, 1, 0); break;
	case SND_DOOR_OPEN: play(S_DOOR_OPEN, vol, pan, rnd(-20, 21) * 0.01f, 1, 0); break;
	case SND_DOOR_CLOSED: play(S_DOOR_CLOSED, vol, pan, rnd(-20, 21) * 0.01f, 1, 0); break;
	case SND_MENU_OPEN: play(S_MENU_OPEN, vol, pan, 0, 1, 0); break;
	case SND_MENU_CLOSE: play(S_MENU_CLOSE, vol, pan, 0, 1, 0); break;
	case SND_MENU_TICK: play(S_MENU_TICK, vol, pan, 0, 1, 0); break;
	case SND_SHATTER: play(S_SHATTER, vol, pan, 0, 1, 0); break;
	case SND_ZOMBIE: play(S_ZOMBIE + rnd(0, 3), vol * 0.4f, pan, 0, 1, 0); break;
	case SND_ROAR: if (style >= 0 && style <= 1) play(S_ROAR + style, vol, pan, 0, 0, 1); break;
	case SND_DOUBLE_JUMP: play(S_DOUBLE_JUMP, vol, pan, rnd(-10, 11) * 0.01f, 1, 0); break;
	case SND_RUN: play(S_RUN, vol, pan, rnd(-10, 11) * 0.01f, 1, 0); break;
	case SND_COINS: play(S_COINS, vol, pan, 0, 1, 0); break;
	case SND_SPLASH: if (style >= 0 && style <= 1) play(S_SPLASH + style, vol, pan, rnd(-10, 11) * 0.01f, 0, 1); break;
	case SND_FEMALE_HIT: play(S_FEMALE_HIT + rnd(0, 3), vol, pan, 0, 1, 0); break;
	case SND_TINK: play(S_TINK + rnd(0, 3), vol, pan, 0, 1, 0); break;
	case SND_UNLOCK: play(S_UNLOCK, vol, pan, 0, 1, 0); break;
	case SND_DROWN: play(S_DROWN, vol, pan, 0, 1, 0); break;
	case SND_CHAT: play(S_CHAT, vol, pan, 0, 1, 0); break;
	case SND_MAX_MANA: play(S_MAX_MANA, vol, pan, 0, 1, 0); break;
	}
}

// Main.UpdateMusic: the old track fades out (0.005 a frame), then the new one fades in.
void sound_music(int want) {
	if (!ready) return;
	if (music_volume <= 0) want = 0;
	if (want != music_cur) {
		if (music_cur && music_fade > 0) music_fade -= 0.005f;
		if (!music_cur || music_fade <= 0) {
			music_fade = 0;
			music_start(want);
		}
	} else if (music_cur && music_fade < 1) {
		music_fade += 0.005f;
		if (music_fade > 1) music_fade = 1;
	}
#ifdef GEKKO
	if (music_cur) MP3Player_Volume((u32)(music_fade * music_volume * 255 / 100));
#endif
}
