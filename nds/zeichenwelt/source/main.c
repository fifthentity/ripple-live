// Zeichenwelt
// Draw your own hero, enemy, blocks and projectile, choose abilities,
// build a world of three levels and play through it.
// Homebrew for Nintendo DS / DS Lite. Worlds are saved to /zeichenwelt/.

#include <nds.h>
#include <fat.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <stddef.h>
#include "font.h"

#ifndef SAVE_DIR
#define SAVE_DIR "/zeichenwelt"
#endif

// ---------------------------------------------------------------------------
// Basics
// ---------------------------------------------------------------------------
#define W  256
#define H  192
#define TS 16                 // tile size in pixels
#define LW 128                // level width in tiles
#define LH 12                 // level height in tiles (= one screen)
#define NLEV 3                // levels per world
#define C(r, g, b) ((u16)((r) | ((g) << 5) | ((b) << 10) | 0x8000))

static inline int clampi(int v, int lo, int hi) { return v < lo ? lo : (v > hi ? hi : v); }
static inline int iabs(int v) { return v < 0 ? -v : v; }
static u32 rngState = 0xC0FFEE;
static inline u32 rnd(void) { rngState = rngState * 1664525u + 1013904223u; return rngState >> 8; }

enum { T_EMPTY, T_GROUND, T_BRICK, T_PLATFORM, T_SPIKES, T_COIN, T_SPRING, T_ENEMY, T_START, T_GOAL,
       T_ICE, T_LAVA, T_CHECK, T_DECO1, T_DECO2, T_DECO3, T_COUNT };
static const char* tileNames[T_COUNT] = {
	"RADIERER", "ERDE", "STEIN", "PLATTFORM", "STACHELN", "M\x82NZE", "FEDER", "GEGNER", "START", "ZIEL",
	"EIS", "LAVA", "FAHNE", "DEKO 1", "DEKO 2", "DEKO 3"
};
#define T_GRASS    T_COUNT        // extra graphic: ground with grass on top
#define NTILES     (T_COUNT + 1)
#define T_CHECK_ON (T_COUNT + 1)  // play map only: activated checkpoint
#define T_FLYER    (T_COUNT + 2)  // flying enemy (added in version 3)
#define T_HOPPER   (T_COUNT + 3)  // jumping enemy (added in version 3)
#define T_IDS      (T_COUNT + 4)
static inline bool validTile(int t) { return t < T_COUNT || t == T_FLYER || t == T_HOPPER; }
static const char* tileName(int t) { return t < T_COUNT ? tileNames[t] : t == T_FLYER ? "FLIEGER" : "H\x82PFER"; }

// sprite sizes
#define HW 16                     // hero 16x24
#define HH 24
#define HFRAMES 4
#define EFRAMES 2
#define SS 8                      // projectile 8x8

enum { AB_SPEED, AB_JUMP, AB_AIRJUMPS, AB_GLIDE, AB_HEARTS, AB_MAGNET, AB_THROW, AB_GRAVITY, AB_ENEMY, AB_COUNT };
#define NABIL 10

// Everything that makes up a world. Saved to the SD card as one file.
typedef struct {
	char magic[4];
	u8 ver, lw, lh, nl;
	u8 theme[NLEV];
	u8 abil[NABIL];
	u8 pad[3];
	u16 pal[16];
	u16 hero[HFRAMES][HW * HH];
	u16 enemy[EFRAMES][TS * TS];
	u16 shot[SS * SS];
	u16 tiles[NTILES][TS * TS];
	u8 lvl[NLEV][LH][LW];
	struct { u8 song[NLEV], vol, tempo, duty, mel[32], res[10]; } mus;   // added in version 2
	u16 enemy2[2][EFRAMES][TS * TS];                                    // added in version 3: flyer, hopper
} World;
#define WORLD_V1_SIZE offsetof(World, mus)
#define WORLD_V2_SIZE offsetof(World, enemy2)
#define SONG_CUSTOM 100           // song number of the player's own melody
static World wd;
static int curLevel = 0;
#define level   (wd.lvl[curLevel])
#define tileGfx (wd.tiles)

static u8 play[LH][LW];           // working copy while playing

enum { ST_TITLE, ST_EDIT, ST_PALETTE, ST_MENU, ST_PAINT, ST_ABIL, ST_MUSIC, ST_MELODY, ST_PLAY, ST_WIN };
static int state = ST_TITLE;
static int frameCount = 0;
static bool dirty = false;        // world changed since last save/load

// ---------------------------------------------------------------------------
// Drawing helpers (16-bit bitmaps, 256 px wide)
// ---------------------------------------------------------------------------
static u16 top[W * H] __attribute__((aligned(32)));   // top screen (RAM)
static u16 bot[W * H] __attribute__((aligned(32)));   // bottom screen (RAM)
static u16 sky[W * H] __attribute__((aligned(32)));   // static sky backdrop

static inline void pset(u16* b, int x, int y, u16 c) {
	if ((unsigned)x < W && (unsigned)y < H) b[y * W + x] = c;
}
static void fillRect(u16* b, int x, int y, int w, int h, u16 c) {
	int x0 = clampi(x, 0, W), x1 = clampi(x + w, 0, W), y0 = clampi(y, 0, H), y1 = clampi(y + h, 0, H);
	for (int yy = y0; yy < y1; yy++) {
		u16* row = b + yy * W;
		for (int xx = x0; xx < x1; xx++) row[xx] = c;
	}
}
static void rectOutline(u16* b, int x, int y, int w, int h, u16 c) {
	fillRect(b, x, y, w, 1, c); fillRect(b, x, y + h - 1, w, 1, c);
	fillRect(b, x, y, 1, h, c); fillRect(b, x + w - 1, y, 1, h, c);
}
static inline u16 scaleCol(u16 a, int s) {
	int r = clampi(((a & 31) * s) >> 8, 0, 31), g = clampi((((a >> 5) & 31) * s) >> 8, 0, 31), bl = clampi((((a >> 10) & 31) * s) >> 8, 0, 31);
	return r | (g << 5) | (bl << 10) | 0x8000;
}
static void darkenRect(u16* b, int x, int y, int w, int h, int s) {
	int x0 = clampi(x, 0, W), x1 = clampi(x + w, 0, W), y0 = clampi(y, 0, H), y1 = clampi(y + h, 0, H);
	for (int yy = y0; yy < y1; yy++)
		for (int xx = x0; xx < x1; xx++) b[yy * W + xx] = scaleCol(b[yy * W + xx], s);
}
static int textWidth(const char* s, int scale) { return (int)strlen(s) * 6 * scale - scale; }
static void drawText(u16* b, int x, int y, const char* s, u16 c, int scale) {
	for (; *s; s++, x += 6 * scale) {
		unsigned ch = (unsigned char)*s;
		if (ch >= FONT_CHARS) continue;
		const unsigned char* g = font5x7[ch];
		for (int r = 0; r < 7; r++)
			for (int k = 0; k < 5; k++)
				if (g[r] & (0x10 >> k)) {
					if (scale == 1) pset(b, x + k, y + r, c);
					else fillRect(b, x + k * scale, y + r * scale, scale, scale, c);
				}
	}
}
static void drawTextShadow(u16* b, int x, int y, const char* s, u16 c, int scale) {
	drawText(b, x + scale, y + scale, s, C(0, 0, 0), scale);
	drawText(b, x, y, s, c, scale);
}
static void drawTextCentered(u16* b, int cx, int y, const char* s, u16 c, int scale) {
	drawTextShadow(b, cx - textWidth(s, scale) / 2, y, s, c, scale);
}

// sprite with transparency (0), optional scale and horizontal flip
static void blitSpr(u16* b, const u16* g, int w, int h, int sx, int sy, int s, bool flip) {
	for (int y = 0; y < h; y++)
		for (int x = 0; x < w; x++) {
			u16 c = g[y * w + (flip ? w - 1 - x : x)];
			if (!c) continue;
			if (s == 1) pset(b, sx + x, sy + y, c);
			else fillRect(b, sx + x * s, sy + y * s, s, s, c);
		}
}
static void blitTile(u16* b, const u16* g, int sx, int sy) {
	for (int y = 0; y < TS; y++) {
		int yy = sy + y;
		if ((unsigned)yy >= H) continue;
		for (int x = 0; x < TS; x++) {
			int xx = sx + x;
			u16 c = g[y * TS + x];
			if (c && (unsigned)xx < W) b[yy * W + xx] = c;
		}
	}
}
// squashed sprite (defeated enemy): every third row, sitting on the bottom
static void blitSquash(u16* b, const u16* g, int sx, int sy, bool flip) {
	for (int k = 0; k < 6; k++)
		for (int x = 0; x < TS; x++) {
			u16 c = g[(k * 3) * TS + (flip ? TS - 1 - x : x)];
			if (c) pset(b, sx + x, sy + 10 + k, c);
		}
}
static void drawHeart(u16* b, int x, int y, int s, bool full) {
	static const char* hp[6] = { ".XX.XX.", "XXXXXXX", "XXXXXXX", ".XXXXX.", "..XXX..", "...X..." };
	for (int r = 0; r < 6; r++)
		for (int k = 0; k < 7; k++)
			if (hp[r][k] == 'X') {
				u16 c = full ? (r == 1 && k == 1 ? C(31, 22, 22) : C(31, 4, 6)) : C(8, 4, 6);
				fillRect(b, x + k * s, y + r * s, s, s, c);
			}
}

// ---------------------------------------------------------------------------
// Backgrounds (themes)
// ---------------------------------------------------------------------------
static s16 hillFar[512], hillNear[512];
#define THEMES 6
enum { TH_MEADOW, TH_EVENING, TH_NIGHT, TH_SNOW, TH_CAVE, TH_RETRO };
static const char* themeNames[THEMES] = { "WIESE", "ABEND", "NACHT", "SCHNEE", "H\x81HLE", "RETRO 80" };
typedef struct { u8 top[3], bot[3]; u16 cloudA, cloudB, hillFar, hillNear; bool clouds; } Theme;
static const Theme themes[THEMES] = {
	{ {8,16,29}, {20,26,31}, C(31,31,31), C(26,28,31), C(12,22,22), C(7,18,12), true },
	{ {10,6,20}, {31,16,8}, C(31,20,14), C(26,12,14), C(16,8,16), C(9,4,10), true },
	{ {1,2,8}, {6,8,18}, C(8,10,18), C(6,7,14), C(4,6,12), C(2,4,8), true },
	{ {16,22,30}, {28,30,31}, C(31,31,31), C(26,28,31), C(24,28,31), C(20,24,28), true },
	{ {3,2,2}, {8,6,5}, 0, 0, C(10,8,7), C(6,5,4), false },
	{ {2,0,8}, {24,4,20}, 0, 0, C(12,0,20), C(6,0,12), false },
};
static int theme = 0;
#define TH (&themes[theme])

static void buildBackground(void) {
	for (int y = 0; y < H; y++) {
		u16 c = C(TH->top[0] + (TH->bot[0] - TH->top[0]) * y / H, TH->top[1] + (TH->bot[1] - TH->top[1]) * y / H, TH->top[2] + (TH->bot[2] - TH->top[2]) * y / H);
		for (int x = 0; x < W; x++) sky[y * W + x] = c;
	}
	static const s16 clouds[][3] = { { 30, 22, 14 }, { 52, 18, 10 }, { 140, 40, 16 }, { 162, 36, 11 }, { 220, 16, 12 }, { 96, 60, 8 } };
	if (TH->clouds)
		for (unsigned i = 0; i < sizeof clouds / sizeof *clouds; i++) {
			int cx = clouds[i][0], cy = clouds[i][1], r = clouds[i][2];
			for (int y = -r; y <= r; y++)
				for (int x = -2 * r; x <= 2 * r; x++)
					if (x * x + 4 * y * y <= 4 * r * r) pset(sky, cx + x, cy + y / 2, y < 0 ? TH->cloudA : TH->cloudB);
		}
	u32 save = rngState; rngState = 99;
	if (theme == TH_NIGHT || theme == TH_RETRO)
		for (int i = 0; i < 70; i++) { int x = rnd() % W, y = rnd() % 100, b = 14 + rnd() % 18; sky[y * W + x] = C(b, b, 31); }
	if (theme == TH_NIGHT)
		for (int y = -10; y <= 10; y++) for (int x = -10; x <= 10; x++)
			if (x * x + y * y <= 100 && (x - 4) * (x - 4) + (y - 2) * (y - 2) > 64) pset(sky, 206 + x, 30 + y, C(30, 30, 22));
	if (theme == TH_RETRO)
		for (int y = -36; y <= 36; y++) {
			if (y > 0 && ((y >> 2) & 1)) continue;
			int hw = 0; while ((hw + 1) * (hw + 1) + y * y <= 36 * 36) hw++;
			u16 c = C(31, 28 - (y + 36) * 20 / 72, 6 + (y + 36) * 14 / 72);
			for (int x = -hw; x <= hw; x++) pset(sky, 128 + x, 96 + y, c);
		}
	if (theme == TH_CAVE)
		for (int k = 0; k < 18; k++) {
			int x0 = k * 15 + rnd() % 8, len = 12 + rnd() % 34, w = 4 + rnd() % 5;
			for (int y = 0; y < len; y++) { int hw = w - (y * w) / len; for (int x = -hw; x <= hw; x++) pset(sky, x0 + x, y, C(12, 9, 7)); }
		}
	rngState = save;
	for (int x = 0; x < 512; x++) {
		int a = x * 64;                                   // 512 px = 1 full circle
		hillFar[x]  = 56 + (sinLerp(a) * 14 >> 12) + (sinLerp(a * 3 + 5000) * 6 >> 12);
		hillNear[x] = 30 + (sinLerp(a * 2 + 9000) * 10 >> 12) + (sinLerp(a * 5) * 4 >> 12);
	}
}
static void applyLevelTheme(void) { theme = wd.theme[curLevel] % THEMES; buildBackground(); }

// ---------------------------------------------------------------------------
// Default drawings (all original). The player can repaint every one of them.
// ---------------------------------------------------------------------------
static void gpix(int t, int x, int y, u16 c) { if ((unsigned)x < TS && (unsigned)y < TS) tileGfx[t][y * TS + x] = c; }
// copy a w*h region from the top-left of the scratch screen into a sprite
static void grab(u16* dst, int w, int h) { for (int y = 0; y < h; y++) memcpy(dst + y * w, top + y * W, w * 2); }
static void outlineSprite(u16* s, int w, int h, u16 col) {
	static u16 tmp[HW * HH];
	memcpy(tmp, s, w * h * 2);
	for (int y = 0; y < h; y++)
		for (int x = 0; x < w; x++) {
			if (tmp[y * w + x]) continue;
			bool n = (x > 0 && tmp[y * w + x - 1]) || (x < w - 1 && tmp[y * w + x + 1]) ||
			         (y > 0 && tmp[(y - 1) * w + x]) || (y < h - 1 && tmp[(y + 1) * w + x]);
			if (n) s[y * w + x] = col;
		}
}

static void drawCoin(u16* b, int sx, int sy) {
	int cx = sx + 8, cy = sy + 8, r = 5;
	for (int y = -r; y <= r; y++)
		for (int x = -r; x <= r; x++) {
			int d = x * x + y * y;
			if (d > r * r) continue;
			u16 c = d > (r - 1) * (r - 1) ? C(22, 14, 0) : C(31, 26, 4);
			if (x < 0 && y < 0 && d < (r * r) / 3) c = C(31, 31, 20);
			if (x == 0 && iabs(y) < 3) c = C(24, 16, 0);
			pset(b, cx + x, cy + y, c);
		}
}

// "Blubb", the default enemy: a purple slime
static void drawBlubb(u16* b, int sx, int sy, int t) {
	int wob = (t >> 3) & 1;
	for (int y = 0; y < 10; y++) {
		int hw = y < 5 ? 3 + y : 7;
		if (y == 0) hw = 3;
		u16 c = y < 2 ? C(26, 12, 30) : C(18, 5, 22);
		fillRect(b, sx + 7 - hw - (y > 6 ? wob : 0), sy + y, hw * 2 + (y > 6 ? wob * 2 : 0), 1, c);
	}
	fillRect(b, sx + 4, sy + 3, 3, 3, C(31, 31, 31));
	fillRect(b, sx + 9, sy + 3, 3, 3, C(31, 31, 31));
	fillRect(b, sx + 6, sy + 4, 1, 2, C(0, 0, 0));
	fillRect(b, sx + 11, sy + 4, 1, 2, C(0, 0, 0));
}

// "Kritzel", the default hero: a kid with a cap and a scarf. f: 0 stand, 1/2 walk, 3 jump
static void drawKritzel(int f) {
	fillRect(top, 0, 0, HW, HH, 0);
	u16 skin = C(31, 24, 18), cap = C(4, 12, 28), shirt = C(31, 17, 4), scarf = C(28, 4, 6), pants = C(6, 8, 20), shoe = C(12, 7, 4);
	// legs and shoes
	int l0 = 5, l1 = 9, ly = 18, lh = 3;
	if (f == 1) { l0 = 3; l1 = 11; }
	if (f == 2) { l0 = 6; l1 = 8; }
	if (f == 3) { l0 = 4; l1 = 10; ly = 17; lh = 2; }
	fillRect(top, l0, ly, 2, lh, pants); fillRect(top, l1, ly, 2, lh, pants);
	fillRect(top, l0 - 1, ly + lh, 3, 2, shoe); fillRect(top, l1, ly + lh, 3, 2, shoe);
	// body, arms
	fillRect(top, 4, 12, 8, 7, shirt);
	fillRect(top, 5, 12, 6, 1, C(31, 24, 12));
	if (f == 3) { fillRect(top, 2, 8, 2, 5, skin); fillRect(top, 12, 8, 2, 5, skin); }
	else {
		int a = f == 1 ? 1 : (f == 2 ? -1 : 0);
		fillRect(top, 2, 13 + a, 2, 4, skin); fillRect(top, 12, 13 - a, 2, 4, skin);
	}
	// head with cap
	for (int y = -5; y <= 5; y++)
		for (int x = -5; x <= 5; x++)
			if (x * x + y * y <= 26) pset(top, 8 + x, 6 + y, y <= -2 ? cap : skin);
	fillRect(top, 9, 4, 6, 1, cap);
	fillRect(top, 6, 2, 2, 1, C(12, 20, 31));
	fillRect(top, 9, 6, 1, 2, C(0, 0, 0));
	fillRect(top, 12, 6, 1, 2, C(0, 0, 0));
	pset(top, 13, 8, C(31, 16, 16));
	fillRect(top, 10, 9, 2, 1, C(16, 6, 6));
	// scarf with a tail blowing back
	fillRect(top, 4, 11, 8, 2, scarf);
	fillRect(top, 2, 12, 2, 2, scarf); pset(top, 1, 14, scarf);
}

