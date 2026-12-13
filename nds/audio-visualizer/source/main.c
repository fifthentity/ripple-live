// DS Audio Visualizer
// Real-time audio visualizer for Nintendo DS / DS Lite.
// Input: built-in microphone or the external mic/headset port (same ADC).
//
// Top screen:    visualization (6 modes)
// Bottom screen: touch controls, input level meter, clip and beat lamps

#include <nds.h>
#include <string.h>
#include <stdlib.h>
#include <math.h>
#include "font.h"

// ---------------------------------------------------------------------------
// Basics
// ---------------------------------------------------------------------------
#define W 256
#define H 192
#define C(r, g, b) ((u16)((r) | ((g) << 5) | ((b) << 10) | 0x8000))

#define SAMPLE_RATE 16364            // MicRate_Div2 (32728 Hz / 2)
#define FFT_N       512
#define FFT_LOG     9
#define RING        2048             // power of two
#define MIC_HALF    256              // samples per mic half buffer

static inline int clampi(int v, int lo, int hi) { return v < lo ? lo : (v > hi ? hi : v); }
static inline int iabs(int v) { return v < 0 ? -v : v; }

static u32 rngState = 0x12345678;
static inline u32 rnd(void) { rngState = rngState * 1664525u + 1013904223u; return rngState >> 8; }

// ---------------------------------------------------------------------------
// Settings / state
// ---------------------------------------------------------------------------
enum { MODE_BARS, MODE_SPECTRO, MODE_SCOPE, MODE_RADIAL, MODE_RETRO, MODE_RIPPLE, MODE_COUNT };
static const char* modeNames[MODE_COUNT]  = { "BALKEN", "SPEKTROGRAMM", "OSZILLOSKOP", "RADIAL", "RETRO 80", "WELLEN" };
static const char* modeButton[MODE_COUNT] = { "BALKEN", "SPEKTRUM", "OSZI", "RADIAL", "RETRO 80", "WELLEN" };

enum { THEME_COUNT = 6 };
static const char* themeNames[THEME_COUNT] = { "NEON", "FEUER", "OZEAN", "SYNTHWAVE", "MATRIX", "REGENBOGEN" };

static const unsigned micGains[4]      = { PmMicGain_20, PmMicGain_40, PmMicGain_80, PmMicGain_160 };
static const char*    micGainNames[4]  = { "20", "40", "80", "160" };

// manual software gain, Q8
static const int   softGains[9]     = { 64, 128, 256, 512, 1024, 2048, 4096, 8192, 16384 };
static const char* softGainNames[9] = { "0.25x", "0.5x", "1x", "2x", "4x", "8x", "16x", "32x", "64x" };

static int mode       = MODE_BARS;
static int theme      = 0;
static int micGainIdx = 1;           // 40
static int softIdx    = 2;           // 1x
static bool agc       = true;
static int beatSens   = 5;           // 1..9
static bool frozen    = false;
static bool demo      = false;
static bool swapped   = false;

static int modeBanner = 120;          // frames to show the mode name on top

// ---------------------------------------------------------------------------
// Colors
// ---------------------------------------------------------------------------
static u16 lut[256];                  // theme gradient: dark -> bright

typedef struct { u8 pos, r, g, b; } Stop;
static const Stop themeStops[THEME_COUNT][6] = {
	{ {0, 1, 0, 6},  {77, 0, 8, 28},   {153, 0, 28, 31}, {217, 31, 8, 28}, {255, 31, 28, 31}, {255, 31, 28, 31} },
	{ {0, 2, 0, 0},  {90, 20, 0, 0},   {166, 31, 14, 0}, {230, 31, 28, 4}, {255, 31, 31, 24}, {255, 31, 31, 24} },
	{ {0, 0, 1, 4},  {100, 0, 8, 20},  {190, 0, 22, 28}, {255, 24, 31, 31},{255, 24, 31, 31}, {255, 24, 31, 31} },
	{ {0, 3, 0, 8},  {90, 18, 0, 24},  {166, 31, 6, 20}, {230, 31, 20, 8}, {255, 31, 30, 14}, {255, 31, 30, 14} },
	{ {0, 0, 2, 0},  {128, 0, 16, 2},  {217, 8, 31, 8},  {255, 26, 31, 26},{255, 26, 31, 26}, {255, 26, 31, 26} },
	{ {0, 10, 0, 20},{51, 0, 0, 31},   {102, 0, 31, 20}, {153, 20, 31, 0}, {204, 31, 16, 0},  {255, 31, 0, 8} },
};

static void buildLut(void) {
	const Stop* s = themeStops[theme];
	for (int i = 0; i < 256; i++) {
		int k = 0;
		while (k < 4 && i > s[k + 1].pos) k++;
		int p0 = s[k].pos, p1 = s[k + 1].pos;
		int t = (p1 > p0) ? ((i - p0) * 256) / (p1 - p0) : 0;
		t = clampi(t, 0, 256);
		int r = s[k].r + (((s[k + 1].r - s[k].r) * t) >> 8);
		int g = s[k].g + (((s[k + 1].g - s[k].g) * t) >> 8);
		int b = s[k].b + (((s[k + 1].b - s[k].b) * t) >> 8);
		lut[i] = C(r, g, b);
	}
}

static inline u16 addSat(u16 a, u16 b) {
	int r = (a & 31) + (b & 31);              if (r > 31) r = 31;
	int g = ((a >> 5) & 31) + ((b >> 5) & 31);  if (g > 31) g = 31;
	int c = ((a >> 10) & 31) + ((b >> 10) & 31); if (c > 31) c = 31;
	return r | (g << 5) | (c << 10) | 0x8000;
}
static inline u16 scaleCol(u16 a, int s) {     // s: 0..256
	int r = ((a & 31) * s) >> 8, g = (((a >> 5) & 31) * s) >> 8, b = (((a >> 10) & 31) * s) >> 8;
	return r | (g << 5) | (b << 10) | 0x8000;
}

