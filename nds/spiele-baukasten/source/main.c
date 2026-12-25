// Spiele-Baukasten
// Level editor + jump'n'run for Nintendo DS / DS Lite.
//
// Editor: build on the touchscreen, overview on the top screen.
// Play:   game on the top screen, status on the touchscreen.
// Levels are saved to the SD card (/baukasten/levelN.lvl).

#include <nds.h>
#include <fat.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <sys/stat.h>
#include "font.h"

#ifndef SAVE_DIR
#define SAVE_DIR "/baukasten"
#endif

// ---------------------------------------------------------------------------
// Basics
// ---------------------------------------------------------------------------
#define W  256
#define H  192
#define TS 16                 // tile size in pixels
#define LW 128                // level width in tiles
#define LH 12                 // level height in tiles (= one screen)
#define C(r, g, b) ((u16)((r) | ((g) << 5) | ((b) << 10) | 0x8000))

static inline int clampi(int v, int lo, int hi) { return v < lo ? lo : (v > hi ? hi : v); }
static inline int iabs(int v) { return v < 0 ? -v : v; }
static u32 rngState = 0xC0FFEE;
static inline u32 rnd(void) { rngState = rngState * 1664525u + 1013904223u; return rngState >> 8; }

enum { T_EMPTY, T_GROUND, T_BRICK, T_PLATFORM, T_SPIKES, T_COIN, T_SPRING, T_ENEMY, T_START, T_GOAL, T_ICE, T_LAVA, T_COUNT };
static const char* tileNames[T_COUNT] = {
	"RADIERER", "ERDE", "STEIN", "PLATTFORM", "STACHELN", "M\x82NZE", "FEDER", "GEGNER", "START", "ZIEL", "EIS", "LAVA"
};
#define T_GRASS T_COUNT       // extra graphic: ground with grass on top

static u8 level[LH][LW];      // the level being edited
static u8 play[LH][LW];       // working copy while playing

enum { ST_EDIT, ST_PALETTE, ST_MENU, ST_PLAY, ST_WIN };
static int state = ST_EDIT;
static int frameCount = 0;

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
	int r = ((a & 31) * s) >> 8, g = (((a >> 5) & 31) * s) >> 8, bl = (((a >> 10) & 31) * s) >> 8;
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

// ---------------------------------------------------------------------------
// Graphics: procedurally drawn tiles and sprites (all original)
// ---------------------------------------------------------------------------
static u16 tileGfx[T_COUNT + 1][TS * TS];   // 0 = transparent
static s16 hillFar[512], hillNear[512];
#define THEMES 6
enum { TH_MEADOW, TH_EVENING, TH_NIGHT, TH_SNOW, TH_CAVE, TH_RETRO };
static const char* themeNames[THEMES] = { "WIESE", "ABEND", "NACHT", "SCHNEE", "H\x81HLE", "RETRO 80" };
typedef struct { u8 top[3], bot[3]; u16 cloudA, cloudB, hillFar, hillNear, grassHi, grass; bool clouds; } Theme;
static const Theme themes[THEMES] = {
	{ {8,16,29}, {20,26,31}, C(31,31,31), C(26,28,31), C(12,22,22), C(7,18,12), C(14,28,8), C(6,22,5), true },
	{ {10,6,20}, {31,16,8}, C(31,20,14), C(26,12,14), C(16,8,16), C(9,4,10), C(16,20,6), C(8,14,4), true },
	{ {1,2,8}, {6,8,18}, C(8,10,18), C(6,7,14), C(4,6,12), C(2,4,8), C(4,14,8), C(2,10,5), true },
	{ {16,22,30}, {28,30,31}, C(31,31,31), C(26,28,31), C(24,28,31), C(20,24,28), C(31,31,31), C(26,28,31), true },
	{ {3,2,2}, {8,6,5}, 0, 0, C(10,8,7), C(6,5,4), C(10,16,6), C(6,10,4), false },
	{ {2,0,8}, {24,4,20}, 0, 0, C(12,0,20), C(6,0,12), C(31,6,24), C(20,2,18), false },
};
static int theme = 0;
#define TH (&themes[theme])
static void themeExtras(void) {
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
}

static void gpix(int t, int x, int y, u16 c) { if ((unsigned)x < TS && (unsigned)y < TS) tileGfx[t][y * TS + x] = c; }