static void buildDefaultTiles(void) {
	memset(tileGfx, 0, sizeof(tileGfx));
	u32 save = rngState; rngState = 4242;
	for (int y = 0; y < TS; y++)
		for (int x = 0; x < TS; x++) {
			int n = rnd() % 10;
			u16 dirt = n == 0 ? C(12, 6, 2) : (n == 1 ? C(22, 13, 6) : C(17, 9, 4));
			gpix(T_GROUND, x, y, dirt);
			int blade = 3 + ((x * 7 + 3) % 3);
			u16 g = y < blade ? (y == 0 ? C(14, 28, 8) : C(6, 22, 5)) : (y == blade ? C(4, 15, 3) : dirt);
			gpix(T_GRASS, x, y, g);
			int row = y / 8, off = (row & 1) ? 4 : 0;
			bool mortar = (y % 8 == 7) || ((x + off) % 8 == 7);
			u16 br = mortar ? C(20, 18, 16) : ((y % 8 == 0) ? C(28, 14, 8) : C(23, 9, 5));
			gpix(T_BRICK, x, y, br);
		}
	rngState = save;
	for (int x = 0; x < TS; x++)
		for (int y = 0; y < 6; y++) {
			u16 c = (y == 0) ? C(29, 21, 11) : (y == 5 ? C(12, 7, 3) : C(24, 15, 7));
			if (x == 0 || x == 15) c = C(12, 7, 3);
			if (y > 0 && y < 5 && (x == 5 || x == 11)) c = C(17, 10, 4);
			gpix(T_PLATFORM, x, y, c);
		}
	for (int s = 0; s < 4; s++)
		for (int y = 0; y < 8; y++) {
			int hw = (y + 1) / 2;
			for (int x = -hw; x <= hw - 1; x++) gpix(T_SPIKES, s * 4 + 2 + x, 8 + y, x < 0 ? C(28, 28, 30) : C(16, 16, 20));
		}
	for (int x = 2; x < 14; x++) { gpix(T_SPRING, x, 14, C(10, 10, 12)); gpix(T_SPRING, x, 15, C(6, 6, 8)); }
	for (int y = 6; y < 14; y++)
		for (int x = 4; x < 12; x++)
			if (((y + (x > 7 ? 1 : 0)) & 1) == 0) gpix(T_SPRING, x, y, (y & 2) ? C(22, 22, 24) : C(14, 14, 18));
	for (int x = 1; x < 15; x++) for (int y = 3; y < 6; y++) gpix(T_SPRING, x, y, y == 3 ? C(31, 12, 12) : C(24, 4, 4));
	for (int x = 2; x < 14; x++) { gpix(T_START, x, 14, C(4, 24, 8)); gpix(T_START, x, 15, C(2, 14, 4)); }
	for (int y = 2; y < 12; y++) {
		int hw = y < 7 ? (y - 2) : 2;
		for (int x = 8 - hw; x <= 7 + hw; x++) gpix(T_START, x, y, C(10, 31, 12));
	}
	for (int y = 1; y < 16; y++) { gpix(T_GOAL, 3, y, C(26, 26, 28)); gpix(T_GOAL, 4, y, C(16, 16, 20)); }
	for (int x = 2; x < 6; x++) gpix(T_GOAL, x, 0, C(31, 28, 6));
	for (int y = 2; y < 10; y++) {
		int len = 10 - iabs(y - 6) * 2;
		for (int x = 5; x < 5 + len; x++) gpix(T_GOAL, x, y, (x + y) & 1 ? C(4, 26, 31) : C(2, 18, 28));
	}
	for (int y = 0; y < TS; y++)
		for (int x = 0; x < TS; x++) {
			u16 c = C(18, 26, 31);
			if (((x + y) % 7) == 0 && x > 1 && x < 14 && y > 1 && y < 10) c = C(30, 31, 31);
			if (y == 0) c = C(28, 31, 31);
			if (y == 15 || x == 15) c = C(10, 18, 26);
			gpix(T_ICE, x, y, c);
			int wave = (x / 4) & 1;
			u16 l = y < 2 + wave ? 0 : (y < 5 ? C(31, 22, 2) : C(28, 8 + ((x * 3 + y * 5) % 7), 0));
			if ((x == 4 && y == 8) || (x == 11 && y == 11) || (x == 7 && y == 13)) l = C(31, 28, 10);
			gpix(T_LAVA, x, y, l);
		}
	// checkpoint: pole with a red flag on a stone base
	for (int x = 4; x < 12; x++) { gpix(T_CHECK, x, 14, C(18, 18, 20)); gpix(T_CHECK, x, 15, C(10, 10, 12)); }
	for (int y = 1; y < 14; y++) { gpix(T_CHECK, 7, y, C(28, 26, 22)); gpix(T_CHECK, 8, y, C(18, 14, 10)); }
	for (int y = 2; y < 8; y++) for (int x = 9; x < 15 - iabs(y - 5); x++) gpix(T_CHECK, x, y, y < 4 ? C(31, 10, 8) : C(24, 4, 4));
	// deco 1: flower
	for (int y = 8; y < 16; y++) gpix(T_DECO1, 7, y, C(4, 18, 4));
	for (int x = 3; x < 7; x++) gpix(T_DECO1, x, 12 - (x - 3) / 2, C(8, 24, 6));
	for (int y = -3; y <= 3; y++) for (int x = -3; x <= 3; x++)
		if (x * x + y * y <= 10) gpix(T_DECO1, 7 + x, 5 + y, x * x + y * y <= 2 ? C(31, 28, 4) : C(31, 12, 22));
	// deco 2: bush
	for (int y = 0; y < 16; y++) for (int x = 0; x < 16; x++) {
		int d1 = (x - 4) * (x - 4) + (y - 11) * (y - 11), d2 = (x - 10) * (x - 10) + (y - 9) * (y - 9), d3 = (x - 13) * (x - 13) + (y - 12) * (y - 12);
		if (d1 <= 16 || d2 <= 25 || d3 <= 9) gpix(T_DECO2, x, y, (d2 <= 6 && y < 9) ? C(12, 26, 8) : C(4, 18, 6));
	}
	// deco 3: wooden sign with "!"
	for (int y = 9; y < 16; y++) { gpix(T_DECO3, 7, y, C(16, 10, 4)); gpix(T_DECO3, 8, y, C(12, 7, 2)); }
	for (int y = 1; y < 10; y++) for (int x = 2; x < 14; x++)
		gpix(T_DECO3, x, y, (y == 1 || y == 9 || x == 2 || x == 13) ? C(14, 8, 3) : C(27, 19, 10));
	for (int y = 3; y < 6; y++) gpix(T_DECO3, 7, y, C(8, 4, 2));
	gpix(T_DECO3, 7, 7, C(8, 4, 2));
	// coin
	fillRect(top, 0, 0, TS, TS, 0);
	drawCoin(top, 0, 0);
	grab(tileGfx[T_COIN], TS, TS);
}

// "Flatter" (flyer, wings up/down) and "Hopsi" (hopper, squashed/stretched)
static void buildDefaultEnemy2(World* w) {
	for (int f = 0; f < EFRAMES; f++) {
		fillRect(top, 0, 0, TS, TS, 0);
		for (int y = -5; y <= 5; y++) for (int x = -5; x <= 5; x++)
			if (x * x + y * y <= 22) pset(top, 8 + x, 9 + y, y < -2 ? C(20, 30, 10) : C(10, 24, 6));
		for (int k = 0; k < 5; k++) {
			int wy = f == 0 ? 6 - k : 8 + k / 2;
			fillRect(top, 1 + k / 2, wy, 3, 2, C(24, 28, 31)); fillRect(top, 12 - k / 2, wy, 3, 2, C(24, 28, 31));
		}
		fillRect(top, 8, 7, 4, 4, C(31, 31, 31)); fillRect(top, 10, 8, 2, 2, C(0, 0, 0));
		pset(top, 13, 11, C(31, 20, 4)); pset(top, 14, 11, C(31, 20, 4));
		grab(w->enemy2[0][f], TS, TS); outlineSprite(w->enemy2[0][f], TS, TS, C(2, 6, 2));
		fillRect(top, 0, 0, TS, TS, 0);
		int rx = f == 0 ? 6 : 4, ry = f == 0 ? 4 : 6, cy = f == 0 ? 10 : 8;
		for (int y = -ry; y <= ry; y++) for (int x = -rx; x <= rx; x++)
			if (x * x * ry * ry + y * y * rx * rx <= rx * rx * ry * ry) pset(top, 8 + x, cy + y, (x < 0 && y < 0) ? C(31, 14, 12) : C(26, 4, 6));
		fillRect(top, 4, cy + ry + 1, 3, 1, C(31, 24, 4)); fillRect(top, 10, cy + ry + 1, 3, 1, C(31, 24, 4));
		fillRect(top, 6, cy - 1, 2, 2, C(31, 31, 31)); fillRect(top, 10, cy - 1, 2, 2, C(31, 31, 31));
		pset(top, 7, cy, C(0, 0, 0)); pset(top, 11, cy, C(0, 0, 0));
		grab(w->enemy2[1][f], TS, TS); outlineSprite(w->enemy2[1][f], TS, TS, C(8, 1, 2));
	}
}

static void buildDefaultGraphics(void) {
	buildDefaultTiles();
	for (int f = 0; f < HFRAMES; f++) { drawKritzel(f); grab(wd.hero[f], HW, HH); outlineSprite(wd.hero[f], HW, HH, C(3, 2, 4)); }
	for (int f = 0; f < EFRAMES; f++) { fillRect(top, 0, 0, TS, TS, 0); drawBlubb(top, 1, 6, f * 8); grab(wd.enemy[f], TS, TS); }
	buildDefaultEnemy2(&wd);
	for (int y = 0; y < SS; y++)              // projectile: a little star
		for (int x = 0; x < SS; x++) {
			int d = iabs(2 * x - 7) + iabs(2 * y - 7);
			wd.shot[y * SS + x] = d <= 3 ? C(31, 31, 26) : (d <= 7 ? C(31, 26, 4) : 0);
		}
}

// ---------------------------------------------------------------------------
// Default world: three levels
// ---------------------------------------------------------------------------
static void setRow(int r, int c0, int c1, int t) { for (int c = c0; c <= c1; c++) level[r][c] = t; }
static void setCol(int c, int r0, int r1, int t) { for (int r = r0; r <= r1; r++) level[r][c] = t; }
static void groundAll(void) { memset(level, 0, sizeof(level)); setRow(10, 0, LW - 1, T_GROUND); setRow(11, 0, LW - 1, T_GROUND); }
static void gap(int c0, int c1, int t) { setRow(10, c0, c1, t); setRow(11, c0, c1, t); }
static void stairsToGoal(void) {
	setCol(117, 9, 9, T_BRICK); setCol(118, 8, 9, T_BRICK); setCol(119, 7, 9, T_BRICK);
	level[9][123] = T_GOAL;
}

static void buildLevel1(void) {        // meadow: the basics
	groundAll();
	static const int gaps[][2] = { { 22, 24 }, { 47, 49 }, { 78, 80 }, { 101, 103 } };
	for (int i = 0; i < 4; i++) gap(gaps[i][0], gaps[i][1], T_EMPTY);
	level[9][2] = T_START;
	level[9][4] = T_DECO3; level[9][10] = T_DECO1; level[9][27] = T_DECO2; level[9][58] = T_DECO1; level[9][95] = T_DECO2;
	setRow(8, 5, 8, T_COIN);
	setRow(7, 12, 15, T_PLATFORM); setRow(6, 12, 15, T_COIN);
	setCol(17, 9, 9, T_BRICK); setCol(18, 8, 9, T_BRICK); setCol(19, 7, 9, T_BRICK); setCol(20, 7, 9, T_BRICK);
	setRow(5, 22, 24, T_COIN);
	level[9][14] = T_ENEMY; level[9][37] = T_ENEMY;
	setRow(9, 30, 31, T_SPIKES);
	level[9][40] = T_SPRING;
	setRow(2, 41, 47, T_PLATFORM); setRow(1, 42, 45, T_COIN);
	level[9][52] = T_CHECK;
	setRow(7, 54, 58, T_BRICK); setRow(6, 54, 58, T_COIN);
	level[9][61] = T_ENEMY;
	level[4][88] = T_FLYER;
	setRow(9, 64, 66, T_SPIKES); setRow(8, 63, 67, T_PLATFORM);
	setCol(70, 8, 9, T_BRICK); setCol(73, 7, 9, T_BRICK);
	setRow(6, 77, 81, T_COIN);
	level[9][85] = T_ENEMY; level[9][90] = T_ENEMY;
	setRow(8, 94, 96, T_PLATFORM); setRow(6, 97, 99, T_PLATFORM); setRow(4, 100, 102, T_PLATFORM);
	setRow(3, 100, 102, T_COIN);
	level[9][108] = T_SPRING; setCol(108, 2, 5, T_COIN);
	stairsToGoal();
}

static void buildLevel2(void) {        // cave: ice and lava
	groundAll();
	setRow(0, 0, LW - 1, T_BRICK);
	level[9][2] = T_START; level[9][5] = T_DECO3;
	setRow(8, 6, 9, T_COIN);
	setCol(12, 9, 9, T_BRICK); setCol(13, 8, 9, T_BRICK);
	gap(19, 21, T_LAVA);
	level[9][25] = T_ENEMY;
	setRow(10, 28, 37, T_ICE); setRow(8, 28, 34, T_COIN);
	gap(40, 42, T_LAVA);
	level[9][46] = T_SPRING; setCol(46, 4, 7, T_COIN);
	setRow(3, 48, 54, T_PLATFORM); setRow(2, 49, 53, T_COIN);
	level[9][60] = T_CHECK;
	setRow(9, 64, 65, T_SPIKES);
	gap(70, 72, T_LAVA);
	level[9][78] = T_ENEMY;
	level[9][86] = T_HOPPER;
	setRow(7, 88, 91, T_PLATFORM); setRow(6, 88, 91, T_COIN);
	gap(96, 98, T_LAVA);
	setRow(10, 100, 112, T_ICE); setRow(7, 102, 110, T_COIN);
	level[9][107] = T_ENEMY;
	stairsToGoal();
}

static void buildLevel3(void) {        // evening: a path of platforms
	groundAll();
	gap(15, 18, T_EMPTY); gap(31, 37, T_EMPTY); gap(51, 57, T_EMPTY); gap(71, 77, T_EMPTY); gap(91, 98, T_EMPTY);
	level[9][2] = T_START;
	level[9][4] = T_DECO1; level[9][8] = T_DECO2; level[9][21] = T_DECO1; level[9][46] = T_DECO2; level[9][101] = T_DECO1;
	setRow(8, 16, 17, T_PLATFORM);
	setRow(6, 20, 23, T_COIN);
	level[9][25] = T_ENEMY;
	setRow(8, 32, 33, T_PLATFORM); setRow(7, 35, 36, T_PLATFORM); setRow(5, 32, 36, T_COIN);
	level[9][40] = T_CHECK;
	level[9][44] = T_ENEMY;
	level[9][50] = T_SPRING; setRow(4, 53, 56, T_PLATFORM); setRow(3, 53, 56, T_COIN);
	setRow(9, 62, 63, T_SPIKES);
	level[9][66] = T_HOPPER;
	level[4][74] = T_FLYER; level[3][95] = T_FLYER;
	setRow(8, 72, 73, T_PLATFORM); setRow(8, 75, 76, T_PLATFORM); setRow(6, 72, 76, T_COIN);
	level[9][80] = T_CHECK;
	level[9][85] = T_ENEMY;
	setRow(7, 92, 94, T_PLATFORM); setRow(8, 96, 97, T_PLATFORM); setRow(5, 92, 97, T_COIN);
	setRow(9, 105, 106, T_SPIKES);
	level[9][110] = T_ENEMY;
	setRow(7, 112, 115, T_COIN);
	stairsToGoal();
}

static const u16 defaultPal[16] = {
	C(0, 0, 0), C(31, 31, 31), C(16, 16, 18), C(26, 26, 28), C(31, 24, 18), C(20, 12, 6), C(10, 6, 4), C(31, 4, 4),
	C(31, 16, 2), C(31, 28, 4), C(8, 26, 6), C(2, 14, 4), C(6, 24, 31), C(4, 8, 28), C(18, 6, 28), C(31, 12, 24)
};
static const u8 defaultAbil[NABIL] = { 3, 3, 0, 0, 3, 0, 1, 1, 2, 0 };

static void setHeader(void) {
	memcpy(wd.magic, "ZWLT", 4); wd.ver = 3; wd.lw = LW; wd.lh = LH; wd.nl = NLEV;
}
static void defaultMusic(World* w) {
	static const u8 mel[32] = { 6, 0, 7, 0, 8, 0, 9, 8, 7, 0, 6, 0, 4, 0, 0, 0, 6, 0, 7, 0, 8, 0, 10, 9, 8, 0, 7, 0, 6, 0, 0, 0 };
	memset(&w->mus, 0, sizeof(w->mus));
	for (int l = 0; l < NLEV; l++) w->mus.song[l] = w->theme[l] == TH_CAVE ? 5 : w->theme[l] == TH_EVENING ? 2 : w->theme[l] == TH_NIGHT ? 3 : w->theme[l] == TH_SNOW ? 4 : w->theme[l] == TH_RETRO ? 6 : 1;
	w->mus.vol = 3; w->mus.tempo = 5; w->mus.duty = 1;
	memcpy(w->mus.mel, mel, 32);
}
static void buildDefaultWorld(void) {
	memset(&wd, 0, sizeof(wd));
	setHeader();
	memcpy(wd.pal, defaultPal, sizeof(defaultPal));
	memcpy(wd.abil, defaultAbil, sizeof(defaultAbil));
	buildDefaultGraphics();
	int keep = curLevel;
	curLevel = 0; buildLevel1(); wd.theme[0] = TH_MEADOW;
	curLevel = 1; buildLevel2(); wd.theme[1] = TH_CAVE;
	curLevel = 2; buildLevel3(); wd.theme[2] = TH_EVENING;
	curLevel = keep;
	defaultMusic(&wd);
}
static void blankLevels(void) {
	for (int l = 0; l < NLEV; l++) {
		int keep = curLevel; curLevel = l;
		groundAll(); level[9][2] = T_START; level[9][123] = T_GOAL;
		curLevel = keep;
	}
}