// ---------------------------------------------------------------------------
// Framebuffers
// ---------------------------------------------------------------------------
static u16 fb[W * H] __attribute__((aligned(32)));        // top screen render target (RAM)
static u16 retroBg[W * H] __attribute__((aligned(32)));   // static synthwave backdrop
static int mainBg, subBg;
static int backBuf = 1;                                    // which VRAM buffer to draw into
static u16* ui;                                            // bottom screen (VRAM direct)

static void fbClear(u16 c) {
	u32 v = c | (c << 16);
	u32* p = (u32*)fb;
	for (int i = 0; i < W * H / 2; i++) p[i] = v;
}

// darken: c - c/4 - 1 (per channel, saturating), two pixels at a time
static void fbFade(void) {
	u32* p = (u32*)fb;
	for (int i = 0; i < W * H / 2; i++) {
		u32 w = p[i];
		w -= (w >> 2) & 0x1CE71CE7;
		u32 nz = (w | (w >> 1) | (w >> 2) | (w >> 3) | (w >> 4)) & 0x04210421;
		p[i] = w - nz;
	}
}

static inline void pset(u16* buf, int x, int y, u16 c) {
	if ((unsigned)x < W && (unsigned)y < H) buf[y * W + x] = c;
}
static inline void padd(u16* buf, int x, int y, u16 c) {
	if ((unsigned)x < W && (unsigned)y < H) buf[y * W + x] = addSat(buf[y * W + x], c);
}

static void fillRect(u16* buf, int x, int y, int w, int h, u16 c) {
	int x0 = clampi(x, 0, W), x1 = clampi(x + w, 0, W), y0 = clampi(y, 0, H), y1 = clampi(y + h, 0, H);
	for (int yy = y0; yy < y1; yy++) {
		u16* row = buf + yy * W;
		for (int xx = x0; xx < x1; xx++) row[xx] = c;
	}
}

static void rectOutline(u16* buf, int x, int y, int w, int h, u16 c) {
	fillRect(buf, x, y, w, 1, c);
	fillRect(buf, x, y + h - 1, w, 1, c);
	fillRect(buf, x, y, 1, h, c);
	fillRect(buf, x + w - 1, y, 1, h, c);
}

static void line(u16* buf, int x0, int y0, int x1, int y1, u16 c, bool additive) {
	int dx = iabs(x1 - x0), sx = x0 < x1 ? 1 : -1;
	int dy = -iabs(y1 - y0), sy = y0 < y1 ? 1 : -1;
	int err = dx + dy;
	for (int n = 0; n < 1024; n++) {
		if (additive) padd(buf, x0, y0, c); else pset(buf, x0, y0, c);
		if (x0 == x1 && y0 == y1) break;
		int e2 = 2 * err;
		if (e2 >= dy) { err += dy; x0 += sx; }
		if (e2 <= dx) { err += dx; y0 += sy; }
	}
}

static int textWidth(const char* s, int scale) { return (int)strlen(s) * 6 * scale - scale; }

static void drawText(u16* buf, int x, int y, const char* s, u16 c, int scale) {
	for (; *s; s++, x += 6 * scale) {
		unsigned ch = (unsigned char)*s;
		if (ch >= FONT_CHARS) continue;
		const unsigned char* g = font5x7[ch];
		for (int r = 0; r < 7; r++)
			for (int b = 0; b < 5; b++)
				if (g[r] & (0x10 >> b)) {
					if (scale == 1) pset(buf, x + b, y + r, c);
					else fillRect(buf, x + b * scale, y + r * scale, scale, scale, c);
				}
	}
}

static void drawTextShadow(u16* buf, int x, int y, const char* s, u16 c, int scale) {
	drawText(buf, x + 1, y + 1, s, C(0, 0, 0), scale);
	drawText(buf, x, y, s, c, scale);
}

static int isqrt(int v) {
	if (v <= 0) return 0;
	int r = 0, bit = 1 << 30;
	while (bit > v) bit >>= 2;
	while (bit) {
		if (v >= r + bit) { v -= r + bit; r = (r >> 1) + bit; } else r >>= 1;
		bit >>= 2;
	}
	return r;
}

// ---------------------------------------------------------------------------
// Audio input
// ---------------------------------------------------------------------------
static s16 micBuf[MIC_HALF * 2] __attribute__((aligned(32)));
static volatile s16 ring[RING];
static volatile u32 ringPos = 0;
static volatile u32 micCallbacks = 0;

static void micCallback(void* user, void* buf, size_t size) {
	(void)user;
	micCallbacks++;
	if (demo) return;
	DC_InvalidateRange(buf, size);
	const s16* s = (const s16*)buf;
	int n = size / 2;
	u32 p = ringPos;
	for (int i = 0; i < n; i++) ring[(p + i) & (RING - 1)] = s[i];
	ringPos = p + n;
}

static void audioInit(void) {
	micInit();
	micSetDmaRate(MicRate_Div2);
	micSetCallback(micCallback, NULL);
	pmMicSetAmp(true, micGains[micGainIdx]);
	micStart(micBuf, MIC_HALF * 2, MicFmt_Pcm16, MicMode_DoubleBuffer);
}

// --- Demo signal (built-in test music, also useful without any input) ------
static u32 dmPhaseKick, dmPhaseLead, dmPhaseBass;
static int dmKickEnv, dmHatEnv, dmClock;
static s32 dmNoisePrev;

