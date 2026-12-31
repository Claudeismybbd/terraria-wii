// The Windows installer's window: one page to choose folders, and a digger as the progress bar.
//
// The pictures (logo, sky, trees, blocks, the Demolitionist...) are Re-Logic's, and none of them are in
// the installer: once a Terraria folder is chosen they're read from there. Until then it's plain.
//
// installer.nsi unpacks this program first and starts it, then unpacks the converter behind it and
// leaves a "ready" file when that's done:   gui.exe <work folder> <version>
#define COBJMACROS
#define _WIN32_WINNT 0x0601
#include <windows.h>
#include <windowsx.h>
#include <shellapi.h>
#include <shlobj.h>
#include <wincrypt.h>
#include <wincodec.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "fonts.h"

typedef unsigned int u32;
enum { W = 400, H = 250 };                 // the picture, in art pixels
#define GROUND 176                         // where the grass is
#define TUNNEL_Y 200                       // the tunnel: 3 blocks high
#define BLOCK 8
#define EXE_MD5 "725a67e5cd554c2138a761c4178c88e5"

static u32 art[W * H];
static float K = 2;                        // screen pixels per art pixel
static int WW, WH;
static HWND win, edits[3], browse[3], b_install, b_music, b_open, b_close, b_min, b_x;
static HDC back_dc;
static HBITMAP back_bmp;
static HFONT fonts[5];
static WNDPROC button_proc, edit_proc;
static WCHAR work[MAX_PATH], version[32] = L"", install_to[MAX_PATH];
static int music = 1, state[3];            // state of each folder: 0 empty, 1 good, 2 bad
static const WCHAR *why[3];                // what's wrong with it
enum { P_CHOOSE, P_WORK, P_DONE, P_FAIL };
static int page = P_CHOOSE;
static WCHAR step_text[160] = L"", error_text[1000];
static float progress, target;             // 0..1: shown, and really
static double now_s, page_t;
static HANDLE job, child;
static HWND hovered;

// ---------------------------------------------------------------- drawing ----
static u32 rgb(int r, int g, int b) { return (u32)(r << 16 | g << 8 | b); }
static u32 mix(u32 a, u32 b, float t) {
	if (t <= 0) return a;
	if (t >= 1) return b;
	int k = (int)(t * 256);
	int r = ((a >> 16 & 255) * (256 - k) + (b >> 16 & 255) * k) >> 8, g = ((a >> 8 & 255) * (256 - k) + (b >> 8 & 255) * k) >> 8;
	return rgb(r, g, ((a & 255) * (256 - k) + (b & 255) * k) >> 8);
}
static unsigned hash(int x, int y) {
	unsigned h = (unsigned)x * 374761393u + (unsigned)y * 668265263u;
	h = (h ^ h >> 13) * 1274126177u;
	return h ^ h >> 16;
}
static void px(int x, int y, u32 c) { if (x >= 0 && y >= 0 && x < W && y < H) art[y * W + x] = c; }
static void pxa(int x, int y, u32 c, float a) { if (x >= 0 && y >= 0 && x < W && y < H) art[y * W + x] = mix(art[y * W + x], c, a); }

// a panel with stepped pixel corners, a light top edge and a dark outline
static void panel(int x, int y, int w, int h, u32 fill, float a, u32 edge) {
	for (int j = 0; j < h; j++)
		for (int i = 0; i < w; i++) {
			int dx = i < w - 1 - i ? i : w - 1 - i, dy = j < h - 1 - j ? j : h - 1 - j;
			if (dx + dy < 2) continue;
			if (dx == 0 || dy == 0 || dx + dy == 2) pxa(x + i, y + j, edge, 1);
			else if (j == 1) pxa(x + i, y + j, mix(fill, 0xFFFFFF, .35f), a);
			else if (j == h - 2) pxa(x + i, y + j, mix(fill, 0, .3f), a);
			else pxa(x + i, y + j, mix(fill, 0, .12f * j / h), a);
		}
}

static void sprite(const char *const *rows, int n, int x, int y, int flip, const u32 *pal) {      // (the tick and the cross)
	for (int j = 0; j < n; j++) {
		int len = (int)strlen(rows[j]);
		for (int i = 0; i < len; i++) if (rows[j][i] != '.') px(x + (flip ? len - 1 - i : i), y + j, pal[rows[j][i] - 'a']);
	}
}

// ---- pictures from the chosen Terraria folder ----
typedef struct { u32 *p; int w, h; } Pic;                  // 0xAARRGGBB
enum { A_LOGO, A_SKY, A_SUN, A_MOON, A_STAR, A_CLOUD0, A_CLOUD1, A_CLOUD2, A_CLOUD3, A_DIRT, A_STONE, A_GRASS, A_PLANTS,
       A_TORCH, A_TRUNK, A_IRON, A_COPPER, A_GOLD, A_SILVER, A_CHEST, A_TREETOP, A_DIGGER, A_PICK, A_COIN, A_COUNT };
static const WCHAR *const pic_name[A_COUNT] = { L"Logo", L"Background_0", L"Sun", L"Moon", L"Star_0", L"Cloud_0", L"Cloud_1", L"Cloud_2", L"Cloud_3",
	L"Tiles_0", L"Tiles_1", L"Tiles_2", L"Tiles_3", L"Tiles_4", L"Tiles_5", L"Tiles_6", L"Tiles_7", L"Tiles_8", L"Tiles_9", L"Tiles_21", L"Tree_Tops_0",
	L"NPC_38", L"Item_1", L"Item_73" };
static Pic pic[A_COUNT], tool;             // tool: pickaxe.png next to the installer, used instead of the game's
static int have_art;
static double art_t;
static HANDLE art_job;

static Pic load_png(const WCHAR *path, int half) {        // half: the game draws every pixel 2 x 2, so keep one of each
	Pic out = { 0 };
	IWICImagingFactory *f = NULL;
	IWICBitmapDecoder *d = NULL;
	IWICBitmapFrameDecode *fr = NULL;
	IWICFormatConverter *c = NULL;
	UINT w = 0, h = 0;
	if (GetFileAttributesW(path) == INVALID_FILE_ATTRIBUTES) return out;
	if (SUCCEEDED(CoCreateInstance(&CLSID_WICImagingFactory, NULL, CLSCTX_INPROC_SERVER, &IID_IWICImagingFactory, (void **)&f)) &&
	    SUCCEEDED(IWICImagingFactory_CreateDecoderFromFilename(f, path, NULL, GENERIC_READ, WICDecodeMetadataCacheOnDemand, &d)) &&
	    SUCCEEDED(IWICBitmapDecoder_GetFrame(d, 0, &fr)) && SUCCEEDED(IWICImagingFactory_CreateFormatConverter(f, &c)) &&
	    SUCCEEDED(IWICFormatConverter_Initialize(c, (IWICBitmapSource *)fr, &GUID_WICPixelFormat32bppBGRA, WICBitmapDitherTypeNone, NULL, 0, WICBitmapPaletteTypeCustom)) &&
	    SUCCEEDED(IWICFormatConverter_GetSize(c, &w, &h)) && w && h && w <= 2048 && h <= 2048) {
		u32 *q = malloc(w * h * 4);
		if (q && SUCCEEDED(IWICFormatConverter_CopyPixels(c, NULL, w * 4, w * h * 4, (BYTE *)q))) {
			if (half) { for (UINT y = 0; y < h / 2; y++) for (UINT x = 0; x < w / 2; x++) q[y * (w / 2) + x] = q[y * 2 * w + x * 2]; w /= 2; h /= 2; }
			out = (Pic){ q, (int)w, (int)h };
		} else free(q);
	}
	if (c) IWICFormatConverter_Release(c);
	if (fr) IWICBitmapFrameDecode_Release(fr);
	if (d) IWICBitmapDecoder_Release(d);
	if (f) IWICImagingFactory_Release(f);
	return out;
}
static void load_art(void) {
	WCHAR p[MAX_PATH + 60];
	int ok = 1;
	for (int i = 0; i < A_COUNT; i++) {
		wsprintfW(p, L"%s\\art\\%s.png", work, pic_name[i]);
		if (!pic[i].p) pic[i] = load_png(p, i != A_LOGO && i != A_PICK);
		if (!pic[i].p) ok = 0;
	}
	if (ok) { have_art = 1; art_t = now_s; }              // (all of it or none: a half-empty scene looks broken)
}
static int start_art(const WCHAR *game) {     // the converter's own .xnb reader turns them into .png
	static WCHAR cmd[16000];
	int n = _snwprintf(cmd, 1000, L"\"%ls\\bin\\node.exe\" \"%ls\\project\\tools\\xnb2png.mjs\" \"%ls\\art\"", work, work, work);
	for (int i = 0; i < A_COUNT && n < 15000; i++) n += _snwprintf(cmd + n, 600, L" \"%ls\\Content\\Images\\%ls.xnb\"", game, pic_name[i]);
	STARTUPINFOW si = { sizeof si };
	PROCESS_INFORMATION pi;
	if (!CreateProcessW(NULL, cmd, NULL, NULL, FALSE, CREATE_NO_WINDOW, NULL, work, &si, &pi)) return 0;
	CloseHandle(pi.hThread);
	art_job = pi.hProcess;
	return 1;
}

