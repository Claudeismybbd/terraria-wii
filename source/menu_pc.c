// TerraView - the PC game's title screens: Main.Draw's sky (as drawn behind the menus),
// Cloud, Star, Main.UpdateMenu's clock, Main.DrawMenu's logo / items / color sliders /
// copyright line, and Main.CursorColor, from Terraria 1.0.6.1. Plus an on-screen keyboard
// for typing names (the PC game uses the computer's keyboard).
#include <math.h>
#include <string.h>
#include <stdio.h>
#include <ogc/lwp_watchdog.h>
#include "menu_pc.h"
#include "render_gx.h"
#include "netrand.h"
#include "sound.h"

#define SW 800                          // the page (Main.screenWidth / screenHeight)
#define SH 600

static u32 col(int r, int g, int b, int a) {
	return ((u32)(r & 255) << 24) | ((u32)(g & 255) << 16) | ((u32)(b & 255) << 8) | (u32)(a & 255);
}
static int cl(int v) { return v < 0 ? 0 : v > 255 ? 255 : v; }

// ---------------------------------------------------------------- the sky ----
static NetRand mrand, crand;            // Main.rand, Cloud.rand
static double sky_time = 13500.0;       // Main.time
static int day_time = 1, moon_phase;
static short sun_mod_y, moon_mod_y;
static int grab_sky;
static float wind_speed, wind_speed_speed;
static int num_clouds, cloud_limit = 100;

typedef struct {
	float x, y, rotation, rSpeed, scale, sSpeed;
	int width, height, type, active;
} Cloud;
static Cloud cloud[100];

typedef struct {
	float x, y, rotation, scale, twinkle, twinkleSpeed, rotationSpeed;
	int type;
} Star;
static Star star[130];
static int num_stars;

static int tex_w(int id) { int w, h; return gx_menu_tex_size(id, &w, &h) ? w : 1; }
static int tex_h(int id) { int w, h; return gx_menu_tex_size(id, &w, &h) ? h : 1; }

static void add_cloud(void) {                       // Cloud.addCloud
	int n = -1;
	for (int i = 0; i < 100; i++) if (!cloud[i].active) { n = i; break; }
	if (n < 0) return;
	Cloud *c = &cloud[n];
	c->rSpeed = 0; c->sSpeed = 0;
	c->type = netrand_next_max(&crand, 4);
	c->scale = netrand_next_range(&crand, 8, 13) * 0.1f;
	c->rotation = netrand_next_range(&crand, -10, 11) * 0.01f;
	int tw = tex_w(MP_CLOUD0 + c->type), th = tex_h(MP_CLOUD0 + c->type);
	c->width = (int)(tw * c->scale);
	c->height = (int)(th * c->scale);
	if (wind_speed > 0) c->x = (float)(-c->width - tw - netrand_next_max(&crand, SW * 2));
	else c->x = (float)(SW + tw + netrand_next_max(&crand, SW * 2));
	c->y = (float)netrand_next_range(&crand, (int)(-SH * 0.25f), (int)(SH * 1.25));
	c->y -= (float)netrand_next_max(&crand, (int)(SH * 0.25f));
	c->y -= (float)netrand_next_max(&crand, (int)(SH * 0.25f));
	c->scale *= 2.2f - (float)((c->y + SH * 0.25f) / (SH * 1.5) + 0.7f);
	if (c->scale > 1.4) c->scale = 1.4f;
	if (c->scale < 0.6) c->scale = 0.6f;
	c->active = 1;
	int x0 = (int)c->x, y0 = (int)c->y;
	for (int i = 0; i < 100; i++) {                 // don't pile on top of another cloud
		if (i == n || !cloud[i].active) continue;
		int x1 = (int)cloud[i].x, y1 = (int)cloud[i].y;
		if (x1 < x0 + c->width && x0 < x1 + cloud[i].width && y1 < y0 + c->height && y0 < y1 + cloud[i].height)
			c->active = 0;
	}
}

static void reset_clouds(void) {                    // Cloud.resetClouds
	num_clouds = netrand_next_range(&crand, 10, cloud_limit);
	wind_speed = 0;
	while (wind_speed == 0) wind_speed = netrand_next_range(&crand, -100, 101) * 0.01f;
	for (int i = 0; i < 100; i++) cloud[i].active = 0;
	for (int i = 0; i < num_clouds; i++) add_cloud();
	for (int i = 0; i < num_clouds; i++) cloud[i].x += wind_speed < 0 ? -(float)(SW * 2) : (float)(SW * 2);
}