// ---------------------------------------------------------------------------
// Scene rendering
// ---------------------------------------------------------------------------
static void drawHills(u16* b, int camX) {
	for (int x = 0; x < W; x++) {
		int hf = hillFar[(x + camX / 4) & 511], hn = hillNear[(x + camX / 2) & 511];
		for (int y = H - hf; y < H; y++) b[y * W + x] = TH->hillFar;
		for (int y = H - hn; y < H; y++) b[y * W + x] = TH->hillNear;
	}
}

static void renderScene(u16* b, u8 (*map)[LW], int camX, bool editor) {
	memcpy(b, sky, sizeof(sky));
	drawHills(b, camX);
	int c0 = camX / TS, ox = camX % TS;
	for (int r = 0; r < LH; r++)
		for (int i = 0; i <= W / TS; i++) {
			int c = c0 + i;
			if (c >= LW) break;
			int t = map[r][c];
			int sx = i * TS - ox, sy = r * TS;
			switch (t) {
				case T_EMPTY: break;
				case T_GROUND: blitTile(b, tileGfx[(r == 0 || map[r - 1][c] != T_GROUND) ? T_GRASS : T_GROUND], sx, sy); break;
				case T_COIN: blitTile(b, tileGfx[T_COIN], sx, sy + (editor ? 0 : (sinLerp((frameCount * 500 + c * 4000) & 32767) * 2 >> 12))); break;
				case T_ENEMY: if (editor) blitSpr(b, wd.enemy[0], TS, TS, sx, sy, 1, false); break;
				case T_FLYER: if (editor) blitSpr(b, wd.enemy2[0][0], TS, TS, sx, sy, 1, false); break;
				case T_HOPPER: if (editor) blitSpr(b, wd.enemy2[1][0], TS, TS, sx, sy, 1, false); break;
				case T_START: if (editor) blitTile(b, tileGfx[T_START], sx, sy); break;
				case T_CHECK_ON: {
					blitTile(b, tileGfx[T_CHECK], sx, sy);
					for (int k = 0; k < 4; k++) {
						int a = (frameCount * 600 + k * 8192) & 32767;
						pset(b, sx + 8 + (cosLerp(a) * 9 >> 12), sy + 6 + (sinLerp(a) * 6 >> 12), C(31, 31, 12));
					}
					break;
				}
				default: if (t < NTILES) blitTile(b, tileGfx[t], sx, sy); break;
			}
		}
	if (editor) {
		for (int y = 0; y < H; y += 2)
			for (int x = TS - ox; x < W; x += TS) b[y * W + x] = scaleCol(b[y * W + x], 150);
		for (int y = TS; y < H; y += TS)
			for (int x = 0; x < W; x += 2) b[y * W + x] = scaleCol(b[y * W + x], 150);
	}
}

// average colour of a drawing (for the mini map)
static u16 avgCol(const u16* g, int n) {
	int r = 0, gg = 0, b = 0, k = 0;
	for (int i = 0; i < n; i++) if (g[i]) { r += g[i] & 31; gg += (g[i] >> 5) & 31; b += (g[i] >> 10) & 31; k++; }
	return k ? C(r / k, gg / k, b / k) : C(16, 16, 16);
}
static void drawMinimap(u16* b, u8 (*map)[LW], int x0, int y0, int viewX) {
	u16 cols[T_IDS];
	cols[T_FLYER] = avgCol(wd.enemy2[0][0], TS * TS); cols[T_HOPPER] = avgCol(wd.enemy2[1][0], TS * TS);
	for (int t = 0; t < NTILES; t++) cols[t] = avgCol(tileGfx[t], TS * TS);
	cols[T_ENEMY] = avgCol(wd.enemy[0], TS * TS);
	cols[T_START] = C(8, 31, 10);
	cols[T_CHECK_ON] = cols[T_CHECK];
	fillRect(b, x0 - 1, y0 - 1, LW * 2 + 2, LH * 2 + 2, C(20, 20, 26));
	for (int r = 0; r < LH; r++)
		for (int c = 0; c < LW; c++) {
			int t = map[r][c];
			u16 col = t ? cols[t < T_IDS ? t : 0] : C(4, 7, 14);
			if (t == T_GROUND && (r == 0 || map[r - 1][c] != T_GROUND)) col = cols[T_GRASS];
			fillRect(b, x0 + c * 2, y0 + r * 2, 2, 2, col);
		}
	if (viewX >= 0) rectOutline(b, x0 + (viewX / TS) * 2 - 1, y0 - 2, (W / TS) * 2 + 2, LH * 2 + 4, C(31, 31, 31));
}

// backdrop with a strip of the player's own blocks; optionally hero and enemy walking along
static void renderShowcase(u16* b, bool walkers) {
	memcpy(b, sky, sizeof(sky));
	drawHills(b, frameCount / 2);
	for (int x = 0; x < W; x += TS) { blitTile(b, tileGfx[T_GRASS], x, 160); blitTile(b, tileGfx[T_GROUND], x, 176); }
	blitTile(b, tileGfx[T_DECO1], 16, 144); blitTile(b, tileGfx[T_DECO2], 64, 144);
	blitTile(b, tileGfx[T_DECO3], 176, 144); blitTile(b, tileGfx[T_CHECK], 120, 144);
	blitTile(b, tileGfx[T_GOAL], 232, 144);
	if (!walkers) return;
	int range = W - 40, p = (frameCount / 2) % (2 * range), hx = p < range ? p : 2 * range - p;
	bool left = p >= range;
	blitSpr(b, wd.hero[1 + ((frameCount >> 3) & 1)], HW, HH, 12 + hx, 136, 1, left);
	int ep = (frameCount / 3 + 90) % (2 * range), ex = ep < range ? ep : 2 * range - ep;
	blitSpr(b, wd.enemy[(frameCount >> 3) & 1], TS, TS, 12 + ex, 144, 1, ep < range);
}

// ---------------------------------------------------------------------------
// World files
// ---------------------------------------------------------------------------
#define SLOTS 6
static bool fatOk = false;
static int slot = 0;
static int loadedSlot = -1;
static bool slotUsed[SLOTS];
static World prevWorld;                 // preview of the selected slot
static bool previewOk = false;

static void slotPath(int s, char* out) { sprintf(out, SAVE_DIR "/welt%d.zw", s + 1); }

static bool readWorldFile(int s, World* dst) {
	char path[64]; slotPath(s, path);
	FILE* f = fopen(path, "rb");
	if (!f) return false;
	size_t n = fread(dst, 1, sizeof(World), f);
	fclose(f);
	bool ok = n >= WORLD_V1_SIZE && !memcmp(dst->magic, "ZWLT", 4) && dst->lw == LW && dst->lh == LH && dst->nl == NLEV &&
	          ((dst->ver == 1 && n == WORLD_V1_SIZE) || (dst->ver == 2 && n == WORLD_V2_SIZE) || (dst->ver == 3 && n == sizeof(World)));
	if (!ok) return false;
	if (dst->ver == 1) defaultMusic(dst);          // older file: no music yet
	if (dst->ver < 3) buildDefaultEnemy2(dst);     // older file: no flyer and hopper drawings yet
	for (int l = 0; l < NLEV; l++) if (dst->mus.song[l] > SONG_CUSTOM) dst->mus.song[l] = 1;
	dst->mus.vol = clampi(dst->mus.vol, 0, 4); dst->mus.tempo = clampi(dst->mus.tempo, 1, 9); dst->mus.duty %= 3;
	for (int c = 0; c < 32; c++) if (dst->mus.mel[c] > 10) dst->mus.mel[c] = 0;
	for (int l = 0; l < NLEV; l++) {
		dst->theme[l] %= THEMES;
		for (int r = 0; r < LH; r++) for (int c = 0; c < LW; c++) if (!validTile(dst->lvl[l][r][c])) dst->lvl[l][r][c] = T_EMPTY;
	}
	return true;
}
static bool writeWorldFile(int s) {
	char path[64]; slotPath(s, path);
	FILE* f = fopen(path, "wb");
	if (!f) return false;
	setHeader();
	bool ok = fwrite(&wd, 1, sizeof(World), f) == sizeof(World);
	fclose(f);
	return ok;
}
static void scanSlots(void) {
	for (int s = 0; s < SLOTS; s++) {
		char path[64]; slotPath(s, path);
		FILE* f = fatOk ? fopen(path, "rb") : NULL;
		slotUsed[s] = f != NULL;
		if (f) fclose(f);
	}
	previewOk = fatOk && slotUsed[slot] && readWorldFile(slot, &prevWorld);
}

// ---------------------------------------------------------------------------
// Sound effects (PSG square + noise channels)
// ---------------------------------------------------------------------------
enum { SFX_NONE, SFX_JUMP, SFX_COIN, SFX_STOMP, SFX_SPRING, SFX_DEATH, SFX_WIN, SFX_CLICK, SFX_HURT, SFX_THROW, SFX_CHECK, SFX_AIR };
static int sfxType = SFX_NONE, sfxT = 0, sfxId = -1, sfxNoiseId = -1;
static void sfx(int type) {
	if (sfxId >= 0) { soundKill(sfxId); sfxId = -1; }
	if (sfxNoiseId >= 0) { soundKill(sfxNoiseId); sfxNoiseId = -1; }
	sfxType = type; sfxT = 0;
}
static void sfxTone(int hz, int vol, DutyCycle duty) {
	if (hz <= 0 || vol <= 0) { if (sfxId >= 0) { soundKill(sfxId); sfxId = -1; } return; }
	if (sfxId < 0) sfxId = soundPlayPSG(duty, hz * 8, vol, 64);      // PSG tone = timer rate / 8
	else { soundSetFreq(sfxId, hz * 8); soundSetVolume(sfxId, vol); }
}
static void sfxNoiseVol(int vol) {
	if (vol <= 0) { if (sfxNoiseId >= 0) { soundKill(sfxNoiseId); sfxNoiseId = -1; } return; }
	if (sfxNoiseId < 0) sfxNoiseId = soundPlayNoise(12000, vol, 64);
	else soundSetVolume(sfxNoiseId, vol);
}
static void sfxUpdate(void) {
	int t = sfxT++;
	switch (sfxType) {
		case SFX_JUMP:   if (t < 9) sfxTone(320 + t * 60, 70 - t * 6, DutyCycle_25); else sfxType = SFX_NONE; break;
		case SFX_AIR:    if (t < 9) sfxTone(600 + t * 90, 60 - t * 5, DutyCycle_12); else sfxType = SFX_NONE; break;
		case SFX_COIN:   if (t < 4) sfxTone(988, 70, DutyCycle_50); else if (t < 16) sfxTone(1319, 70 - (t - 4) * 5, DutyCycle_50); else sfxType = SFX_NONE; break;
		case SFX_STOMP:  if (t < 8) { sfxNoiseVol(80 - t * 10); sfxTone(220 - t * 15, 60 - t * 7, DutyCycle_50); } else sfxType = SFX_NONE; break;
		case SFX_SPRING: if (t < 18) sfxTone(200 + t * 70, 70 - t * 3, DutyCycle_12); else sfxType = SFX_NONE; break;
		case SFX_DEATH:  if (t < 36) sfxTone(700 - t * 17, 80 - t * 2, DutyCycle_50); else sfxType = SFX_NONE; break;
		case SFX_HURT:   if (t < 12) { sfxNoiseVol(60 - t * 5); sfxTone(300 - t * 12, 70 - t * 5, DutyCycle_25); } else sfxType = SFX_NONE; break;
		case SFX_THROW:  if (t < 6) sfxTone(1400 - t * 120, 50 - t * 7, DutyCycle_12); else sfxType = SFX_NONE; break;
		case SFX_CHECK:  if (t < 6) sfxTone(784, 60, DutyCycle_25); else if (t < 18) sfxTone(1175, 60 - (t - 6) * 4, DutyCycle_25); else sfxType = SFX_NONE; break;
		case SFX_WIN: {
			static const u16 notes[] = { 523, 659, 784, 1047, 784, 1047 };
			if (t < 48) sfxTone(notes[t / 8], t < 40 ? 70 : 70 - (t - 40) * 8, DutyCycle_25); else sfxType = SFX_NONE;
			break;
		}
		case SFX_CLICK:  if (t < 2) sfxTone(1800, 40, DutyCycle_50); else sfxType = SFX_NONE; break;
		default: break;
	}
	if (sfxType == SFX_NONE) { sfxTone(0, 0, DutyCycle_50); sfxNoiseVol(0); }
}

// ---------------------------------------------------------------------------
// Music: chiptune songs, composed by the program from a song number,
// or the player's own melody with automatic accompaniment.
// Voices: lead, bass and arpeggio on square channels, drums on noise.
// ---------------------------------------------------------------------------
#define SONG_STEPS 64
static const char* songNamed[7] = { "AUS", "SONNENWIESE", "ABENDROT", "STERNENLICHT", "SCHNEEFLOCKE", "TROPFSTEIN", "NEONNACHT" };
static const char* songName(int id) {
	static char buf[16];
	if (id <= 6) return songNamed[id];
	if (id == SONG_CUSTOM) return "MEINE MELODIE";
	sprintf(buf, "SONG %d", id);
	return buf;
}
// lead/bass/arp: 0 = rest, 1 = hold, otherwise MIDI note. drum: 0 none, 1 kick, 2 snare, 3 hi-hat
typedef struct { u8 lead[SONG_STEPS], bass[SONG_STEPS], arp[SONG_STEPS], drum[SONG_STEPS]; int len, stepFrames, duty; } Song;
static Song song;
static int songId = -1, songStep = 0, stepTimer = 0, songBeats = 0;
static int mLead = -1, mBass = -1, mArp = -1, mNoise = -1;
static int envLead, envBass, envArp, envDrum, drumDecay, noteLead, noteBass, noteArp;
static u16 midiHz[128];

static void initMidi(void) {
	float f = 8.1758f;
	for (int n = 0; n < 128; n++) { midiHz[n] = (u16)(f + 0.5f); f *= 1.0594631f; }
}

static const s8 scales[4][7] = { { 0, 2, 4, 5, 7, 9, 11 }, { 0, 2, 3, 5, 7, 8, 10 }, { 0, 2, 3, 5, 7, 9, 10 }, { 0, 2, 4, 5, 7, 9, 10 } };
typedef struct { u8 scale, tonic, frames, drums, arp, duty, penta; } Style;
static const Style styles[6] = {
	{ 0, 60, 8, 2, 1, 1, 0 },   // SONNENWIESE: major, bouncy
	{ 3, 62, 10, 1, 0, 3, 0 },  // ABENDROT: mixolydian, relaxed
	{ 1, 57, 11, 0, 1, 0, 0 },  // STERNENLICHT: minor, calm
	{ 0, 65, 9, 1, 1, 0, 1 },   // SCHNEEFLOCKE: major pentatonic, bright
	{ 2, 55, 10, 1, 0, 3, 0 },  // TROPFSTEIN: dorian
	{ 1, 57, 7, 2, 1, 1, 0 },   // NEONNACHT: minor, fast
};
static int degMidi(const Style* st, int d) {
	int o = d >= 0 ? d / 7 : -((-d + 6) / 7);
	return st->tonic + scales[st->scale][d - o * 7] + 12 * o;
}

static void genSong(int id) {
	memset(&song, 0, sizeof(song));
	const Style* st = &styles[(id - 1) % 6];
	u32 save = rngState; rngState = id * 7919u + 17;
	static const s8 progMaj[4][4] = { { 0, 5, 3, 4 }, { 0, 3, 4, 0 }, { 0, 4, 5, 3 }, { 0, 3, 0, 4 } };
	static const s8 progMin[4][4] = { { 0, 5, 6, 4 }, { 0, 6, 5, 6 }, { 0, 3, 6, 0 }, { 0, 5, 3, 4 } };
	const s8* prog = (st->scale == 1 || st->scale == 2) ? progMin[rnd() % 4] : progMaj[rnd() % 4];
	song.len = SONG_STEPS; song.stepFrames = st->frames; song.duty = st->duty;
	// two rhythms; bars are played A B A C
	bool rhy[2][16];
	for (int k = 0; k < 2; k++)
		for (int s = 0; s < 16; s++) {
			int p = s == 0 ? 95 : (s % 4 == 0 ? 60 : (s % 2 == 0 ? 45 : 14));
			if (st->frames <= 7 && s % 2 == 1) p += 10;
			rhy[k][s] = (int)(rnd() % 100) < p;
		}
	int d = 7 + rnd() % 3;
	for (int bar = 0; bar < 4; bar++) {
		int root = prog[bar];
		if (bar == 2) { memcpy(song.lead + 32, song.lead, 16); continue; }
		const bool* r = rhy[bar == 1 ? 1 : 0];
		int dur = 0;
		for (int s = 0; s < 16; s++) {
			int i = bar * 16 + s;
			bool onset = r[s];
			if (bar == 3 && s >= 8) onset = s == 8;
			if (onset) {
				if (bar == 3 && s == 8) d = 7;
				else if (s % 4 == 0) {          // strong beat: a nearby chord tone, preferably a new one
					int cand[8], nc = 0;
					for (int t = d - 3; t <= d + 3 && nc < 8; t++) {
						int rel = ((t - root) % 7 + 7) % 7;
						if ((rel == 0 || rel == 2 || rel == 4) && t != d && t >= 3 && t <= 13) cand[nc++] = t;
					}
					if (nc) d = cand[rnd() % nc];
				} else {
					static const s8 steps[6] = { -2, -1, -1, 1, 1, 2 };
					d += steps[rnd() % 6];
				}
				d = clampi(d, 3, 13);
				if (st->penta && (((d % 7) + 7) % 7 == 3 || ((d % 7) + 7) % 7 == 6)) d++;
				song.lead[i] = degMidi(st, d);
				dur = bar == 3 && s == 8 ? 8 : 1 + rnd() % 3;
			} else song.lead[i] = dur-- > 0 ? 1 : 0;
		}
	}
	for (int bar = 0; bar < 4; bar++) {
		int root = prog[bar];
		int bn = degMidi(st, root) - 24, fifth = degMidi(st, root + 4) - 24;
		for (int s = 0; s < 16; s++) {
			int i = bar * 16 + s;
			if (st->frames <= 7) song.bass[i] = s % 2 == 0 ? ((s / 2) % 2 ? bn + 12 : bn) : 0;
			else if (st->drums == 0) song.bass[i] = (s == 0 || s == 8) ? bn : (s % 8 < 6 ? 1 : 0);
			else song.bass[i] = s == 0 ? bn : s == 8 ? fifth : s == 12 ? bn : (s % 4 == 1 || s % 4 == 2 ? 1 : 0);
			if (st->arp) {
				static const s8 at[4] = { 0, 2, 4, 7 };
				song.arp[i] = s % 2 == 0 ? degMidi(st, root + at[(s / 2) % 4]) : 0;
			}
			int dr = 0;
			if (st->drums == 2) dr = (s == 0 || s == 8 || (s == 10 && bar % 2)) ? 1 : (s == 4 || s == 12) ? 2 : (s % 2 == 0 ? 3 : 0);
			else if (st->drums == 1) dr = s == 0 ? 1 : s == 8 ? 2 : (s == 4 || s == 12) ? 3 : 0;
			else dr = (s == 0 || s == 8) ? 3 : 0;
			song.drum[i] = dr;
		}
	}
	rngState = save;
}