// part of a picture onto the scene
static void blit(const Pic *s, int sx, int sy, int w, int h, int x, int y, int flip, float a) {
	for (int j = 0; j < h; j++) for (int i = 0; i < w; i++) {
		int u = sx + (flip ? w - 1 - i : i), v = sy + j;
		if (u < 0 || v < 0 || u >= s->w || v >= s->h) continue;
		u32 c = s->p[v * s->w + u];
		if (c >> 24) pxa(x + i, y + j, c & 0xFFFFFF, (c >> 24) / 255.f * a);
	}
}
#define TILE(id, fx, fy, x, y) blit(&pic[id], (fx) * 9, (fy) * 9, BLOCK, BLOCK, x, y, 0, 1)

// ---- the scene ----
static float day;                          // 0 = morning .. 1 = night .. 2 = the next morning
static float darkness(void) { float n = 1 - fabsf(day - 1.45f) * 1.9f; return n < 0 ? 0 : n > .8f ? .8f : n; }
static u32 tint(u32 c, float r, float g, float b) {
	int R = (int)((c >> 16 & 255) * r), G = (int)((c >> 8 & 255) * g), B = (int)((c & 255) * b);
	return rgb(R > 255 ? 255 : R, G > 255 ? 255 : G, B > 255 ? 255 : B);
}
static void sky(void) {
	float n = darkness() / .8f, dusk = 1 - fabsf(day - .82f) * 3.2f;
	if (dusk < 0) dusk = 0;
	float r = (1 - .9f * n) * (1 + .35f * dusk), g = (1 - .9f * n) * (1 - .18f * dusk), b = (1 - .78f * n) * (1 - .35f * dusk);
	const Pic *s = &pic[A_SKY];
	for (int y = 0; y < H; y++) {
		int v = y * (s->h - 1) / GROUND;
		if (v >= s->h) v = s->h - 1;
		for (int x = 0; x < W; x++) art[y * W + x] = tint(s->p[v * s->w + x % s->w], r, g, b);
	}
	if (n > 0) for (int k = 0; k < 60; k++) {
		int x = hash(k, 1) % W, y = hash(k, 2) % (GROUND - 40);
		float tw = n * (.55f + .45f * sinf((float)now_s * (1 + hash(k, 3) % 3) + k));
		if (k % 6 == 0) blit(&pic[A_STAR], 0, 0, pic[A_STAR].w, pic[A_STAR].h, x, y, 0, tw);
		else pxa(x, y, 0xFFFFFF, tw);
	}
	for (int m = 0; m < 2; m++) {
		float p = m ? (day - .85f) / 1.0f : (day < 1.4f ? day * .9f + .02f : day - 1.75f);
		if (p < -.1f || p > 1.1f) continue;
		const Pic *q = &pic[m ? A_MOON : A_SUN];
		blit(q, 0, 0, q->w, m ? q->w : q->h, (int)(p * (W + 60)) - 30 - q->w / 2, 118 - (int)(96 * sinf(p * 3.1416f)) - q->w / 2, 0, 1);
	}
	for (int k = 0; k < 5; k++) {
		const Pic *q = &pic[A_CLOUD0 + k % 4];
		float x = fmodf(hash(k, 8) % 560 + (float)now_s * (1.5f + k % 3), W + 160.f) - 140;
		blit(q, 0, 0, q->w, q->h, (int)x, 6 + hash(k, 9) % 80, 0, .75f * (1 - .75f * n));
	}
}

static void tree(int x, int blocks, int kind) {            // x: left edge, on the block grid
	for (int k = 1; k <= blocks; k++) blit(&pic[A_TRUNK], 0, 11 * (hash(x, k) % 3), 10, 10, x - 1, GROUND - k * BLOCK, 0, 1);
	blit(&pic[A_TREETOP], kind * 41, 0, 40, 40, x - 16, GROUND - blocks * BLOCK - 38, 0, 1);
}

static void swing(const Pic *s, float hx, float hy, float a) {      // turned so its corner-to-corner line is the handle
	float c = cosf(a), n = sinf(a), len = sqrtf((float)(s->w * s->w + s->h * s->h)), k = len > 80 ? len / 40 : 2, ux = s->w / len, uy = -s->h / len;
	for (int j = -42; j <= 42; j++) for (int i = -42; i <= 42; i++) {     // (2: every pixel is doubled in the file)
		float al = (i * c + j * n) * k, ac = (-i * n + j * c) * k;      // along the handle, and across it
		int sx = (int)floorf(al * ux - ac * uy), sy = (int)floorf(s->h + al * uy + ac * ux);
		if (sx < 0 || sy < 0 || sx >= s->w || sy >= s->h) continue;
		u32 q = s->p[sy * s->w + sx];
		if (q >> 24 > 100) px((int)hx + i, (int)hy + j, q & 0xFFFFFF);
	}
}
static void digger(int x, int feet, int working) {
	const Pic *s = &pic[A_DIGGER];
	int h = s->h / 16, f = working ? 2 + (int)(now_s * 10) % 13 : 0;
	blit(s, 0, f * h, s->w, h, x, feet - h + 1, 1, 1);
	float a = working ? -1.9f + 2.3f * (float)fmod(now_s * 2.6, 1) : -1.0f;
	swing(tool.p ? &tool : &pic[A_PICK], x + s->w / 2.f + 4, feet - 9, a);
}