static void buildGraphics(void) {
	memset(tileGfx, 0, sizeof(tileGfx));
	u32 save = rngState; rngState = 4242;
	for (int y = 0; y < TS; y++)
		for (int x = 0; x < TS; x++) {
			// dirt with speckles
			int n = rnd() % 10;
			u16 dirt = n == 0 ? C(12, 6, 2) : (n == 1 ? C(22, 13, 6) : C(17, 9, 4));
			gpix(T_GROUND, x, y, dirt);
			// grass top
			int blade = 3 + ((x * 7 + 3) % 3);
			u16 g = y < blade ? (y == 0 ? TH->grassHi : TH->grass) : (y == blade ? scaleCol(TH->grass, 140) : dirt);
			gpix(T_GRASS, x, y, g);
			// bricks with mortar
			int row = y / 8, off = (row & 1) ? 4 : 0;
			bool mortar = (y % 8 == 7) || ((x + off) % 8 == 7);
			u16 br = mortar ? C(20, 18, 16) : ((y % 8 == 0) ? C(28, 14, 8) : C(23, 9, 5));
			gpix(T_BRICK, x, y, br);
		}
	rngState = save;
	// platform: wooden plank on top
	for (int x = 0; x < TS; x++)
		for (int y = 0; y < 6; y++) {
			u16 c = (y == 0) ? C(29, 21, 11) : (y == 5 ? C(12, 7, 3) : C(24, 15, 7));
			if (x == 0 || x == 15) c = C(12, 7, 3);
			if (y > 0 && y < 5 && (x == 5 || x == 11)) c = C(17, 10, 4);
			gpix(T_PLATFORM, x, y, c);
		}
	// spikes: 4 metal triangles in the lower half
	for (int s = 0; s < 4; s++)
		for (int y = 0; y < 8; y++) {
			int hw = (y + 1) / 2;
			for (int x = -hw; x <= hw - 1; x++) {
				int px = s * 4 + 2 + x;
				u16 c = x < 0 ? C(28, 28, 30) : C(16, 16, 20);
				gpix(T_SPIKES, px, 8 + y, c);
			}
		}
	// spring: base, coil, top plate
	for (int x = 2; x < 14; x++) { gpix(T_SPRING, x, 14, C(10, 10, 12)); gpix(T_SPRING, x, 15, C(6, 6, 8)); }
	for (int y = 6; y < 14; y++)
		for (int x = 4; x < 12; x++)
			if (((y + (x > 7 ? 1 : 0)) & 1) == 0 && (x == 4 + ((y >> 1) & 1) * 0 || x > 4)) gpix(T_SPRING, x, y, (y & 2) ? C(22, 22, 24) : C(14, 14, 18));
	for (int x = 1; x < 15; x++) for (int y = 3; y < 6; y++) gpix(T_SPRING, x, y, y == 3 ? C(31, 12, 12) : C(24, 4, 4));
	// start marker (editor only): green arrow pad
	for (int x = 2; x < 14; x++) { gpix(T_START, x, 14, C(4, 24, 8)); gpix(T_START, x, 15, C(2, 14, 4)); }
	for (int y = 2; y < 12; y++) {
		int hw = y < 7 ? (y - 2) : 2;
		for (int x = 8 - hw; x <= 7 + hw; x++) gpix(T_START, x, y, C(10, 31, 12));
	}
	// goal: pole with a pennant and a star
	for (int y = 1; y < 16; y++) { gpix(T_GOAL, 3, y, C(26, 26, 28)); gpix(T_GOAL, 4, y, C(16, 16, 20)); }
	for (int x = 2; x < 6; x++) gpix(T_GOAL, x, 0, C(31, 28, 6));
	for (int y = 2; y < 10; y++) {
		int len = 10 - iabs(y - 6) * 2;
		for (int x = 5; x < 5 + len; x++) gpix(T_GOAL, x, y, (x + y) & 1 ? C(4, 26, 31) : C(2, 18, 28));
	}
	gpix(T_GOAL, 8, 6, C(31, 31, 31)); gpix(T_GOAL, 7, 6, C(31, 31, 31)); gpix(T_GOAL, 8, 5, C(31, 31, 31)); gpix(T_GOAL, 8, 7, C(31, 31, 31));

	// ice: light blue with shine
	for (int y = 0; y < TS; y++)
		for (int x = 0; x < TS; x++) {
			u16 c = C(18, 26, 31);
			if (((x + y) % 7) == 0 && x > 1 && x < 14 && y > 1 && y < 10) c = C(30, 31, 31);
			if (y == 0) c = C(28, 31, 31);
			if (y == 15 || x == 15) c = C(10, 18, 26);
			gpix(T_ICE, x, y, c);
		}
	// lava: glowing with bubbles
	for (int y = 0; y < TS; y++)
		for (int x = 0; x < TS; x++) {
			int wave = (x / 4) & 1;
			u16 c = y < 2 + wave ? 0 : (y < 5 ? C(31, 22, 2) : C(28, 8 + ((x * 3 + y * 5) % 7), 0));
			if ((x == 4 && y == 8) || (x == 11 && y == 11) || (x == 7 && y == 13)) c = C(31, 28, 10);
			gpix(T_LAVA, x, y, c);
		}
	// sky gradient + clouds
	for (int y = 0; y < H; y++) {
		u16 c = C(TH->top[0] + (TH->bot[0] - TH->top[0]) * y / H, TH->top[1] + (TH->bot[1] - TH->top[1]) * y / H, TH->top[2] + (TH->bot[2] - TH->top[2]) * y / H);
		for (int x = 0; x < W; x++) sky[y * W + x] = c;
	}
	static const s16 clouds[][3] = { { 30, 22, 14 }, { 52, 18, 10 }, { 140, 40, 16 }, { 162, 36, 11 }, { 220, 16, 12 }, { 96, 60, 8 } };
	for (unsigned i = 0; i < sizeof clouds / sizeof *clouds; i++) {
		int cx = clouds[i][0], cy = clouds[i][1], r = clouds[i][2];
		for (int y = -r; y <= r; y++)
			for (int x = -2 * r; x <= 2 * r; x++)
				if (TH->clouds && x * x + 4 * y * y <= 4 * r * r) pset(sky, cx + x, cy + y / 2, y < 0 ? TH->cloudA : TH->cloudB);
	}
	themeExtras();
	// parallax hill profiles (512 px repeating)
	for (int x = 0; x < 512; x++) {
		int a = x * 64;                                   // 512 px = 1 full circle
		hillFar[x]  = 56 + (sinLerp(a) * 14 >> 12) + (sinLerp(a * 3 + 5000) * 6 >> 12);
		hillNear[x] = 30 + (sinLerp(a * 2 + 9000) * 10 >> 12) + (sinLerp(a * 5) * 4 >> 12);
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
static void blitTileScaled(u16* b, const u16* g, int sx, int sy, int s) {
	for (int y = 0; y < TS; y++)
		for (int x = 0; x < TS; x++) {
			u16 c = g[y * TS + x];
			if (c) fillRect(b, sx + x * s, sy + y * s, s, s, c);
		}
}

static void drawCoin(u16* b, int sx, int sy, int t, int s) {
	int cx = sx + 8 * s, cy = sy + 8 * s, r = 5 * s;
	int w = (iabs(cosLerp(t * 300)) * r >> 12) + s;      // spinning
	for (int y = -r; y <= r; y++)
		for (int x = -w; x <= w; x++) {
			int d = (x * x * r * r) / (w * w) + y * y;
			if (d > r * r) continue;
			u16 c = d > (r - s) * (r - s) ? C(22, 14, 0) : C(31, 26, 4);
			if (x < 0 && y < 0 && d < (r * r) / 3) c = C(31, 31, 20);
			pset(b, cx + x, cy + y, c);
		}
}

// The player: "Bit", a small cube robot. Sprite 12x16, hitbox 10x14.
static void drawBit(u16* b, int sx, int sy, int facing, int walk, bool air) {
	u16 out = C(2, 8, 10), body = C(6, 22, 26), hi = C(16, 29, 31);
	fillRect(b, sx + 5, sy + 1, 2, 2, C(20, 20, 22));           // antenna
	fillRect(b, sx + 4, sy - 1, 4, 2, C(31, 6, 6));
	fillRect(b, sx, sy + 3, 12, 10, out);
	fillRect(b, sx + 1, sy + 4, 10, 8, body);
	fillRect(b, sx + 1, sy + 4, 10, 1, hi);
	int ex = facing > 0 ? 1 : 0;
	fillRect(b, sx + 2 + ex, sy + 6, 3, 3, C(31, 31, 31));      // eyes
	fillRect(b, sx + 7 + ex, sy + 6, 3, 3, C(31, 31, 31));
	fillRect(b, sx + 3 + ex + (facing > 0), sy + 7, 1, 2, C(0, 0, 0));
	fillRect(b, sx + 8 + ex + (facing > 0), sy + 7, 1, 2, C(0, 0, 0));
	int f = air ? 1 : ((walk >> 2) & 1);
	fillRect(b, sx + 1 + f, sy + 13, 3, 3, out);                 // feet
	fillRect(b, sx + 8 - f, sy + 13, 3, 3, out);
}

// Enemy: "Blubb", a purple slime. Sprite 14x10.
static void drawBlubb(u16* b, int sx, int sy, int dir, int t, bool squashed) {
	if (squashed) {
		fillRect(b, sx - 1, sy + 7, 16, 3, C(14, 4, 18));
		fillRect(b, sx, sy + 7, 14, 1, C(24, 12, 28));
		return;
	}
	int wob = (t >> 3) & 1;
	for (int y = 0; y < 10; y++) {
		int hw = y < 5 ? 3 + y : 7;
		if (y == 0) hw = 3;
		u16 c = y < 2 ? C(26, 12, 30) : C(18, 5, 22);
		fillRect(b, sx + 7 - hw - (y > 6 ? wob : 0), sy + y, hw * 2 + (y > 6 ? wob * 2 : 0), 1, c);
	}
	int ex = dir > 0 ? 1 : -1;
	fillRect(b, sx + 3 + ex, sy + 3, 3, 3, C(31, 31, 31));
	fillRect(b, sx + 8 + ex, sy + 3, 3, 3, C(31, 31, 31));
	fillRect(b, sx + 4 + ex + (dir > 0), sy + 4, 1, 2, C(0, 0, 0));
	fillRect(b, sx + 9 + ex + (dir > 0), sy + 4, 1, 2, C(0, 0, 0));
}

// Background + tiles of a map. editor=true also shows start/enemy markers and a grid.
static void renderScene(u16* b, u8 (*map)[LW], int camX, bool editor) {
	memcpy(b, sky, sizeof(sky));
	for (int x = 0; x < W; x++) {
		int hf = hillFar[(x + camX / 4) & 511], hn = hillNear[(x + camX / 2) & 511];
		for (int y = H - hf; y < H; y++) b[y * W + x] = TH->hillFar;
		for (int y = H - hn; y < H; y++) b[y * W + x] = TH->hillNear;
	}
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
				case T_COIN: drawCoin(b, sx, sy, frameCount + c * 7, 1); break;
				case T_ENEMY: if (editor) drawBlubb(b, sx + 1, sy + 6, 1, 0, false); break;
				case T_START: if (editor) blitTile(b, tileGfx[T_START], sx, sy); break;
				default: blitTile(b, tileGfx[t], sx, sy); break;
			}
		}
	if (editor) {
		for (int y = 0; y < H; y += 2)
			for (int x = TS - ox; x < W; x += TS) b[y * W + x] = scaleCol(b[y * W + x], 150);
		for (int y = TS; y < H; y += TS)
			for (int x = 0; x < W; x += 2) b[y * W + x] = scaleCol(b[y * W + x], 150);
	}
}