static void demoGenerate(int count) {
	static const u16 notes[8] = { 220, 277, 330, 440, 554, 659, 880, 659 };
	static const u16 bassNotes[4] = { 55, 55, 73, 82 };
	const int beatLen = SAMPLE_RATE / 2;                // 120 BPM
	u32 p = ringPos;
	for (int i = 0; i < count; i++) {
		int t = dmClock++ % (beatLen * 16);
		int inBeat = t % beatLen;
		if (inBeat == 0) dmKickEnv = 32767;
		if (inBeat == beatLen / 2) dmHatEnv = 32767;
		int step = (t / (beatLen / 4)) & 7;
		int bar = (t / (beatLen * 4)) & 3;

		// kick: pitch sweep 130 -> 45 Hz
		int kf = 45 + ((85 * dmKickEnv) >> 15);
		dmPhaseKick += kf * 262464u;
		int kick = (sinLerp(dmPhaseKick >> 17) * dmKickEnv) >> 12;   // Q15-ish
		dmKickEnv -= dmKickEnv >> 11;

		// lead arpeggio (sine + octave)
		u32 lf = notes[step] * (bar == 3 ? 3 : 2) / 2;
		dmPhaseLead += lf * 262464u;
		int lead = sinLerp(dmPhaseLead >> 17) + (sinLerp((dmPhaseLead * 2) >> 17) >> 1);

		// bass
		dmPhaseBass += bassNotes[bar] * 262464u;
		int bass = sinLerp(dmPhaseBass >> 17);

		// hi-hat: high-passed noise
		s32 nz = (s32)(rnd() & 0xFFFF) - 32768;
		int hat = ((nz - dmNoisePrev) * (dmHatEnv >> 3)) >> 15;
		dmNoisePrev = nz;
		dmHatEnv -= dmHatEnv >> 8;

		int v = (kick >> 1) + lead * 1 + (bass * 2) + (hat >> 1);
		ring[(p + i) & (RING - 1)] = (s16)clampi(v, -32767, 32767);
	}
	ringPos = p + count;
}

// ---------------------------------------------------------------------------
// Analysis
// ---------------------------------------------------------------------------
static s16 twCos[FFT_N / 2], twSin[FFT_N / 2], hann[FFT_N];
static u16 bitrev[FFT_N];
static s32 fre[FFT_N], fim[FFT_N];
static s16 wave[FFT_N];              // gain-adjusted samples (latest window)
static u8  binLevel[FFT_N / 2];      // 0..255 log magnitude per bin

#define NBARS 32
static u8 barLo[NBARS], barHi[NBARS];
static u8 rowLo[H], rowHi[H];        // spectrogram rows (bottom = low freq)
static int bars[NBARS];              // smoothed 0..255
static int barsRaw[NBARS];           // unsmoothed
static int peaks[NBARS], peakHold[NBARS];

static int inPeak, inRms;            // raw input level (0..32767)
static int peakEnv = 2000;
static int agcGain = 256;            // Q8
static int curGain = 256;
static int clipHold = 0;
static int bass = 0, energy = 0;     // 0..255 smoothed
static int bassHist[48], bassHistPos;
static int beatFlash = 0, beatCooldown = 0;
static bool beatNow = false;
static u32 lastRingPos = 0;
static u32 lastMicCallbacks = 0;
static int noSignalFrames = 0;

static void makeBands(int count, u8* lo, u8* hi, float fmin, float fmax) {
	const float binHz = (float)SAMPLE_RATE / FFT_N;
	for (int i = 0; i < count; i++) {
		float f0 = fmin * powf(fmax / fmin, (float)i / count);
		float f1 = fmin * powf(fmax / fmin, (float)(i + 1) / count);
		int b0 = (int)(f0 / binHz), b1 = (int)(f1 / binHz);
		b0 = clampi(b0, 1, FFT_N / 2 - 1);
		b1 = clampi(b1, b0 + 1, FFT_N / 2);
		lo[i] = b0; hi[i] = b1 - 1;           // inclusive (fits u8 since <= 255)
	}
}

static void analysisInit(void) {
	for (int i = 0; i < FFT_N / 2; i++) {
		int a = (i * 32768) / FFT_N;          // angle: 32768 = full circle
		twCos[i] = cosLerp(a);
		twSin[i] = sinLerp(a);
	}
	for (int i = 0; i < FFT_N; i++) {
		hann[i] = 2048 - (cosLerp((i * 32768) / FFT_N) >> 1);   // Q12
		unsigned r = 0;
		for (int b = 0; b < FFT_LOG; b++) if (i & (1 << b)) r |= 1 << (FFT_LOG - 1 - b);
		bitrev[i] = r;
	}
	makeBands(NBARS, barLo, barHi, 45.f, 8000.f);
	makeBands(H, rowLo, rowHi, 40.f, 8000.f);
}

static void fft(void) {
	for (int size = 2; size <= FFT_N; size <<= 1) {
		int half = size >> 1, step = FFT_N / size;
		for (int i = 0; i < FFT_N; i += size) {
			for (int j = 0; j < half; j++) {
				int k = j * step;
				s32 wr = twCos[k], wi = -twSin[k];
				s32 xr = fre[i + j + half], xi = fim[i + j + half];
				s32 tr = (s32)(((s64)wr * xr - (s64)wi * xi) >> 12);
				s32 ti = (s32)(((s64)wr * xi + (s64)wi * xr) >> 12);
				fre[i + j + half] = fre[i + j] - tr;
				fim[i + j + half] = fim[i + j] - ti;
				fre[i + j] += tr;
				fim[i + j] += ti;
			}
		}
	}
}

// log2(v) * 256
static int log2fix(u32 v) {
	if (!v) return 0;
	int b = 31 - __builtin_clz(v);
	u32 frac = (b >= 8) ? (v >> (b - 8)) & 255 : (v << (8 - b)) & 255;
	return b * 256 + frac;
}

#define LVL_LO (17 * 256)
#define LVL_HI (27 * 256)