static int light_n;
static struct { int x, y; float r; } lights[24];
static void torch(int x) {
	blit(&pic[A_TORCH], 0, 0, 10, 10, x - 5, TUNNEL_Y + 7, 0, 1);
	lights[light_n].x = x; lights[light_n].y = TUNNEL_Y + 9; lights[light_n++].r = 34 + 1.5f * sinf((float)now_s * 7 + x);
}
static void blob(int id, int bx, int by, int w, int h) {   // a patch of stone or ore in the dirt, with its own edges
	for (int j = 0; j < h; j++) for (int i = 0; i < w; i++) {
		int v = hash(bx + i, by + j) % 3, l = i == 0, r_ = i == w - 1, u = j == 0, d = j == h - 1, x = (bx + i) * BLOCK, y = (by + j) * BLOCK;
		if (u && l) TILE(id, v * 2, 3, x, y); else if (u && r_) TILE(id, v * 2 + 1, 3, x, y);
		else if (d && l) TILE(id, v * 2, 4, x, y); else if (d && r_) TILE(id, v * 2 + 1, 4, x, y);
		else if (u) TILE(id, 1 + v, 0, x, y); else if (d) TILE(id, 1 + v, 2, x, y);
		else if (l) TILE(id, 0, v, x, y); else if (r_) TILE(id, 4, v, x, y);
		else TILE(id, 1 + v, 1, x, y);
	}
}
static void scene(void) {
	sky();
	tree(1 * BLOCK, 5, 0); tree(7 * BLOCK, 3, 1); tree(43 * BLOCK, 4, 1); tree(47 * BLOCK, 6, 2);
	int digging = page != P_CHOOSE;
	int face = page == P_DONE ? W - 34 : digging ? (int)(18 + progress * (W - 62)) : -99;                 // how far the tunnel goes
	light_n = 0;
	const int g = GROUND / BLOCK;
	for (int bx = 0; bx < W / BLOCK; bx++) {
		if (hash(bx, 11) % 3) blit(&pic[A_PLANTS], 9 * (hash(bx, 12) % 8), 0, 8, 10, bx * BLOCK, GROUND - 9, 0, 1);
		for (int by = g; by * BLOCK < H; by++) {
			if (by == g) TILE(A_DIRT, 1 + hash(bx, by) % 3, 1, bx * BLOCK, by * BLOCK);
			if (by == g) TILE(A_GRASS, 1 + hash(bx, by) % 3, 0, bx * BLOCK, by * BLOCK);
			else TILE(A_DIRT, 1 + hash(bx, by) % 3, 1, bx * BLOCK, by * BLOCK);
		}
	}
	static const struct { unsigned char id, x, y, w, h; } ores[] = { { A_STONE, 3, 24, 4, 3 }, { A_COPPER, 9, 25, 3, 2 }, { A_STONE, 14, 28, 5, 2 }, { A_IRON, 15, 24, 2, 3 },
		{ A_STONE, 21, 25, 4, 4 }, { A_SILVER, 27, 25, 3, 3 }, { A_STONE, 32, 23, 3, 3 }, { A_GOLD, 36, 25, 3, 3 }, { A_COPPER, 41, 28, 3, 2 }, { A_STONE, 40, 24, 3, 3 }, { A_IRON, 5, 29, 3, 2 }, { A_STONE, 46, 28, 3, 3 } };
	for (size_t i = 0; i < sizeof ores / sizeof *ores; i++) blob(ores[i].id, ores[i].x, ores[i].y, ores[i].w, ores[i].h);
	if (digging) {
		for (int y = TUNNEL_Y; y < TUNNEL_Y + 24; y++) for (int x = 6; x < W - 8; x++)          // the tunnel: a dark dirt wall
			if (x >= W - 42 || x / BLOCK * BLOCK + 4 < face) {
				const Pic *d = &pic[A_DIRT];
				px(x, y, mix(d->p[(9 + y % BLOCK) * d->w + 9 * (1 + hash(x / BLOCK, y / BLOCK + 50) % 3) + x % BLOCK], 0x0A0808, .74f));
			}
		int open = page == P_DONE;
		for (int x = 30; x < face - 10; x += 48) torch(x);
		torch(W - 13);
		blit(&pic[A_CHEST], 0, 0, 8, 8, W - 32, TUNNEL_Y + 9, 0, 1); blit(&pic[A_CHEST], 9, 0, 8, 8, W - 24, TUNNEL_Y + 9, 0, 1);
		blit(&pic[A_CHEST], 0, 9, 8, 8, W - 32, TUNNEL_Y + 17, 0, 1); blit(&pic[A_CHEST], 9, 9, 8, 8, W - 24, TUNNEL_Y + 17, 0, 1);
		int mx = face - 22;
		if (mx > W - 68) mx = W - 68;
		digger(mx, TUNNEL_Y + 23, page == P_WORK);
		lights[light_n].x = mx + 14; lights[light_n].y = TUNNEL_Y + 10; lights[light_n++].r = 38;
		if (page == P_WORK) for (int k = 0; k < 9; k++) {                       // crumbs of dirt
			float t = (float)fmod(now_s * 1.9 + k * .31, 1);
			int cx = mx + 27 + (int)(hash(k, (int)(now_s * 1.9 + k * .31)) % 7) - (int)(t * 12), cy = TUNNEL_Y + 8 + (int)(hash(k, 77) % 8) + (int)(t * t * 14);
			u32 c = pic[A_DIRT].p[(11 + k % 5) * pic[A_DIRT].w + 11 + k % 6] & 0xFFFFFF;
			if (cy < TUNNEL_Y + 23) { px(cx, cy, c); px(cx + 1, cy, c); }
		}
		if (open) for (int k = 0; k < 12; k++) {                                // coins out of the chest
			float t = (float)fmod(now_s * .55 + k * .0833, 1), a = (hash(k, 3) % 100 / 100.f - .5f) * 2;
			blit(&pic[A_COIN], 0, 0, pic[A_COIN].w, pic[A_COIN].h, W - 28 + (int)(a * 32 * t), TUNNEL_Y + 8 - (int)(100 * t - 100 * t * t), 0, t > .8f ? (1 - t) * 5 : 1);
		}
	} else digger(20, GROUND - 1, 0);
	// night and the dark of the tunnel, lit by torches
	float dk = darkness() * .8f;
	if (dk > 0 || digging) for (int y = 60; y < H; y++) for (int x = 0; x < W; x++) {
		float d = y >= GROUND - 2 ? dk : dk * .85f * (y - 60) / (GROUND - 62);
		if (y > GROUND + 5 && digging && d < .42f) d = .42f;
		if (d <= 0) continue;
		float l = 0;
		if (y > GROUND - 10) for (int k = 0; k < light_n; k++) {
			float q = 1 - sqrtf((float)((x - lights[k].x) * (x - lights[k].x) + (y - lights[k].y) * (y - lights[k].y))) / lights[k].r;
			if (q > l) l = q;
		}
		l = (int)(l * 8) / 8.f;                                                  // in steps, like the pixels
		pxa(x, y, mix(0x0A0A1E, 0x3C1E0A, l), d * (1 - l * 1.15f > 0 ? 1 - l * 1.15f : 0));
	}
}

// Before there's a Terraria folder to take pictures from
static void plain(float t) {
	for (int y = 0; y < H; y++) {
		u32 c = mix(0x232850, 0x0F1128, (float)y / H);
		for (int x = 0; x < W; x++) art[y * W + x] = t >= 1 ? c : mix(art[y * W + x], c, t);
	}
}

// The game's logo, shrunk smoothly to h art pixels high. Returns its width on the screen
static int draw_logo(int x, int y, int h) {
	static HBITMAP bmp;
	static HDC dc;
	static int made, bw, bh;
	const Pic *s = &pic[A_LOGO];
	int th = (int)(h * K), tw = th * s->w / s->h;
	if (x < 0) return tw;
	if (made != th) {
		if (bmp) DeleteObject(bmp);
		if (!dc) dc = CreateCompatibleDC(back_dc);
		BITMAPINFO bi = { { sizeof(BITMAPINFOHEADER), tw, -th, 1, 32, BI_RGB } };
		u32 *d;
		bmp = CreateDIBSection(dc, &bi, DIB_RGB_COLORS, (void **)&d, NULL, 0);
		if (!bmp) return tw;
		for (int j = 0; j < th; j++) for (int i = 0; i < tw; i++) {
			float r = 0, g = 0, b = 0, a = 0;
			for (int v = 0; v < 4; v++) for (int u = 0; u < 4; u++) {
				u32 c = s->p[(int)((j + (v + .5f) / 4) * s->h / th) * s->w + (int)((i + (u + .5f) / 4) * s->w / tw)];
				float q = (c >> 24) / 255.f;
				a += q; r += q * (c >> 16 & 255); g += q * (c >> 8 & 255); b += q * (c & 255);
			}
			d[j * tw + i] = (u32)(a / 16 * 255) << 24 | (u32)(r / 16) << 16 | (u32)(g / 16) << 8 | (u32)(b / 16);
		}
		SelectObject(dc, bmp);
		made = th; bw = tw; bh = th;
	}
	BLENDFUNCTION bf = { AC_SRC_OVER, 0, 255, AC_SRC_ALPHA };
	AlphaBlend(back_dc, x, y, bw, bh, dc, 0, 0, bw, bh, bf);
	return tw;
}