static u16 tileMapColor(int t) {
	static const u16 cols[T_COUNT] = { 0, C(17, 9, 4), C(26, 11, 6), C(27, 18, 9), C(22, 22, 26), C(31, 27, 4),
		C(31, 6, 6), C(22, 6, 28), C(8, 31, 10), C(4, 28, 31), C(20, 28, 31), C(31, 10, 0) };
	return cols[t];
}

static void drawMinimap(u16* b, u8 (*map)[LW], int x0, int y0, int viewX) {
	fillRect(b, x0 - 1, y0 - 1, LW * 2 + 2, LH * 2 + 2, C(20, 20, 26));
	for (int r = 0; r < LH; r++)
		for (int c = 0; c < LW; c++) {
			u16 col = map[r][c] ? tileMapColor(map[r][c]) : C(4, 7, 14);
			if (map[r][c] == T_GROUND && (r == 0 || map[r - 1][c] != T_GROUND)) col = C(8, 24, 6);
			fillRect(b, x0 + c * 2, y0 + r * 2, 2, 2, col);
		}
	if (viewX >= 0) rectOutline(b, x0 + (viewX / TS) * 2 - 1, y0 - 2, (W / TS) * 2 + 2, LH * 2 + 4, C(31, 31, 31));
}

// ---------------------------------------------------------------------------
// Level files
// ---------------------------------------------------------------------------
#define SLOTS 6
static bool fatOk = false;
static int slot = 0;                 // selected slot in the menu (0..5)
static int loadedSlot = -1;          // slot the current level came from
static bool dirty = false;
static bool slotUsed[SLOTS];
static u8 preview[LH][LW];
static bool previewOk = false;
static int fileTheme = 0;

static void slotPath(int s, char* out) { sprintf(out, SAVE_DIR "/level%d.lvl", s + 1); }