static void cloud_update(Cloud *c) {                // Cloud.Update (in the menu)
	int tw = tex_w(MP_CLOUD0 + c->type);
	c->x += wind_speed * c->scale * 3.0f;
	if (wind_speed > 0) { if (c->x - tw > SW) c->active = 0; }
	else if (c->x + c->width + tw < 0) c->active = 0;
	c->rSpeed += netrand_next_range(&crand, -10, 11) * 2e-05f;
	if (c->rSpeed > 0.0007) c->rSpeed = 0.0007f;
	if (c->rSpeed < -0.0007) c->rSpeed = -0.0007f;
	if (c->rotation > 0.05) c->rotation = 0.05f;
	if (c->rotation < -0.05) c->rotation = -0.05f;
	c->sSpeed += netrand_next_range(&crand, -10, 11) * 2e-05f;
	if (c->sSpeed > 0.0007) c->sSpeed = 0.0007f;
	if (c->sSpeed < -0.0007) c->sSpeed = -0.0007f;
	if (c->scale > 1.4) c->scale = 1.4f;
	if (c->scale < 0.6) c->scale = 0.6f;
	c->rotation += c->rSpeed;
	c->scale += c->sSpeed;
	c->width = (int)(tw * c->scale);
	c->height = (int)(tex_h(MP_CLOUD0 + c->type) * c->scale);
}

static void update_clouds(void) {                   // Cloud.UpdateClouds
	int n = 0;
	for (int i = 0; i < 100; i++) if (cloud[i].active) { cloud_update(&cloud[i]); n++; }
	for (int i = 0; i < 100; i++) {                 // keep them sorted by size (small ones behind)
		if (!cloud[i].active) continue;
		if (i > 1 && (!cloud[i - 1].active || cloud[i - 1].scale > cloud[i].scale + 0.02)) {
			Cloud t = cloud[i - 1]; cloud[i - 1] = cloud[i]; cloud[i] = t;
		}
		if (i < 99 && (!cloud[i].active || cloud[i + 1].scale < cloud[i].scale - 0.02)) {
			Cloud t = cloud[i + 1]; cloud[i + 1] = cloud[i]; cloud[i] = t;
		}
	}
	if (n < num_clouds) add_cloud();
}

static void spawn_stars(void) {                     // Star.SpawnStars
	num_stars = netrand_next_range(&mrand, 65, 130);
	for (int i = 0; i < num_stars; i++) {
		Star *s = &star[i];
		s->x = (float)netrand_next_range(&mrand, -12, SW + 1);
		s->y = (float)netrand_next_range(&mrand, -12, (int)(SH * 1.35));
		s->rotation = netrand_next_max(&mrand, 628) * 0.01f;
		s->scale = netrand_next_range(&mrand, 50, 120) * 0.01f;
		s->type = netrand_next_range(&mrand, 0, 5);
		s->twinkle = netrand_next_max(&mrand, 101) * 0.01f;
		s->twinkleSpeed = netrand_next_range(&mrand, 40, 100) * 0.0001f;
		if (netrand_next_max(&mrand, 2) == 0) s->twinkleSpeed *= -1;
		s->rotationSpeed = netrand_next_range(&mrand, 10, 40) * 0.0001f;
		if (netrand_next_max(&mrand, 2) == 0) s->rotationSpeed *= -1;
	}
}

static void update_stars(void) {                    // Star.UpdateStars
	for (int i = 0; i < num_stars; i++) {
		Star *s = &star[i];
		s->twinkle += s->twinkleSpeed;
		if (s->twinkle > 1) { s->twinkle = 1; s->twinkleSpeed *= -1; }
		else if (s->twinkle < 0.5) { s->twinkle = 0.5f; s->twinkleSpeed *= -1; }
		s->rotation += s->rotationSpeed;
		if (s->rotation > 6.28) s->rotation -= 6.28f;
		if (s->rotation < 0) s->rotation += 6.28f;
	}
}

void menu_sky_init(void) {
	static int done;
	if (done) return;
	done = 1;
	u32 seed = (u32)gettime();
	netrand_seed(&mrand, (int)(seed & 0x7FFFFFFF));
	netrand_seed(&crand, (int)((seed >> 7) & 0x7FFFFFFF));
	spawn_stars();
	reset_clouds();
}

// Main.CursorColor
MenuColor menu_mouse_color = { 255, 50, 95 };
static float cursor_alpha, cursor_scale;
static int cursor_dir = 1;
static u32 cursor_color;
static void cursor_color_update(void) {
	cursor_alpha += cursor_dir * 0.015f;
	if (cursor_alpha >= 1) { cursor_alpha = 1; cursor_dir = -1; }
	if (cursor_alpha <= 0.6) { cursor_alpha = 0.6f; cursor_dir = 1; }
	float a = cursor_alpha * 0.3f + 0.7f;
	cursor_color = col((u8)(menu_mouse_color.r * cursor_alpha), (u8)(menu_mouse_color.g * cursor_alpha),
	                   (u8)(menu_mouse_color.b * cursor_alpha), (u8)(255 * a));
	cursor_scale = cursor_alpha * 0.3f + 0.7f + 0.1f;
}
unsigned menu_cursor_rgba(void) {
	return col(menu_mouse_color.r, menu_mouse_color.g, menu_mouse_color.b, 255);
}