// the player's own melody: 32 steps, rows 1..10 on a pentatonic scale
static void genCustom(void) {
	int keepStep = songStep;
	memset(&song, 0, sizeof(song));
	song.len = 32; song.stepFrames = 14 - clampi(wd.mus.tempo, 1, 9); song.duty = wd.mus.duty == 0 ? 0 : wd.mus.duty == 1 ? 1 : 3;
	static const u8 pent[5] = { 0, 2, 4, 7, 9 };
	int dur = 0;
	for (int s = 0; s < 32; s++) {
		int r = wd.mus.mel[s];
		if (r) { song.lead[s] = 60 + pent[(r - 1) % 5] + 12 * ((r - 1) / 5); dur = 2; }
		else song.lead[s] = dur-- > 0 ? 1 : 0;
	}
	static const u8 roots[4] = { 36, 45, 41, 43 };     // C, A, F, G
	for (int s = 0; s < 32; s++) {
		int bn = roots[s / 8], k = s % 8;
		song.bass[s] = k == 0 ? bn : k == 4 ? bn + 7 : (k == 1 || k == 2 || k == 5) ? 1 : 0;
		song.drum[s] = k == 0 ? 1 : k == 4 ? 2 : (k % 2 == 0 ? 3 : 0);
	}
	songStep = keepStep % 32;
}

static void voice(int* id, int note, int vol, int duty, int pan) {
	if (note < 24 || vol <= 0) { if (*id >= 0) soundSetVolume(*id, 0); return; }
	u16 f = midiHz[note & 127] * 8;
	if (*id < 0) *id = soundPlayPSG(duty == 0 ? DutyCycle_12 : duty == 1 ? DutyCycle_25 : DutyCycle_50, f, vol, pan);
	else { soundSetFreq(*id, f); soundSetVolume(*id, vol); }
}
static void musicStop(void) {
	int* ids[4] = { &mLead, &mBass, &mArp, &mNoise };
	for (int k = 0; k < 4; k++) if (*ids[k] >= 0) { soundKill(*ids[k]); *ids[k] = -1; }
	songId = 0; song.len = 0;
}
static void musicStart(int id) {
	musicStop();
	songId = id;
	if (id <= 0) return;
	songStep = 0;
	if (id == SONG_CUSTOM) genCustom(); else genSong(id);
	songStep = -1; stepTimer = 0; envLead = envBass = envArp = envDrum = 0; noteLead = noteBass = noteArp = 0;
}

static void musicUpdate(int want) {
	if (want != songId) musicStart(want);
	if (!song.len) return;
	int mv = clampi(wd.mus.vol, 0, 4);
	if (--stepTimer <= 0) {
		stepTimer = song.stepFrames;
		songStep = (songStep + 1) % song.len;
		if (songStep % 4 == 0) songBeats++;
		int s = songStep;
		if (song.lead[s] > 1) { noteLead = song.lead[s]; envLead = 256; } else if (!song.lead[s]) envLead = 0;
		if (song.bass[s] > 1) { noteBass = song.bass[s]; envBass = 256; } else if (!song.bass[s]) envBass = 0;
		if (song.arp[s] > 1) { noteArp = song.arp[s]; envArp = 256; } else if (!song.arp[s]) envArp = 0;
		if (song.drum[s]) {
			static const u16 nf[4] = { 0, 1800, 9000, 30000 };
			static const u8 de[4] = { 0, 200, 170, 70 }, dd[4] = { 0, 34, 26, 24 };
			envDrum = de[song.drum[s]]; drumDecay = dd[song.drum[s]];
			if (mNoise < 0) mNoise = soundPlayNoise(nf[song.drum[s]], 0, 64);
			else soundSetFreq(mNoise, nf[song.drum[s]]);
		}
	}
	envLead -= envLead > 170 ? 6 : 0;
	envBass -= envBass > 140 ? 8 : 0;
	envArp = envArp > 12 ? envArp - 12 : 0;
	envDrum = envDrum > drumDecay ? envDrum - drumDecay : 0;
	voice(&mLead, noteLead, (12 * mv * envLead) >> 8, song.duty == 0 ? 0 : song.duty == 1 ? 1 : 2, 64);
	voice(&mBass, noteBass, (13 * mv * envBass) >> 8, 2, 64);
	voice(&mArp, noteArp, (5 * mv * envArp) >> 8, 0, 40);
	if (mNoise >= 0) soundSetVolume(mNoise, (10 * mv * envDrum) >> 8);
}

// ---------------------------------------------------------------------------
// Game
// ---------------------------------------------------------------------------
#define PW 12
#define PH 22
#define MAXE 48
#define MAXP 96
#define MAXT 4

typedef struct { s32 x, y, vx, vy; bool ground; int facing, coyote, jumpBuf, walk, jumpsLeft; } Player;
typedef struct { s32 x, y, vx, vy; bool alive, ground; int squash, type, t; s32 baseY; } Enemy;
typedef struct { s32 x, y, vx, vy; int life; u16 col; } Particle;
typedef struct { s32 x, y, vx; int life; } Throw;

static Player pl;
static Enemy en[MAXE];
static int enemyCount;
static Particle parts[MAXP];
static Throw throws[MAXT];
static int throwCool;
static int camX = 0, editX = 0;
static int coins, coinsTotal, deaths, playFrames, deathTimer;
static int springAnimTimer, springTx, springTy;
static bool springBoost, onIce;
static int hearts, invuln;
static bool cpActive; static s32 cpX, cpY;
static bool adventure; static int advCoins, advFrames;
typedef struct { int w, h, bx, by; } EBox;
static EBox ebox[3];                               // hitbox per enemy type, measured from the drawing
static const u16* enemyFrame(int type, int f) { return type == 0 ? wd.enemy[f] : wd.enemy2[type - 1][f]; }

static void spawnParticles(int x, int y, int n, u16 col, int speed) {
	for (int i = 0, k = 0; i < MAXP && k < n; i++) {
		if (parts[i].life > 0) continue;
		int a = rnd() & 32767;
		int s = speed / 2 + (rnd() % (speed / 2 + 1));
		parts[i] = (Particle){ x << 8, y << 8, (cosLerp(a) * s) >> 12, ((sinLerp(a) * s) >> 12) - 200, 20 + rnd() % 20, col };
		k++;
	}
}

static void computeEnemyBox(int type) {
	EBox* b = &ebox[type];
	int x0 = TS, y0 = TS, x1 = -1, y1 = -1;
	for (int f = 0; f < EFRAMES; f++) {
		const u16* g = enemyFrame(type, f);
		for (int y = 0; y < TS; y++)
			for (int x = 0; x < TS; x++)
				if (g[y * TS + x]) { if (x < x0) x0 = x; if (x > x1) x1 = x; if (y < y0) y0 = y; if (y > y1) y1 = y; }
	}
	if (x1 < 0) { x0 = 2; x1 = 13; y0 = 6; y1 = 15; }   // empty drawing: invisible but still there
	b->w = x1 - x0 - 1; if (b->w < 6) b->w = 6;
	b->bx = (x0 + x1 + 1) / 2 - b->w / 2;
	b->by = y0 + 1; if (y1 - b->by + 1 < 6) b->by = y1 - 5;
	b->h = y1 - b->by + 1;
}

static int enemySpeed(void) { static const int s[4] = { 0, 120, 180, 260 }; return s[clampi(wd.abil[AB_ENEMY], 1, 3)]; }

static void startPlay(void) {
	memcpy(play, level, sizeof(play));
	for (int k = 0; k < 3; k++) computeEnemyBox(k);
	enemyCount = 0; coins = 0; coinsTotal = 0; playFrames = 0; deathTimer = 0; springAnimTimer = 0;
	memset(parts, 0, sizeof(parts)); memset(throws, 0, sizeof(throws));
	springBoost = false; onIce = false; cpActive = false; invuln = 0; throwCool = 0;
	hearts = clampi(wd.abil[AB_HEARTS], 1, 5);
	pl = (Player){ 24 << 8, 0, 0, 0, false, 1, 0, 0, 0, 0 };
	for (int r = 0; r < LH; r++)
		for (int c = 0; c < LW; c++) {
			int t = play[r][c];
			if (t == T_START) { pl.x = (c * TS + 2) << 8; pl.y = (r * TS + TS - PH) << 8; play[r][c] = T_EMPTY; }
			else if (t == T_ENEMY) {
				if (enemyCount < MAXE) en[enemyCount++] = (Enemy){ (c * TS + (TS - ebox[0].w) / 2) << 8, (r * TS + TS - ebox[0].h) << 8, -enemySpeed(), 0, true, false, 0, 0, 0, 0 };
				play[r][c] = T_EMPTY;
			} else if (t == T_FLYER || t == T_HOPPER) {
				int ty = t == T_FLYER ? 1 : 2;
				s32 y = (r * TS + (ty == 1 ? (TS - ebox[1].h) / 2 : TS - ebox[2].h)) << 8;
				if (enemyCount < MAXE) en[enemyCount++] = (Enemy){ (c * TS + (TS - ebox[ty].w) / 2) << 8, y, ty == 1 ? -enemySpeed() : 0, 0, true, false, 0, ty, (c * 13) % 70, y };
				play[r][c] = T_EMPTY;
			} else if (t == T_COIN) coinsTotal++;
		}
	camX = clampi((pl.x >> 8) - 100, 0, LW * TS - W);
	state = ST_PLAY;
}

static void respawn(void) {
	pl.x = cpX; pl.y = cpY; pl.vx = pl.vy = 0; pl.facing = 1; pl.ground = false;
	hearts = clampi(wd.abil[AB_HEARTS], 1, 5); invuln = 60; springBoost = false;
}

static inline int tileAt(int tx, int ty) {
	if (tx < 0 || tx >= LW) return T_BRICK;      // level borders are walls
	if (ty < 0 || ty >= LH) return T_EMPTY;
	return play[ty][tx];
}
static inline bool isSolid(int t) { return t == T_GROUND || t == T_BRICK || t == T_SPRING || t == T_ICE; }

static void killPlayer(void) {
	if (deathTimer) return;
	deathTimer = 45;
	hearts = 0;
	sfx(SFX_DEATH);
	deaths++;
	spawnParticles((pl.x >> 8) + PW / 2, (pl.y >> 8) + PH / 2, 24, avgCol(wd.hero[0], HW * HH), 700);
	spawnParticles((pl.x >> 8) + PW / 2, (pl.y >> 8) + PH / 2, 8, C(31, 31, 31), 500);
}

static void hurtPlayer(void) {
	if (invuln || deathTimer) return;
	if (--hearts <= 0) { killPlayer(); return; }
	invuln = 90;
	sfx(SFX_HURT);
	pl.vy = -1000; pl.vx = -pl.facing * 400; pl.ground = false;
	spawnParticles((pl.x >> 8) + PW / 2, (pl.y >> 8) + 6, 8, C(31, 6, 8), 400);
}

// generic box move with tile collision; returns landing tile (or -1)
static int moveBox(s32* x, s32* y, s32* vx, s32* vy, int w, int h, bool* ground, bool* hitWall) {
	*hitWall = false;
	*x += *vx;
	int left = *x >> 8, right = (*x >> 8) + w - 1, topY = *y >> 8, bottom = (*y >> 8) + h - 1;
	if (*vx > 0) {
		int tx = right >> 4;
		for (int ty = topY >> 4; ty <= bottom >> 4; ty++)
			if (isSolid(tileAt(tx, ty))) { *x = (tx * TS - w) << 8; *vx = 0; *hitWall = true; break; }
	} else if (*vx < 0) {
		int tx = left >> 4;
		for (int ty = topY >> 4; ty <= bottom >> 4; ty++)
			if (isSolid(tileAt(tx, ty))) { *x = ((tx + 1) * TS) << 8; *vx = 0; *hitWall = true; break; }
	}
	int prevBottom = (*y >> 8) + h;
	*y += *vy;
	*ground = false;
	left = *x >> 8; right = (*x >> 8) + w - 1; topY = *y >> 8;
	int landed = -1;
	if (*vy > 0) {
		// round up: any sub-pixel overlap with the floor counts as touching it
		int ty = (((*y + 255) >> 8) + h - 1) >> 4;
		for (int tx = left >> 4; tx <= right >> 4; tx++) {
			int t = tileAt(tx, ty);
			if (isSolid(t) || (t == T_PLATFORM && prevBottom <= ty * TS)) {
				*y = (ty * TS - h) << 8; *vy = 0; *ground = true;
				if (t == T_SPRING) { landed = T_SPRING; springTx = tx; springTy = ty; }
				else if (landed < 0) landed = t;
			}
		}
	} else if (*vy < 0) {
		int ty = topY >> 4;
		for (int tx = left >> 4; tx <= right >> 4; tx++)
			if (isSolid(tileAt(tx, ty))) { *y = ((ty + 1) * TS) << 8; *vy = 0; break; }
	}
	return landed;
}

static void collectCoin(int tx, int ty) {
	play[ty][tx] = T_EMPTY; coins++; sfx(SFX_COIN);
	spawnParticles(tx * TS + 8, ty * TS + 8, 8, C(31, 28, 8), 400);
}

static int prevPlayerBottom;
static void updatePlayer(u32 held, u32 down) {
	const u8* ab = wd.abil;
	prevPlayerBottom = (pl.y >> 8) + PH;
	if (invuln) invuln--;
	bool jumpDown = down & (KEY_A | KEY_B | KEY_UP);
	bool jumpHeld = held & (KEY_A | KEY_B | KEY_UP);
	if (jumpDown) pl.jumpBuf = 6; else if (pl.jumpBuf) pl.jumpBuf--;
	int maxV = 380 + 60 * clampi(ab[AB_SPEED], 1, 5);
	if (held & KEY_Y) maxV = maxV * 3 / 2;
	int acc = pl.ground ? (onIce ? 14 : 48) : 32;
	if (held & KEY_LEFT) {
		pl.facing = -1;
		if (pl.vx > -maxV) { pl.vx -= acc; if (pl.vx < -maxV) pl.vx = -maxV; }
		else { pl.vx += 24; if (pl.vx > -maxV) pl.vx = -maxV; }      // slow down after running
	} else if (held & KEY_RIGHT) {
		pl.facing = 1;
		if (pl.vx < maxV) { pl.vx += acc; if (pl.vx > maxV) pl.vx = maxV; }
		else { pl.vx -= 24; if (pl.vx < maxV) pl.vx = maxV; }
	} else {
		int fr = pl.ground ? (onIce ? 3 : 40) : 10;
		if (pl.vx > fr) pl.vx -= fr; else if (pl.vx < -fr) pl.vx += fr; else pl.vx = 0;
	}
	static const int gravMul[3] = { 150, 256, 330 };
	int gm = gravMul[clampi(ab[AB_GRAVITY], 0, 2)];
	int jumpV = 1100 + 100 * clampi(ab[AB_JUMP], 1, 5);
	if (pl.ground) pl.jumpsLeft = clampi(ab[AB_AIRJUMPS], 0, 2);
	pl.coyote = pl.ground ? 6 : (pl.coyote ? pl.coyote - 1 : 0);
	if (pl.jumpBuf && pl.coyote) { pl.vy = -jumpV; pl.jumpBuf = 0; pl.coyote = 0; pl.ground = false; sfx(SFX_JUMP); }
	else if (jumpDown && !pl.coyote && pl.jumpsLeft > 0) {
		pl.vy = -jumpV * 9 / 10; pl.jumpsLeft--; pl.jumpBuf = 0; springBoost = false; sfx(SFX_AIR);
		spawnParticles((pl.x >> 8) + PW / 2, (pl.y >> 8) + PH, 10, C(31, 31, 31), 400);
	}
	if (pl.vy >= 0) springBoost = false;
	pl.vy += ((((jumpHeld || springBoost) && pl.vy < 0) ? 70 : 120) * gm) >> 8;
	if (pl.vy > 1536) pl.vy = 1536;
	if (ab[AB_GLIDE] && jumpHeld && pl.vy > 260) {
		pl.vy = 260;
		if ((frameCount & 3) == 0) spawnParticles((pl.x >> 8) + PW / 2, (pl.y >> 8) + 4, 1, C(28, 30, 31), 120);
	}

	// throwing
	if (throwCool) throwCool--;
	if (ab[AB_THROW] && (down & KEY_X) && !throwCool)
		for (int i = 0; i < MAXT; i++)
			if (throws[i].life <= 0) {
				throws[i] = (Throw){ pl.x + ((PW / 2 - SS / 2) << 8), pl.y + (6 << 8), pl.facing * 900 + pl.vx / 2, 45 };
				throwCool = 14; sfx(SFX_THROW);
				break;
			}

	bool wall;
	int landed = moveBox(&pl.x, &pl.y, &pl.vx, &pl.vy, PW, PH, &pl.ground, &wall);
	onIce = pl.ground && landed == T_ICE;
	if (landed == T_SPRING) {
		pl.vy = -2300; pl.ground = false; pl.coyote = 0; springBoost = true; sfx(SFX_SPRING);
		springAnimTimer = 10;
	}
	if (pl.ground && pl.vx) pl.walk++;

	// tile interactions
	int left = pl.x >> 8, right = left + PW - 1, topY = pl.y >> 8, bottom = topY + PH - 1;
	for (int ty = topY >> 4; ty <= bottom >> 4; ty++)
		for (int tx = left >> 4; tx <= right >> 4; tx++) {
			int t = tileAt(tx, ty);
			if (t == T_LAVA && bottom >= ty * TS + 4) killPlayer();
			else if (t == T_SPIKES && bottom >= ty * TS + 9) hurtPlayer();
			else if (t == T_COIN) {
				int cx = tx * TS + 8, cy = ty * TS + 8;
				if (cx >= left - 3 && cx <= right + 3 && cy >= topY - 3 && cy <= bottom + 3) collectCoin(tx, ty);
			} else if (t == T_CHECK && !deathTimer) {
				for (int r = 0; r < LH; r++) for (int c = 0; c < LW; c++) if (play[r][c] == T_CHECK_ON) play[r][c] = T_CHECK;
				play[ty][tx] = T_CHECK_ON; cpActive = true;
				cpX = (tx * TS + 2) << 8; cpY = (ty * TS + TS - PH) << 8;
				hearts = clampi(ab[AB_HEARTS], 1, 5);
				sfx(SFX_CHECK); spawnParticles(tx * TS + 8, ty * TS + 4, 16, C(31, 31, 12), 600);
			} else if (t == T_GOAL && !deathTimer) { state = ST_WIN; sfx(SFX_WIN); spawnParticles(left + 5, topY, 30, C(4, 28, 31), 900); }
		}
	// the goal counts at any height: passing over the flag also finishes the level
	if (state == ST_PLAY && !deathTimer)
		for (int tx = left >> 4; tx <= right >> 4; tx++)
			for (int ty = 0; ty < LH; ty++)
				if (tileAt(tx, ty) == T_GOAL) { state = ST_WIN; sfx(SFX_WIN); spawnParticles(left + 5, topY, 30, C(4, 28, 31), 900); tx = 999; break; }
	if (ab[AB_MAGNET]) {
		int cx = left + PW / 2, cy = topY + PH / 2;
		for (int ty = (cy - 40) >> 4; ty <= (cy + 40) >> 4; ty++)
			for (int tx = (cx - 40) >> 4; tx <= (cx + 40) >> 4; tx++)
				if (tileAt(tx, ty) == T_COIN) {
					int dx = tx * TS + 8 - cx, dy = ty * TS + 8 - cy;
					if (dx * dx + dy * dy < 40 * 40) collectCoin(tx, ty);
				}
	}
	if (topY > H + 8) killPlayer();
}