static void analyze(void) {
	u32 pos = ringPos;
	int fresh = (int)(pos - lastRingPos);
	lastRingPos = pos;
	fresh = clampi(fresh, 0, FFT_N);

	// raw window + DC removal
	static s32 raw[FFT_N];
	s32 mean = 0;
	for (int i = 0; i < FFT_N; i++) { raw[i] = ring[(pos - FFT_N + i) & (RING - 1)]; mean += raw[i]; }
	mean /= FFT_N;

	// input level on the fresh samples
	int pk = 0; u32 sq = 0;
	for (int i = FFT_N - fresh; i < FFT_N; i++) {
		int v = raw[i] - mean;
		if (iabs(v) > pk) pk = iabs(v);
		sq += (u32)(v * v) >> 8;
	}
	inPeak = pk;
	inRms = fresh ? isqrt((int)((sq / fresh) << 8)) : 0;
	if (pk >= 31000) clipHold = 45;
	else if (clipHold) clipHold--;

	// gain
	if (pk > peakEnv) peakEnv = pk; else peakEnv -= peakEnv >> 7;
	if (peakEnv < 60) peakEnv = 60;
	int target = clampi((14000 * 256) / peakEnv, 64, 64 * 256);
	agcGain += (target - agcGain) >> 3;
	curGain = agc ? agcGain : softGains[softIdx];

	for (int i = 0; i < FFT_N; i++) {
		int v = ((raw[i] - mean) * curGain) >> 8;
		v = clampi(v, -32767, 32767);
		wave[i] = v;
		int b = bitrev[i];
		fre[b] = (v * hann[i]) >> 6;
		fim[b] = 0;
	}
	fft();

	for (int k = 0; k < FFT_N / 2; k++) {
		u32 ar = iabs(fre[k]), ai = iabs(fim[k]);
		u32 mx = ar > ai ? ar : ai, mn = ar > ai ? ai : ar;
		u32 mag = mx + ((mn * 3) >> 3);
		// gentle tilt so higher frequencies are visible too (+~3dB/octave)
		int l = log2fix(mag) + (k > 0 ? (log2fix(k) >> 1) : 0) - 512;
		binLevel[k] = clampi(((l - LVL_LO) * 255) / (LVL_HI - LVL_LO), 0, 255);
	}

	int sum = 0;
	for (int i = 0; i < NBARS; i++) {
		int m = 0;
		for (int k = barLo[i]; k <= barHi[i]; k++) if (binLevel[k] > m) m = binLevel[k];
		barsRaw[i] = m;
		if (m > bars[i]) bars[i] = m; else bars[i] -= (bars[i] >> 3) + 2;
		if (bars[i] < 0) bars[i] = 0;
		if (bars[i] >= peaks[i]) { peaks[i] = bars[i]; peakHold[i] = 24; }
		else if (peakHold[i]) peakHold[i]--;
		else peaks[i] = peaks[i] > 3 ? peaks[i] - 3 : 0;
		sum += m;
	}

	// bass + beat detection (bins ~30-190 Hz)
	int b = 0;
	for (int k = 1; k <= 6; k++) b += binLevel[k];
	b /= 6;
	int avg = 0;
	for (int i = 0; i < 48; i++) avg += bassHist[i];
	avg /= 48;
	bassHist[bassHistPos] = b; bassHistPos = (bassHistPos + 1) % 48;
	int delta = 52 - beatSens * 5;
	beatNow = false;
	if (beatCooldown) beatCooldown--;
	else if (b > avg + delta && b > 70) { beatNow = true; beatFlash = 255; beatCooldown = 12; }
	if (beatFlash) beatFlash = beatFlash > 20 ? beatFlash - 20 : 0;

	bass += (b - bass) >> 1;
	energy += (sum / NBARS - energy) >> 2;

	// signal watchdog
	if (!demo && micCallbacks == lastMicCallbacks) noSignalFrames++; else noSignalFrames = 0;
	lastMicCallbacks = micCallbacks;
}

// ---------------------------------------------------------------------------
// Visual modes
// ---------------------------------------------------------------------------
static void renderBars(void) {
	const int floorY = 150, maxH = 142;
	u16 bgc = scaleCol(lut[60], 40 + (beatFlash >> 2));
	fbClear(C(0, 0, 0));
	for (int y = 0; y < floorY; y++) {
		int s = (y * 256) / floorY;
		u16 c = scaleCol(bgc, s);
		u16* row = fb + y * W;
		for (int x = 0; x < W; x++) row[x] = c;
	}
	for (int y = floorY - 24; y > 0; y -= 24) fillRect(fb, 0, y, W, 1, scaleCol(lut[90], 70));

	for (int i = 0; i < NBARS; i++) {
		int x = i * 8;
		int h = (bars[i] * maxH) >> 8;
		for (int y = 0; y < h; y++) {
			u16 c = lut[clampi(60 + (y * 195) / maxH, 0, 255)];
			u16* row = fb + (floorY - 1 - y) * W + x;
			for (int k = 0; k < 7; k++) row[k] = c;
			// reflection
			if (y < (H - floorY) * 2 && (y & 1) == 0) {
				int ry = floorY + 1 + (y >> 1);
				if (ry < H) {
					u16 rc = scaleCol(c, 70 - (y >> 1));
					u16* rr = fb + ry * W + x;
					for (int k = 0; k < 7; k++) rr[k] = rc;
				}
			}
		}
		int py = floorY - 2 - ((peaks[i] * maxH) >> 8);
		if (peaks[i] > 4) fillRect(fb, x, py, 7, 2, C(31, 31, 31));
	}
	fillRect(fb, 0, floorY, W, 1, lut[230]);
}

static void renderSpectro(void) {
	for (int y = 0; y < H; y++) {
		u16* row = fb + y * W;
		memmove(row, row + 1, (W - 1) * 2);
		int r = H - 1 - y;
		int m = 0;
		for (int k = rowLo[r]; k <= rowHi[r]; k++) if (binLevel[k] > m) m = binLevel[k];
		row[W - 1] = m < 8 ? C(0, 0, 0) : lut[m];
	}
	if (beatFlash > 200) for (int y = 0; y < H; y += 2) fb[y * W + W - 1] = C(31, 31, 31);
}