static bool readLevelFile(int s, u8 (*dst)[LW]) {
	char path[64]; slotPath(s, path);
	FILE* f = fopen(path, "rb");
	if (!f) return false;
	u8 hdr[8];
	bool ok = fread(hdr, 1, 8, f) == 8 && !memcmp(hdr, "DSBK", 4) && hdr[4] == 1 && hdr[5] == LW && hdr[6] == LH;
	if (ok) ok = fread(dst, 1, LW * LH, f) == LW * LH;
	if (ok) fileTheme = hdr[7] < THEMES ? hdr[7] : 0;
	fclose(f);
	if (ok) for (int r = 0; r < LH; r++) for (int c = 0; c < LW; c++) if (dst[r][c] >= T_COUNT) dst[r][c] = T_EMPTY;
	return ok;
}

static bool writeLevelFile(int s) {
	char path[64]; slotPath(s, path);
	FILE* f = fopen(path, "wb");
	if (!f) return false;
	u8 hdr[8] = { 'D', 'S', 'B', 'K', 1, LW, LH, (u8)theme };
	bool ok = fwrite(hdr, 1, 8, f) == 8 && fwrite(level, 1, LW * LH, f) == LW * LH;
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
	previewOk = fatOk && slotUsed[slot] && readLevelFile(slot, preview);
}

// ---------------------------------------------------------------------------
// Example level
// ---------------------------------------------------------------------------
static void setRow(int r, int c0, int c1, int t) { for (int c = c0; c <= c1; c++) level[r][c] = t; }
static void setCol(int c, int r0, int r1, int t) { for (int r = r0; r <= r1; r++) level[r][c] = t; }

static void buildExample(void) {
	memset(level, 0, sizeof(level));
	setRow(10, 0, LW - 1, T_GROUND); setRow(11, 0, LW - 1, T_GROUND);
	static const int gaps[][2] = { { 22, 24 }, { 47, 49 }, { 78, 80 }, { 101, 103 } };
	for (int i = 0; i < 4; i++) { setRow(10, gaps[i][0], gaps[i][1], T_EMPTY); setRow(11, gaps[i][0], gaps[i][1], T_EMPTY); }
	level[9][2] = T_START;
	setRow(8, 5, 8, T_COIN);
	setRow(7, 12, 15, T_PLATFORM); setRow(6, 12, 15, T_COIN);
	setCol(17, 9, 9, T_BRICK); setCol(18, 8, 9, T_BRICK); setCol(19, 7, 9, T_BRICK); setCol(20, 7, 9, T_BRICK);
	setRow(5, 22, 24, T_COIN);
	level[9][14] = T_ENEMY; level[9][37] = T_ENEMY;
	setRow(9, 30, 31, T_SPIKES);
	level[9][40] = T_SPRING;
	setRow(2, 41, 47, T_PLATFORM); setRow(1, 42, 45, T_COIN);
	setRow(7, 54, 58, T_BRICK); setRow(6, 54, 58, T_COIN);
	level[9][60] = T_ENEMY;
	setRow(9, 64, 66, T_SPIKES); setRow(8, 63, 67, T_PLATFORM);
	setCol(70, 8, 9, T_BRICK); setCol(73, 7, 9, T_BRICK);
	setRow(6, 77, 81, T_COIN);
	level[9][85] = T_ENEMY; level[9][90] = T_ENEMY;
	setRow(8, 94, 96, T_PLATFORM); setRow(6, 97, 99, T_PLATFORM); setRow(4, 100, 102, T_PLATFORM);
	setRow(3, 100, 102, T_COIN);
	level[9][108] = T_SPRING; setCol(108, 2, 5, T_COIN);
	setCol(117, 9, 9, T_BRICK); setCol(118, 8, 9, T_BRICK); setCol(119, 7, 9, T_BRICK);
	level[9][123] = T_GOAL;
}

// ---------------------------------------------------------------------------
// Game
// ---------------------------------------------------------------------------
#define PW 10
#define PH 14
#define EW 12
#define EH 10
#define MAXE 48
#define MAXP 64

typedef struct { s32 x, y, vx, vy; bool ground; int facing, coyote, jumpBuf, walk; } Player;
typedef struct { s32 x, y, vx, vy; bool alive, ground; int squash; } Enemy;
typedef struct { s32 x, y, vx, vy; int life; u16 col; } Particle;

static Player pl;
static Enemy en[MAXE];
static int enemyCount;
static Particle parts[MAXP];
static int camX = 0, editX = 0;
static int coins, coinsTotal, deaths, playFrames, deathTimer;
static int springAnimTimer, springTx, springTy;
static bool springBoost;
static bool onIce;

// --- sound effects (PSG square + noise channels) ---
enum { SFX_NONE, SFX_JUMP, SFX_COIN, SFX_STOMP, SFX_SPRING, SFX_DEATH, SFX_WIN, SFX_CLICK };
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
		case SFX_COIN:   if (t < 4) sfxTone(988, 70, DutyCycle_50); else if (t < 16) sfxTone(1319, 70 - (t - 4) * 5, DutyCycle_50); else sfxType = SFX_NONE; break;
		case SFX_STOMP:  if (t < 8) { sfxNoiseVol(80 - t * 10); sfxTone(220 - t * 15, 60 - t * 7, DutyCycle_50); } else sfxType = SFX_NONE; break;
		case SFX_SPRING: if (t < 18) sfxTone(200 + t * 70, 70 - t * 3, DutyCycle_12); else sfxType = SFX_NONE; break;
		case SFX_DEATH:  if (t < 36) sfxTone(700 - t * 17, 80 - t * 2, DutyCycle_50); else sfxType = SFX_NONE; break;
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

static void spawnParticles(int x, int y, int n, u16 col, int speed) {
	for (int i = 0, k = 0; i < MAXP && k < n; i++) {
		if (parts[i].life > 0) continue;
		int a = rnd() & 32767;
		int s = speed / 2 + (rnd() % (speed / 2 + 1));
		parts[i] = (Particle){ x << 8, y << 8, (cosLerp(a) * s) >> 12, ((sinLerp(a) * s) >> 12) - 200, 20 + rnd() % 20, col };
		k++;
	}
}