void menu_sky_update(void) {
	// Main.UpdateMenu: a whole day goes by in about 15 seconds
	if (!grab_sky) {
		sky_time += 86.4;
		if (!day_time) {
			if (sky_time > 32400.0) { sky_time = 0; day_time = 1; if (++moon_phase >= 8) moon_phase = 0; }
		} else if (sky_time > 54000.0) { sky_time = 0; day_time = 0; }
	}
	// Main.Draw: the wind and how many clouds there are
	wind_speed_speed += netrand_next_range(&mrand, -10, 11) * 0.0001f;
	if (wind_speed_speed < -0.002) wind_speed_speed = -0.002f;
	if (wind_speed_speed > 0.002) wind_speed_speed = 0.002f;
	wind_speed += wind_speed_speed;
	if (wind_speed < -0.3) wind_speed = -0.3f;
	if (wind_speed > 0.3) wind_speed = 0.3f;
	num_clouds += netrand_next_range(&mrand, -1, 2);
	if (num_clouds < 0) num_clouds = 0;
	if (num_clouds > cloud_limit) num_clouds = cloud_limit;
	// Main.DrawMenu
	update_stars();
	update_clouds();
	cursor_color_update();
}

static u32 sky_rgb[3];                  // this frame's sky color (Main.Draw's color, for the logo too)
static u8 tile_r;