static void renderScope(void) {
	fbFade();
	for (int x = 0; x < W; x += 4) fb[96 * W + x] = scaleCol(lut[120], 120);

	// trigger: rising zero crossing within the first half
	int start = 0;
	for (int i = 1; i < FFT_N - W; i++) if (wave[i - 1] < 0 && wave[i] >= 0) { start = i; break; }

	int px = 0, py = 96;
	for (int x = 0; x < W; x++) {
		int s = wave[start + x];
		int y = clampi(96 - (s * 150) / 32768, 1, H - 2);
		u16 c = lut[clampi(110 + (iabs(s) >> 7), 0, 255)];
		if (x) {
			line(fb, px, py, x, y, c, false);
			line(fb, px, py - 1, x, y - 1, scaleCol(c, 110), true);
			line(fb, px, py + 1, x, y + 1, scaleCol(c, 110), true);
		}
		px = x; py = y;
	}
}

static int radialAngle = 0;
static void renderRadial(void) {
	fbFade();
	const int cx = 128, cy = 96;
	int r0 = 22 + (bass * 14 >> 8) + (beatFlash >> 4);
	radialAngle += 40 + energy;
	for (int i = 0; i < 64; i++) {
		int band = i < 32 ? i : 63 - i;
		int v = bars[band];
		int a = radialAngle + i * 512;                       // 64 spokes over 32768
		int ca = cosLerp(a), sa = sinLerp(a);
		int len = 4 + ((v * 70) >> 8);
		int x0 = cx + ((ca * r0) >> 12), y0 = cy + ((sa * r0) >> 12);
		int x1 = cx + ((ca * (r0 + len)) >> 12), y1 = cy + ((sa * (r0 + len)) >> 12);
		line(fb, x0, y0, x1, y1, lut[clampi(80 + v * 2 / 3, 0, 255)], false);
		pset(fb, x1, y1, C(31, 31, 31));
	}
	// ring
	for (int a = 0; a < 32768; a += 256) {
		int x = cx + ((cosLerp(a) * (r0 - 3)) >> 12), y = cy + ((sinLerp(a) * (r0 - 3)) >> 12);
		padd(fb, x, y, lut[200]);
	}
	if (beatNow) {
		for (int a = 0; a < 32768; a += 128) {
			int x = cx + ((cosLerp(a) * (r0 + 80)) >> 12), y = cy + ((sinLerp(a) * (r0 + 80)) >> 12);
			pset(fb, x, y, lut[255]);
		}
	}
}

#define HORIZON 120
static void buildRetroBg(void) {
	for (int y = 0; y < H; y++) {
		u16 c;
		if (y < HORIZON) {
			int t = (y * 256) / HORIZON;
			c = C(2 + ((18 * t * t) >> 16), (3 * t) >> 8, 6 + ((10 * t) >> 8));
		} else {
			int t = ((y - HORIZON) * 256) / (H - HORIZON);
			c = C(6 - ((4 * t) >> 8), 0, 10 - ((6 * t) >> 8));
		}
		for (int x = 0; x < W; x++) retroBg[y * W + x] = c;
	}
	u32 save = rngState;
	rngState = 777;
	for (int i = 0; i < 90; i++) {
		int x = rnd() % W, y = rnd() % 80;
		int b = 10 + rnd() % 22;
		retroBg[y * W + x] = C(b, b, clampi(b + 4, 0, 31));
	}
	rngState = save;
}

static int retroPhase = 0;
static void renderRetro(void) {
	memcpy(fb, retroBg, sizeof(fb));

	// sun
	const int cx = 128, cy = 92;
	int R = 38 + ((bass * 10) >> 8);
	for (int y = cy - R; y < HORIZON; y++) {
		int dy = y - cy;
		if (dy > R) break;
		int hw = isqrt(R * R - dy * dy);
		if (y > cy - 6) {                               // stripes in the lower half
			int g = (y - (cy - 6)) / 5 + 1;
			if (((y - cy + (retroPhase >> 6)) & 7) < (g > 6 ? 6 : g) / 2 + 1) continue;
		}
		int t = clampi(((y - (cy - R)) * 256) / (2 * R), 0, 255);
		u16 c = C(31, 30 - ((24 * t) >> 8), 6 + ((14 * t) >> 8));
		fillRect(fb, cx - hw, y, hw * 2, 1, c);
	}

	// spectrum mountains (bass at the edges, highs in the middle)
	u16 rock = C(5, 0, 10), edge = lut[220];
	for (int x = 0; x < W; x++) {
		int d = iabs(x - 128);                          // 0..128
		int fpos = (128 - d) * (NBARS - 1);             // fixed /128
		int i0 = fpos >> 7, fr = fpos & 127;
		int i1 = i0 + 1 < NBARS ? i0 + 1 : i0;
		int v = (bars[i0] * (128 - fr) + bars[i1] * fr) >> 7;
		int h = 2 + ((v * 52) >> 8) + (((128 - d) < 8) ? 0 : 0);
		for (int y = HORIZON - h; y < HORIZON; y++) fb[y * W + x] = rock;
		pset(fb, x, HORIZON - h, edge);
		pset(fb, x, HORIZON - h + 1, scaleCol(edge, 140));
	}

	// perspective grid
	retroPhase += 30 + energy;
	int ph = (retroPhase >> 2) & 255;
	u16 gc = addSat(lut[170], scaleCol(C(31, 31, 31), beatFlash >> 1));
	fillRect(fb, 0, HORIZON, W, 1, lut[240]);
	for (int j = 0; j < 20; j++) {
		int d = (j << 8) + 256 - ph;                    // depth in 1/256 units
		if (d <= 0) continue;
		int y = HORIZON + (72 * 256) / d;
		if (y >= H || y <= HORIZON) continue;
		u16 c = scaleCol(gc, clampi(256 - j * 14, 40, 256));
		fillRect(fb, 0, y, W, 1, c);
	}
	for (int k = -12; k <= 12; k++) {
		int xb = 128 + k * 44;
		line(fb, 128 + (k * 44) / 36, HORIZON + 2, xb, H + 1, gc, false);
	}

	// CRT scanlines
	for (int y = 1; y < H; y += 2) {
		u32* row = (u32*)(fb + y * W);
		for (int x = 0; x < W / 2; x++) { u32 w = row[x]; row[x] = w - ((w >> 2) & 0x1CE71CE7); }
	}
}