static void startPlay(void) {
	memcpy(play, level, sizeof(level));
	enemyCount = 0; coins = 0; coinsTotal = 0; playFrames = 0; deathTimer = 0; springAnimTimer = 0;
	memset(parts, 0, sizeof(parts));
	springBoost = false;
	pl = (Player){ (24) << 8, 0, 0, 0, false, 1, 0, 0, 0 };
	for (int r = 0; r < LH; r++)
		for (int c = 0; c < LW; c++) {
			int t = play[r][c];
			if (t == T_START) { pl.x = (c * TS + 3) << 8; pl.y = (r * TS + TS - PH) << 8; play[r][c] = T_EMPTY; }
			else if (t == T_ENEMY) {
				if (enemyCount < MAXE) en[enemyCount++] = (Enemy){ (c * TS + 2) << 8, (r * TS + TS - EH) << 8, -180, 0, true, false, 0 };
				play[r][c] = T_EMPTY;
			} else if (t == T_COIN) coinsTotal++;
		}
	camX = clampi((pl.x >> 8) - 100, 0, LW * TS - W);
	state = ST_PLAY;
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
	sfx(SFX_DEATH);
	deaths++;
	spawnParticles((pl.x >> 8) + PW / 2, (pl.y >> 8) + PH / 2, 24, C(6, 22, 26), 700);
	spawnParticles((pl.x >> 8) + PW / 2, (pl.y >> 8) + PH / 2, 8, C(31, 6, 6), 500);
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
	left = *x >> 8; right = (*x >> 8) + w - 1; topY = *y >> 8; bottom = (*y >> 8) + h - 1;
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

static int prevPlayerBottom;
static void updatePlayer(u32 held, u32 down) {
	prevPlayerBottom = (pl.y >> 8) + PH;
	if (down & (KEY_A | KEY_B | KEY_UP)) pl.jumpBuf = 6; else if (pl.jumpBuf) pl.jumpBuf--;
	bool jumpHeld = held & (KEY_A | KEY_B | KEY_UP);
	int maxV = (held & KEY_Y) ? 820 : 560;
	int acc = pl.ground ? (onIce ? 14 : 48) : 32;
	if (held & KEY_LEFT) {
		pl.facing = -1;
		if (pl.vx > -maxV) { pl.vx -= acc; if (pl.vx < -maxV) pl.vx = -maxV; }
		else { pl.vx += 24; if (pl.vx > -maxV) pl.vx = -maxV; }      // slow down after running
	} else if (held & KEY_RIGHT) {
		pl.facing = 1;
		if (pl.vx < maxV) { pl.vx += acc; if (pl.vx > maxV) pl.vx = maxV; }
		else { pl.vx -= 24; if (pl.vx < maxV) pl.vx = maxV; }
	}
	else {
		int fr = pl.ground ? (onIce ? 3 : 40) : 10;
		if (pl.vx > fr) pl.vx -= fr; else if (pl.vx < -fr) pl.vx += fr; else pl.vx = 0;
	}
	pl.coyote = pl.ground ? 6 : (pl.coyote ? pl.coyote - 1 : 0);
	if (pl.jumpBuf && pl.coyote) { pl.vy = -1400; pl.jumpBuf = 0; pl.coyote = 0; pl.ground = false; sfx(SFX_JUMP); }
	if (pl.vy >= 0) springBoost = false;
	pl.vy += ((jumpHeld || springBoost) && pl.vy < 0) ? 70 : 120;
	if (pl.vy > 1536) pl.vy = 1536;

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
			if ((t == T_SPIKES && bottom >= ty * TS + 9) || (t == T_LAVA && bottom >= ty * TS + 4)) killPlayer();
			else if (t == T_COIN) {
				int cx = tx * TS + 8, cy = ty * TS + 8;
				if (cx >= left - 3 && cx <= right + 3 && cy >= topY - 3 && cy <= bottom + 3) {
					play[ty][tx] = T_EMPTY; coins++; sfx(SFX_COIN);
					spawnParticles(cx, cy, 8, C(31, 28, 8), 400);
				}
			} else if (t == T_GOAL && !deathTimer) { state = ST_WIN; sfx(SFX_WIN); spawnParticles(left + 5, topY, 30, C(4, 28, 31), 900); }
		}
	if (topY > H + 8) killPlayer();
}