// Main.Draw: the sky, stars, sun or moon, and clouds (as behind the menus)
static void draw_sky(const MenuInput *in) {
	int bg_y = -200;                                // num5 while the sun and moon are placed
	int sw_ = tex_w(MP_SUN), mw = tex_w(MP_MOON);
	int sunX = (int)(sky_time / 54000.0 * (SW + sw_ * 2)) - sw_, sunY = 0;
	float sunScale = 1, sunRot = (float)(sky_time / 54000.0) * 2 - 7.3f;
	int moonX = (int)(sky_time / 32400.0 * (SW + mw * 2)) - mw, moonY = 0;
	float moonScale = 1, moonRot = (float)(sky_time / 32400.0) * 2 - 7.3f;
	int bg[3] = { 255, 255, 255 }, sun[3] = { 255, 255, 255 }, moon[3] = { 255, 255, 255 };
	if (day_time) {
		double k = sky_time < 27000 ? pow(1 - sky_time / 54000.0 * 2, 2) : pow((sky_time / 54000.0 - 0.5) * 2, 2);
		sunY = (int)(bg_y + k * 250.0 + 180.0);
		sunScale = (float)(1.2 - k * 0.4);
	} else {
		double k = sky_time < 16200 ? pow(1 - sky_time / 32400.0 * 2, 2) : pow((sky_time / 32400.0 - 0.5) * 2, 2);
		moonY = (int)(bg_y + k * 250.0 + 180.0);
		moonScale = (float)(1.2 - k * 0.4);
	}
	if (day_time) {
		if (sky_time < 13500) {
			float f = (float)(sky_time / 13500.0);
			sun[0] = (u8)(f * 200 + 55); sun[1] = (u8)(f * 180 + 75); sun[2] = (u8)(f * 250 + 5);
			bg[0] = bg[1] = bg[2] = (u8)(f * 200 + 55);
		}
		if (sky_time > 45900) {
			float f = (float)(1 - (sky_time / 54000.0 - 0.85) * (20.0 / 3.0));
			sun[0] = (u8)(f * 120 + 55); sun[1] = (u8)(f * 100 + 25); sun[2] = (u8)(f * 120 + 55);
			bg[0] = (u8)(f * 200 + 55); bg[1] = (u8)(f * 85 + 55); bg[2] = (u8)(f * 135 + 55);
		} else if (sky_time > 37800) {
			float f = (float)(1 - (sky_time / 54000.0 - 0.7) * (20.0 / 3.0));
			sun[0] = (u8)(f * 80 + 175); sun[1] = (u8)(f * 130 + 125); sun[2] = (u8)(f * 100 + 155);
			bg[0] = (u8)(f * 0 + 255); bg[1] = (u8)(f * 115 + 140); bg[2] = (u8)(f * 75 + 180);
		}
	} else {
		if (sky_time < 16200) {
			float f = (float)(1 - sky_time / 16200.0);
			moon[0] = (u8)(f * 10 + 205); moon[1] = (u8)(f * 70 + 155); moon[2] = (u8)(f * 100 + 155);
		} else {
			float f = (float)((sky_time / 32400.0 - 0.5) * 2);
			moon[0] = (u8)(f * 50 + 205); moon[1] = (u8)(f * 100 + 155); moon[2] = (u8)(f * 100 + 155);
		}
		bg[0] = bg[1] = bg[2] = 55;                 // the menu's night sky
	}
	bg_y = 0;
	tile_r = (u8)((bg[0] + bg[2] + bg[1]) / 3);
	for (int i = 0; i < 3; i++) sky_rgb[i] = bg[i];

	// the sky strips (Background_0)
	int bw = tex_w(MP_SKY), bh = tex_h(MP_SKY);
	int x0 = -bw / 2, strips = SW / bw + 2;
	for (int i = 0; i < strips; i++) gx_menu_stretch(MP_SKY, x0 + bw * i, bg_y, bw, bh, col(bg[0], bg[1], bg[2], 255));
	// stars (when the sky is dark)
	if (255 - tile_r - 100 > 0) {
		for (int i = 0; i < num_stars; i++) {
			const Star *s = &star[i];
			int v = (int)((float)(255 - tile_r - 100) * s->twinkle);
			if (v < 0) v = 0;
			int t = MP_STAR0 + s->type, tw = tex_w(t), th = tex_h(t);
			gx_menu_sprite(t, 0, 0, 0, 0, s->x + tw * 0.5f, s->y + th * 0.5f + bg_y, col(v, v, v, 0),
			               s->rotation, tw * 0.5f, th * 0.5f, s->scale * s->twinkle, 0);
		}
	}
	if (day_time)
		gx_menu_sprite(MP_SUN, 0, 0, 0, 0, sunX, sunY + sun_mod_y, col(sun[0], sun[1], sun[2], 255), sunRot,
		               sw_ / 2, tex_h(MP_SUN) / 2, sunScale, 0);
	else
		gx_menu_sprite(MP_MOON, 0, mw * moon_phase, mw, mw, moonX, moonY + moon_mod_y,
		               col(moon[0], moon[1], moon[2], 255), moonRot, mw / 2, mw / 2, moonScale, 0);

	// dragging the sun or moon around changes the time of day
	float rx, ry, rw;
	if (day_time) { rx = sunX - sw_ * 0.5f * sunScale; ry = sunY - tex_h(MP_SUN) * 0.5f * sunScale + sun_mod_y; rw = sw_ * sunScale; }
	else { rx = moonX - mw * 0.5f * moonScale; ry = moonY - mw * 0.5f * moonScale + moon_mod_y; rw = mw * moonScale; }
	sun_mod_y = (short)(sun_mod_y * 0.999);
	moon_mod_y = (short)(moon_mod_y * 0.999);
	int over = in->pointer && in->mx >= (int)rx && in->mx < (int)rx + (int)rw && in->my >= (int)ry && in->my < (int)ry + (int)rw;
	if (in->pointer && in->left && (over || grab_sky)) {
		if (day_time) {
			sky_time = 54000.0 * ((in->mx + sw_) / (float)(SW + sw_ * 2));
			sun_mod_y = (short)(in->my - sunY);
			if (sky_time > 53990.0) sky_time = 53990.0;
		} else {
			sky_time = 32400.0 * ((in->mx + mw) / (float)(SW + mw * 2));
			moon_mod_y = (short)(in->my - moonY);
			if (sky_time > 32390.0) sky_time = 32390.0;
		}
		if (sky_time < 10.0) sky_time = 10.0;
		grab_sky = 1;
	} else grab_sky = 0;

	// clouds
	for (int i = 0; i < 100; i++) {
		const Cloud *c = &cloud[i];
		if (!c->active) continue;
		int k = (int)(40.0f * (2.0f - c->scale));
		int t = MP_CLOUD0 + c->type, tw = tex_w(t), th = tex_h(t);
		gx_menu_sprite(t, 0, 0, 0, 0, c->x + tw * 0.5f, c->y + th * 0.5f + bg_y,
		               col(cl(bg[0] - k), cl(bg[1] - k), cl(bg[2] - k), 255 - k), c->rotation, tw * 0.5f, th * 0.5f, c->scale, 0);
	}
}

// ---------------------------------------------------------------- the logo ----
static float logo_rot, logo_rot_dir = 1, logo_rot_speed = 1, logo_scale = 1, logo_scale_dir = 1, logo_scale_speed = 1;
static u8 logo_level;                   // num (the logo's and the menus' gray level)

