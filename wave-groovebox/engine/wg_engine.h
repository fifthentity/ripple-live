/*
 * Wave Groovebox – Audio-Engine
 *
 * Portables C++98, "freestanding": keine libc, keine libm, keine STL,
 * kein Heap, keine Exceptions/RTTI. Dadurch kompiliert derselbe Code mit
 *   - dem GCC 4.4 aus dem bada SDK 1.2 (ARMv7 / Cortex-A8),
 *   - clang -> WebAssembly (Browser-Emulator),
 *   - g++/clang auf dem PC (Tests, WAV-Rendering).
 *
 * Intern: 32-bit float, Stereo, beliebige Samplerate (Standard 44100 Hz).
 * Ausgabe: float, oder gewandelt nach 16 Bit (mit TPDF-Dither, für bada),
 *          24 Bit gepackt bzw. 24-in-32 (für Hosts, die das können).
 */
#ifndef WG_ENGINE_H
#define WG_ENGINE_H

#if defined(__GNUC__) && !defined(__wasm__)
#define WG_BARRIER() __sync_synchronize()
#else
#define WG_BARRIER() ((void)0)
#endif

namespace wg {

typedef unsigned int   u32;
typedef signed int     s32;
typedef unsigned char  u8;
typedef signed short   s16;

enum {
    kSteps       = 16,
    kTracks      = 5,
    kSynthVoices = 4,
    kDelayLen    = 65536,  /* pro Kanal, Zweierpotenz */
    kMidiQueue   = 1024,   /* Zweierpotenz */
    kMidiSources = 2,      /* 0 = lokal (Touch/UI), 1 = extern (Bluetooth/USB) */
    kCtrlRate    = 16      /* Filter/Pitch werden alle 16 Samples neu berechnet */
};

enum TrackId { TRACK_KICK = 0, TRACK_SNARE, TRACK_HAT, TRACK_CLAP, TRACK_SYNTH };

enum MidiSource { MIDI_LOCAL = 0, MIDI_EXTERNAL = 1 };

enum ParamId {
    P_BPM = 0,     /* 40..240                              */
    P_SWING,       /* 50..75 (%)                           */
    P_MASTER,      /* 0..1                                 */
    P_CUTOFF,      /* 30..12000 Hz                         */
    P_RESO,        /* 0..1                                 */
    P_ENVMOD,      /* 0..1  (Filterhüllkurve, bis +5 Okt.) */
    P_DECAY,       /* 0.02..2 s                            */
    P_SUSTAIN,     /* 0..1                                 */
    P_WAVE,        /* 0 = Sägezahn, 1 = Rechteck           */
    P_DETUNE,      /* 0..50 Cent (2. Oszillator)           */
    P_DELAY_MIX,   /* 0..1 (Send vom Synth)                */
    P_DELAY_FB,    /* 0..0.9                               */
    P_LVL_KICK, P_LVL_SNARE, P_LVL_HAT, P_LVL_CLAP, P_LVL_SYNTH, /* 0..1 */
    P_EXT_CLOCK,   /* 0 = intern, 1 = folgt MIDI-Clock     */
    P_COUNT
};

/* Zustandsvariablen-Filter (TPT/"Zavalishin"), stabil bei Modulation. */
struct Svf {
    float ic1, ic2, a1, a2, a3, k;
    void reset() { ic1 = ic2 = 0.f; }
    void set(float g, float kk) {
        k  = kk;
        a1 = 1.f / (1.f + g * (g + kk));
        a2 = g * a1;
        a3 = g * a2;
    }
    void tick(float v0, float& lp, float& bp) {
        float v3 = v0 - ic2;
        float v1 = a1 * ic1 + a2 * v3;
        float v2 = ic2 + a2 * ic1 + a3 * v3;
        ic1 = 2.f * v1 - ic1;
        ic2 = 2.f * v2 - ic2;
        lp = v2; bp = v1;
    }
};

struct Kick  { int on; float phase, penv, pcoef, amp, acoef, click, vel; };
struct Snare { int on; float phase, tamp, tcoef, namp, ncoef, vel; Svf hp; };
struct Hat   { int on; float amp, coef, vel; Svf hp; };
struct Clap  { int on; int t; int left; float benv, bcoef, tail, tcoef, vel; Svf bp; };

struct Voice {
    int   active, note, stage, gateLeft; /* gateLeft: -1 = gehalten (MIDI) */
    float p1, p2, dt1, dt2, env, fenv, vel;
    u32   age;
    Svf   f;
};

struct MidiQueue {
    u8 buf[kMidiQueue];
    volatile u32 w;
    volatile u32 r;
};

struct MidiParser {
    u8  status, d0;
    int n, need, sysex;
};

/*
 * Wichtig: Engine hat bewusst keinen Konstruktor (POD), damit sie als
 * statisches Objekt ohne C++-Laufzeit funktioniert. Immer init() aufrufen.
 * Grösse ~0,55 MB (Delay-Puffer) – auf bada per new/malloc anlegen.
 */
class Engine {
public:
    void  init(float sampleRate);
    void  loadDemoPattern();