#define RW 128
#define RH 96
#define RS (RW + 2)
static s16 rippleA[RS * (RH + 2)], rippleB[RS * (RH + 2)];
static s16 *rCur = rippleA, *rPrev = rippleB;
static int prevBars[NBARS];

static void rippleDrop(int x, int y, int amp) {
	for (int dy = -1; dy <= 1; dy++)
		for (int dx = -1; dx <= 1; dx++) {
			int xx = clampi(x + dx, 1, RW), yy = clampi(y + dy, 1, RH);
			int a = (dx || dy) ? amp / 2 : amp;
			rCur[yy * RS + xx] = clampi(rCur[yy * RS + xx] + a, -12000, 12000);
		}
}

static void renderRipple(void) {
	int drops = 0;
	for (int i = 0; i < NBARS && drops < 4; i++) {
		int v = barsRaw[i];
		if (v > 120 && v > prevBars[i] + 24) {
			rippleDrop(1 + i * 4 + (rnd() & 3), 4 + rnd() % (RH - 8), v * 6);
			drops++;
		}
	}
	for (int i = 0; i < NBARS; i++) prevBars[i] = barsRaw[i];
	if (beatNow) rippleDrop(16 + rnd() % (RW - 32), 12 + rnd() % (RH - 24), 6000);

	// wave step
	for (int y = 1; y <= RH; y++) {
		s16* c = rCur + y * RS;
		s16* p = rPrev + y * RS;
		for (int x = 1; x <= RW; x++) {
			int n = ((c[x - 1] + c[x + 1] + c[x - RS] + c[x + RS]) >> 1) - p[x];
			n -= n >> 5;
			p[x] = n;
		}
	}
	s16* t = rCur; rCur = rPrev; rPrev = t;

	// shade + 2x upscale
	for (int y = 1; y <= RH; y++) {
		s16* c = rCur + y * RS;
		u32* o0 = (u32*)(fb + (y - 1) * 2 * W);
		u32* o1 = o0 + W / 2;
		for (int x = 1; x <= RW; x++) {
			int sh = (c[x - 1] - c[x + 1]) + (c[x - RS] - c[x + RS]);
			int idx = clampi(45 + (sh >> 4) + (c[x] >> 6), 0, 255);
			u32 col = lut[idx];
			col |= col << 16;
			o0[x - 1] = col;
			o1[x - 1] = col;
		}
	}
}

static void resetMode(void) {
	fbClear(C(0, 0, 0));
	memset(rippleA, 0, sizeof(rippleA));
	memset(rippleB, 0, sizeof(rippleB));
	modeBanner = 120;
}

// ---------------------------------------------------------------------------
// Bottom screen UI
// ---------------------------------------------------------------------------
enum {
	BTN_MODE0, BTN_MODE5 = BTN_MODE0 + 5,
	BTN_GAIN0, BTN_GAIN3 = BTN_GAIN0 + 3,
	BTN_SOFT_DOWN, BTN_SOFT_UP, BTN_AGC,
	BTN_THEME, BTN_BEAT_DOWN, BTN_BEAT_UP,
	BTN_DEMO, BTN_FREEZE, BTN_SWAP,
	BTN_COUNT
};
typedef struct { s16 x, y, w, h; } Rect;
static Rect btn[BTN_COUNT];
static bool uiDirty = true;
static int pressedBtn = -1, pressedTimer = 0;

#define ROW_A 44
#define ROW_B 66
#define ROW_C 92
#define ROW_D 114
#define ROW_E 136
#define ROW_F 158
#define BTN_H 19

static void layoutButtons(void) {
	for (int i = 0; i < 6; i++)
		btn[BTN_MODE0 + i] = (Rect){ 4 + (i % 3) * 84, i < 3 ? ROW_A : ROW_B, 80, BTN_H };
	for (int i = 0; i < 4; i++)
		btn[BTN_GAIN0 + i] = (Rect){ 92 + i * 41, ROW_C, 38, BTN_H };
	btn[BTN_SOFT_DOWN] = (Rect){ 92, ROW_D, 24, BTN_H };
	btn[BTN_SOFT_UP]   = (Rect){ 176, ROW_D, 24, BTN_H };
	btn[BTN_AGC]       = (Rect){ 204, ROW_D, 48, BTN_H };
	btn[BTN_THEME]     = (Rect){ 4, ROW_E, 120, BTN_H };
	btn[BTN_BEAT_DOWN] = (Rect){ 128, ROW_E, 24, BTN_H };
	btn[BTN_BEAT_UP]   = (Rect){ 228, ROW_E, 24, BTN_H };
	btn[BTN_DEMO]      = (Rect){ 4, ROW_F, 80, BTN_H };
	btn[BTN_FREEZE]    = (Rect){ 88, ROW_F, 80, BTN_H };
	btn[BTN_SWAP]      = (Rect){ 172, ROW_F, 80, BTN_H };
}