static void draw_logo(void) {
	logo_level = (u8)((255 + tile_r * 2) / 3);
	logo_rot += logo_rot_speed * 3e-05f;
	if (logo_rot > 0.1) logo_rot_dir = -1;
	else if (logo_rot < -0.1) logo_rot_dir = 1;
	if (logo_rot_speed < 20 && logo_rot_dir == 1) logo_rot_speed += 1;
	else if (logo_rot_speed > -20 && logo_rot_dir == -1) logo_rot_speed -= 1;
	logo_scale += logo_scale_speed * 1e-05f;
	if (logo_scale > 1.1) logo_scale_dir = -1;
	else if (logo_scale < 0.9) logo_scale_dir = 1;
	if (logo_scale_speed < 50 && logo_scale_dir == 1) logo_scale_speed += 1;
	else if (logo_scale_speed > -50 && logo_scale_dir == -1) logo_scale_speed -= 1;
	int w = tex_w(MP_LOGO), h = tex_h(MP_LOGO);
	gx_menu_sprite(MP_LOGO, 0, 0, 0, 0, SW / 2, 100, col(logo_level, logo_level, logo_level, 255), logo_rot,
	               w / 2, h / 2, logo_scale, 0);
}

// ---------------------------------------------------------------- items ----
void menu_page_clear(MenuPage *pg) {
	memset(pg, 0, sizeof *pg);
	pg->top = 250;
	pg->step = 80;
	pg->lr_item = -1;
	pg->back_item = -1;
	for (int i = 0; i < MP_MAX; i++) pg->sc[i] = 1;
}

void menu_state_reset(MenuState *st) {
	for (int i = 0; i < MP_MAX; i++) st->scale[i] = 0.8f;
	st->focus = st->selected = st->selected2 = -1;
	st->pad = -1;
	st->pad_slider = -1;
	st->kpad = 0;
}

// Text drawn 5 times: 4 black outlines then the color (the menus' look)
static void outlined(int font, const char *s, float x, float y, u32 c, u32 shadow, float ox, float oy, float sc) {
	static const int dx[4] = { -2, 2, 0, 0 }, dy[4] = { 0, 0, -2, 2 };
	for (int k = 0; k < 4; k++) gx_menu_text(font, s, x + dx[k], y + dy[k], shadow, 0, ox, oy, sc);
	gx_menu_text(font, s, x, y, c, 0, ox, oy, sc);
}

// the sliders' gray (num, half way to white)
static u32 slider_color(int a) {
	int v = (255 + logo_level) / 2;
	v = cl(v - (255 - a));
	return col(v, v, v, a);
}

// One "-" or "+" button of a slider row; returns 1 while it's being held down (with repeat)
static int slider_button(MenuState *st, const MenuInput *in, int which, int row, int baseY, int *hover_any,
                         int pad_lit) {
	int y = baseY + row * 30 - 12;
	int x = 360 + SW / 2 - 400;
	if (which == 0) { x -= 70; y += 2; } else x -= 40;
	int a = 142, fire = 0;
	if (in->pointer && st->pad < 0 && st->pad_slider < 0 && in->mx > x && in->mx < x + 24 &&
	    in->my > y + 13 && in->my < y + 13 + 24) {
		int id = (which + 1) * (row + 10);
		if (st->focusColor != id) sound_play(SND_MENU_TICK, -1, -1, 1);
		st->focusColor = id;
		*hover_any = 1;
		a = 255;
		if (in->left) {
			if (st->colorDelay <= 1) {
				st->colorDelay = st->colorDelay == 0 ? 40 : 3;
				fire = 1;
			} else st->colorDelay--;
		} else st->colorDelay = 0;
	}
	if (pad_lit) a = 255;
	const char *s = which ? "+" : "-";
	static const int dx[4] = { -2, 2, 0, 0 }, dy[4] = { 0, 0, -2, 2 };
	for (int k = 0; k < 4; k++) gx_menu_text(0, s, x + dx[k], y + dy[k], col(0, 0, 0, a), 0, 0, 0, 0.9f);
	gx_menu_text(0, s, x, y, slider_color(a), 0, 0, 0, 0.9f);
	return fire;
}

static void slider_text(const char *s, int x, int y) {
	static const int dx[4] = { -2, 2, 0, 0 }, dy[4] = { 0, 0, -2, 2 };
	for (int k = 0; k < 4; k++) gx_menu_text(0, s, x + dx[k], y + dy[k], col(0, 0, 0, 255), 0, 0, 0, 0.5f);
	gx_menu_text(0, s, x, y, slider_color(255), 0, 0, 0, 0.5f);
}

// D-pad on a slider row: Left / Right change it, repeating while held
static int pad_repeat(const MenuInput *in) {
	static int held;
	if (!in->lheld && !in->rheld) { held = 0; return 0; }
	int dir = in->rheld ? 1 : -1;
	if (in->l || in->r) { held = 1; return dir; }
	held++;
	if (held > 40 && (held - 40) % 3 == 0) return dir;
	return 0;
}