static void defeatEnemy(Enemy* e) {
	e->alive = false; e->squash = 25; sfx(SFX_STOMP);
	spawnParticles((e->x >> 8) + ebox[e->type].w / 2, (e->y >> 8) + 4, 10, avgCol(enemyFrame(e->type, 0), TS * TS), 500);
}

static void updateEnemies(void) {
	int pLeft = pl.x >> 8, pTop = pl.y >> 8;
	for (int i = 0; i < enemyCount; i++) {
		Enemy* e = &en[i];
		if (e->squash) { e->squash--; continue; }
		if (!e->alive) continue;
		int EW = ebox[e->type].w, EH = ebox[e->type].h;
		e->t++;
		if (e->type == 1) {                  // flyer: glides back and forth on a wave, ignores gravity
			int front = e->vx > 0 ? (e->x >> 8) + EW : (e->x >> 8) - 1;
			if (isSolid(tileAt(front >> 4, ((e->y >> 8) + EH / 2) >> 4)) || e->t % 240 == 0) e->vx = -e->vx;
			e->x += e->vx;
			e->y = e->baseY + ((sinLerp((e->t * 280) & 32767) * 12) >> 4);
		} else {
			e->vy += 100; if (e->vy > 1536) e->vy = 1536;
			if (e->type == 0) {               // walker: turn at walls, spikes, lava and edges
				int front = e->vx > 0 ? (e->x >> 8) + EW : (e->x >> 8) - 1;
				int midY = (e->y >> 8) + EH / 2, footY = (e->y >> 8) + EH;
				int ft = tileAt(front >> 4, midY >> 4), below = tileAt(front >> 4, footY >> 4);
				if (e->ground && (isSolid(ft) || ft == T_SPIKES || ft == T_LAVA || (!isSolid(below) && below != T_PLATFORM))) e->vx = -e->vx;
			} else if (e->ground) {           // hopper: waits, then jumps towards the hero
				e->vx = 0;
				if (e->t % 80 == 0) { e->vy = -1300; e->vx = ((pl.x < e->x) ? -1 : 1) * (enemySpeed() + 40); e->ground = false; }
			}
			s32 dir = e->vx;
			bool wall;
			moveBox(&e->x, &e->y, &e->vx, &e->vy, EW, EH, &e->ground, &wall);
			e->vx = wall ? -dir : dir;
			if ((e->y >> 8) > H + 16) { e->alive = false; continue; }
		}

		if (deathTimer) continue;
		int ex = e->x >> 8, ey = e->y >> 8;
		if (pLeft + PW > ex && pLeft < ex + EW && pTop + PH > ey && pTop < ey + EH) {
			if (prevPlayerBottom <= ey + 6) { defeatEnemy(e); pl.vy = -1000; pl.jumpsLeft = clampi(wd.abil[AB_AIRJUMPS], 0, 2); }
			else hurtPlayer();
		}
	}
}

static void updateThrows(void) {
	for (int i = 0; i < MAXT; i++) {
		Throw* t = &throws[i];
		if (t->life <= 0) continue;
		t->life--; t->x += t->vx;
		int cx = (t->x >> 8) + SS / 2, cy = (t->y >> 8) + SS / 2;
		if (isSolid(tileAt(cx >> 4, cy >> 4))) { t->life = 0; spawnParticles(cx, cy, 6, avgCol(wd.shot, SS * SS), 300); continue; }
		for (int k = 0; k < enemyCount; k++) {
			Enemy* e = &en[k];
			int ex = e->x >> 8, ey = e->y >> 8;
			if (e->alive && cx + 3 > ex && cx - 3 < ex + ebox[e->type].w && cy + 3 > ey && cy - 3 < ey + ebox[e->type].h) { defeatEnemy(e); t->life = 0; break; }
		}
	}
}

static void updateParticles(void) {
	for (int i = 0; i < MAXP; i++) {
		Particle* p = &parts[i];
		if (p->life <= 0) continue;
		p->life--; p->x += p->vx; p->y += p->vy; p->vy += 40;
	}
}

static int heroFrame(void) { return !pl.ground ? 3 : (pl.vx ? 1 + ((pl.walk >> 3) & 1) : 0); }

static void renderGame(void) {
	int target = (pl.x >> 8) - W / 2 + pl.facing * 24;
	camX += (target - camX) / 8;
	camX = clampi(camX, 0, LW * TS - W);
	renderScene(top, play, camX, false);
	if (springAnimTimer) {
		springAnimTimer--;
		fillRect(top, springTx * TS - camX + 1, springTy * TS, 14, 3, C(31, 12, 12));
	}
	for (int i = 0; i < enemyCount; i++) {
		Enemy* e = &en[i];
		int sx = (e->x >> 8) - ebox[e->type].bx - camX, sy = (e->y >> 8) - ebox[e->type].by;
		int f = e->type == 2 ? !e->ground : ((frameCount >> (e->type == 1 ? 2 : 3)) + i) & 1;
		bool flip = e->type == 2 ? pl.x < e->x : e->vx < 0;
		if (e->alive) blitSpr(top, enemyFrame(e->type, f), TS, TS, sx, sy, 1, flip);
		else if (e->squash) blitSquash(top, enemyFrame(e->type, 0), sx, sy, flip);
	}
	if (!deathTimer && !((invuln >> 2) & 1))
		blitSpr(top, wd.hero[heroFrame()], HW, HH, (pl.x >> 8) - 2 - camX, (pl.y >> 8) - 2, 1, pl.facing < 0);
	for (int i = 0; i < MAXT; i++)
		if (throws[i].life > 0) blitSpr(top, wd.shot, SS, SS, (throws[i].x >> 8) - camX, throws[i].y >> 8, 1, throws[i].vx < 0);
	for (int i = 0; i < MAXP; i++)
		if (parts[i].life > 0) fillRect(top, (parts[i].x >> 8) - camX, parts[i].y >> 8, 2, 2, parts[i].col);

	// HUD
	int maxH = clampi(wd.abil[AB_HEARTS], 1, 5);
	for (int i = 0; i < maxH; i++) drawHeart(top, 6 + i * 10, 6, 1, i < hearts);
	char tmp[48];
	sprintf(tmp, "M\x82NZEN %d/%d", coins, coinsTotal);
	drawTextShadow(top, 12 + maxH * 10, 6, tmp, C(31, 31, 31), 1);
	int sec = playFrames / 60;
	sprintf(tmp, "%d:%02d", sec / 60, sec % 60);
	drawTextShadow(top, W - 6 - textWidth(tmp, 1), 6, tmp, C(31, 31, 31), 1);
	if (state == ST_WIN) {
		bool last = adventure && curLevel == NLEV - 1;
		darkenRect(top, 0, 56, W, 80, 110);
		if (adventure) sprintf(tmp, last ? "WELT GESCHAFFT!" : "LEVEL %d GESCHAFFT!", curLevel + 1);
		else strcpy(tmp, "GESCHAFFT!");
		drawTextCentered(top, W / 2, 64, tmp, C(31, 28, 6), 2);
		if (last) {
			int ts = (advFrames + playFrames) / 60;
			sprintf(tmp, "M\x82NZEN %d   ZEIT %d:%02d", advCoins + coins, ts / 60, ts % 60);
		} else sprintf(tmp, "M\x82NZEN %d/%d   ZEIT %d:%02d", coins, coinsTotal, sec / 60, sec % 60);
		drawTextCentered(top, W / 2, 90, tmp, C(31, 31, 31), 1);
		sprintf(tmp, "VERSUCHE %d", deaths + 1);
		drawTextCentered(top, W / 2, 102, tmp, C(24, 24, 28), 1);
		drawTextCentered(top, W / 2, 118, adventure ? (last ? "A: ZUM MEN\x82" : "A: N\x80" "CHSTES LEVEL") : "A: NOCHMAL", C(16, 30, 16), 1);
	}
}

// ---------------------------------------------------------------------------
// UI (buttons, messages)
// ---------------------------------------------------------------------------
typedef struct { s16 x, y, w, h; } Rect;
static bool inRect(Rect r, int x, int y) { return x >= r.x && x < r.x + r.w && y >= r.y && y < r.y + r.h; }

static void drawButton(u16* b, Rect r, const char* label, bool active) {
	u16 fill = active ? C(6, 16, 24) : C(4, 5, 10);
	fillRect(b, r.x, r.y, r.w, r.h, fill);
	rectOutline(b, r.x, r.y, r.w, r.h, active ? C(16, 28, 31) : C(10, 14, 22));
	pset(b, r.x, r.y, C(0, 0, 0)); pset(b, r.x + r.w - 1, r.y, C(0, 0, 0));
	pset(b, r.x, r.y + r.h - 1, C(0, 0, 0)); pset(b, r.x + r.w - 1, r.y + r.h - 1, C(0, 0, 0));
	drawTextShadow(b, r.x + (r.w - textWidth(label, 1)) / 2, r.y + (r.h - 7) / 2, label, active ? C(31, 31, 31) : C(24, 24, 28), 1);
}
static void titleBar(u16* b, const char* left, const char* right) {
	for (int y = 0; y < 14; y++) fillRect(b, 0, y, W, 1, C(4 + y / 3, 10 + y / 2, 20 - y / 2));
	drawTextShadow(b, 4, 4, left, C(31, 31, 31), 1);
	drawTextShadow(b, 5, 4, left, C(31, 31, 31), 1);
	if (right) drawTextShadow(b, W - 4 - textWidth(right, 1), 4, right, C(31, 31, 31), 1);
}
static void gradientBg(u16* b) { for (int y = 0; y < H; y++) fillRect(b, 0, y, W, 1, C(1, 2, 6 + y / 24)); }
static const Rect backZone = { 180, 0, 76, 14 };     // "ZURÜCK" in the title bar

static char msg[48] = "";
static int msgTimer = 0;
static void setMsg(const char* m) { strncpy(msg, m, sizeof(msg) - 1); msg[sizeof(msg) - 1] = 0; msgTimer = 180; }
static void drawMsg(u16* b, int y) { if (msgTimer > 0) { msgTimer--; drawTextCentered(b, W / 2, y, msg, C(31, 28, 8), 1); } }

// ---------------------------------------------------------------------------
// Title menu
// ---------------------------------------------------------------------------
enum { TB_PLAY, TB_BUILD, TB_HERO, TB_ENEMY, TB_TILES, TB_SHOT, TB_ABIL, TB_MUSIC, TB_WORLDS, TB_COUNT };
static const char* titleLabels[TB_COUNT] = { "SPIELEN", "LEVEL BAUEN", "HELD MALEN", "GEGNER MALEN", "BL\x81" "CKE MALEN", "WURF MALEN", "F\x80HIGKEITEN", "MUSIK", "WELTEN" };
static Rect titleRect(int i) { return (Rect){ 4 + (i % 3) * 84, 18 + (i / 3) * 58, 80, 54 }; }

static void renderTitleTop(void) {
	int range = LW * TS - W, p = (frameCount / 2) % (2 * range);
	renderScene(top, level, p < range ? p : 2 * range - p, false);
	darkenRect(top, 0, 18, W, 120, 120);
	drawTextCentered(top, W / 2, 26, "ZEICHENWELT", C(31, 28, 8), 3);
	drawTextCentered(top, W / 2, 54, "MAL DIR DEINE EIGENE SPIELWELT", C(28, 30, 31), 1);
	int f = (frameCount >> 5) & 3;
	blitSpr(top, wd.hero[f == 3 ? 0 : f], HW, HH, 104, 68, 3, false);
	blitSpr(top, wd.enemy[(frameCount >> 3) & 1], TS, TS, 168, 92, 3, true);
	if (!fatOk) drawTextCentered(top, W / 2, 144, "KEINE SD-KARTE: SPEICHERN NICHT M\x81GLICH", C(31, 12, 12), 1);
	drawMsg(top, 156);
}

static void renderTitleBottom(void) {
	gradientBg(bot);
	titleBar(bot, "ZEICHENWELT", dirty ? "NICHT GESPEICHERT" : NULL);
	for (int i = 0; i < TB_COUNT; i++) {
		Rect r = titleRect(i);
		drawButton(bot, r, "", i == TB_PLAY);
		int ix = r.x + 32, iy = r.y + 10;
		switch (i) {
			case TB_PLAY:   blitTile(bot, tileGfx[T_COIN], ix, iy); break;
			case TB_BUILD:  blitTile(bot, tileGfx[T_BRICK], ix, iy); break;
			case TB_HERO:   blitSpr(bot, wd.hero[0], HW, HH, ix, iy - 4, 1, false); break;
			case TB_ENEMY:  blitSpr(bot, wd.enemy[0], TS, TS, ix, iy, 1, false); break;
			case TB_TILES:  blitTile(bot, tileGfx[T_GRASS], ix, iy); break;
			case TB_SHOT:   blitSpr(bot, wd.shot, SS, SS, ix, iy, 2, false); break;
			case TB_ABIL:   drawHeart(bot, ix + 1, iy + 2, 2, true); break;
			case TB_MUSIC:
				fillRect(bot, ix + 3, iy + 10, 5, 4, C(31, 28, 8)); fillRect(bot, ix + 11, iy + 8, 5, 4, C(31, 28, 8));
				fillRect(bot, ix + 7, iy + 1, 1, 11, C(31, 28, 8)); fillRect(bot, ix + 15, iy - 1, 1, 11, C(31, 28, 8));
				fillRect(bot, ix + 7, iy, 9, 2, C(31, 28, 8)); break;
			case TB_WORLDS:
				fillRect(bot, ix + 1, iy + 1, 14, 14, C(6, 10, 26)); fillRect(bot, ix + 4, iy + 1, 8, 5, C(26, 26, 28));
				fillRect(bot, ix + 3, iy + 9, 10, 6, C(31, 31, 31)); break;
		}
		drawTextShadow(bot, r.x + (r.w - textWidth(titleLabels[i], 1)) / 2, r.y + 38, titleLabels[i], C(31, 31, 31), 1);
	}
}

// ---------------------------------------------------------------------------
// Paint studio
// ---------------------------------------------------------------------------
enum { G_HERO, G_ENEMY, G_SHOT, G_TILES };
static const u8 paintTiles[] = { T_GRASS, T_GROUND, T_BRICK, T_PLATFORM, T_SPIKES, T_COIN, T_SPRING, T_GOAL, T_ICE, T_LAVA, T_CHECK, T_DECO1, T_DECO2, T_DECO3 };
#define NPT ((int)sizeof(paintTiles))
static const char* paintTileNames[] = { "GRAS", "ERDE", "STEIN", "PLATTFORM", "STACHELN", "M\x82NZE", "FEDER", "ZIEL", "EIS", "LAVA", "FAHNE", "DEKO 1", "DEKO 2", "DEKO 3" };
static const char* heroFrameNames[HFRAMES] = { "STEHEN", "LAUFEN 1", "LAUFEN 2", "SPRINGEN" };
static const char* enemyFrameNames[6] = { "BLUBB 1", "BLUBB 2", "FLIEGER 1", "FLIEGER 2", "H\x82PFER 1", "H\x82PFER 2" };
static const char* groupTitles[4] = { "HELD", "GEGNER", "WURF", "BL\x81" "CKE" };
enum { TOOL_PEN, TOOL_FILL, TOOL_PICK, TOOL_ERASE };
static int paintGroup = G_HERO, paintIdx = 0, tool = TOOL_PEN, selSlot = 4;
static bool mirror = false, gridOn = true;
static int dragSlider = -1, lastPX = -1, lastPY = -1;
static bool strokeOn = false;

static int groupCount(int g) { return g == G_HERO ? HFRAMES : g == G_ENEMY ? 6 : g == G_SHOT ? 1 : NPT; }
static u16* assetPtr(int g, int i, int* w, int* h) {
	switch (g) {
		case G_HERO:  *w = HW; *h = HH; return wd.hero[i];
		case G_ENEMY: *w = TS; *h = TS; return i < 2 ? wd.enemy[i] : wd.enemy2[(i - 2) / 2][i & 1];
		case G_SHOT:  *w = SS; *h = SS; return wd.shot;
		default:      *w = TS; *h = TS; return wd.tiles[paintTiles[i]];
	}
}
static const char* assetName(int g, int i) {
	return g == G_HERO ? heroFrameNames[i] : g == G_ENEMY ? enemyFrameNames[i] : g == G_SHOT ? "WURF" : paintTileNames[i];
}
static void canvasGeom(int w, int h, int* z, int* x0, int* y0) {
	int zx = 128 / w, zy = 174 / h;
	*z = zx < zy ? zx : zy;
	*x0 = 4 + (128 - w * *z) / 2;
	*y0 = 16 + (174 - h * *z) / 2;
}