static void drawButton(int id, const char* label, bool active) {
	Rect r = btn[id];
	bool pressed = (id == pressedBtn && pressedTimer > 0);
	u16 fill = active ? scaleCol(lut[200], 150) : C(3, 3, 6);
	if (pressed) fill = lut[240];
	u16 border = active ? lut[240] : scaleCol(lut[200], 170);
	fillRect(ui, r.x, r.y, r.w, r.h, fill);
	rectOutline(ui, r.x, r.y, r.w, r.h, border);
	// soften corners
	pset(ui, r.x, r.y, C(0, 0, 0)); pset(ui, r.x + r.w - 1, r.y, C(0, 0, 0));
	pset(ui, r.x, r.y + r.h - 1, C(0, 0, 0)); pset(ui, r.x + r.w - 1, r.y + r.h - 1, C(0, 0, 0));
	u16 tc = active || pressed ? C(31, 31, 31) : C(24, 24, 28);
	drawTextShadow(ui, r.x + (r.w - textWidth(label, 1)) / 2, r.y + (r.h - 7) / 2, label, tc, 1);
}

static void drawLabel(int x, int y, const char* s) {
	drawText(ui, x, y, s, C(20, 20, 24), 1);
}

static void drawUI(void) {
	fillRect(ui, 0, 0, W, H, C(0, 0, 0));
	// title bar
	for (int y = 0; y < 14; y++) fillRect(ui, 0, y, W, 1, scaleCol(lut[170], 150 - y * 8));
	drawTextShadow(ui, 4, 4, "AUDIO VISUALIZER", C(31, 31, 31), 1);
	drawTextShadow(ui, 5, 4, "AUDIO VISUALIZER", C(31, 31, 31), 1);
	const char* mn = modeNames[mode];
	drawTextShadow(ui, W - 4 - textWidth(mn, 1), 4, mn, C(31, 31, 31), 1);

	drawLabel(4, 19, "EINGANG");

	for (int i = 0; i < 6; i++) drawButton(BTN_MODE0 + i, modeButton[i], mode == i);

	drawLabel(4, ROW_C + 6, "MIC-VERST\x80RK.");
	for (int i = 0; i < 4; i++) drawButton(BTN_GAIN0 + i, micGainNames[i], micGainIdx == i);

	drawLabel(4, ROW_D + 6, "PEGEL");
	drawButton(BTN_SOFT_DOWN, "-", false);
	drawButton(BTN_SOFT_UP, "+", false);
	drawButton(BTN_AGC, "AUTO", agc);

	char tmp[32];
	strcpy(tmp, "FARBE: ");
	strcat(tmp, themeNames[theme]);
	drawButton(BTN_THEME, tmp, false);
	drawButton(BTN_BEAT_DOWN, "-", false);
	drawButton(BTN_BEAT_UP, "+", false);
	strcpy(tmp, "BEAT: 0");
	tmp[6] = '0' + beatSens;
	drawText(ui, 152 + (76 - textWidth(tmp, 1)) / 2, ROW_E + 6, tmp, C(24, 24, 28), 1);

	drawButton(BTN_DEMO, "DEMO", demo);
	drawButton(BTN_FREEZE, frozen ? "WEITER" : "PAUSE", frozen);
	drawButton(BTN_SWAP, "TAUSCHEN", swapped);

	drawText(ui, 4, 183, "L/R MODUS  A FARBE  B PAUSE  Y DEMO", C(12, 12, 16), 1);
	uiDirty = false;
}

static void drawUIDynamic(void) {
	// input meter (raw level before gain): -60..0 dBFS
	const int mx = 52, my = 18, mw = 150, mh = 9;
	int lvl = inRms ? clampi(((log2fix(inRms) - 5 * 256) * mw) / (10 * 256), 0, mw) : 0;
	int pk  = inPeak ? clampi(((log2fix(inPeak) - 5 * 256) * mw) / (10 * 256), 0, mw) : 0;
	for (int x = 0; x < mw; x++) {
		u16 on = x < mw * 7 / 10 ? C(4, 26, 8) : (x < mw * 9 / 10 ? C(28, 26, 2) : C(31, 4, 4));
		u16 off = scaleCol(on, 40);
		u16 c = (x < lvl && (x & 3) != 3) ? on : ((x & 3) != 3 ? off : C(0, 0, 0));
		if (x == pk || x == pk - 1) c = C(31, 31, 31);
		for (int y = 0; y < mh; y++) ui[(my + y) * W + mx + x] = c;
	}
	// clip lamp
	u16 cc = clipHold ? C(31, 3, 3) : C(6, 1, 1);
	fillRect(ui, 208, 17, 44, 11, cc);
	drawText(ui, 218, 19, "CLIP", clipHold ? C(31, 31, 31) : C(12, 4, 4), 1);

	// status line: beat lamp, source, gain
	fillRect(ui, 0, 30, W, 11, C(0, 0, 0));
	u16 bc = beatFlash ? scaleCol(lut[255], 80 + (beatFlash * 176 >> 8)) : C(3, 3, 5);
	fillRect(ui, 4, 30, 30, 10, bc);
	drawText(ui, 7, 32, "BEAT", beatFlash > 100 ? C(0, 0, 0) : C(14, 14, 18), 1);

	char tmp[40];
	if (frozen) strcpy(tmp, "PAUSE");
	else if (demo) strcpy(tmp, "QUELLE: DEMO-SIGNAL");
	else if (noSignalFrames > 60) strcpy(tmp, "KEIN SIGNAL VOM MIKROFON!");
	else strcpy(tmp, "QUELLE: MIKROFON / BUCHSE");
	drawText(ui, 40, 32, tmp, noSignalFrames > 60 && !demo ? C(31, 10, 10) : C(18, 18, 22), 1);

	// software gain value
	fillRect(ui, 118, ROW_D, 56, BTN_H, C(0, 0, 0));
	if (agc) {
		int g = curGain;
		int whole = g >> 8, frac = ((g & 255) * 10) >> 8;
		if (whole > 99) whole = 99;
		char* p = tmp;
		if (whole >= 10) *p++ = '0' + whole / 10;
		*p++ = '0' + whole % 10;
		*p++ = '.'; *p++ = '0' + frac; *p++ = 'x'; *p = 0;
	} else strcpy(tmp, softGainNames[softIdx]);
	drawText(ui, 118 + (56 - textWidth(tmp, 1)) / 2, ROW_D + 6, tmp, agc ? C(16, 16, 20) : C(31, 31, 31), 1);
}