static void draw_sliders(MenuPage *pg, MenuState *st, const MenuInput *in) {
	int hover = 0, rows = pg->slider == 1 ? 3 : 2, baseY = pg->slider == 1 ? pg->sliderY : 400;
	char t[24];
	for (int r = 0; r < rows; r++) {
		int y = baseY + r * 30, x = 370 + SW / 2 - 400;
		if (pg->slider == 1) {
			static const char *names[3] = { "Red:", "Green:", "Blue:" };
			int v = r == 0 ? st->sel.r : r == 1 ? st->sel.g : st->sel.b;
			slider_text(names[r], x, y);
			snprintf(t, sizeof t, "%d", v);
			slider_text(t, x + 90, y);
		} else {
			slider_text(r == 0 ? "Sound:" : "Music:", x, y);
			snprintf(t, sizeof t, "%d%%", *st->vol[r]);
			slider_text(t, x + 90, y);
		}
	}
	int pd = st->pad_slider >= 0 ? pad_repeat(in) : 0;
	for (int which = 0; which < 2; which++)
		for (int r = 0; r < rows; r++) {
			int lit = st->pad_slider == r;
			int fire = slider_button(st, in, which, r, baseY, &hover, lit);
			int d = fire ? (which ? 1 : -1) : (lit && which == 1 ? pd : 0);
			if (!d) continue;
			if (pg->slider == 1) {
				int *ch = r == 0 ? &st->sel.r : r == 1 ? &st->sel.g : &st->sel.b;
				if (d < 0 && st->sel.r + st->sel.g + st->sel.b < 255) d = 0;   // not too dark to see
				if (*ch + d >= 0 && *ch + d <= 255) *ch += d;
			} else {
				int *v = st->vol[r];
				*v += d;
				if (*v > 100) *v = 100;
				if (*v < 0) *v = 0;
			}
		}
	if (!hover) { st->focusColor = 0; if (st->pad_slider < 0) st->colorDelay = 0; }
}

static void pad_nav(MenuPage *pg, MenuState *st, const MenuInput *in) {
	// the things the D-pad can be on, top to bottom: items, and slider rows
	int ent[MP_MAX + 4], ys[MP_MAX + 4], n = 0;
	for (int i = 0; i < pg->count; i++) {
		if (!pg->text[i] || pg->label[i] || pg->off[i] || !pg->text[i][0]) continue;
		ent[n] = i; ys[n] = pg->top + pg->step * i + pg->dy[i]; n++;
	}
	if (pg->slider) {
		int rows = pg->slider == 1 ? 3 : 2, baseY = pg->slider == 1 ? pg->sliderY : 400;
		for (int r = 0; r < rows; r++) { ent[n] = 100 + r; ys[n] = baseY + r * 30 - 25; n++; }
	}
	for (int i = 1; i < n; i++)                     // sort by height
		for (int j = i; j > 0 && ys[j] < ys[j - 1]; j--) {
			int t = ys[j]; ys[j] = ys[j - 1]; ys[j - 1] = t;
			t = ent[j]; ent[j] = ent[j - 1]; ent[j - 1] = t;
		}
	if (!n) { st->pad = st->pad_slider = -1; return; }
	int cur = -1;
	for (int i = 0; i < n; i++)
		if ((st->pad >= 0 && ent[i] == st->pad) || (st->pad_slider >= 0 && ent[i] == 100 + st->pad_slider)) cur = i;
	if (in->up || in->down) {
		if (cur < 0) cur = in->down ? 0 : n - 1;
		else cur = (cur + (in->down ? 1 : n - 1)) % n;
		sound_play(SND_MENU_TICK, -1, -1, 1);
	} else if (cur < 0 && (st->pad >= 0 || st->pad_slider >= 0)) cur = 0;   // the item went away
	else if (cur < 0 && in->autofocus) {
		cur = 0;
		for (int i = 0; i < n; i++) if (pg->first && ent[i] == pg->first) cur = i;
	}
	if (cur < 0) return;
	st->pad = ent[cur] < 100 ? ent[cur] : -1;
	st->pad_slider = ent[cur] >= 100 ? ent[cur] - 100 : -1;
}

