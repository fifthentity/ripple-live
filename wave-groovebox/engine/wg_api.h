/*
 * Schlanke C-Schnittstelle zur Engine (eine globale Instanz).
 * Wird vom WebAssembly-Emulator benutzt; auf bada kann man direkt
 * wg::Engine verwenden.
 */
#ifndef WG_API_H
#define WG_API_H

#if defined(__wasm__)
#define WG_API __attribute__((visibility("default")))
#else
#define WG_API
#endif

#ifdef __cplusplus
extern "C" {
#endif

enum { WG_MAX_FRAMES = 4096 };

WG_API void   wg_init(float sample_rate);
WG_API void   wg_load_demo(void);
WG_API float* wg_buffer(void);              /* Stereo interleaved, WG_MAX_FRAMES */
WG_API void   wg_render(int frames);        /* rendert in wg_buffer() */
WG_API void   wg_simulate16(int frames);    /* Puffer auf 16 Bit + Dither quantisieren */
WG_API void   wg_set_param(int id, float v);
WG_API float  wg_get_param(int id);
WG_API void   wg_set_step(int track, int step, int velocity);
WG_API int    wg_get_step(int track, int step);
WG_API void   wg_set_note(int step, int note);
WG_API int    wg_get_note(int step);
WG_API void   wg_set_mute(int track, int muted);
WG_API int    wg_get_mute(int track);
WG_API void   wg_set_playing(int on);
WG_API int    wg_get_playing(void);
WG_API int    wg_current_step(void);
WG_API void   wg_midi(int source, int byte);
WG_API float  wg_bpm(void);

#ifdef __cplusplus
}
#endif

#endif