static void updateEnemies(void) {
	int pLeft = pl.x >> 8, pTop = pl.y >> 8;
	for (int i = 0; i < enemyCount; i++) {
		Enemy* e = &en[i];
		if (e->squash) { e->squash--; continue; }
		if (!e->alive) continue;
		e->vy += 100; if (e->vy > 1536) e->vy = 1536;
		// turn at walls, spikes and edges
		int front = e->vx > 0 ? (e->x >> 8) + EW : (e->x >> 8) - 1;
		int midY = (e->y >> 8) + EH / 2, footY = (e->y >> 8) + EH;
		int ft = tileAt(front >> 4, midY >> 4), below = tileAt(front >> 4, footY >> 4);
		if (e->ground && (isSolid(ft) || ft == T_SPIKES || ft == T_LAVA || (!isSolid(below) && below != T_PLATFORM))) e->vx = -e->vx;
		s32 dir = e->vx;
		bool wall;
		moveBox(&e->x, &e->y, &e->vx, &e->vy, EW, EH, &e->ground, &wall);
		e->vx = wall ? -dir : dir;
		if ((e->y >> 8) > H + 16) { e->alive = false; continue; }

		// player contact
		if (deathTimer) continue;
		int ex = e->x >> 8, ey = e->y >> 8;
		if (pLeft + PW > ex && pLeft < ex + EW && pTop + PH > ey && pTop < ey + EH) {
			if (prevPlayerBottom <= ey + 6) {
				e->alive = false; e->squash = 25; sfx(SFX_STOMP);
				pl.vy = -1000;
				spawnParticles(ex + EW / 2, ey + 4, 10, C(22, 8, 28), 500);
			} else killPlayer();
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

static void renderGame(void) {
	int target = (pl.x >> 8) - W / 2 + pl.facing * 24;
	camX += (target - camX) / 8;
	camX = clampi(camX, 0, LW * TS - W);
	renderScene(top, play, camX, false);
	if (springAnimTimer) {
		springAnimTimer--;
		int sx = springTx * TS - camX, sy = springTy * TS;
		fillRect(top, sx + 1, sy, 14, 3, C(31, 12, 12));
	}
	for (int i = 0; i < enemyCount; i++) {
		Enemy* e = &en[i];
		if (e->alive || e->squash) drawBlubb(top, (e->x >> 8) - 1 - camX, e->y >> 8, e->vx > 0 ? 1 : -1, frameCount + i * 5, !e->alive);
	}
	if (!deathTimer) drawBit(top, (pl.x >> 8) - 1 - camX, (pl.y >> 8) - 2, pl.facing, pl.walk, !pl.ground);
	for (int i = 0; i < MAXP; i++)
		if (parts[i].life > 0) fillRect(top, (parts[i].x >> 8) - camX, parts[i].y >> 8, 2, 2, parts[i].col);

	// HUD
	char tmp[48];
	sprintf(tmp, "M\x82NZEN %d/%d", coins, coinsTotal);
	drawTextShadow(top, 6, 6, tmp, C(31, 31, 31), 1);
	int sec = playFrames / 60;
	sprintf(tmp, "ZEIT %d:%02d", sec / 60, sec % 60);
	drawTextShadow(top, W - 6 - textWidth(tmp, 1), 6, tmp, C(31, 31, 31), 1);
	if (state == ST_WIN) {
		darkenRect(top, 0, 60, W, 70, 120);
		drawTextCentered(top, W / 2, 70, "GESCHAFFT!", C(31, 28, 6), 3);
		sprintf(tmp, "M\x82NZEN %d/%d   ZEIT %d:%02d", coins, coinsTotal, sec / 60, sec % 60);
		drawTextCentered(top, W / 2, 104, tmp, C(31, 31, 31), 1);
		sprintf(tmp, "VERSUCHE %d", deaths + 1);
		drawTextCentered(top, W / 2, 116, tmp, C(24, 24, 28), 1);
	}
}

// ---------------------------------------------------------------------------
// UI (buttons)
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

// --- editor state ---
static int curTile = T_GROUND, lastTile = T_GROUND;
#define UNDO_MAX 24
static u8 undoBuf[UNDO_MAX][LH][LW];
static int undoCount = 0, undoPos = 0;
static int lastPaintC = -1, lastPaintR = -1;
static char msg[48] = "";
static int msgTimer = 0;

static void setMsg(const char* m) { strncpy(msg, m, sizeof(msg) - 1); msg[sizeof(msg) - 1] = 0; msgTimer = 180; }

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
	for (int i = 0; i <= n; i++) {
		int c = n ? c0 + (c1 - c0) * i / n : c0, r = n ? r0 + (r1 - r0) * i / n : r0;
		placeTile(c, r, t);
	}
}

static void renderEditorTop(void) {
	for (int y = 0; y < H; y++) fillRect(top, 0, y, W, 1, C(2, 3 + y / 24, 8 + y / 16));
	drawTextCentered(top, W / 2, 6, "SPIELE-BAUKASTEN", C(31, 31, 31), 2);

	char tmp[48];
	if (loadedSlot >= 0) sprintf(tmp, "LEVEL %d%s", loadedSlot + 1, dirty ? " (NICHT GESPEICHERT)" : "");
	else sprintf(tmp, "NEUES LEVEL%s", dirty ? " (NICHT GESPEICHERT)" : "");
	drawText(top, 0 + (W - textWidth(tmp, 1)) / 2, 26, tmp, dirty ? C(31, 24, 10) : C(20, 24, 28), 1);
	drawMinimap(top, level, 0, 40, editX);

	// current tile
	fillRect(top, 8, 74, 56, 56, C(1, 2, 5));
	rectOutline(top, 8, 74, 56, 56, C(16, 28, 31));
	if (curTile == T_EMPTY) {
		drawText(top, 22, 98, "LEER", C(20, 20, 24), 1);
	} else if (curTile == T_COIN) drawCoin(top, 12, 78, frameCount, 3);
	else if (curTile == T_ENEMY) drawBlubb(top, 29, 97, 1, frameCount, false);
	else blitTileScaled(top, tileGfx[curTile == T_GROUND ? T_GRASS : curTile], 12, 78, 3);
	drawTextShadow(top, 74, 80, tileNames[curTile], C(31, 31, 31), 2);
	static const char* hints[T_COUNT] = {
		"ENTFERNT BL\x81" "CKE", "BODEN MIT GRAS", "FESTER BLOCK", "VON UNTEN DURCHSPRINGBAR",
		"VORSICHT, SPITZ!", "EINSAMMELN", "KATAPULTIERT NACH OBEN", "L\x80UFT HIN UND HER",
		"HIER STARTET BIT", "LEVEL GESCHAFFT", "RUTSCHIG!", "HEISS! NICHT ANFASSEN"
	};
	drawText(top, 74, 100, hints[curTile], C(20, 22, 26), 1);
	{ char th[32]; sprintf(th, "THEMA: %s (X)", themeNames[theme]); drawText(top, 74, 114, th, C(14, 16, 22), 1); }

	if (msgTimer > 0) { msgTimer--; drawTextCentered(top, W / 2, 136, msg, C(31, 28, 8), 1); }

	static const char* help[] = {
		"STIFT: MALEN      < >: SCROLLEN",
		"B: R\x82" "CKG\x80NGIG  Y: RADIERER  X: THEMA",
		"START: TESTEN     SELECT: SPEICHERN/LADEN",
	};
	for (int i = 0; i < 3; i++) drawText(top, 4, 152 + i * 12, help[i], C(16, 18, 24), 1);
}

// --- palette ---
static Rect palRect(int t) { return (Rect){ 6 + (t % 4) * 62, 20 + (t / 4) * 57, 58, 53 }; }

static void renderPalette(void) {
	renderScene(bot, level, editX, true);
	darkenRect(bot, 0, 0, W, H, 70);
	titleBar(bot, "BLOCK W\x80HLEN", "A/B: ZUR\x82" "CK");
	for (int t = 0; t < T_COUNT; t++) {
		Rect r = palRect(t);
		fillRect(bot, r.x, r.y, r.w, r.h, t == curTile ? C(6, 16, 24) : C(3, 4, 9));
		rectOutline(bot, r.x, r.y, r.w, r.h, t == curTile ? C(16, 28, 31) : C(10, 14, 22));
		int ix = r.x + 13, iy = r.y + 4;
		if (t == T_EMPTY) { rectOutline(bot, ix, iy, 32, 32, C(20, 8, 8)); for (int k = 0; k < 32; k++) { pset(bot, ix + k, iy + k, C(28, 8, 8)); pset(bot, ix + 31 - k, iy + k, C(28, 8, 8)); } }
		else if (t == T_COIN) drawCoin(bot, ix, iy, frameCount, 2);
		else if (t == T_ENEMY) drawBlubb(bot, ix + 9, iy + 14, 1, frameCount, false);
		else blitTileScaled(bot, tileGfx[t == T_GROUND ? T_GRASS : t], ix, iy, 2);
		const char* n = tileNames[t];
		int scale = 1;
		drawText(bot, r.x + (r.w - textWidth(n, scale)) / 2, r.y + 42, n, C(28, 28, 30), scale);
	}
}

// --- menu ---
static Rect slotRect(int s) { return (Rect){ 6 + (s % 3) * 82, 34 + (s / 3) * 44, 78, 38 }; }
enum { M_SAVE, M_LOAD, M_NEW, M_EXAMPLE, M_BACK, M_COUNT };
static const char* menuLabels[M_COUNT] = { "SPEICHERN", "LADEN", "NEU", "BEISPIEL", "ZUR\x82" "CK" };
static Rect menuRect(int m) {
	if (m < 2) return (Rect){ 6 + m * 124, 128, 120, 22 };
	return (Rect){ 6 + (m - 2) * 82, 156, 78, 22 };
}

static void renderMenu(void) {
	for (int y = 0; y < H; y++) fillRect(bot, 0, y, W, 1, C(1, 2, 6 + y / 24));
	titleBar(bot, "SPEICHERN / LADEN", fatOk ? "SD-KARTE OK" : "KEINE SD!");
	drawText(bot, 6, 20, "SPEICHERPLATZ W\x80HLEN:", C(20, 22, 26), 1);
	for (int s = 0; s < SLOTS; s++) {
		Rect r = slotRect(s);
		bool sel = s == slot;
		fillRect(bot, r.x, r.y, r.w, r.h, sel ? C(6, 16, 24) : C(3, 4, 9));
		rectOutline(bot, r.x, r.y, r.w, r.h, sel ? C(16, 28, 31) : C(10, 14, 22));
		char tmp[16]; sprintf(tmp, "LEVEL %d", s + 1);
		drawTextShadow(bot, r.x + (r.w - textWidth(tmp, 1)) / 2, r.y + 8, tmp, C(31, 31, 31), 1);
		const char* st = slotUsed[s] ? "BELEGT" : "LEER";
		drawText(bot, r.x + (r.w - textWidth(st, 1)) / 2, r.y + 22, st, slotUsed[s] ? C(10, 28, 12) : C(14, 14, 18), 1);
	}
	for (int m = 0; m < M_COUNT; m++) drawButton(bot, menuRect(m), menuLabels[m], m == M_SAVE || m == M_LOAD);
	drawText(bot, 6, 183, "DATEIEN: SD-KARTE / BAUKASTEN /", C(12, 12, 18), 1);
}

static void renderMenuTop(void) {
	for (int y = 0; y < H; y++) fillRect(top, 0, y, W, 1, C(2, 3 + y / 24, 8 + y / 16));
	drawTextCentered(top, W / 2, 6, "SPIELE-BAUKASTEN", C(31, 31, 31), 2);
	char tmp[48];
	sprintf(tmp, "VORSCHAU LEVEL %d", slot + 1);
	drawTextCentered(top, W / 2, 34, tmp, C(20, 24, 28), 1);
	if (previewOk) drawMinimap(top, preview, 0, 50, -1);
	else {
		fillRect(top, 0, 50, W, LH * 2, C(4, 7, 14));
		drawTextCentered(top, W / 2, 58, fatOk ? "LEER" : "SD-KARTE NICHT GEFUNDEN", C(16, 16, 20), 1);
	}
	drawText(top, 4, 90, "AKTUELLES LEVEL IM EDITOR:", C(16, 18, 24), 1);
	drawMinimap(top, level, 0, 104, -1);
	if (msgTimer > 0) { msgTimer--; drawTextCentered(top, W / 2, 140, msg, C(31, 28, 8), 1); }
	if (!fatOk) {
		drawTextCentered(top, W / 2, 160, "SPEICHERN BRAUCHT DLDI (R4-MEN\x82)", C(31, 12, 12), 1);
		drawTextCentered(top, W / 2, 172, "LEVEL BLEIBT NUR BIS ZUM AUSSCHALTEN", C(20, 20, 24), 1);
	}
}

static void menuAction(int m) {
	char tmp[48];
	switch (m) {
		case M_SAVE:
			if (!fatOk) { setMsg("KEINE SD-KARTE - SPEICHERN NICHT M\x81GLICH"); break; }
			if (writeLevelFile(slot)) { loadedSlot = slot; dirty = false; sprintf(tmp, "IN LEVEL %d GESPEICHERT", slot + 1); setMsg(tmp); }
			else setMsg("FEHLER BEIM SPEICHERN");
			scanSlots();
			break;
		case M_LOAD:
			if (!fatOk || !slotUsed[slot]) { setMsg("DIESER PLATZ IST LEER"); break; }
			pushUndo();
			if (readLevelFile(slot, level)) { loadedSlot = slot; dirty = false; editX = 0; theme = fileTheme; buildGraphics(); sprintf(tmp, "LEVEL %d GELADEN", slot + 1); setMsg(tmp); state = ST_EDIT; }
			else setMsg("FEHLER BEIM LADEN");
			break;
		case M_NEW:
			pushUndo();
			memset(level, 0, sizeof(level));
			for (int c = 0; c < LW; c++) { level[10][c] = T_GROUND; level[11][c] = T_GROUND; }
			level[9][2] = T_START;
			loadedSlot = -1; dirty = false; editX = 0;
			setMsg("NEUES LEVEL - LOS GEHT'S!");
			state = ST_EDIT;
			break;
		case M_EXAMPLE:
			pushUndo();
			buildExample(); theme = 0; buildGraphics(); loadedSlot = -1; dirty = false; editX = 0;
			setMsg("BEISPIEL-LEVEL GELADEN");
			state = ST_EDIT;
			break;
		case M_BACK: state = ST_EDIT; break;
	}
}

// --- play status (bottom) ---
static const Rect btnRestart = { 8, 120, 116, 24 }, btnEditor = { 132, 120, 116, 24 };

static void renderPlayBottom(void) {
	for (int y = 0; y < H; y++) fillRect(bot, 0, y, W, 1, C(1, 2, 6 + y / 24));
	titleBar(bot, "SPIELE-BAUKASTEN", state == ST_WIN ? "ZIEL ERREICHT" : "TESTLAUF");
	char tmp[48];
	sprintf(tmp, "M\x82NZEN %d/%d", coins, coinsTotal);
	drawTextShadow(bot, 10, 26, tmp, C(31, 28, 8), 2);
	int sec = playFrames / 60;
	sprintf(tmp, "ZEIT %d:%02d", sec / 60, sec % 60);
	drawTextShadow(bot, 10, 50, tmp, C(31, 31, 31), 2);
	sprintf(tmp, "VERSUCHE %d", deaths + 1);
	drawTextShadow(bot, 10, 74, tmp, C(20, 24, 28), 2);
	if (state == ST_WIN) drawTextShadow(bot, 10, 98, "GESCHAFFT!", C(10, 31, 12), 2);
	drawButton(bot, btnRestart, state == ST_WIN ? "NOCHMAL" : "NEUSTART", false);
	drawButton(bot, btnEditor, "ZUM EDITOR", true);
	drawText(bot, 8, 156, "< >: LAUFEN    Y HALTEN: RENNEN", C(16, 18, 24), 1);
	drawText(bot, 8, 168, "A/B: SPRINGEN  START: EDITOR", C(16, 18, 24), 1);
	drawText(bot, 8, 180, "SELECT: NEUSTART", C(16, 18, 24), 1);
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

static void editorInput(u32 down, u32 held) {
	if (down & KEY_START) { startPlay(); return; }
	if (down & KEY_SELECT) { scanSlots(); state = ST_MENU; return; }
	if (down & KEY_A) { state = ST_PALETTE; return; }
	if (down & KEY_B) popUndo();
	if (down & KEY_X) {
		theme = (theme + 1) % THEMES; buildGraphics(); dirty = true;
		char m[32]; sprintf(m, "THEMA: %s", themeNames[theme]); setMsg(m);
	}
	if (down & KEY_Y) {
		if (curTile == T_EMPTY) curTile = lastTile; else { lastTile = curTile; curTile = T_EMPTY; }
	}
	if (down & (KEY_R | KEY_DOWN)) { curTile = (curTile + 1) % T_COUNT; if (curTile) lastTile = curTile; }
	if (down & (KEY_L | KEY_UP))   { curTile = (curTile + T_COUNT - 1) % T_COUNT; if (curTile) lastTile = curTile; }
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

int main(void) {
	videoInit();
	buildGraphics();
	soundEnable();
	fatOk = fatInitDefault();
	if (fatOk) mkdir(SAVE_DIR, 0777);
	buildExample();
	scanSlots();
	setMsg(fatOk ? "BEISPIEL-LEVEL: START ZUM SPIELEN" : "KEINE SD-KARTE GEFUNDEN (DLDI?)");

	while (pmMainLoop()) {
		swiWaitForVBlank();
		bgSetMapBase(mainBg, backBuf ? 8 : 0);
		backBuf ^= 1;
		frameCount++;

		scanKeys();
		u32 down = keysDown(), held = keysHeld();
		touchPosition tp = { 0 };
		if (down & KEY_TOUCH) touchRead(&tp);

		switch (state) {
			case ST_EDIT:
				editorInput(down, held);
				if (state == ST_EDIT) { renderEditorTop(); renderScene(bot, level, editX, true); }
				break;
			case ST_PALETTE:
				if (down & (KEY_A | KEY_B)) state = ST_EDIT;
				if (down & KEY_TOUCH)
					for (int t = 0; t < T_COUNT; t++)
						if (inRect(palRect(t), tp.px, tp.py)) { curTile = t; if (t) lastTile = t; state = ST_EDIT; }
				renderEditorTop();
				renderPalette();
				break;
			case ST_MENU:
				if (down & KEY_B) state = ST_EDIT;
				if (down & KEY_TOUCH) {
					for (int s = 0; s < SLOTS; s++) if (inRect(slotRect(s), tp.px, tp.py)) { slot = s; scanSlots(); }
					for (int m = 0; m < M_COUNT; m++) if (inRect(menuRect(m), tp.px, tp.py)) menuAction(m);
				}
				if (down & KEY_RIGHT) { slot = (slot + 1) % SLOTS; scanSlots(); }
				if (down & KEY_LEFT)  { slot = (slot + SLOTS - 1) % SLOTS; scanSlots(); }
				if (down & KEY_A) menuAction(M_SAVE);
				if (down & KEY_X) menuAction(M_LOAD);
				renderMenuTop();
				renderMenu();
				break;
			case ST_PLAY:
			case ST_WIN: {
				bool toEditor = (down & KEY_START) || ((down & KEY_TOUCH) && inRect(btnEditor, tp.px, tp.py));
				bool restart = (down & KEY_SELECT) || ((down & KEY_TOUCH) && inRect(btnRestart, tp.px, tp.py));
				if (state == ST_WIN && (down & KEY_A)) restart = true;
				if (toEditor) { state = ST_EDIT; deaths = 0; break; }
				if (restart) { startPlay(); deaths = 0; }
				if (state == ST_PLAY) {
					if (deathTimer) {
						if (--deathTimer == 0) { int d = deaths; startPlay(); deaths = d; }
					} else {
						playFrames++;
						updatePlayer(held, down);
						updateEnemies();
					}
				}
				updateParticles();
				renderGame();
				renderPlayBottom();
				break;
			}
		}
		sfxUpdate();
		present();
	}
	return 0;
}