static void draw_items(MenuPage *pg, MenuState *st, const MenuInput *in) {
	int prev_focus = st->focus;
	st->selected = st->selected2 = -1;
	st->focus = -1;
	int x0 = SW / 2;
	for (int i = 0; i < pg->count; i++) {
		const char *s = pg->text[i];
		if (!s) continue;
		float mw, mh;
		gx_menu_measure(0, s, &mw, &mh);
		mw *= 0.5f; mh *= 0.5f;
		float sc = st->scale[i] * pg->sc[i];
		for (int k = 0; k < 5; k++) {
			int r = 0, g = 0, b = 0;
			if (k == 4) {
				r = g = b = logo_level;
				if (pg->diff[i] == 2) { r = 200; g = 125; b = 255; }          // Main.hcColor
				else if (pg->diff[i] == 1) { r = 125; g = 125; b = 255; }     // Main.mcColor
				r = (255 + r) / 2; g = (255 + g) / 2; b = (255 + b) / 2;
			}
			int a = (int)(255.0f * (st->scale[i] * 2.0f - 1.0f));
			if (pg->label[i]) a = 255;
			int dx = k == 0 ? -2 : k == 1 ? 2 : 0, dy = k == 2 ? -2 : k == 3 ? 2 : 0;
			u32 c = col(cl(r - (255 - a)), cl(g - (255 - a)), cl(b - (255 - a)), a);
			gx_menu_text(0, s, x0 + dx + pg->dx[i], pg->top + pg->step * i + dy + mh * pg->sc[i] + pg->dy[i],
			             c, 0, mw, mh, sc);
		}
		// pointing at it (Main.DrawMenu measures 10 pixels a letter each way)
		if (st->pad < 0 && st->pad_slider < 0 && in->pointer) {
			float half = (float)(strlen(s) * 10) * pg->sc[i];
			int y = pg->top + pg->step * i + pg->dy[i];
			if (in->mx > x0 - half + pg->dx[i] && in->mx < x0 + half + pg->dx[i] &&
			    in->my > y && in->my < y + 50.0f * pg->sc[i]) {
				st->focus = i;
				if (pg->label[i] || pg->off[i]) { st->focus = -1; continue; }
				if (prev_focus != st->focus) sound_play(SND_MENU_TICK, -1, -1, 1);
				if (in->a || in->start) st->selected = i;
				if (i == pg->lr_item && in->r) st->selected = i;
				if (i == pg->lr_item && in->l) st->selected2 = i;
			}
		}
	}
	if (st->pad >= 0 && st->pad < pg->count) {
		st->focus = st->pad;
		if (in->a || in->start) st->selected = st->pad;   // Start / + pick it too
		if (st->pad == pg->lr_item && in->r) st->selected = st->pad;
		if (st->pad == pg->lr_item && in->l) st->selected2 = st->pad;
	}
	if (in->b && pg->back_item >= 0 && !pg->keyboard) st->selected = pg->back_item;
	for (int i = 0; i < MP_MAX; i++) {
		if (i == st->focus) {
			if (st->scale[i] < 1) st->scale[i] += 0.02f;
			if (st->scale[i] > 1) st->scale[i] = 1;
		} else if ((double)st->scale[i] > 0.8) st->scale[i] -= 0.02f;
	}
}

// ---------------------------------------------------------------- keyboard ----
static const char *const krows[5] = { "ABCDEFGHIJKLM", "NOPQRSTUVWXYZ", "abcdefghijklm", "nopqrstuvwxyz", "0123456789 -'" };
#define KX0 114
#define KY0 378
#define KW 44
#define KH 29
#define KSTEP 32
static const struct { const char *name; int x, w; } kctl[3] = { { "Delete", 114, 180 }, { "Accept", 302, 180 }, { "Back", 490, 196 } };

static u32 pm(int r, int g, int b, int a) { return col(r * a / 255, g * a / 255, b * a / 255, a); }