    /* --- vom UI-Thread aufrufbar --- */
    void  setParam(int id, float value);
    float param(int id) const;
    void  setStep(int track, int step, int velocity); /* 0 = aus, 1..127 */
    int   stepVelocity(int track, int step) const;
    void  setStepNote(int step, int midiNote);
    int   stepNote(int step) const;
    void  setMute(int track, int muted);
    int   muted(int track) const;
    void  setPlaying(int on);
    int   playing() const;
    int   currentStep() const;

    /* MIDI-Bytes einspeisen. Pro Quelle genau EIN Producer-Thread
       (z.B. Quelle 0 = UI, Quelle 1 = Bluetooth-Thread). Lock-frei. */
    void  midiPush(int source, u8 byte);
    void  midiPushBytes(int source, const u8* bytes, int count);

    /* --- nur vom Audio-Thread --- */
    void  render(float* interleavedLR, int frames);

    /* Diagnose / Tests */
    int   activeSynthVoices() const;
    u32   sampleClock() const { return clock_; }
    u32   lastStepTime() const { return lastStepTime_; }
    float estimatedBpm() const;

private:
    void  processMidi();
    void  parseByte(MidiParser& p, u8 b);
    void  handleMessage(u8 status, u8 d0, u8 d1);
    void  realtime(u8 b);
    void  advanceStep();
    float stepLength(int stepIndex) const;
    void  updateControl();
    void  triggerDrum(int track, float vel);
    void  noteOn(int note, float vel, int gateSamples);
    void  noteOff(int note);
    void  allNotesOff();
    float renderSynth();
    float coefForTau(float seconds) const;

    float sr_;
    float params_[P_COUNT];
    u8    vel_[kTracks][kSteps];
    u8    notes_[kSteps];
    int   mute_[kTracks];

    int    playing_;
    volatile int playReq_;   /* -1 nichts, 0 stop, 1 start */
    int    step_;
    double toNext_;
    int    clockTicks_;
    double samplesSinceTick_;
    double tickInterval_;
    u32    clock_, lastStepTime_;
    int    ctrlCounter_;

    Kick  kick_;
    Snare snare_;
    Hat   hat_;
    Clap  clap_;
    Voice voices_[kSynthVoices];
    u32   voiceAge_;
    float bend_;
    float dcoef_, rcoef_, aInc_;
    u32   rng_;

    float delayL_[kDelayLen];
    float delayR_[kDelayLen];
    u32   dpos_;
    int   dtime_;
    int   clapBurst_;
    float damp_;

    MidiQueue  queues_[kMidiSources];
    MidiParser parsers_[kMidiSources];
};

/* --- Format-Wandlung (n = Anzahl Samples, nicht Frames) --- */
void convertToS16(const float* in, s16* out, int n, u32& rng); /* TPDF-Dither */
void convertToS24(const float* in, u8* out, int n);            /* 3 Byte LE  */
void convertToS32(const float* in, s32* out, int n);           /* 24 Bit linksbündig in 32 */
void simulate16Bit(float* io, int n, u32& rng);                /* float -> 16 Bit -> float */

} /* namespace wg */

#endif