// ---- text ----
enum { F_SMALL, F_BODY, F_BUTTON, F_HEAD, F_TITLE };
static int S(float v) { return (int)floorf(v * K + .5f); }
static void text(int f, float x, float y, float w, const WCHAR *s, u32 c, int align, int outline) {
	HDC dc = back_dc;
	SelectObject(dc, fonts[f]);
	SetBkMode(dc, TRANSPARENT);
	RECT r = { S(x), S(y), S(x + w), S(y + 60) };
	UINT fl = align | DT_NOPREFIX | DT_WORDBREAK;
	int o = outline ? (int)(K * (f == F_TITLE ? 1.5f : .5f) + .5f) : 0;
	if (o) {
		SetTextColor(dc, f == F_TITLE ? RGB(38, 22, 14) : RGB(16, 14, 30));
		int st = o > 2 ? o / 2 : 1;
		for (int dy = -o; dy <= o; dy += st) for (int dx = -o; dx <= o; dx += st) if (dx || dy) {
			RECT q = r; OffsetRect(&q, dx, dy); DrawTextW(dc, s, -1, &q, fl);
		}
	}
	SetTextColor(dc, RGB(c >> 16 & 255, c >> 8 & 255, c & 255));
	DrawTextW(dc, s, -1, &r, fl);
}

// ---- layout ----
typedef struct { float x, y, w, h; } Box;
static const float row_y[3] = { 70, 102, 134 };
static Box edit_box(int i) { return (Box){ 62, row_y[i] + 11, 210, 14 }; }
static Box browse_box(int i) { return (Box){ 292, row_y[i] + 10, 48, 16 }; }
static const Box box_install = { 238, 172, 102, 24 }, box_music = { 58, 176, 150, 16 }, box_open = { 120, 134, 90, 22 }, box_close = { 218, 134, 62, 22 },
                 box_min = { 366, 5, 13, 13 }, box_x = { 382, 5, 13, 13 };

static void draw_button(HWND h, Box b, u32 col, const WCHAR *label, int font) {
	if (!IsWindowVisible(h)) return;
	int on = IsWindowEnabled(h), hot = on && hovered == h, down = on && (SendMessage(h, BM_GETSTATE, 0, 0) & BST_PUSHED);
	u32 c = !on ? 0x5F6478 : down ? mix(col, 0, .25f) : hot ? mix(col, 0xFFFFFF, .22f) : col;
	panel((int)b.x, (int)b.y, (int)b.w, (int)b.h, c, 1, GetFocus() == h ? 0xFFF096 : 0x141028);
	(void)label; (void)font;
}
static void label_button(HWND h, Box b, const WCHAR *label, int font) {
	if (!IsWindowVisible(h)) return;
	int down = SendMessage(h, BM_GETSTATE, 0, 0) & BST_PUSHED;
	float fh = font == F_BUTTON ? 16 : 11;
	text(font, b.x, b.y + (b.h - fh) / 2 - .5f + (down ? 1 : 0), b.w, label, IsWindowEnabled(h) ? 0xFFFFFF : 0xAAAFBE, DT_CENTER, 1);
}

static void mark(int x, int y, int st) {
	static const char *const ok[] = { ".......a", "......aa", "a....aa.", "aa..aa..", ".aaaa...", "..aa....", "........" };
	static const char *const no[] = { "aa...aa.", ".aa.aa..", "..aaa...", ".aa.aa..", "aa...aa.", "........", "........" };
	static const u32 g[] = { 0x6EF05A }, r[] = { 0xFF645A }, k[] = { 0x141028 };
	const char *const *s = st == 1 ? ok : no;
	if (!st) return;
	for (int dy = -1; dy <= 1; dy++) for (int dx = -1; dx <= 1; dx++) sprite(s, 7, x + dx, y + dy, 0, k);
	sprite(s, 7, x, y, 0, st == 1 ? g : r);
}

static const WCHAR *row_label[3] = { L"Your Terraria 1.0.6.1 folder", L"Install to (SD card, or Dolphin's SD folder)", L"Xbox 360 style menus: TerrariaOGC folder (optional)" };

