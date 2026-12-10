#include "wg_api.h"
#include "wg_engine.h"

static wg::Engine g_engine;
static float      g_buffer[WG_MAX_FRAMES * 2];
static wg::u32    g_dither = 0x9E3779B9u;

extern "C" {

void   wg_init(float sr)              { g_engine.init(sr); }
void   wg_load_demo(void)             { g_engine.loadDemoPattern(); }
float* wg_buffer(void)                { return g_buffer; }
void   wg_render(int frames) {
    if (frames > WG_MAX_FRAMES) frames = WG_MAX_FRAMES;
    if (frames > 0) g_engine.render(g_buffer, frames);
}
void   wg_simulate16(int frames) {
    if (frames > WG_MAX_FRAMES) frames = WG_MAX_FRAMES;
    if (frames > 0) wg::simulate16Bit(g_buffer, frames * 2, g_dither);
}
void   wg_set_param(int id, float v)  { g_engine.setParam(id, v); }
float  wg_get_param(int id)           { return g_engine.param(id); }
void   wg_set_step(int t, int s, int v) { g_engine.setStep(t, s, v); }
int    wg_get_step(int t, int s)      { return g_engine.stepVelocity(t, s); }
void   wg_set_note(int s, int n)      { g_engine.setStepNote(s, n); }
int    wg_get_note(int s)             { return g_engine.stepNote(s); }
void   wg_set_mute(int t, int m)      { g_engine.setMute(t, m); }
int    wg_get_mute(int t)             { return g_engine.muted(t); }
void   wg_set_playing(int on)         { g_engine.setPlaying(on); }
int    wg_get_playing(void)           { return g_engine.playing(); }
int    wg_current_step(void)          { return g_engine.currentStep(); }
void   wg_midi(int src, int b)        { g_engine.midiPush(src, (wg::u8)(b & 0xFF)); }
float  wg_bpm(void)                   { return g_engine.estimatedBpm(); }

}

#if defined(__wasm__)
/* Minimale Laufzeit für freistehendes WebAssembly (der Compiler darf
   Schleifen in memset/memcpy umwandeln). */
extern "C" {
void* memset(void* d, int c, unsigned long n) {
    unsigned char* p = (unsigned char*)d;
    while (n--) *p++ = (unsigned char)c;
    return d;
}
void* memcpy(void* d, const void* s, unsigned long n) {
    unsigned char* p = (unsigned char*)d;
    const unsigned char* q = (const unsigned char*)s;
    while (n--) *p++ = *q++;
    return d;
}
}
#endif