// returns 0, 1 = Accept, 2 = Back
static int keyboard(MenuState *st, const MenuInput *in, char *name, int cap, int can_accept) {
	int len = (int)strlen(name), act = -1;          // act: 0..64 a key, 100+ a wide key
	if (in->up || in->down || in->l || in->r) {
		if (!st->kpad) { st->kpad = 1; }
		else {
			if (in->l) st->kx = (st->kx + 12) % 13;
			if (in->r) st->kx = (st->kx + 1) % 13;
			if (in->up) st->ky = (st->ky + 5) % 6;
			if (in->down) st->ky = (st->ky + 1) % 6;
		}
		sound_play(SND_MENU_TICK, -1, -1, 1);
	}
	if (in->moved) st->kpad = 0;
	int hover = -1;
	if (!st->kpad && in->pointer) {
		for (int r = 0; r < 5; r++)
			for (int c = 0; c < 13; c++) {
				int x = KX0 + c * KW, y = KY0 + r * KSTEP;
				if (in->mx >= x && in->mx < x + KW - 4 && in->my >= y && in->my < y + KH) hover = r * 13 + c;
			}
		for (int k = 0; k < 3; k++) {
			int y = KY0 + 5 * KSTEP;
			if (in->mx >= kctl[k].x && in->mx < kctl[k].x + kctl[k].w - 4 && in->my >= y && in->my < y + KH) hover = 100 + k;
		}
		if (hover != st->kfocus && hover >= 0) sound_play(SND_MENU_TICK, -1, -1, 1);
	} else if (st->kpad) {
		hover = st->ky < 5 ? st->ky * 13 + st->kx : 100 + (st->kx < 4 ? 0 : st->kx < 8 ? 1 : 2);
	}
	st->kfocus = hover;
	if (in->a && hover >= 0) act = hover;
	if (in->b) act = 100;                            // B deletes
	if (in->plus) act = 101;                         // + accepts

	// the panel
	gx_menu_fill(KX0 - 12, KY0 - 10, 13 * KW + 20, 6 * KSTEP + 14, pm(10, 14, 30, 150));
	for (int r = 0; r < 5; r++)
		for (int c = 0; c < 13; c++) {
			int x = KX0 + c * KW, y = KY0 + r * KSTEP, id = r * 13 + c;
			gx_menu_fill(x, y, KW - 4, KH, id == hover ? pm(200, 160, 40, 230) : pm(40, 60, 100, 200));
			char ch[2] = { krows[r][c], 0 };
			const char *t = ch[0] == ' ' ? "_" : ch;
			float w, h;
			gx_menu_measure(1, t, &w, &h);
			outlined(1, t, x + (KW - 4) / 2, y + KH / 2 + 1, col(255, 255, 255, 255), col(0, 0, 0, 255), w / 2, h / 2, 1.0f);
		}
	for (int k = 0; k < 3; k++) {
		int x = kctl[k].x, y = KY0 + 5 * KSTEP, on = hover == 100 + k;
		int dim = k == 1 && !can_accept;
		gx_menu_fill(x, y, kctl[k].w - 4, KH, on ? pm(200, 160, 40, 230) : pm(40, 60, 100, 200));
		float w, h;
		gx_menu_measure(1, kctl[k].name, &w, &h);
		int v = dim ? 140 : 255;
		outlined(1, kctl[k].name, x + (kctl[k].w - 4) / 2, y + KH / 2 + 1, col(v, v, v, 255), col(0, 0, 0, 255), w / 2, h / 2, 1.0f);
	}

	if (act < 0) return 0;
	sound_play(SND_MENU_TICK, -1, -1, 1);
	if (act == 100) { if (len) name[len - 1] = 0; return 0; }
	if (act == 101) return can_accept ? 1 : 0;
	if (act == 102) return 2;
	if (act < 65) {
		char ch = krows[act / 13][act % 13];
		if (len == 0 && ch == ' ') return 0;         // names don't start with a space
		if (len < cap - 1) { name[len] = ch; name[len + 1] = 0; }
	}
	return 0;
}

// ---------------------------------------------------------------- a frame ----
int menu_frame(MenuPage *pg, MenuState *st, const MenuInput *in, void *fb, char *name, int namecap, int can_accept) {
	int ret = 0;
	gx_menu_begin();
	draw_sky(in);
	draw_logo();
	if (in->moved) { st->pad = -1; st->pad_slider = -1; }
	if (!pg->keyboard) pad_nav(pg, st, in);
	if (pg->slider) draw_sliders(pg, st, in);
	if (pg->keyboard) {
		MenuInput none = *in;                        // the keyboard has the buttons
		none.a = none.b = none.up = none.down = none.l = none.r = none.plus = none.start = 0;
		draw_items(pg, st, &none);
		ret = keyboard(st, in, name, namecap, can_accept);
	} else draw_items(pg, st, in);
	if (pg->player) gx_menu_player(pg->player, pg->playerX, pg->playerY);

	// copyright and version (Mouse_Text)
	const char *cr = "Copyright \xC2\xA9 2011 Re-Logic", *ver = "v1.0.6.1";
	for (int k = 0; k < 5 && !pg->keyboard; k++) {
		u32 c;
		if (k == 4) { int v = (255 + logo_level) / 2; c = col(v, v, v, (u8)(255 * 0.3f)); }
		else c = col(0, 0, 0, (u8)(255 * 0.3f));
		int dx = k == 0 ? -2 : k == 1 ? 2 : 0, dy = k == 2 ? -2 : k == 3 ? 2 : 0;
		float w, h;
		gx_menu_measure(1, cr, &w, &h); w *= 0.5f; h *= 0.5f;
		gx_menu_text(1, cr, SW - w + dx - 24, SH - h + dy - 24, c, 0, w, h, 1);
		gx_menu_measure(1, ver, &w, &h); w *= 0.5f; h *= 0.5f;
		gx_menu_text(1, ver, w + dx + 24, SH - h + dy - 24, c, 0, w, h, 1);
	}
	// the pointer
	if (in->pointer && st->pad < 0 && st->pad_slider < 0) {
		u32 c = cursor_color;
		u32 sh = col((int)(((c >> 24) & 255) * 0.2f), (int)(((c >> 16) & 255) * 0.2f), (int)(((c >> 8) & 255) * 0.2f),
		             (int)((c & 255) * 0.5f));
		gx_menu_sprite(MP_CURSOR, 0, 0, 0, 0, in->mx + 1, in->my + 1, sh, 0, 0, 0, cursor_scale * 1.1f, 0);
		gx_menu_sprite(MP_CURSOR, 0, 0, 0, 0, in->mx, in->my, c, 0, 0, 0, cursor_scale, 0);
	}
	gx_menu_end(fb);
	return ret;
}