static void compose(void) {
	float fade = have_art ? (float)(now_s - art_t) / .8f : 0;
	if (fade > 0) scene();
	if (fade < 1) plain(1 - fade);
	const u32 slate = 0x32376E, edge = 0x141028;
	if (page == P_CHOOSE) {
		panel(46, 58, 308, 148, slate, .88f, edge);
		for (int i = 0; i < 3; i++) {
			Box e = edit_box(i), b = browse_box(i);
			panel((int)e.x - 4, (int)e.y - 1, (int)e.w + 8, (int)e.h + 2, 0x1C1E46, 1, GetFocus() == edits[i] ? 0xFFF096 : edge);
			draw_button(browse[i], b, 0x4B64B4, L"", 0);
			mark(279, (int)e.y + 4, state[i]);
		}
		draw_button(b_install, box_install, 0x37A046, L"", 0);
		panel((int)box_music.x, (int)box_music.y + 1, 14, 14, hovered == b_music ? 0x323C82 : 0x1C1E46, 1, GetFocus() == b_music ? 0xFFF096 : edge);
		if (music) mark((int)box_music.x + 3, (int)box_music.y + 5, 1);
	} else if (page == P_WORK) {
		panel(60, 70, 280, 72, slate, .88f, edge);
		panel(74, 116, 252, 12, 0x1C1E46, 1, edge);
		int n = (int)(248 * progress);
		for (int i = 0; i < n; i++) for (int j = 0; j < 8; j++) {
			u32 c = j < 2 ? 0xA0F078 : j < 6 ? 0x50C35A : 0x328C3C;
			if (((i + j - (int)(now_s * 14)) % 16 + 16) % 16 < 4) c = mix(c, 0xFFFFFF, .18f);
			px(76 + i, 118 + j, c);
		}
	} else {
		panel(60, 70, 280, page == P_FAIL ? 100 : 98, page == P_FAIL ? 0x6E2D3C : slate, .9f, edge);
		if (page == P_DONE) draw_button(b_open, box_open, 0x37A046, L"", 0);
		else draw_button(b_open, box_open, 0x4B64B4, L"", 0);
		draw_button(b_close, box_close, 0x4B64B4, L"", 0);
	}
	draw_button(b_min, box_min, 0x4B64B4, L"", 0);
	draw_button(b_x, box_x, 0xC84646, L"", 0);
	for (int i = 0; i < 5; i++) { px(370 + i, 13, 0xFFFFFF); px(370 + i, 14, 0xFFFFFF); }
	for (int i = 0; i < 6; i++) { px(385 + i, 8 + i, 0xFFFFFF); px(386 + i, 8 + i, 0xFFFFFF); px(391 - i, 8 + i, 0xFFFFFF); px(390 - i, 8 + i, 0xFFFFFF); }

	BITMAPINFO bi = { { sizeof(BITMAPINFOHEADER), W, -H, 1, 32, BI_RGB } };
	SetStretchBltMode(back_dc, COLORONCOLOR);
	StretchDIBits(back_dc, 0, 0, WW, WH, 0, 0, W, H, art, &bi, DIB_RGB_COLORS, SRCCOPY);

	float bob = page == P_DONE ? 1.2f * sinf((float)now_s * 3) : 0;
	if (fade > .5f) {
		int h = page == P_CHOOSE ? 44 : 56, lw = draw_logo(-1, 0, h), all = lw + S(66), x = (WW - all) / 2, y = S(page == P_CHOOSE ? 2 : 6 + bob);
		draw_logo(x, y, h);
		text(F_TITLE, (x + lw) / K + 5, page == P_CHOOSE ? 13 : 24 + bob, 70, L"Wii", 0xFFFFFF, DT_LEFT, 1);
	} else text(F_TITLE, 0, 7 + bob, W, L"Terraria Wii", 0xFFFFFF, DT_CENTER, 1);
	WCHAR t[300];
	if (page == P_CHOOSE) {
		text(F_SMALL, 0, 47, W, L"Made from your own copy of the game", 0xFFFFFF, DT_CENTER, 1);
		for (int i = 0; i < 3; i++) {
			text(F_BODY, 58, row_y[i] - 1, 290, row_label[i], 0xFFFFFF, DT_LEFT, 1);
			label_button(browse[i], browse_box(i), L"Browse", F_BODY);
		}
		label_button(b_install, box_install, L"Install", F_BUTTON);
		text(F_BODY, box_music.x + 18, box_music.y + 3, 130, L"Convert the music", 0xFFFFFF, DT_LEFT, 1);
		const WCHAR *m = NULL;
		for (int i = 0; i < 3 && !m; i++) if (state[i] == 2) m = why[i];
		text(F_SMALL, 58, 163, 286, m ? m : L"Worlds, characters and settings already there are kept.", m ? 0xFFA096 : 0xBEC3EB, DT_LEFT, 1);
	} else if (page == P_WORK) {
		text(F_HEAD, 60, 77, 280, L"Digging up your game...", 0xFFFFFF, DT_CENTER, 1);
		text(F_BODY, 66, 97, 268, step_text, 0xFFF096, DT_CENTER, 1);
		wsprintfW(t, L"%d%%", (int)(progress * 100));
		text(F_BODY, 60, 129, 280, t, 0xBEC3EB, DT_CENTER, 1);
	} else if (page == P_DONE) {
		text(F_HEAD, 60, 76, 280, L"Ready to play!", 0xFFF096, DT_CENTER, 1);
		text(F_BODY, 72, 95, 256, L"On a Wii, start it from the Homebrew Channel.\nIn Dolphin, open boot.dol from the game's folder.", 0xFFFFFF, DT_CENTER, 1);
		label_button(b_open, box_open, L"Open folder", F_BODY);
		label_button(b_close, box_close, L"Close", F_BODY);
		text(F_SMALL, 60, 157, 280, L"These files contain parts of Terraria: please don't share them.", 0xBEC3EB, DT_CENTER, 1);
	} else {
		text(F_HEAD, 60, 76, 280, L"That didn't work", 0xFFC8BE, DT_CENTER, 1);
		text(F_BODY, 72, 94, 256, error_text, 0xFFFFFF, DT_CENTER, 1);
		label_button(b_open, box_open, L"Try again", F_BODY);
		label_button(b_close, box_close, L"Close", F_BODY);
	}
	wsprintfW(t, L"v%s   Unofficial fan project. Terraria and its art \x00A9 Re-Logic.", version);
	text(F_SMALL, 6, 239, 360, t, 0xE6E6F5, DT_LEFT, 1);
}

// --------------------------------------------------------------- choosing ----
static int exists(const WCHAR *dir, const WCHAR *name) {
	WCHAR p[MAX_PATH * 2];
	_snwprintf(p, MAX_PATH * 2 - 1, L"%ls\\%ls", dir, name);
	p[MAX_PATH * 2 - 1] = 0;
	return GetFileAttributesW(p) != INVALID_FILE_ATTRIBUTES;
}
static int is_dir(const WCHAR *d) { DWORD a = GetFileAttributesW(d); return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY); }