static void setMicGain(int idx) {
	micGainIdx = idx;
	pmMicSetAmp(true, micGains[micGainIdx]);
	uiDirty = true;
}

static void doAction(int id) {
	pressedBtn = id; pressedTimer = 6;
	if (id >= BTN_MODE0 && id <= BTN_MODE5) { mode = id - BTN_MODE0; resetMode(); }
	else if (id >= BTN_GAIN0 && id <= BTN_GAIN3) setMicGain(id - BTN_GAIN0);
	else switch (id) {
		case BTN_SOFT_DOWN: if (agc) { agc = false; } else if (softIdx > 0) softIdx--; break;
		case BTN_SOFT_UP:   if (agc) { agc = false; } else if (softIdx < 8) softIdx++; break;
		case BTN_AGC:       agc = !agc; break;
		case BTN_THEME:     theme = (theme + 1) % THEME_COUNT; buildLut(); break;
		case BTN_BEAT_DOWN: if (beatSens > 1) beatSens--; break;
		case BTN_BEAT_UP:   if (beatSens < 9) beatSens++; break;
		case BTN_DEMO:      demo = !demo; break;
		case BTN_FREEZE:    frozen = !frozen; break;
		case BTN_SWAP:      swapped = !swapped; lcdSwap(); break;
	}
	uiDirty = true;
}

// ---------------------------------------------------------------------------
// Main
// ---------------------------------------------------------------------------
static void videoInit(void) {
	videoSetMode(MODE_5_2D);
	videoSetModeSub(MODE_5_2D);
	vramSetBankA(VRAM_A_MAIN_BG_0x06000000);
	vramSetBankB(VRAM_B_MAIN_BG_0x06020000);
	vramSetBankC(VRAM_C_SUB_BG_0x06200000);
	mainBg = bgInit(3, BgType_Bmp16, BgSize_B16_256x256, 0, 0);
	subBg  = bgInitSub(3, BgType_Bmp16, BgSize_B16_256x256, 0, 0);
	ui = bgGetGfxPtr(subBg);
	BG_PALETTE[0] = 0;
	BG_PALETTE_SUB[0] = 0;
	lcdMainOnTop();
}

static void presentTop(void) {
	u16* vram = BG_GFX + (backBuf ? 0x10000 : 0);   // 2nd buffer at +128 KB (VRAM B)
	DC_FlushRange(fb, sizeof(fb));
	dmaCopyWords(3, fb, vram, sizeof(fb));
}

int main(void) {
	videoInit();
	buildLut();
	buildRetroBg();
	analysisInit();
	layoutButtons();
	resetMode();
	audioInit();

	keysSetRepeat(20, 5);
#ifdef AUTOTEST
	// emulator test build: demo signal, cycle through all modes
	demo = true;
	int autoFrame = 0;
#endif

	while (pmMainLoop()) {
		swiWaitForVBlank();
		// show the buffer rendered during the previous frame
		bgSetMapBase(mainBg, backBuf ? 8 : 0);
		backBuf ^= 1;

		scanKeys();
		u32 down = keysDown();
		u32 rep = keysDownRepeat();

		if (down & KEY_TOUCH && !swapped) {
			touchPosition tp;
			touchRead(&tp);
			for (int i = 0; i < BTN_COUNT; i++) {
				Rect r = btn[i];
				if (tp.px >= r.x && tp.px < r.x + r.w && tp.py >= r.y && tp.py < r.y + r.h) { doAction(i); break; }
			}
		}
		if (down & (KEY_R | KEY_RIGHT)) { mode = (mode + 1) % MODE_COUNT; resetMode(); uiDirty = true; }
		if (down & (KEY_L | KEY_LEFT))  { mode = (mode + MODE_COUNT - 1) % MODE_COUNT; resetMode(); uiDirty = true; }
		if (rep & KEY_UP)   { if (agc) agc = false; else if (softIdx < 8) softIdx++; uiDirty = true; }
		if (rep & KEY_DOWN) { if (agc) agc = false; else if (softIdx > 0) softIdx--; uiDirty = true; }
		if (down & KEY_A)      doAction(BTN_THEME);
		if (down & KEY_B)      doAction(BTN_FREEZE);
		if (down & KEY_X)      doAction(BTN_SWAP);
		if (down & KEY_Y)      doAction(BTN_DEMO);
		if (down & KEY_SELECT) setMicGain((micGainIdx + 1) & 3);
		if (down & KEY_START)  doAction(BTN_AGC);

#ifdef AUTOTEST
		if (++autoFrame % AUTOTEST == 0) { mode = (mode + 1) % MODE_COUNT; resetMode(); uiDirty = true; if (mode == 0) { theme = (theme + 1) % THEME_COUNT; buildLut(); } }
#endif
		if (demo) demoGenerate(SAMPLE_RATE / 60 + 1);

		if (!frozen) {
			analyze();
			switch (mode) {
				case MODE_BARS:    renderBars(); break;
				case MODE_SPECTRO: renderSpectro(); break;
				case MODE_SCOPE:   renderScope(); break;
				case MODE_RADIAL:  renderRadial(); break;
				case MODE_RETRO:   renderRetro(); break;
				case MODE_RIPPLE:  renderRipple(); break;
			}
			if (modeBanner > 0) {
				modeBanner--;
				if (mode != MODE_SPECTRO)
					drawTextShadow(fb, 6, 6, modeNames[mode], C(31, 31, 31), 2);
			}
		}
		presentTop();

		if (pressedTimer > 0 && --pressedTimer == 0) uiDirty = true;
		if (uiDirty) drawUI();
		drawUIDynamic();
	}
	return 0;
}