// undo ring for drawings
#define PUNDO 16
typedef struct { u8 g, i; u16 d[HW * HH]; } PUndo;
static PUndo pundo[PUNDO];
static int pundoPos = 0, pundoCount = 0;
static void pushPaintUndo(void) {
	int w, h; u16* d = assetPtr(paintGroup, paintIdx, &w, &h);
	pundo[pundoPos].g = paintGroup; pundo[pundoPos].i = paintIdx;
	memcpy(pundo[pundoPos].d, d, w * h * 2);
	pundoPos = (pundoPos + 1) % PUNDO;
	if (pundoCount < PUNDO) pundoCount++;
	dirty = true;
}
static void popPaintUndo(void) {
	if (!pundoCount) { setMsg("NICHTS R\x82" "CKG\x80NGIG ZU MACHEN"); return; }
	pundoPos = (pundoPos + PUNDO - 1) % PUNDO; pundoCount--;
	paintGroup = pundo[pundoPos].g; paintIdx = pundo[pundoPos].i;
	int w, h; u16* d = assetPtr(paintGroup, paintIdx, &w, &h);
	memcpy(d, pundo[pundoPos].d, w * h * 2);
	setMsg("R\x82" "CKG\x80NGIG");
}

static void setPix(u16* d, int w, int h, int x, int y, u16 c) {
	if ((unsigned)x >= (unsigned)w || (unsigned)y >= (unsigned)h) return;
	d[y * w + x] = c;
	if (mirror) d[y * w + (w - 1 - x)] = c;
}
static void floodFill(u16* d, int w, int h, int x, int y, u16 nc) {
	static u16 stk[HW * HH];
	u16 oc = d[y * w + x];
	if (oc == nc) return;
	int sp = 0;
	d[y * w + x] = nc; stk[sp++] = y * w + x;
	while (sp) {
		int p = stk[--sp], px = p % w, py = p / w;
		static const int dx[4] = { 1, -1, 0, 0 }, dy[4] = { 0, 0, 1, -1 };
		for (int k = 0; k < 4; k++) {
			int nx = px + dx[k], ny = py + dy[k];
			if ((unsigned)nx < (unsigned)w && (unsigned)ny < (unsigned)h && d[ny * w + nx] == oc) { d[ny * w + nx] = nc; stk[sp++] = ny * w + nx; }
		}
	}
}
static void resetAssetToDefault(void) {
	static World bak;
	int w, h;
	pushPaintUndo();
	memcpy(&bak, &wd, sizeof(World));
	buildDefaultGraphics();
	static u16 tmp[HW * HH];
	u16* d = assetPtr(paintGroup, paintIdx, &w, &h);
	memcpy(tmp, d, w * h * 2);
	memcpy(&wd, &bak, sizeof(World));
	memcpy(assetPtr(paintGroup, paintIdx, &w, &h), tmp, w * h * 2);
	setMsg("STANDARD-BILD WIEDERHERGESTELLT");
}
static void copyPrevAsset(void) {
	if (paintIdx == 0) { setMsg("DAS IST SCHON DAS ERSTE BILD"); return; }
	int w, h, w2, h2;
	pushPaintUndo();
	u16* d = assetPtr(paintGroup, paintIdx, &w, &h), *s = assetPtr(paintGroup, paintIdx - 1, &w2, &h2);
	memcpy(d, s, w * h * 2);
	setMsg("BILD DAVOR KOPIERT");
}

static Rect swatchRect(int i) { return (Rect){ 136 + (i % 4) * 29, 17 + (i / 4) * 17, 27, 15 }; }
static Rect sliderRect(int k) { return (Rect){ 148, 87 + k * 10, 104, 8 }; }
static Rect toolRect(int k) { return (Rect){ 136 + (k % 2) * 59, 119 + (k / 2) * 17, 57, 15 }; }
static const Rect btnPrev = { 136, 172, 22, 17 }, btnNext = { 230, 172, 22, 17 };
static const char* toolLabels[6] = { "STIFT", "F\x82LLEN", "PIPETTE", "RADIERER", "SPIEGELN", "LEEREN" };

static void renderPaintBottom(void) {
	gradientBg(bot);
	char tmp[40];
	sprintf(tmp, "MALEN: %s", groupTitles[paintGroup]);
	titleBar(bot, tmp, "ZUR\x82" "CK");
	int w, h, z, x0, y0;
	u16* d = assetPtr(paintGroup, paintIdx, &w, &h);
	canvasGeom(w, h, &z, &x0, &y0);
	for (int y = 0; y < h; y++)
		for (int x = 0; x < w; x++) {
			u16 c = d[y * w + x];
			if (!c) c = ((x + y) & 1) ? C(20, 20, 22) : C(25, 25, 27);
			fillRect(bot, x0 + x * z, y0 + y * z, z, z, c);
		}
	if (gridOn)
		for (int k = 1; k < (w > h ? w : h); k++) {
			if (k < w) for (int y = y0; y < y0 + h * z; y += 2) bot[y * W + x0 + k * z] = scaleCol(bot[y * W + x0 + k * z], 170);
			if (k < h) for (int x = x0; x < x0 + w * z; x += 2) bot[(y0 + k * z) * W + x] = scaleCol(bot[(y0 + k * z) * W + x], 170);
		}
	if (mirror) for (int y = y0; y < y0 + h * z; y += 3) fillRect(bot, x0 + w * z / 2, y, 1, 2, C(31, 8, 24));
	rectOutline(bot, x0 - 1, y0 - 1, w * z + 2, h * z + 2, C(16, 28, 31));

	for (int i = 0; i < 16; i++) {
		Rect r = swatchRect(i);
		fillRect(bot, r.x, r.y, r.w, r.h, wd.pal[i]);
		rectOutline(bot, r.x, r.y, r.w, r.h, C(4, 4, 6));
		if (i == selSlot) { rectOutline(bot, r.x - 1, r.y - 1, r.w + 2, r.h + 2, C(31, 31, 31)); rectOutline(bot, r.x, r.y, r.w, r.h, C(0, 0, 0)); }
	}
	u16 cur = wd.pal[selSlot];
	int ch[3] = { cur & 31, (cur >> 5) & 31, (cur >> 10) & 31 };
	static const char* sl[3] = { "R", "G", "B" };
	for (int k = 0; k < 3; k++) {
		Rect r = sliderRect(k);
		drawText(bot, 138, r.y, sl[k], C(28, 28, 30), 1);
		for (int x = 0; x < r.w; x++) {
			int v = x * 31 / (r.w - 1);
			fillRect(bot, r.x + x, r.y + 1, 1, r.h - 2, k == 0 ? C(v, 0, 0) : (k == 1 ? C(0, v, 0) : C(0, 0, v)));
		}
		int kx = r.x + ch[k] * (r.w - 1) / 31;
		fillRect(bot, kx - 1, r.y - 1, 3, r.h + 2, C(0, 0, 0)); fillRect(bot, kx, r.y, 1, r.h, C(31, 31, 31));
	}
	for (int k = 0; k < 6; k++) {
		bool act = (k < 4 && k == tool) || (k == 4 && mirror);
		drawButton(bot, toolRect(k), toolLabels[k], act);
	}
	drawButton(bot, btnPrev, "<", false);
	drawButton(bot, btnNext, ">", false);
	drawTextCentered(bot, 194, 177, assetName(paintGroup, paintIdx), C(31, 31, 31), 1);
}

static void renderPaintTop(void) {
	renderShowcase(top, true);
	darkenRect(top, 0, 0, W, 132, 80);
	char tmp[48];
	sprintf(tmp, "%s MALEN", groupTitles[paintGroup]);
	drawTextCentered(top, W / 2, 4, tmp, C(31, 28, 8), 2);
	int w, h;
	u16* d = assetPtr(paintGroup, paintIdx, &w, &h);
	int s = 48 / (w > h ? w : h);
	if (paintGroup == G_HERO) s = 3;
	int bx = 10, by = 24;
	fillRect(top, bx - 2, by - 2, w * s + 4, h * s + 4, C(4, 5, 10));
	blitSpr(top, d, w, h, bx, by, s, false);
	int ax = 72;
	fillRect(top, ax - 2, by - 2, 52, 76, C(4, 5, 10));
	if (paintGroup == G_HERO) blitSpr(top, wd.hero[(frameCount >> 6) & 1 ? 1 + ((frameCount >> 3) & 1) : ((frameCount >> 4) & 3) == 3 ? 3 : 0], HW, HH, ax + 1, by, 3, false);
	else if (paintGroup == G_ENEMY) blitSpr(top, enemyFrame(paintIdx / 2, (frameCount >> 3) & 1), TS, TS, ax + 1, by + 12, 3, false);
	else if (paintGroup == G_SHOT) blitSpr(top, wd.shot, SS, SS, ax + 1 + ((frameCount * 2) % 40), by + 24, 1, false);
	else {
		int t = paintTiles[paintIdx];
		for (int r = 0; r < 3; r++)
			for (int c = 0; c < 3; c++) {
				int tt = t == T_GRASS ? (r == 0 ? T_GRASS : T_GROUND) : (t == T_GROUND ? (r == 0 ? T_GRASS : T_GROUND) : t);
				blitTile(top, tileGfx[tt], ax + c * TS, by + 12 + r * TS);
			}
	}
	drawTextShadow(top, 130, 26, assetName(paintGroup, paintIdx), C(31, 31, 31), 2);
	sprintf(tmp, "BILD %d VON %d", paintIdx + 1, groupCount(paintGroup));
	drawText(top, 130, 46, tmp, C(20, 24, 28), 1);
	sprintf(tmp, "WERKZEUG: %s", toolLabels[tool]);
	drawText(top, 130, 58, tmp, C(20, 24, 28), 1);
	drawText(top, 130, 70, mirror ? "SPIEGELN: AN" : "SPIEGELN: AUS", C(20, 24, 28), 1);
	if (paintGroup == G_HERO) drawText(top, 130, 82, "ANIMATION L\x80UFT MIT", C(14, 16, 22), 1);
	drawMsg(top, 138);
	static const char* help[8] = { "L/R: BILD WECHSELN", "X: STANDARD-BILD", "A: STIFT/RADIERER", "Y: GITTER", "B: R\x82" "CKG\x80NGIG", "SELECT: BILD DAVOR", "STEUERKREUZ: BILD", "VERSCHIEBEN" };
	for (int i = 0; i < 8; i++) drawText(top, i == 7 ? 6 + 18 * 6 : 6 + (i & 1) * 128, 100 + (i >> 1) * 8 + (i == 7 ? 0 : 0), help[i], C(16, 18, 24), 1);
}

static void openPaint(int g) { paintGroup = g; paintIdx = 0; strokeOn = false; dragSlider = -1; state = ST_PAINT; }

static void shiftAsset(int dx, int dy) {
	int w, h; u16* d = assetPtr(paintGroup, paintIdx, &w, &h);
	static u16 tmp[HW * HH];
	memcpy(tmp, d, w * h * 2);
	for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) d[((y + dy + h) % h) * w + (x + dx + w) % w] = tmp[y * w + x];
	dirty = true;
}
static void paintInput(u32 down, u32 held, u32 rep) {
	if (down & (KEY_LEFT | KEY_RIGHT | KEY_UP | KEY_DOWN)) pushPaintUndo();
	if (rep & (KEY_LEFT | KEY_RIGHT | KEY_UP | KEY_DOWN))
		shiftAsset((rep & KEY_RIGHT) ? 1 : (rep & KEY_LEFT) ? -1 : 0, (rep & KEY_DOWN) ? 1 : (rep & KEY_UP) ? -1 : 0);
	if ((down & KEY_START)) { state = ST_TITLE; return; }
	if (down & KEY_B) popPaintUndo();
	if (down & KEY_A) tool = tool == TOOL_ERASE ? TOOL_PEN : TOOL_ERASE;
	if (down & KEY_Y) gridOn = !gridOn;
	if (down & KEY_X) resetAssetToDefault();
	if (down & KEY_SELECT) copyPrevAsset();
	int n = groupCount(paintGroup);
	if (down & KEY_R) paintIdx = (paintIdx + 1) % n;
	if (down & KEY_L) paintIdx = (paintIdx + n - 1) % n;
	if (!(held & KEY_TOUCH)) { strokeOn = false; dragSlider = -1; return; }
	touchPosition tp; touchRead(&tp);
	int tx = tp.px, ty = tp.py;
	int w, h, z, x0, y0;
	u16* d = assetPtr(paintGroup, paintIdx, &w, &h);
	canvasGeom(w, h, &z, &x0, &y0);
	if (down & KEY_TOUCH) {
		if (inRect(backZone, tx, ty)) { state = ST_TITLE; sfx(SFX_CLICK); return; }
		for (int i = 0; i < 16; i++) if (inRect(swatchRect(i), tx, ty)) { selSlot = i; if (tool != TOOL_FILL) tool = TOOL_PEN; return; }
		for (int k = 0; k < 3; k++) { Rect r = sliderRect(k); r.y -= 1; r.h += 2; if (inRect(r, tx, ty)) dragSlider = k; }
		for (int k = 0; k < 6; k++)
			if (inRect(toolRect(k), tx, ty)) {
				sfx(SFX_CLICK);
				if (k < 4) tool = k;
				else if (k == 4) mirror = !mirror;
				else { pushPaintUndo(); memset(d, 0, w * h * 2); setMsg("BILD GELEERT (B = R\x82" "CKG\x80NGIG)"); }
				return;
			}
		if (inRect(btnPrev, tx, ty)) { paintIdx = (paintIdx + n - 1) % n; sfx(SFX_CLICK); return; }
		if (inRect(btnNext, tx, ty)) { paintIdx = (paintIdx + 1) % n; sfx(SFX_CLICK); return; }
	}
	if (dragSlider >= 0) {
		Rect r = sliderRect(dragSlider);
		int v = clampi((tx - r.x) * 31 / (r.w - 1), 0, 31);
		u16 c = wd.pal[selSlot];
		int sh = dragSlider * 5;
		wd.pal[selSlot] = (c & ~(31 << sh)) | (v << sh) | 0x8000;
		dirty = true;
		return;
	}
	int px = (tx - x0) / z, py = (ty - y0) / z;
	bool inCanvas = tx >= x0 && ty >= y0 && px < w && py < h;
	if (!inCanvas) { strokeOn = false; return; }
	u16 col = tool == TOOL_ERASE ? 0 : wd.pal[selSlot];
	if (down & KEY_TOUCH) {
		if (tool == TOOL_PICK) { if (d[py * w + px]) { wd.pal[selSlot] = d[py * w + px]; dirty = true; } tool = TOOL_PEN; return; }
		pushPaintUndo();
		if (tool == TOOL_FILL) { floodFill(d, w, h, px, py, col); if (mirror) floodFill(d, w, h, w - 1 - px, py, col); return; }
		strokeOn = true; lastPX = px; lastPY = py;
	}
	if (!strokeOn || tool == TOOL_FILL || tool == TOOL_PICK) return;
	int dx = iabs(px - lastPX), dy = iabs(py - lastPY), steps = dx > dy ? dx : dy;
	for (int i = 0; i <= steps; i++)
		setPix(d, w, h, steps ? lastPX + (px - lastPX) * i / steps : px, steps ? lastPY + (py - lastPY) * i / steps : py, col);
	lastPX = px; lastPY = py;
}

// ---------------------------------------------------------------------------
// Abilities
// ---------------------------------------------------------------------------
static const char* abNames[AB_COUNT] = { "TEMPO", "SPRUNGKRAFT", "LUFTSPR\x82NGE", "GLEITEN", "HERZEN", "M\x82NZMAGNET", "WERFEN (X)", "SCHWERKRAFT", "GEGNER-TEMPO" };
static const char* abDesc[AB_COUNT] = {
	"WIE SCHNELL DEIN HELD L\x80UFT", "WIE HOCH DEIN HELD SPRINGT", "EXTRA-SPR\x82NGE MITTEN IN DER LUFT",
	"SPRUNGTASTE HALTEN: LANGSAM FALLEN", "SO OFT DARF DEIN HELD GETROFFEN WERDEN", "M\x82NZEN IN DER N\x80HE FLIEGEN ZU DIR",
	"MIT X DEIN GEMALTES WURFGESCHOSS WERFEN", "MOND: HOHE SPR\x82NGE - STARK: SCHWER", "WIE SCHNELL DIE GEGNER LAUFEN"
};
static const u8 abMin[AB_COUNT] = { 1, 1, 0, 0, 1, 0, 0, 0, 1 };
static const u8 abMax[AB_COUNT] = { 5, 5, 2, 1, 5, 1, 1, 2, 3 };
static int abSel = 0;
static Rect abMinus(int i) { return (Rect){ 116, 17 + i * 19, 22, 17 }; }
static Rect abPlus(int i)  { return (Rect){ 228, 17 + i * 19, 22, 17 }; }

static void abChange(int i, int d) {
	int v = clampi(wd.abil[i] + d, abMin[i], abMax[i]);
	if (v != wd.abil[i]) { wd.abil[i] = v; dirty = true; sfx(SFX_CLICK); }
}

static void renderAbilBottom(void) {
	gradientBg(bot);
	titleBar(bot, "F\x80HIGKEITEN", "ZUR\x82" "CK");
	for (int i = 0; i < AB_COUNT; i++) {
		int y = 17 + i * 19;
		if (i == abSel) fillRect(bot, 2, y - 1, W - 4, 19, C(4, 10, 18));
		drawTextShadow(bot, 6, y + 5, abNames[i], i == abSel ? C(31, 31, 31) : C(22, 24, 28), 1);
		drawButton(bot, abMinus(i), "-", false);
		drawButton(bot, abPlus(i), "+", false);
		int v = wd.abil[i];
		if (abMax[i] == 1) drawTextCentered(bot, 183, y + 5, v ? "AN" : "AUS", v ? C(10, 31, 12) : C(20, 14, 14), 1);
		else if (i == AB_GRAVITY) { static const char* g[3] = { "MOND", "NORMAL", "STARK" }; drawTextCentered(bot, 183, y + 5, g[v], C(28, 28, 31), 1); }
		else
			for (int k = 0; k < abMax[i]; k++) {
				int bx = 183 - abMax[i] * 17 / 2 + k * 17;
				fillRect(bot, bx, y + 3, 14, 11, k < v ? C(31, 24, 4) : C(6, 7, 12));
				rectOutline(bot, bx, y + 3, 14, 11, C(14, 16, 22));
			}
	}
}