static int right_version(const WCHAR *dir) {      // is Terraria.exe 1.0.6.1?
	WCHAR p[MAX_PATH * 2];
	_snwprintf(p, MAX_PATH * 2 - 1, L"%ls\\Terraria.exe", dir);
	p[MAX_PATH * 2 - 1] = 0;
	HANDLE f = CreateFileW(p, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
	if (f == INVALID_HANDLE_VALUE) return 0;
	HCRYPTPROV cp = 0; HCRYPTHASH ch = 0;
	char hex[33] = "";
	if (CryptAcquireContextW(&cp, NULL, NULL, PROV_RSA_FULL, CRYPT_VERIFYCONTEXT) && CryptCreateHash(cp, CALG_MD5, 0, 0, &ch)) {
		static BYTE buf[65536];
		DWORD n, len = 16;
		BYTE d[16];
		while (ReadFile(f, buf, sizeof buf, &n, NULL) && n) CryptHashData(ch, buf, n, 0);
		if (CryptGetHashParam(ch, HP_HASHVAL, d, &len, 0)) for (int i = 0; i < 16; i++) sprintf(hex + i * 2, "%02x", d[i]);
	}
	if (ch) CryptDestroyHash(ch);
	if (cp) CryptReleaseContext(cp, 0);
	CloseHandle(f);
	return !strcmp(hex, EXE_MD5);
}

static void get_path(int i, WCHAR *out) {
	GetWindowTextW(edits[i], out, MAX_PATH);
	WCHAR *s = out;
	while (*s == L' ' || *s == L'"') s++;
	memmove(out, s, (wcslen(s) + 1) * sizeof(WCHAR));
	size_t n = wcslen(out);
	while (n && (out[n - 1] == L' ' || out[n - 1] == L'"' || (out[n - 1] == L'\\' && n > 3))) out[--n] = 0;
}
static void check(int i) {
	WCHAR p[MAX_PATH];
	get_path(i, p);
	state[i] = 1;
	why[i] = NULL;
	if (!*p) state[i] = 0;
	else if (i == 0) {
		if (!exists(p, L"Terraria.exe")) why[i] = L"There's no Terraria.exe in that folder.";
		else if (!exists(p, L"Content\\Images")) why[i] = L"The Content folder that goes with Terraria.exe is missing.";
		else if (!right_version(p)) why[i] = L"That's a different version of Terraria. It has to be 1.0.6.1.";
	} else if (!is_dir(p)) why[i] = i == 1 ? L"The folder to install to isn't there. Is the SD card in?" : L"That TerrariaOGC folder isn't there. Leave it empty to skip it.";
	if (why[i]) state[i] = 2;
	EnableWindow(b_install, state[0] == 1 && state[1] == 1 && state[2] != 2);
}

static void pick(int i) {
	static const WCHAR *title[3] = { L"Choose your Terraria 1.0.6.1 folder", L"Choose your SD card, or Dolphin's SD folder", L"Choose the TerrariaOGC folder" };
	IFileOpenDialog *d;
	if (FAILED(CoCreateInstance(&CLSID_FileOpenDialog, NULL, CLSCTX_INPROC_SERVER, &IID_IFileOpenDialog, (void **)&d))) return;
	DWORD o;
	IFileOpenDialog_GetOptions(d, &o);
	IFileOpenDialog_SetOptions(d, o | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM);
	IFileOpenDialog_SetTitle(d, title[i]);
	if (SUCCEEDED(IFileOpenDialog_Show(d, win))) {
		IShellItem *it;
		if (SUCCEEDED(IFileOpenDialog_GetResult(d, &it))) {
			WCHAR *p;
			if (SUCCEEDED(IShellItem_GetDisplayName(it, SIGDN_FILESYSPATH, &p))) { SetWindowTextW(edits[i], p); CoTaskMemFree(p); }
			IShellItem_Release(it);
		}
	}
	IFileOpenDialog_Release(d);
}

// Dolphin's SD card folder: the one in its settings, or its usual place
static int dolphin_sd(const WCHAR *user, WCHAR *out) {
	WCHAR ini[MAX_PATH * 2];
	_snwprintf(ini, MAX_PATH * 2 - 1, L"%ls\\Config\\Dolphin.ini", user);
	ini[MAX_PATH * 2 - 1] = 0;
	FILE *f = _wfopen(ini, L"rb");
	if (f) {
		char line[1024];
		while (fgets(line, sizeof line, f)) {
			char *v = strchr(line, '=');
			if (strncmp(line, "WiiSDCardSyncFolder", 19) || !v) continue;
			v++;
			while (*v == ' ') v++;
			v[strcspn(v, "\r\n")] = 0;
			MultiByteToWideChar(CP_UTF8, 0, v, -1, out, MAX_PATH);
			out[MAX_PATH - 1] = 0;
			for (WCHAR *c = out; *c; c++) if (*c == L'/') *c = L'\\';
			if (is_dir(out)) { fclose(f); return 1; }
		}
		fclose(f);
	}
	_snwprintf(out, MAX_PATH - 1, L"%ls\\Load\\WiiSDSync", user);
	return is_dir(out);
}
static void guess_folders(void) {
	WCHAR p[MAX_PATH], u[MAX_PATH], out[MAX_PATH] = L"";
	int found = 0;
	WCHAR src[MAX_PATH] = L"";
	GetEnvironmentVariableW(L"TERRARIA_WII_FROM", src, MAX_PATH);      // where the installer itself is
	if (*src) { WCHAR tp[MAX_PATH + 20]; _snwprintf(tp, MAX_PATH + 19, L"%ls\\pickaxe.png", src); tool = load_png(tp, 0); }
	if (*src && exists(src, L"Terraria.exe")) SetWindowTextW(edits[0], src);
	for (WCHAR d = L'D'; d <= L'Z' && !found; d++) {                    // an SD card with homebrew on it
		WCHAR r[4] = { d, L':', L'\\', 0 };
		if (GetDriveTypeW(r) == DRIVE_REMOVABLE && exists(r, L"apps")) { wcscpy(out, r); found = 1; }
	}
	static const int where[2] = { CSIDL_PERSONAL, CSIDL_APPDATA };
	for (int i = 0; i < 2 && !found; i++)
		if (SUCCEEDED(SHGetFolderPathW(NULL, where[i], NULL, 0, p)) && wcslen(p) < MAX_PATH - 40) { wsprintfW(u, L"%s\\Dolphin Emulator", p); found = dolphin_sd(u, out); }
	if (found) SetWindowTextW(edits[1], out);
}

// --------------------------------------------------------------- the work ----
static void show_page(int p) {
	page = p;
	page_t = now_s;
	for (int i = 0; i < 3; i++) { ShowWindow(edits[i], p == P_CHOOSE); ShowWindow(browse[i], p == P_CHOOSE); }
	ShowWindow(b_install, p == P_CHOOSE); ShowWindow(b_music, p == P_CHOOSE);
	ShowWindow(b_open, p >= P_DONE); ShowWindow(b_close, p >= P_DONE);
	SetWindowTextW(b_open, p == P_FAIL ? L"Try again" : L"Open folder");
	if (p >= P_DONE) SetFocus(b_open);
}

#define WM_LINE (WM_APP + 1)
#define WM_ENDED (WM_APP + 2)
static HANDLE pipe_r;
static DWORD WINAPI reader(void *x) {
	char buf[512], line[2048];
	size_t n = 0;
	DWORD got;
	(void)x;
	while (ReadFile(pipe_r, buf, sizeof buf, &got, NULL) && got)
		for (DWORD i = 0; i < got; i++) {
			if (buf[i] == '\n') {
				line[n] = 0;
				n = 0;
				PostMessageW(win, WM_LINE, 0, (LPARAM)_strdup(line));
			} else if (buf[i] != '\r' && n < sizeof line - 1) line[n++] = buf[i];
		}
	CloseHandle(pipe_r);
	WaitForSingleObject(child, INFINITE);
	DWORD code = 1;
	GetExitCodeProcess(child, &code);
	PostMessageW(win, WM_ENDED, code, 0);
	return 0;
}

static WCHAR cmdline[4096];
static int waiting;                          // for the converter to be unpacked
static void start_work(void) {
	WCHAR g[MAX_PATH], d[MAX_PATH], o[MAX_PATH], q[MAX_PATH + 40];
	get_path(0, g); get_path(1, d); get_path(2, o);
	size_t n = wcslen(d);                    // "E:\" would end in \" on the command line, which reads as a quote
	if (n == 3 && d[2] == L'\\') wcscat(d, L".");
	n = wcslen(g);
	if (n == 3 && g[2] == L'\\') wcscat(g, L".");
	wcscpy(install_to, d);
	_snwprintf(cmdline, 4095, L"\"%ls\\python\\python.exe\" -I -X utf8 -u \"%ls\\project\\setup.py\" --terraria \"%ls\" --install \"%ls\" --toolchain \"%ls\\toolchain\" --strict", work, work, g, d, work);
	if (*o) { _snwprintf(q, MAX_PATH + 39, L" --console \"%ls\"", o); wcsncat(cmdline, q, 4095 - wcslen(cmdline)); }
	if (!music) wcsncat(cmdline, L" --no-music", 4095 - wcslen(cmdline));
	progress = 0;
	target = .03f;
	waiting = 1;
	wcscpy(step_text, L"Unpacking the tools");
	show_page(P_WORK);
}
static void fail(const WCHAR *m) { wcsncpy(error_text, m, 999); show_page(P_FAIL); }
static void launch(void) {
	WCHAR path[MAX_PATH + 10], err[MAX_PATH + 40];
	waiting = 0;
	wsprintfW(err, L"%s\\project\\error.txt", work);
	DeleteFileW(err);
	wsprintfW(path, L"%s\\bin", work);
	SetEnvironmentVariableW(L"PATH", path);
	SECURITY_ATTRIBUTES sa = { sizeof sa, NULL, TRUE };
	HANDLE w;
	if (!CreatePipe(&pipe_r, &w, &sa, 0)) { fail(L"Windows couldn't start the converter."); return; }
	SetHandleInformation(pipe_r, HANDLE_FLAG_INHERIT, 0);
	STARTUPINFOW si = { sizeof si };
	si.dwFlags = STARTF_USESTDHANDLES;
	si.hStdOutput = si.hStdError = w;
	PROCESS_INFORMATION pi;
	job = CreateJobObjectW(NULL, NULL);      // closing the window stops everything the converter started
	JOBOBJECT_EXTENDED_LIMIT_INFORMATION li = { 0 };
	li.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
	SetInformationJobObject(job, JobObjectExtendedLimitInformation, &li, sizeof li);
	BOOL ok = CreateProcessW(NULL, cmdline, NULL, NULL, TRUE, CREATE_NO_WINDOW | CREATE_SUSPENDED, NULL, work, &si, &pi);
	CloseHandle(w);
	if (!ok) { CloseHandle(pipe_r); fail(L"Windows couldn't start the converter. An antivirus program may be blocking it."); return; }
	AssignProcessToJobObject(job, pi.hProcess);
	ResumeThread(pi.hThread);
	CloseHandle(pi.hThread);
	child = pi.hProcess;
	CloseHandle(CreateThread(NULL, 0, reader, NULL, 0, NULL));
}

static float next_target;                    // where the running step ends
static void got_line(const char *s) {
	static const struct { const char *in; const WCHAR *say; float from, to; } st[] = {
		{ "== Converting the game's code", L"Reading the game's rules", .05f, .20f }, { "== Reading the game's pictures", L"Collecting blocks, items and monsters", .20f, .34f },
		{ "== Packing pictures", L"Packing the pictures", .34f, .40f }, { "== Packing sound", L"Packing the sounds", .40f, .42f },
		{ "== Converting the music", L"Converting the music", .42f, .52f }, { "== Making the console", L"Adding the Xbox 360 style menus", .52f, .55f },
		{ "== Building the game", L"Building the game for the Wii", .55f, .96f }, { "== Copying the game", L"Copying it to your folder", .96f, .99f } };
	for (size_t i = 0; i < sizeof st / sizeof *st; i++)
		if (!strncmp(s, st[i].in, strlen(st[i].in))) { wcscpy(step_text, st[i].say); if (st[i].from > target) target = st[i].from; next_target = st[i].to; }
	int a, b;
	if (sscanf(s, " %d/%d ", &a, &b) == 2 && b > 0) {
		float t = .55f + .41f * a / b;
		if (t > target) target = t;
		wsprintfW(step_text, L"Building the game for the Wii (%d of %d)", a, b);
	}
}
static void ended(int code) {
	CloseHandle(child); child = NULL;
	CloseHandle(job); job = NULL;
	if (!code) { target = progress = 1; show_page(P_DONE); return; }
	WCHAR p[MAX_PATH + 40], m[1000] = L"Something went wrong while converting the game.";
	wsprintfW(p, L"%s\\project\\error.txt", work);
	FILE *f = _wfopen(p, L"rb");
	if (f) {
		WCHAR b[1000];
		size_t n = fread(b, 2, 998, f);
		b[n] = 0;
		if (n > 1) wcscpy(m, b[0] == 0xFEFF ? b + 1 : b);
		fclose(f);
	}
	if (wcslen(m) > 170) wcscpy(m + 167, L"...");
	fail(m);
}

static void game_folder(void) {              // (the same tidying as setup.py: .../apps/TerrariaWii may have been chosen)
	WCHAR p[MAX_PATH * 2], full[MAX_PATH];
	GetFullPathNameW(install_to, MAX_PATH, full, NULL);
	static const WCHAR *const part[3] = { L"\\apps\\TerrariaWii", L"\\apps\\TerraView", L"\\apps" };
	for (int i = 0; i < 3; i++) {
		size_t n = wcslen(full), k = wcslen(part[i]);
		if (n > k && !_wcsicmp(full + n - k, part[i])) { full[n - k] = 0; break; }
	}
	size_t n = wcslen(full);
	if (n && full[n - 1] == L'\\') full[n - 1] = 0;
	wsprintfW(p, L"%s\\apps\\TerrariaWii", full);
	ShellExecuteW(win, L"open", p, NULL, NULL, SW_SHOWNORMAL);
}

// ---------------------------------------------------------------- windows ----
static LRESULT CALLBACK btn_proc(HWND h, UINT m, WPARAM w, LPARAM l) {
	if (m == WM_ERASEBKGND) return 1;
	if (m == WM_SETCURSOR) { SetCursor(LoadCursor(NULL, IDC_HAND)); return 1; }
	return CallWindowProcW(button_proc, h, m, w, l);
}
static LRESULT CALLBACK ed_proc(HWND h, UINT m, WPARAM w, LPARAM l) {
	if (m == WM_CHAR && w == 1) { SendMessageW(h, EM_SETSEL, 0, -1); return 0; }      // Ctrl+A
	if (m == WM_DROPFILES) {
		WCHAR p[MAX_PATH];
		if (DragQueryFileW((HDROP)w, 0, p, MAX_PATH)) {
			if (!is_dir(p)) { WCHAR *s = wcsrchr(p, L'\\'); if (s) *s = 0; }     // a file: its folder
			SetWindowTextW(h, p);
		}
		DragFinish((HDROP)w);
		return 0;
	}
	return CallWindowProcW(edit_proc, h, m, w, l);
}
static void place(HWND h, Box b) { SetWindowPos(h, NULL, S(b.x), S(b.y), S(b.x + b.w) - S(b.x), S(b.y + b.h) - S(b.y), SWP_NOZORDER | SWP_NOACTIVATE); }

static HWND button(const WCHAR *t, Box b, int id) {
	HWND h = CreateWindowExW(0, L"BUTTON", t, WS_CHILD | WS_TABSTOP | WS_VISIBLE | BS_OWNERDRAW, 0, 0, 1, 1, win, (HMENU)(INT_PTR)id, NULL, NULL);
	button_proc = (WNDPROC)SetWindowLongPtrW(h, GWLP_WNDPROC, (LONG_PTR)btn_proc);
	place(h, b);
	return h;
}

static void make_fonts(void) {
	static const float size[5] = { 9, 10.5f, 16, 17, 38 };
	for (int i = 0; i < 5; i++) {
		if (fonts[i]) DeleteObject(fonts[i]);
		fonts[i] = CreateFontW(-S(size[i]), 0, 0, 0, 400, 0, 0, 0, DEFAULT_CHARSET, OUT_TT_ONLY_PRECIS, 0, NONANTIALIASED_QUALITY, 0, i >= F_BUTTON ? L"TWPixelBold" : L"TWPixel");
	}
}

static int may_close(void) {
	if (page != P_WORK) return 1;
	return MessageBoxW(win, L"Stop installing?", L"Terraria Wii", MB_YESNO | MB_ICONQUESTION | MB_DEFBUTTON2) == IDYES;
}

static void get_path(int i, WCHAR *out);
static LRESULT CALLBACK proc(HWND h, UINT m, WPARAM w, LPARAM l) {
	switch (m) {
	case WM_ERASEBKGND: return 1;
	case WM_TIMER: {
		static LARGE_INTEGER f, t0;
		LARGE_INTEGER t;
		QueryPerformanceCounter(&t);
		if (!f.QuadPart) { QueryPerformanceFrequency(&f); t0 = t; }
		double last = now_s;
		now_s = (double)(t.QuadPart - t0.QuadPart) / f.QuadPart;
		float dt = (float)(now_s - last);
		if (dt > .2f) dt = .2f;
		if (!have_art && !art_job && state[0] == 1) {             // a good folder: get the pictures from it
			static WCHAR tried[MAX_PATH];
			WCHAR p[MAX_PATH + 10], g[MAX_PATH];
			get_path(0, g);
			wsprintfW(p, L"%s\\ready", work);
			if (wcscmp(tried, g) && GetFileAttributesW(p) != INVALID_FILE_ATTRIBUTES) { wcscpy(tried, g); start_art(g); }
		} else if (art_job && WaitForSingleObject(art_job, 0) == WAIT_OBJECT_0) { CloseHandle(art_job); art_job = NULL; load_art(); }
		if (page == P_WORK) {
			if (waiting) {
				WCHAR p[MAX_PATH + 10];
				wsprintfW(p, L"%s\\ready", work);
				if (GetFileAttributesW(p) != INVALID_FILE_ATTRIBUTES) launch();
				else { wsprintfW(p, L"%s\\failed", work); if (GetFileAttributesW(p) != INVALID_FILE_ATTRIBUTES) { waiting = 0; fail(L"The tools couldn't be unpacked. Is this computer's disk full?"); } }
			}
			if (target < next_target - .01f) target += (next_target - target) * dt * .06f;   // creep on during a long step
			progress += (target - progress) * (1 - expf(-dt * 3));
		}
		float want = page == P_CHOOSE ? .12f + (float)now_s * .002f : page == P_DONE ? 2 : .15f + progress * 1.35f;
		if (page == P_FAIL) want = day;
		day += (want - day) * (1 - expf(-dt * (page == P_DONE ? 1.1f : 1.5f)));
		POINT c;
		GetCursorPos(&c);
		hovered = WindowFromPoint(c);
		InvalidateRect(h, NULL, FALSE);
		HWND all[] = { browse[0], browse[1], browse[2], b_install, b_music, b_open, b_close, b_min, b_x };
		for (size_t i = 0; i < sizeof all / sizeof *all; i++) if (IsWindowVisible(all[i])) InvalidateRect(all[i], NULL, FALSE);
		return 0;
	}
	case WM_PAINT: {
		PAINTSTRUCT ps;
		HDC dc = BeginPaint(h, &ps);
		compose();
		BitBlt(dc, 0, 0, WW, WH, back_dc, 0, 0, SRCCOPY);
		EndPaint(h, &ps);
		return 0;
	}
	case WM_DRAWITEM: {
		const DRAWITEMSTRUCT *d = (const DRAWITEMSTRUCT *)l;
		POINT p = { 0, 0 };
		MapWindowPoints(d->hwndItem, h, &p, 1);
		BitBlt(d->hDC, 0, 0, d->rcItem.right, d->rcItem.bottom, back_dc, p.x, p.y, SRCCOPY);
		return TRUE;
	}
	case WM_CTLCOLOREDIT: {
		static HBRUSH b;
		if (!b) b = CreateSolidBrush(RGB(0x1C, 0x1E, 0x46));
		SetTextColor((HDC)w, RGB(255, 255, 255));
		SetBkColor((HDC)w, RGB(0x1C, 0x1E, 0x46));
		return (LRESULT)b;
	}
	case WM_NCHITTEST: {
		LRESULT r = DefWindowProcW(h, m, w, l);
		POINT p = { GET_X_LPARAM(l), GET_Y_LPARAM(l) };
		ScreenToClient(h, &p);
		return r == HTCLIENT && p.y < S(56) ? HTCAPTION : r;      // move the window by its title
	}
	case WM_COMMAND: {
		int id = LOWORD(w);
		if (HIWORD(w) == EN_CHANGE && id >= 100 && id < 103) { check(id - 100); return 0; }
		if (HIWORD(w) != BN_CLICKED) return 0;
		if (id >= 110 && id < 113) pick(id - 110);
		else if (id == 120) { for (int i = 0; i < 3; i++) check(i); if (IsWindowEnabled(b_install)) start_work(); }
		else if (id == 121) music = !music;
		else if (id == 122) { if (page == P_FAIL) show_page(P_CHOOSE); else game_folder(); }
		else if (id == 124) ShowWindow(h, SW_MINIMIZE);
		else if (id == 123 || id == 125 || id == IDCANCEL) SendMessageW(h, WM_CLOSE, 0, 0);
		else if (id == IDOK && page == P_CHOOSE && IsWindowEnabled(b_install)) SendMessageW(h, WM_COMMAND, 120, 0);
		return 0;
	}
	case WM_LINE: got_line((const char *)l); free((void *)l); return 0;
	case WM_ENDED: ended((int)w); return 0;
	case WM_CLOSE: if (may_close()) DestroyWindow(h); return 0;
	case WM_DESTROY: PostQuitMessage(0); return 0;
	}
	return DefWindowProcW(h, m, w, l);
}

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE prev, PWSTR args, int show) {
	int argc;
	WCHAR **argv = CommandLineToArgvW(GetCommandLineW(), &argc);
	(void)prev; (void)args; (void)show;
	if (argc < 3) return 1;
	wcsncpy(work, argv[1], MAX_PATH - 60);
	wcsncpy(version, argv[2], 31);
	SetProcessDPIAware();
	CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);
	DWORD n;
	AddFontMemResourceEx((void *)font_regular, sizeof font_regular, NULL, &n);
	AddFontMemResourceEx((void *)font_bold, sizeof font_bold, NULL, &n);
	HDC dc = GetDC(NULL);
	int dpi = GetDeviceCaps(dc, LOGPIXELSX);
	RECT wa;
	SystemParametersInfoW(SPI_GETWORKAREA, 0, &wa, 0);
	K = 2 * dpi / 96.f;
	if (K > 2 && dpi <= 144) K = 3;                               // whole numbers keep the pixels square
	else K = floorf(K + .5f);
	while (K > 1 && (W * K > wa.right - wa.left || H * K > wa.bottom - wa.top)) K--;
	WW = S(W); WH = S(H);
	back_dc = CreateCompatibleDC(dc);
	back_bmp = CreateCompatibleBitmap(dc, WW, WH);
	SelectObject(back_dc, back_bmp);
	ReleaseDC(NULL, dc);
	make_fonts();
	WNDCLASSEXW wc = { sizeof wc, CS_DROPSHADOW, proc, 0, 0, inst, LoadIconW(inst, MAKEINTRESOURCEW(1)), LoadCursor(NULL, IDC_ARROW), NULL, NULL, L"TerrariaWiiSetup", LoadIconW(inst, MAKEINTRESOURCEW(1)) };
	RegisterClassExW(&wc);
	win = CreateWindowExW(WS_EX_APPWINDOW | WS_EX_CONTROLPARENT, wc.lpszClassName, L"Terraria Wii Setup", WS_POPUP | WS_SYSMENU | WS_MINIMIZEBOX | WS_CLIPCHILDREN,
	                      (wa.left + wa.right - WW) / 2, (wa.top + wa.bottom - WH) / 2, WW, WH, NULL, NULL, inst, NULL);
	for (int i = 0; i < 3; i++) {
		edits[i] = CreateWindowExW(0, L"EDIT", L"", WS_CHILD | WS_TABSTOP | WS_VISIBLE | ES_AUTOHSCROLL, 0, 0, 1, 1, win, (HMENU)(INT_PTR)(100 + i), inst, NULL);
		edit_proc = (WNDPROC)SetWindowLongPtrW(edits[i], GWLP_WNDPROC, (LONG_PTR)ed_proc);
		SendMessageW(edits[i], WM_SETFONT, (WPARAM)fonts[F_BODY], TRUE);
		SendMessageW(edits[i], EM_SETLIMITTEXT, MAX_PATH - 4, 0);
		Box b = edit_box(i);
		b.y += 1.5f; b.h -= 3;
		place(edits[i], b);
		DragAcceptFiles(edits[i], TRUE);
		browse[i] = button(L"Browse", browse_box(i), 110 + i);
	}
	b_music = button(L"Convert the music", box_music, 121);
	b_install = button(L"Install", box_install, 120);
	b_open = button(L"Open folder", box_open, 122);
	b_close = button(L"Close", box_close, 123);
	b_min = button(L"Minimize", box_min, 124);
	b_x = button(L"Close the installer", box_x, 125);
	show_page(P_CHOOSE);
	guess_folders();
	for (int i = 0; i < 3; i++) check(i);
	SetTimer(win, 1, 33, NULL);
	SendMessageW(win, WM_TIMER, 1, 0);
	ShowWindow(win, SW_SHOWNORMAL);
	SetForegroundWindow(win);
	SetFocus(browse[0]);
	MSG msg;
	while (GetMessageW(&msg, NULL, 0, 0) > 0)
		if (!IsDialogMessageW(win, &msg)) { TranslateMessage(&msg); DispatchMessageW(&msg); }
	if (art_job) { TerminateProcess(art_job, 1); WaitForSingleObject(art_job, 3000); }
	if (job) { TerminateJobObject(job, 1); CloseHandle(job); if (child) WaitForSingleObject(child, 5000); }
	return page == P_DONE ? 0 : 1;
}