static void renderAbilTop(void) {
	renderShowcase(top, true);
	darkenRect(top, 0, 0, W, 132, 80);
	drawTextCentered(top, W / 2, 4, "F\x80HIGKEITEN", C(31, 28, 8), 2);
	blitSpr(top, wd.hero[0], HW, HH, 12, 26, 3, false);
	drawTextShadow(top, 72, 28, abNames[abSel], C(31, 31, 31), 2);
	drawTextCentered(top, W / 2, 98, abDesc[abSel], C(31, 31, 20), 1);
	char tmp[48];
	sprintf(tmp, "HERZEN %d   LUFTSPR\x82NGE %d", wd.abil[AB_HEARTS], wd.abil[AB_AIRJUMPS]);
	drawText(top, 72, 52, tmp, C(16, 20, 26), 1);
	sprintf(tmp, "GLEITEN %s   WERFEN %s", wd.abil[AB_GLIDE] ? "AN" : "AUS", wd.abil[AB_THROW] ? "AN" : "AUS");
	drawText(top, 72, 64, tmp, C(16, 20, 26), 1);
	drawText(top, 8, 112, "OBEN/UNTEN: W\x80HLEN  LINKS/RECHTS: \x80NDERN", C(16, 18, 24), 1);
	drawText(top, 8, 122, "START: FERTIG", C(16, 18, 24), 1);
}

static void abilInput(u32 down) {
	if (down & (KEY_START | KEY_B)) { state = ST_TITLE; return; }
	if (down & KEY_DOWN) abSel = (abSel + 1) % AB_COUNT;
	if (down & KEY_UP) abSel = (abSel + AB_COUNT - 1) % AB_COUNT;
	if (down & KEY_RIGHT) abChange(abSel, 1);
	if (down & KEY_LEFT) abChange(abSel, -1);
	if (down & KEY_TOUCH) {
		touchPosition tp; touchRead(&tp);
		if (inRect(backZone, tp.px, tp.py)) { state = ST_TITLE; return; }
		for (int i = 0; i < AB_COUNT; i++) {
			if (inRect(abMinus(i), tp.px, tp.py)) { abSel = i; abChange(i, -1); }
			else if (inRect(abPlus(i), tp.px, tp.py)) { abSel = i; abChange(i, 1); }
			else if (tp.py >= 17 + i * 19 && tp.py < 36 + i * 19 && tp.px < 116) abSel = i;
		}
	}
}

// ---------------------------------------------------------------------------
// Music menu and melody painter
// ---------------------------------------------------------------------------
static int musSel = 0;
static bool melPlaying = true;
static Rect musPrev(int l) { return (Rect){ 70, 22 + l * 28, 24, 22 }; }
static Rect musNext(int l) { return (Rect){ 196, 22 + l * 28, 24, 22 }; }
static const Rect volMinus = { 116, 110, 22, 20 }, volPlus = { 228, 110, 22, 20 };
static const Rect btnMelody = { 6, 150, 150, 28 }, btnMusBack = { 162, 150, 88, 28 };

static void songChange(int l, int d) {
	int v = wd.mus.song[l] + d;
	if (v < 0) v = SONG_CUSTOM;
	if (v > SONG_CUSTOM) v = 0;
	wd.mus.song[l] = v; dirty = true; musSel = l;
}

static void drawDancer(u16* b, int x, int y, int s) {
	bool hop = songId > 0 && (songStep % 4) < 2;
	blitSpr(b, wd.hero[hop ? 3 : ((songBeats >> 1) & 1) ? 1 : 0], HW, HH, x, y - (hop ? 2 * s : 0), s, (songBeats & 2) != 0);
}
static void drawVoiceBars(u16* b, int x, int y) {
	int v[4] = { envLead, envBass, envArp, envDrum };
	static const char* nm[4] = { "MELODIE", "BASS", "ARPEGGIO", "TROMMEL" };
	u16 col[4] = { C(31, 24, 4), C(8, 24, 31), C(24, 10, 31), C(31, 10, 10) };
	for (int k = 0; k < 4; k++) {
		drawText(b, x, y + k * 12, nm[k], C(20, 22, 26), 1);
		int w = songId > 0 ? v[k] * 100 / 256 : 0;
		fillRect(b, x + 56, y + k * 12, 100, 7, C(4, 5, 10));
		fillRect(b, x + 56, y + k * 12, w, 7, col[k]);
	}
}

static void renderMusicTop(void) {
	renderShowcase(top, false);
	darkenRect(top, 0, 0, W, 136, 80);
	drawTextCentered(top, W / 2, 4, "MUSIK", C(31, 28, 8), 2);
	drawDancer(top, 14, 34, 3);
	char tmp[48];
	sprintf(tmp, "VORSCHAU: LEVEL %d", musSel + 1);
	drawText(top, 76, 28, tmp, C(20, 24, 28), 1);
	drawTextShadow(top, 76, 40, songName(wd.mus.song[musSel]), C(31, 31, 31), 2);
	drawVoiceBars(top, 76, 64);
	drawText(top, 6, 116, "JEDE NUMMER IST EIN ANDERER SONG (1-99)", C(16, 18, 24), 1);
	drawText(top, 6, 126, "NR. 100 = MEINE MELODIE", C(16, 18, 24), 1);
	drawMsg(top, 140);
}
static void renderMusicBottom(void) {
	gradientBg(bot);
	titleBar(bot, "MUSIK", "ZUR\x82" "CK");
	char tmp[32];
	for (int l = 0; l < NLEV; l++) {
		int y = 22 + l * 28;
		if (l == musSel) fillRect(bot, 2, y - 2, W - 4, 26, C(4, 10, 18));
		sprintf(tmp, "LEVEL %d", l + 1);
		drawTextShadow(bot, 8, y + 7, tmp, C(31, 31, 31), 1);
		drawButton(bot, musPrev(l), "<", false);
		drawButton(bot, musNext(l), ">", false);
		drawTextCentered(bot, 145, y + 4, songName(wd.mus.song[l]), C(31, 28, 8), 1);
		if (wd.mus.song[l] > 0 && wd.mus.song[l] < SONG_CUSTOM) { sprintf(tmp, "NR. %d", wd.mus.song[l]); drawTextCentered(bot, 145, y + 13, tmp, C(16, 18, 24), 1); }
	}
	int y = 110;
	if (musSel == 3) fillRect(bot, 2, y - 2, W - 4, 24, C(4, 10, 18));
	drawTextShadow(bot, 8, y + 6, "LAUTST\x80RKE", C(31, 31, 31), 1);
	drawButton(bot, volMinus, "-", false);
	drawButton(bot, volPlus, "+", false);
	for (int k = 0; k < 4; k++) {
		int bx = 147 + k * 20;
		fillRect(bot, bx, y + 14 - k * 3, 14, 6 + k * 3, k < wd.mus.vol ? C(10, 28, 12) : C(6, 7, 12));
	}
	drawButton(bot, btnMelody, "MELODIE MALEN", true);
	drawButton(bot, btnMusBack, "ZUR\x82" "CK", false);
	drawText(bot, 8, 184, "MUSIK WIRD MIT DER WELT GESPEICHERT", C(12, 12, 18), 1);
}

#define MEL_ROWS 10
static Rect melCell(int c, int r) { return (Rect){ c * 8, 18 + (MEL_ROWS - r) * 11, 8, 11 }; }
static const Rect btnMelPlay = { 6, 136, 78, 22 }, btnMelRand = { 88, 136, 78, 22 }, btnMelClear = { 170, 136, 80, 22 };
static const Rect btnTempoM = { 6, 164, 22, 22 }, btnTempoP = { 92, 164, 22, 22 }, btnSound = { 120, 164, 80, 22 }, btnMelBack = { 204, 164, 46, 22 };
static const char* soundNames[3] = { "SPITZ", "HELL", "WEICH" };
static int melLastC = -1;

static void renderMelodyTop(void) {
	renderShowcase(top, false);
	darkenRect(top, 0, 0, W, 136, 80);
	drawTextCentered(top, W / 2, 4, "MELODIE MALEN", C(31, 28, 8), 2);
	drawDancer(top, 14, 30, 3);
	static const char* t[4] = { "TIPPE NOTEN INS GITTER.", "OBEN HOCH, UNTEN TIEF.", "NOCHMAL TIPPEN: L\x81SCHEN.", "BEGLEITUNG SPIELT MIT." };
	for (int i = 0; i < 4; i++) drawText(top, 74, 26 + i * 10, t[i], C(24, 26, 30), 1);
	drawVoiceBars(top, 74, 70);
	drawText(top, 6, 124, "LEVEL-SONG NR. 100 = MEINE MELODIE", C(16, 18, 24), 1);
	drawMsg(top, 140);
}
static void renderMelodyBottom(void) {
	gradientBg(bot);
	titleBar(bot, "MELODIE MALEN", "ZUR\x82" "CK");
	int play = (songId == SONG_CUSTOM) ? songStep : -1;
	for (int c = 0; c < 32; c++)
		for (int r = 1; r <= MEL_ROWS; r++) {
			Rect q = melCell(c, r);
			u16 bg = (c / 8) % 2 ? C(3, 4, 9) : C(5, 6, 12);
			if (r == 1 || r == 6) bg = scaleCol(bg, 330);
			if (c == play) bg = C(10, 12, 20);
			fillRect(bot, q.x, q.y, q.w, q.h, bg);
			if (wd.mus.mel[c] == r) {
				static const u16 rc[5] = { C(31, 6, 6), C(31, 18, 2), C(31, 28, 4), C(8, 28, 8), C(6, 18, 31) };
				u16 nc = rc[(r - 1) % 5];
				fillRect(bot, q.x + 1, q.y + 1, 6, 9, c == play ? C(31, 31, 31) : nc);
			}
		}
	for (int c = 8; c < 32; c += 8) fillRect(bot, c * 8, 18, 1, MEL_ROWS * 11, C(14, 16, 22));
	drawButton(bot, btnMelPlay, melPlaying ? "STOPP" : "ABSPIELEN", melPlaying);
	drawButton(bot, btnMelRand, "ZUFALL", false);
	drawButton(bot, btnMelClear, "LEEREN", false);
	drawButton(bot, btnTempoM, "-", false);
	drawButton(bot, btnTempoP, "+", false);
	char tmp[24]; sprintf(tmp, "TEMPO %d", wd.mus.tempo);
	drawTextCentered(bot, 60, 171, tmp, C(31, 31, 31), 1);
	sprintf(tmp, "KLANG: %s", soundNames[wd.mus.duty % 3]);
	drawButton(bot, btnSound, tmp, false);
	drawButton(bot, btnMelBack, "OK", false);
}

static void melodyChanged(void) { dirty = true; if (songId == SONG_CUSTOM) genCustom(); }

static void melodyInput(u32 down, u32 held) {
	if (down & (KEY_START | KEY_B)) { state = ST_MUSIC; return; }
	if (!(held & KEY_TOUCH)) { melLastC = -1; return; }
	touchPosition tp; touchRead(&tp);
	int x = tp.px, y = tp.py;
	if (down & KEY_TOUCH) {
		if (inRect(backZone, x, y) || inRect(btnMelBack, x, y)) { state = ST_MUSIC; sfx(SFX_CLICK); return; }
		if (inRect(btnMelPlay, x, y)) { melPlaying = !melPlaying; return; }
		if (inRect(btnMelRand, x, y)) {
			int r = 6;
			for (int c = 0; c < 32; c++) {
				if (c % 2 == 1 && rnd() % 3) { wd.mus.mel[c] = 0; continue; }
				r = clampi(r + (int)(rnd() % 5) - 2, 1, MEL_ROWS);
				wd.mus.mel[c] = (c == 31 || (c % 8 == 7 && rnd() % 2)) ? 0 : r;
			}
			wd.mus.mel[24] = 1; wd.mus.mel[28] = 0;
			melodyChanged(); setMsg("NEUE ZUFALLS-MELODIE"); return;
		}
		if (inRect(btnMelClear, x, y)) { memset(wd.mus.mel, 0, 32); melodyChanged(); setMsg("MELODIE GELEERT"); return; }
		if (inRect(btnTempoM, x, y)) { wd.mus.tempo = clampi(wd.mus.tempo - 1, 1, 9); melodyChanged(); return; }
		if (inRect(btnTempoP, x, y)) { wd.mus.tempo = clampi(wd.mus.tempo + 1, 1, 9); melodyChanged(); return; }
		if (inRect(btnSound, x, y)) { wd.mus.duty = (wd.mus.duty + 1) % 3; dirty = true; musicStop(); return; }
	}
	if (y < 18 || y >= 18 + MEL_ROWS * 11) return;
	int c = clampi(x / 8, 0, 31), r = MEL_ROWS - (y - 18) / 11;
	if (c == melLastC) return;
	if ((down & KEY_TOUCH) && wd.mus.mel[c] == r) wd.mus.mel[c] = 0;
	else wd.mus.mel[c] = r;
	melLastC = c;
	melodyChanged();
}

static void musicInput(u32 down, u32 rep) {
	if (down & (KEY_START | KEY_B)) { state = ST_TITLE; return; }
	if (down & KEY_DOWN) musSel = (musSel + 1) % 4;
	if (down & KEY_UP) musSel = (musSel + 3) % 4;
	int d = (rep & KEY_RIGHT) ? 1 : (rep & KEY_LEFT) ? -1 : 0;
	if (d) { if (musSel < 3) songChange(musSel, d); else { wd.mus.vol = clampi(wd.mus.vol + d, 0, 4); dirty = true; } }
	if (down & KEY_TOUCH) {
		touchPosition tp; touchRead(&tp);
		int x = tp.px, y = tp.py;
		if (inRect(backZone, x, y) || inRect(btnMusBack, x, y)) { state = ST_TITLE; return; }
		if (inRect(btnMelody, x, y)) { state = ST_MELODY; melPlaying = true; sfx(SFX_CLICK); return; }
		for (int l = 0; l < NLEV; l++) {
			if (inRect(musPrev(l), x, y)) songChange(l, -1);
			else if (inRect(musNext(l), x, y)) songChange(l, 1);
			else if (y >= 20 + l * 28 && y < 46 + l * 28) musSel = l;
		}
		if (inRect(volMinus, x, y)) { wd.mus.vol = clampi(wd.mus.vol - 1, 0, 4); dirty = true; musSel = 3; }
		if (inRect(volPlus, x, y)) { wd.mus.vol = clampi(wd.mus.vol + 1, 0, 4); dirty = true; musSel = 3; }
	}
}

// which song should be playing right now
static int wantedSong(void) {
	switch (state) {
		case ST_TITLE: return wd.mus.song[0];
		case ST_PLAY:  return wd.mus.song[curLevel];
		case ST_MUSIC: return wd.mus.song[musSel < 3 ? musSel : 0];
		case ST_MELODY: return melPlaying ? SONG_CUSTOM : 0;
		default: return 0;
	}
}

// ---------------------------------------------------------------------------
// Level editor
// ---------------------------------------------------------------------------
static int curTile = T_GROUND, lastTile = T_GROUND;
static const u8 palList[] = { T_EMPTY, T_GROUND, T_BRICK, T_PLATFORM, T_ICE, T_SPIKES, T_LAVA, T_SPRING, T_COIN, T_CHECK,
                              T_START, T_GOAL, T_ENEMY, T_FLYER, T_HOPPER, T_DECO1, T_DECO2, T_DECO3 };
#define NPAL ((int)sizeof(palList))
static int palIndex(int t) { for (int i = 0; i < NPAL; i++) if (palList[i] == t) return i; return 0; }
#define UNDO_MAX 24
static u8 undoBuf[UNDO_MAX][LH][LW];
static int undoCount = 0, undoPos = 0;
static int lastPaintC = -1, lastPaintR = -1;

static void pushUndo(void) {
	memcpy(undoBuf[undoPos], level, sizeof(level));
	undoPos = (undoPos + 1) % UNDO_MAX;
	if (undoCount < UNDO_MAX) undoCount++;
}
static void popUndo(void) {
	if (!undoCount) { setMsg("NICHTS R\x82" "CKG\x80NGIG ZU MACHEN"); return; }
	undoPos = (undoPos + UNDO_MAX - 1) % UNDO_MAX;
	undoCount--;
	memcpy(level, undoBuf[undoPos], sizeof(level));
	dirty = true;
	setMsg("R\x82" "CKG\x80NGIG");
}
static void placeTile(int c, int r, int t) {
	if (c < 0 || c >= LW || r < 0 || r >= LH || level[r][c] == t) return;
	if (t == T_START)
		for (int rr = 0; rr < LH; rr++) for (int cc = 0; cc < LW; cc++) if (level[rr][cc] == T_START) level[rr][cc] = T_EMPTY;
	level[r][c] = t;
	dirty = true;
}
static void paintLine(int c0, int r0, int c1, int r1, int t) {
	int dc = iabs(c1 - c0), dr = iabs(r1 - r0), n = dc > dr ? dc : dr;
	for (int i = 0; i <= n; i++) placeTile(n ? c0 + (c1 - c0) * i / n : c0, n ? r0 + (r1 - r0) * i / n : r0, t);
}
static void tileIcon(u16* b, int t, int x, int y, int s) {
	if (t == T_EMPTY) {
		rectOutline(b, x, y, 16 * s, 16 * s, C(20, 8, 8));
		for (int k = 0; k < 16 * s; k++) { pset(b, x + k, y + k, C(28, 8, 8)); pset(b, x + 16 * s - 1 - k, y + k, C(28, 8, 8)); }
	} else if (t == T_ENEMY) blitSpr(b, wd.enemy[0], TS, TS, x, y, s, false);
	else if (t == T_FLYER || t == T_HOPPER) blitSpr(b, wd.enemy2[t == T_HOPPER][0], TS, TS, x, y, s, false);
	else blitSpr(b, tileGfx[t == T_GROUND ? T_GRASS : t], TS, TS, x, y, s, false);
}

static void renderEditorTop(void) {
	for (int y = 0; y < H; y++) fillRect(top, 0, y, W, 1, C(2, 3 + y / 24, 8 + y / 16));
	char tmp[48];
	sprintf(tmp, "LEVEL %d VON %d", curLevel + 1, NLEV);
	drawTextCentered(top, W / 2, 4, tmp, C(31, 31, 31), 2);
	sprintf(tmp, "THEMA: %s (X)   LEVEL: OBEN/UNTEN", themeNames[theme]);
	drawText(top, (W - textWidth(tmp, 1)) / 2, 24, tmp, C(20, 24, 28), 1);
	drawMinimap(top, level, 0, 38, editX);
	fillRect(top, 8, 72, 56, 56, C(1, 2, 5));
	rectOutline(top, 8, 72, 56, 56, C(16, 28, 31));
	tileIcon(top, curTile, 12, 76, 3);
	drawTextShadow(top, 74, 78, tileName(curTile), C(31, 31, 31), 2);
	static const char* hints[T_COUNT] = {
		"ENTFERNT BL\x81" "CKE", "BODEN MIT GRAS", "FESTER BLOCK", "VON UNTEN DURCHSPRINGBAR",
		"KOSTET EIN HERZ", "EINSAMMELN", "KATAPULTIERT NACH OBEN", "DEIN GEMALTER GEGNER",
		"HIER STARTET DEIN HELD", "LEVEL GESCHAFFT", "RUTSCHIG!", "HEISS! SOFORT VORBEI",
		"CHECKPOINT ZUM WEITERSPIELEN", "NUR ZUM ANSCHAUEN", "NUR ZUM ANSCHAUEN", "NUR ZUM ANSCHAUEN"
	};
	drawText(top, 74, 98, curTile < T_COUNT ? hints[curTile] : curTile == T_FLYER ? "FLIEGT HIN UND HER" : "SPRINGT DIR ENTGEGEN", C(20, 22, 26), 1);
	drawText(top, 74, 110, "BL\x81" "CKE SELBST MALEN: IM MEN\x82", C(14, 16, 22), 1);
	drawMsg(top, 136);
	static const char* help[] = {
		"STIFT: BAUEN     < >: SCROLLEN   A: BL\x81" "CKE",
		"L/R: BLOCK  B: R\x82" "CKG\x80NGIG  Y: RADIERER",
		"START: TESTEN    SELECT: MEN\x82",
	};
	for (int i = 0; i < 3; i++) drawText(top, 4, 152 + i * 12, help[i], C(16, 18, 24), 1);
}

static Rect palRect(int i) { return (Rect){ 3 + (i % 5) * 50, 17 + (i / 5) * 43, 49, 42 }; }
static const char* palLabel(int t) { return t == T_PLATFORM ? "BRETT" : t == T_EMPTY ? "WEG" : tileName(t); }
static void renderPalette(void) {
	renderScene(bot, level, editX, true);
	darkenRect(bot, 0, 0, W, H, 70);
	titleBar(bot, "BLOCK W\x80HLEN", "A/B: ZUR\x82" "CK");
	for (int i = 0; i < NPAL; i++) {
		int t = palList[i];
		Rect r = palRect(i);
		fillRect(bot, r.x, r.y, r.w, r.h, t == curTile ? C(6, 16, 24) : C(3, 4, 9));
		rectOutline(bot, r.x, r.y, r.w, r.h, t == curTile ? C(16, 28, 31) : C(10, 14, 22));
		tileIcon(bot, t, r.x + 8, r.y + 1, 2);
		drawText(bot, r.x + (r.w - textWidth(palLabel(t), 1)) / 2, r.y + 34, palLabel(t), C(28, 28, 30), 1);
	}
}

static void switchLevel(int d) {
	curLevel = (curLevel + d + NLEV) % NLEV;
	undoCount = 0; editX = 0;
	applyLevelTheme();
	char m[32]; sprintf(m, "LEVEL %d", curLevel + 1); setMsg(m);
}

static void editorInput(u32 down, u32 held) {
	if (down & KEY_START) { adventure = false; deaths = 0; startPlay(); return; }
	if (down & KEY_SELECT) { state = ST_TITLE; return; }
	if (down & KEY_A) { state = ST_PALETTE; return; }
	if (down & KEY_B) popUndo();
	if (down & KEY_X) {
		wd.theme[curLevel] = (wd.theme[curLevel] + 1) % THEMES; applyLevelTheme(); dirty = true;
		char m[32]; sprintf(m, "THEMA: %s", themeNames[theme]); setMsg(m);
	}
	if (down & KEY_Y) { if (curTile == T_EMPTY) curTile = lastTile; else { lastTile = curTile; curTile = T_EMPTY; } }
	if (down & KEY_R) { curTile = palList[(palIndex(curTile) + 1) % NPAL]; if (curTile) lastTile = curTile; }
	if (down & KEY_L) { curTile = palList[(palIndex(curTile) + NPAL - 1) % NPAL]; if (curTile) lastTile = curTile; }
	if (down & KEY_UP) switchLevel(-1);
	if (down & KEY_DOWN) switchLevel(1);
	if (held & KEY_RIGHT) editX += 5;
	if (held & KEY_LEFT)  editX -= 5;
	editX = clampi(editX, 0, LW * TS - W);
	if (held & KEY_TOUCH) {
		touchPosition tp; touchRead(&tp);
		int c = (tp.px + editX) / TS, r = tp.py / TS;
		if (down & KEY_TOUCH) { pushUndo(); lastPaintC = c; lastPaintR = r; }
		paintLine(lastPaintC, lastPaintR, c, r, curTile);
		lastPaintC = c; lastPaintR = r;
	}
}

// ---------------------------------------------------------------------------
// Worlds menu (save / load)
// ---------------------------------------------------------------------------
static Rect slotRect(int s) { return (Rect){ 6 + (s % 3) * 82, 34 + (s / 3) * 44, 78, 38 }; }
enum { M_SAVE, M_LOAD, M_NEW, M_DEFAULT, M_BACK, M_COUNT };
static const char* menuLabels[M_COUNT] = { "SPEICHERN", "LADEN", "LEERE LEVEL", "STANDARD", "ZUR\x82" "CK" };
static int confirmM = -1, confirmT = 0;
static Rect menuRect(int m) {
	if (m < 2) return (Rect){ 6 + m * 124, 128, 120, 22 };
	return (Rect){ 6 + (m - 2) * 82, 156, 78, 22 };
}
static void renderMenu(void) {
	gradientBg(bot);
	titleBar(bot, "WELTEN", fatOk ? "SD-KARTE OK" : "KEINE SD!");
	drawText(bot, 6, 20, "SPEICHERPLATZ W\x80HLEN:", C(20, 22, 26), 1);
	for (int s = 0; s < SLOTS; s++) {
		Rect r = slotRect(s);
		bool sel = s == slot;
		fillRect(bot, r.x, r.y, r.w, r.h, sel ? C(6, 16, 24) : C(3, 4, 9));
		rectOutline(bot, r.x, r.y, r.w, r.h, sel ? C(16, 28, 31) : C(10, 14, 22));
		char tmp[16]; sprintf(tmp, "WELT %d", s + 1);
		drawTextShadow(bot, r.x + (r.w - textWidth(tmp, 1)) / 2, r.y + 8, tmp, C(31, 31, 31), 1);
		const char* st = slotUsed[s] ? "BELEGT" : "LEER";
		drawText(bot, r.x + (r.w - textWidth(st, 1)) / 2, r.y + 22, st, slotUsed[s] ? C(10, 28, 12) : C(14, 14, 18), 1);
	}
	for (int m = 0; m < M_COUNT; m++) drawButton(bot, menuRect(m), menuLabels[m], m == M_SAVE || m == M_LOAD || m == confirmM);
	drawText(bot, 6, 183, "DATEIEN: SD-KARTE / ZEICHENWELT /", C(12, 12, 18), 1);
}
static void renderMenuTop(void) {
	for (int y = 0; y < H; y++) fillRect(top, 0, y, W, 1, C(2, 3 + y / 24, 8 + y / 16));
	char tmp[48];
	sprintf(tmp, "WELT %d", slot + 1);
	drawTextCentered(top, W / 2, 4, tmp, C(31, 31, 31), 2);
	if (previewOk) {
		blitSpr(top, prevWorld.hero[0], HW, HH, 12, 26, 2, false);
		blitSpr(top, prevWorld.enemy[0], TS, TS, 50, 42, 2, false);
		for (int k = 0; k < 6; k++) blitTile(top, prevWorld.tiles[paintTiles[k]], 96 + k * 18, 40);
		drawText(top, 96, 62, "VORSCHAU DER GESPEICHERTEN WELT", C(16, 18, 24), 1);
		for (int l = 0; l < NLEV; l++) drawMinimap(top, prevWorld.lvl[l], 0, 82 + l * 28, -1);
	} else {
		drawTextCentered(top, W / 2, 60, fatOk ? "DIESER PLATZ IST LEER" : "SD-KARTE NICHT GEFUNDEN", C(16, 16, 20), 1);
		if (!fatOk) {
			drawTextCentered(top, W / 2, 80, "SPEICHERN BRAUCHT DLDI (R4-MEN\x82)", C(31, 12, 12), 1);
			drawTextCentered(top, W / 2, 92, "DEINE WELT BLEIBT NUR BIS ZUM AUSSCHALTEN", C(20, 20, 24), 1);
		}
	}
	if (dirty) drawTextCentered(top, W / 2, 168, "AKTUELLE WELT: NICHT GESPEICHERT", C(31, 24, 10), 1);
	drawMsg(top, 180);
}
static void loadedWorld(void) {
	curLevel = 0; editX = 0; undoCount = 0; pundoCount = 0; dirty = false;
	applyLevelTheme();
}
static void menuAction(int m) {
	char tmp[48];
	if ((m == M_NEW || m == M_DEFAULT) && confirmM != m) { confirmM = m; confirmT = 180; setMsg("NOCHMAL TIPPEN ZUM BEST\x80TIGEN"); return; }
	confirmM = -1;
	switch (m) {
		case M_SAVE:
			if (!fatOk) { setMsg("KEINE SD-KARTE - SPEICHERN NICHT M\x81GLICH"); break; }
			if (writeWorldFile(slot)) { loadedSlot = slot; dirty = false; sprintf(tmp, "IN WELT %d GESPEICHERT", slot + 1); setMsg(tmp); }
			else setMsg("FEHLER BEIM SPEICHERN");
			scanSlots();
			break;
		case M_LOAD:
			if (!fatOk || !slotUsed[slot]) { setMsg("DIESER PLATZ IST LEER"); break; }
			if (readWorldFile(slot, &prevWorld)) {
				memcpy(&wd, &prevWorld, sizeof(World)); loadedSlot = slot; loadedWorld();
				sprintf(tmp, "WELT %d GELADEN", slot + 1); setMsg(tmp); state = ST_TITLE;
			} else setMsg("FEHLER BEIM LADEN");
			break;
		case M_NEW:
			blankLevels(); loadedSlot = -1; loadedWorld(); dirty = true;
			setMsg("3 LEERE LEVEL - ZEICHNUNGEN BLEIBEN");
			break;
		case M_DEFAULT:
			buildDefaultWorld(); loadedSlot = -1; loadedWorld();
			setMsg("STANDARD-WELT GELADEN");
			break;
		case M_BACK: state = ST_TITLE; break;
	}
}

// --- play status (bottom) ---
static const Rect btnRestart = { 8, 120, 116, 24 }, btnLeave = { 132, 120, 116, 24 };
static void renderPlayBottom(void) {
	gradientBg(bot);
	char tmp[48];
	if (adventure) sprintf(tmp, "ABENTEUER - LEVEL %d/%d", curLevel + 1, NLEV);
	else sprintf(tmp, "TESTLAUF - LEVEL %d", curLevel + 1);
	titleBar(bot, tmp, state == ST_WIN ? "ZIEL!" : NULL);
	int maxH = clampi(wd.abil[AB_HEARTS], 1, 5);
	for (int i = 0; i < maxH; i++) drawHeart(bot, 10 + i * 18, 22, 2, i < hearts);
	sprintf(tmp, "M\x82NZEN %d/%d", coins, coinsTotal);
	drawTextShadow(bot, 10, 42, tmp, C(31, 28, 8), 2);
	int sec = playFrames / 60;
	sprintf(tmp, "ZEIT %d:%02d", sec / 60, sec % 60);
	drawTextShadow(bot, 10, 64, tmp, C(31, 31, 31), 2);
	sprintf(tmp, "VERSUCHE %d", deaths + 1);
	drawTextShadow(bot, 10, 86, tmp, C(20, 24, 28), 2);
	blitSpr(bot, wd.hero[heroFrame()], HW, HH, 196, 30, 3, pl.facing < 0);
	drawButton(bot, btnRestart, state == ST_WIN ? "NOCHMAL" : "NEUSTART", false);
	drawButton(bot, btnLeave, adventure ? "ZUM MEN\x82" : "ZUM EDITOR", true);
	drawText(bot, 8, 156, "< >: LAUFEN    Y HALTEN: RENNEN", C(16, 18, 24), 1);
	drawText(bot, 8, 168, wd.abil[AB_THROW] ? "A/B: SPRINGEN  X: WERFEN" : "A/B: SPRINGEN", C(16, 18, 24), 1);
	drawText(bot, 8, 180, "SELECT: NEUSTART  START: ZUR\x82" "CK", C(16, 18, 24), 1);
}

// ---------------------------------------------------------------------------
// Main
// ---------------------------------------------------------------------------
static int mainBg, subBg, backBuf = 1;

static void videoInit(void) {
	videoSetMode(MODE_5_2D);
	videoSetModeSub(MODE_5_2D);
	vramSetBankA(VRAM_A_MAIN_BG_0x06000000);
	vramSetBankB(VRAM_B_MAIN_BG_0x06020000);
	vramSetBankC(VRAM_C_SUB_BG_0x06200000);
	mainBg = bgInit(3, BgType_Bmp16, BgSize_B16_256x256, 0, 0);
	subBg  = bgInitSub(3, BgType_Bmp16, BgSize_B16_256x256, 0, 0);
	lcdMainOnTop();
}

static void present(void) {
	DC_FlushRange(top, sizeof(top));
	DC_FlushRange(bot, sizeof(bot));
	dmaCopyWords(3, top, BG_GFX + (backBuf ? 0x10000 : 0), sizeof(top));
	dmaCopyWords(3, bot, bgGetGfxPtr(subBg), sizeof(bot));
}

static void titleAction(int i) {
	sfx(SFX_CLICK);
	switch (i) {
		case TB_PLAY:
			adventure = true; curLevel = 0; advCoins = advFrames = 0; deaths = 0;
			applyLevelTheme(); startPlay(); break;
		case TB_BUILD:  state = ST_EDIT; editX = clampi(editX, 0, LW * TS - W); break;
		case TB_HERO:   openPaint(G_HERO); break;
		case TB_ENEMY:  openPaint(G_ENEMY); break;
		case TB_TILES:  openPaint(G_TILES); break;
		case TB_SHOT:   openPaint(G_SHOT); break;
		case TB_ABIL:   state = ST_ABIL; break;
		case TB_MUSIC:  state = ST_MUSIC; break;
		case TB_WORLDS: confirmM = -1; scanSlots(); state = ST_MENU; break;
	}
}

int main(void) {
	videoInit();
	soundEnable();
	initMidi();
	keysSetRepeat(20, 4);
	buildDefaultWorld();
	applyLevelTheme();
	fatOk = fatInitDefault();
	if (fatOk) mkdir(SAVE_DIR, 0777);
	scanSlots();
	setMsg(fatOk ? "WILLKOMMEN! MAL DIR DEINEN HELDEN" : "KEINE SD-KARTE GEFUNDEN (DLDI?)");

	while (pmMainLoop()) {
		swiWaitForVBlank();
		bgSetMapBase(mainBg, backBuf ? 8 : 0);
		backBuf ^= 1;
		frameCount++;

		scanKeys();
		u32 down = keysDown(), held = keysHeld(), rep = keysDownRepeat();
		touchPosition tp = { 0 };
		if (down & KEY_TOUCH) touchRead(&tp);

		switch (state) {
			case ST_TITLE:
				if (down & KEY_TOUCH) for (int i = 0; i < TB_COUNT; i++) if (inRect(titleRect(i), tp.px, tp.py)) titleAction(i);
				if (down & KEY_START) titleAction(TB_PLAY);
				if (state == ST_TITLE) { renderTitleTop(); renderTitleBottom(); }
				break;
			case ST_PAINT:
				paintInput(down, held, rep);
				if (state == ST_PAINT) { renderPaintTop(); renderPaintBottom(); }
				break;
			case ST_MUSIC:
				musicInput(down, rep);
				if (state == ST_MUSIC) { renderMusicTop(); renderMusicBottom(); }
				break;
			case ST_MELODY:
				melodyInput(down, held);
				if (state == ST_MELODY) { renderMelodyTop(); renderMelodyBottom(); }
				break;
			case ST_ABIL:
				abilInput(down);
				if (state == ST_ABIL) { renderAbilTop(); renderAbilBottom(); }
				break;
			case ST_EDIT:
				editorInput(down, held);
				if (state == ST_EDIT) { renderEditorTop(); renderScene(bot, level, editX, true); }
				break;
			case ST_PALETTE:
				if (down & (KEY_A | KEY_B)) state = ST_EDIT;
				if (down & KEY_TOUCH)
					for (int i = 0; i < NPAL; i++)
						if (inRect(palRect(i), tp.px, tp.py)) { curTile = palList[i]; if (curTile) lastTile = curTile; state = ST_EDIT; }
				renderEditorTop();
				renderPalette();
				break;
			case ST_MENU:
				if (confirmT && --confirmT == 0) confirmM = -1;
				if (down & KEY_B) state = ST_TITLE;
				if (down & KEY_TOUCH) {
					if (inRect(backZone, tp.px, tp.py)) state = ST_TITLE;
					for (int s = 0; s < SLOTS; s++) if (inRect(slotRect(s), tp.px, tp.py)) { slot = s; scanSlots(); }
					for (int m = 0; m < M_COUNT; m++) if (inRect(menuRect(m), tp.px, tp.py)) menuAction(m);
				}
				if (down & KEY_RIGHT) { slot = (slot + 1) % SLOTS; scanSlots(); }
				if (down & KEY_LEFT)  { slot = (slot + SLOTS - 1) % SLOTS; scanSlots(); }
				if (down & KEY_A) menuAction(M_SAVE);
				if (down & KEY_X) menuAction(M_LOAD);
				if (state == ST_MENU) { renderMenuTop(); renderMenu(); }
				break;
			case ST_PLAY:
			case ST_WIN: {
				bool leave = (down & KEY_START) || ((down & KEY_TOUCH) && inRect(btnLeave, tp.px, tp.py));
				bool restart = (down & KEY_SELECT) || ((down & KEY_TOUCH) && inRect(btnRestart, tp.px, tp.py));
				if (leave) { state = adventure ? ST_TITLE : ST_EDIT; break; }
				if (state == ST_WIN && (down & KEY_A)) {
					if (!adventure) restart = true;
					else if (curLevel < NLEV - 1) {
						advCoins += coins; advFrames += playFrames;
						curLevel++; applyLevelTheme(); startPlay();
					} else { state = ST_TITLE; curLevel = 0; applyLevelTheme(); break; }
				}
				if (restart) { startPlay(); deaths = 0; }
				if (state == ST_PLAY) {
					if (deathTimer) {
						if (--deathTimer == 0) {
							if (cpActive) respawn();
							else { int d = deaths; startPlay(); deaths = d; }
						}
					} else {
						playFrames++;
						updatePlayer(held, down);
						updateEnemies();
						updateThrows();
					}
				}
				updateParticles();
				renderGame();
				renderPlayBottom();
				break;
			}
		}
		sfxUpdate();
		musicUpdate(wantedSong());
		present();
	}
	return 0;
}
