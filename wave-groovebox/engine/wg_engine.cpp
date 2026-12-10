/*
 * Wave Groovebox – Audio-Engine (Implementierung)
 * Siehe wg_engine.h. Bewusst ohne libm: alle Funktionen sind hier
 * approximiert (schnell genug für Cortex-A8, ohne Abhängigkeiten).
 */
#include "wg_engine.h"

namespace wg {

namespace {

const float  kPi  = 3.14159265358979f;
const double kLn2 = 0.69314718055994530942;

inline float clampf(float x, float lo, float hi) { return x < lo ? lo : (x > hi ? hi : x); }
inline float absf(float x) { return x < 0.f ? -x : x; }

/* exp(x) mit Bereichsreduktion auf |r| <= ln2/2, Taylor 7. Ordnung
   (rel. Fehler < 1e-8). Nur auf Kontrollrate benutzt. */
double expd(double x) {
    if (x < -80.0) return 0.0;
    if (x > 80.0) x = 80.0;
    double kf = x / kLn2;
    int k = (int)(kf + (kf >= 0.0 ? 0.5 : -0.5));
    double r = x - k * kLn2;
    double p = 1.0 + r * (1.0 + r * (0.5 + r * (1.0 / 6 + r * (1.0 / 24 +
               r * (1.0 / 120 + r * (1.0 / 720 + r * (1.0 / 5040)))))));
    double s = 1.0;
    if (k > 0) { while (k-- > 0) s *= 2.0; }
    else       { while (k++ < 0) s *= 0.5; }
    return p * s;
}

inline double exp2d(double x) { return expd(x * kLn2); }

/* tan(x) per Kettenbruch, genau bis ~1.5 rad (wir brauchen <= 0.45*pi). */
inline float tanApprox(float x) {
    float x2 = x * x;
    return x * (135135.f - 17325.f * x2 + 378.f * x2 * x2) /
           (135135.f - 62370.f * x2 + 3150.f * x2 * x2 - 28.f * x2 * x2 * x2);
}

/* sin(2*pi*p) für p in [0,1), max. Fehler ~0.001 */
inline float sinCycle(float p) {
    float t = 2.f * p - 1.f;
    float y = 4.f * t - 4.f * t * absf(t);
    y = 0.225f * (y * absf(y) - y) + y;
    return -y;
}

inline float noise(u32& s) {
    s ^= s << 13; s ^= s >> 17; s ^= s << 5;
    return (float)(s32)s * 4.6566129e-10f;
}

inline float softclip(float x) {
    if (x > 3.f) return 1.f;
    if (x < -3.f) return -1.f;
    float x2 = x * x;
    return x * (27.f + x2) / (27.f + 9.f * x2);
}

/* PolyBLEP gegen Aliasing bei Sägezahn/Rechteck */
inline float blep(float t, float dt) {
    if (t < dt)       { t /= dt;             return t + t - t * t - 1.f; }
    if (t > 1.f - dt) { t = (t - 1.f) / dt;  return t * t + t + t + 1.f; }
    return 0.f;
}

inline float osc(float p, float dt, int square) {
    if (!square) return 2.f * p - 1.f - blep(p, dt);
    float p2 = p + 0.5f; if (p2 >= 1.f) p2 -= 1.f;
    return (p < 0.5f ? 1.f : -1.f) + blep(p, dt) - blep(p2, dt);
}

inline int roundToInt(float x) { return (int)(x + (x >= 0.f ? 0.5f : -0.5f)); }

const float kParamMin[P_COUNT] = { 40, 50, 0, 30, 0, 0, 0.02f, 0, 0, 0, 0, 0,   0, 0, 0, 0, 0, 0 };
const float kParamMax[P_COUNT] = { 240, 75, 1, 12000, 1, 1, 2, 1, 1, 50, 1, 0.9f, 1, 1, 1, 1, 1, 1 };

const float kPanL[kTracks] = { 1.00f, 0.95f, 0.75f, 1.00f, 1.00f };
const float kPanR[kTracks] = { 1.00f, 1.00f, 1.00f, 0.80f, 1.00f };

} /* namespace */

/* ------------------------------------------------------------------ */

void Engine::init(float sampleRate) {
    sr_ = sampleRate;
    int i, j;
    for (i = 0; i < kTracks; ++i) {
        mute_[i] = 0;
        for (j = 0; j < kSteps; ++j) vel_[i][j] = 0;
    }
    for (j = 0; j < kSteps; ++j) notes_[j] = 36;
    for (i = 0; i < kDelayLen; ++i) { delayL_[i] = 0.f; delayR_[i] = 0.f; }
    for (i = 0; i < kMidiSources; ++i) {
        queues_[i].w = queues_[i].r = 0;
        parsers_[i].status = parsers_[i].d0 = 0;
        parsers_[i].n = parsers_[i].need = parsers_[i].sysex = 0;
    }
    for (i = 0; i < kSynthVoices; ++i) {
        voices_[i].active = 0; voices_[i].note = -1; voices_[i].age = 0;
        voices_[i].f.reset(); voices_[i].f.set(0.1f, 1.f);
    }
    kick_.on = snare_.on = hat_.on = clap_.on = 0;
    snare_.hp.reset(); hat_.hp.reset(); clap_.bp.reset();
    snare_.hp.set(tanApprox(kPi * 1500.f / sr_), 1.2f);
    hat_.hp.set(tanApprox(kPi * clampf(7500.f, 20.f, 0.45f * sr_) / sr_), 1.0f);
    clap_.bp.set(tanApprox(kPi * 1300.f / sr_), 0.6f);

    params_[P_BPM] = 120;        params_[P_SWING] = 54;      params_[P_MASTER] = 0.8f;
    params_[P_CUTOFF] = 600;     params_[P_RESO] = 0.55f;    params_[P_ENVMOD] = 0.6f;
    params_[P_DECAY] = 0.25f;    params_[P_SUSTAIN] = 0.2f;  params_[P_WAVE] = 0;
    params_[P_DETUNE] = 8;       params_[P_DELAY_MIX] = 0.25f; params_[P_DELAY_FB] = 0.45f;
    params_[P_LVL_KICK] = 0.9f;  params_[P_LVL_SNARE] = 0.7f; params_[P_LVL_HAT] = 0.45f;
    params_[P_LVL_CLAP] = 0.6f;  params_[P_LVL_SYNTH] = 0.6f; params_[P_EXT_CLOCK] = 0;

    playing_ = 0; playReq_ = -1; step_ = -1; toNext_ = 0.0;
    clockTicks_ = 0; samplesSinceTick_ = 0.0; tickInterval_ = 0.0;
    clock_ = 0; lastStepTime_ = 0; ctrlCounter_ = 0;
    voiceAge_ = 0; bend_ = 0.f; rng_ = 0x12345678u;
    dpos_ = 0; dtime_ = 1; damp_ = 0.f;
    clapBurst_ = (int)(0.011f * sr_);
    dcoef_ = rcoef_ = 0.99f; aInc_ = 1.f;
    updateControl();
}

void Engine::loadDemoPattern() {
    static const int kick[]  = { 0, 4, 8, 12 };
    static const int bass[]  = { 0, 3, 6, 8, 10, 11, 14 };
    static const int bassN[] = { 36, 36, 39, 36, 43, 46, 48 };
    int i;
    for (i = 0; i < kSteps; ++i) {
        setStep(TRACK_KICK, i, 0); setStep(TRACK_SNARE, i, 0);
        setStep(TRACK_HAT, i, (i & 1) ? 55 : 100); setStep(TRACK_CLAP, i, 0);
        setStep(TRACK_SYNTH, i, 0);
    }
    for (i = 0; i < 4; ++i) setStep(TRACK_KICK, kick[i], 120);
    setStep(TRACK_KICK, 14, 70);
    setStep(TRACK_SNARE, 4, 110); setStep(TRACK_SNARE, 12, 110);
    setStep(TRACK_CLAP, 12, 90);  setStep(TRACK_CLAP, 15, 50);
    for (i = 0; i < 7; ++i) { setStep(TRACK_SYNTH, bass[i], i == 0 ? 127 : 100); setStepNote(bass[i], bassN[i]); }
}

/* ------------------------------------------------------------------ */

void Engine::setParam(int id, float v) {
    if (id < 0 || id >= P_COUNT) return;
    params_[id] = clampf(v, kParamMin[id], kParamMax[id]);
}
float Engine::param(int id) const { return (id >= 0 && id < P_COUNT) ? params_[id] : 0.f; }

void Engine::setStep(int t, int s, int v) {
    if (t < 0 || t >= kTracks || s < 0 || s >= kSteps) return;
    vel_[t][s] = (u8)(v < 0 ? 0 : (v > 127 ? 127 : v));
}
int Engine::stepVelocity(int t, int s) const {
    return (t < 0 || t >= kTracks || s < 0 || s >= kSteps) ? 0 : vel_[t][s];
}
void Engine::setStepNote(int s, int n) {
    if (s < 0 || s >= kSteps) return;
    notes_[s] = (u8)(n < 0 ? 0 : (n > 127 ? 127 : n));
}
int  Engine::stepNote(int s) const { return (s < 0 || s >= kSteps) ? 0 : notes_[s]; }
void Engine::setMute(int t, int m) { if (t >= 0 && t < kTracks) mute_[t] = m ? 1 : 0; }
int  Engine::muted(int t) const { return (t >= 0 && t < kTracks) ? mute_[t] : 0; }
void Engine::setPlaying(int on) { playReq_ = on ? 1 : 0; }
int  Engine::playing() const { return playing_; }
int  Engine::currentStep() const { return step_; }

int Engine::activeSynthVoices() const {
    int n = 0;
    for (int i = 0; i < kSynthVoices; ++i) n += voices_[i].active ? 1 : 0;
    return n;
}

float Engine::estimatedBpm() const {
    if (params_[P_EXT_CLOCK] > 0.5f && tickInterval_ > 1.0)
        return (float)(sr_ * 60.0 / (24.0 * tickInterval_));
    return params_[P_BPM];
}

float Engine::coefForTau(float seconds) const {
    return (float)expd(-1.0 / ((double)seconds * sr_));
}

/* ------------------------------ MIDI ------------------------------- */

void Engine::midiPush(int source, u8 b) {
    if (source < 0 || source >= kMidiSources) return;
    MidiQueue& q = queues_[source];
    u32 w = q.w;
    if (w - q.r >= (u32)kMidiQueue) return;   /* voll: Byte verwerfen */
    q.buf[w & (kMidiQueue - 1)] = b;
    WG_BARRIER();
    q.w = w + 1;
}

void Engine::midiPushBytes(int source, const u8* b, int n) {
    for (int i = 0; i < n; ++i) midiPush(source, b[i]);
}

void Engine::processMidi() {
    for (int s = 0; s < kMidiSources; ++s) {
        MidiQueue& q = queues_[s];
        u32 r = q.r, w = q.w;
        WG_BARRIER();
        while (r != w) {
            parseByte(parsers_[s], q.buf[r & (kMidiQueue - 1)]);
            ++r;
        }
        WG_BARRIER();
        q.r = r;
    }
}

void Engine::parseByte(MidiParser& p, u8 b) {
    if (b >= 0xF8) { realtime(b); return; }         /* Realtime: darf überall stehen */
    if (b >= 0xF0) {                                  /* System Common / SysEx */
        p.status = 0;
        p.sysex = (b == 0xF0);
        return;
    }
    if (b & 0x80) {                                   /* neuer Status */
        p.status = b; p.n = 0; p.sysex = 0;
        u8 type = b & 0xF0;
        p.need = (type == 0xC0 || type == 0xD0) ? 1 : 2;
        return;
    }
    if (p.sysex || !p.status) return;                 /* Daten ohne gültigen Status */
    if (p.n == 0) p.d0 = b;
    ++p.n;
    if (p.n == p.need) {                              /* Running Status: Status bleibt */
        handleMessage(p.status, p.d0, p.need == 2 ? b : 0);
        p.n = 0;
    }
}

void Engine::handleMessage(u8 status, u8 d0, u8 d1) {
    u8 type = status & 0xF0;
    int ch = status & 0x0F;
    if (type == 0x90 && d1 > 0) {
        if (ch == 9) {                                /* GM-Drums auf Kanal 10 */
            float v = d1 / 127.f;
            if (d0 == 35 || d0 == 36)                     triggerDrum(TRACK_KICK, v);
            else if (d0 == 38 || d0 == 40)                triggerDrum(TRACK_SNARE, v);
            else if (d0 == 42 || d0 == 44 || d0 == 46)    triggerDrum(TRACK_HAT, v);
            else if (d0 == 39)                            triggerDrum(TRACK_CLAP, v);
        } else {
            noteOn(d0, d1 / 127.f, -1);
        }
    } else if (type == 0x80 || type == 0x90) {
        if (ch != 9) noteOff(d0);
    } else if (type == 0xB0) {
        float v = d1 / 127.f;
        switch (d0) {
        case 7:   setParam(P_MASTER, v); break;
        case 71:  setParam(P_RESO, v); break;
        case 72:  setParam(P_SUSTAIN, v); break;
        case 73:  setParam(P_DECAY, 0.02f + v * v * 1.98f); break;
        case 74:  setParam(P_CUTOFF, (float)(30.0 * exp2d(v * 8.64))); break;
        case 79:  setParam(P_ENVMOD, v); break;
        case 91:  setParam(P_DELAY_MIX, v); break;
        case 120: case 123: allNotesOff(); break;
        default: break;
        }
    } else if (type == 0xE0) {
        int value = (d1 << 7) | d0;                   /* 0..16383, Mitte 8192 */
        bend_ = (value - 8192) / 8192.f * 2.f;        /* +/- 2 Halbtöne */
    }
}

void Engine::realtime(u8 b) {
    int ext = params_[P_EXT_CLOCK] > 0.5f;
    switch (b) {
    case 0xFA: /* Start */
        playing_ = 1; step_ = -1; clockTicks_ = 0; toNext_ = 0.0;
        break;
    case 0xFB: /* Continue */
        playing_ = 1;
        break;
    case 0xFC: /* Stop */
        playing_ = 0;
        break;
    case 0xF8: /* Clock, 24 ppqn -> 6 Ticks pro 16tel */
        if (samplesSinceTick_ > 0.0) {
            tickInterval_ = tickInterval_ > 0.0
                ? tickInterval_ * 0.9 + samplesSinceTick_ * 0.1
                : samplesSinceTick_;
        }
        samplesSinceTick_ = 0.0;
        if (ext && playing_) {
            if (clockTicks_ % 6 == 0) advanceStep();
            ++clockTicks_;
        }
        break;
    default: break;
    }
}

/* --------------------------- Sequencer ----------------------------- */

float Engine::stepLength(int idx) const {
    double base = sr_ * 60.0 / (estimatedBpm() * 4.0);
    double s = 2.0 * params_[P_SWING] / 100.0 - 1.0;   /* 50% -> 0, 75% -> 0.5 */
    return (float)(base * ((idx & 1) ? (1.0 - s) : (1.0 + s)));
}

void Engine::advanceStep() {
    step_ = (step_ + 1) % kSteps;
    lastStepTime_ = clock_;
    for (int t = 0; t < TRACK_SYNTH; ++t) {
        int v = vel_[t][step_];
        if (v && !mute_[t]) triggerDrum(t, v / 127.f);
    }
    int v = vel_[TRACK_SYNTH][step_];
    if (v && !mute_[TRACK_SYNTH]) {
        int gate = (int)(stepLength(step_) * 0.5f);
        noteOn(notes_[step_], v / 127.f, gate < 1 ? 1 : gate);
    }
}

/* ----------------------------- Drums ------------------------------- */

void Engine::triggerDrum(int track, float vel) {
    float v = vel * vel;
    switch (track) {
    case TRACK_KICK:
        kick_.on = 1; kick_.phase = 0.f; kick_.penv = 1.f;
        kick_.pcoef = coefForTau(0.03f);
        kick_.amp = 1.f; kick_.acoef = coefForTau(0.13f);
        kick_.click = 1.f; kick_.vel = v;
        break;
    case TRACK_SNARE:
        snare_.on = 1; snare_.phase = 0.f;
        snare_.tamp = 1.f; snare_.tcoef = coefForTau(0.045f);
        snare_.namp = 1.f; snare_.ncoef = coefForTau(0.07f);
        snare_.vel = v;
        break;
    case TRACK_HAT:
        hat_.on = 1; hat_.amp = 1.f; hat_.coef = coefForTau(0.018f + 0.02f * vel); hat_.vel = v;
        break;
    case TRACK_CLAP:
        clap_.on = 1; clap_.t = 0; clap_.left = 1; clap_.benv = 0.f; clap_.bcoef = coefForTau(0.004f);
        clap_.tail = 0.f; clap_.tcoef = coefForTau(0.07f); clap_.vel = v;
        break;
    default: break;
    }
}

/* ----------------------------- Synth ------------------------------- */

void Engine::noteOn(int note, float vel, int gateSamples) {
    int idx = -1, i;
    for (i = 0; i < kSynthVoices; ++i)
        if (voices_[i].active && voices_[i].note == note) { idx = i; break; }
    if (idx < 0) for (i = 0; i < kSynthVoices; ++i)
        if (!voices_[i].active) { idx = i; break; }
    if (idx < 0) {                                    /* ältesten Voice stehlen */
        idx = 0;
        for (i = 1; i < kSynthVoices; ++i) if (voices_[i].age < voices_[idx].age) idx = i;
    }
    Voice& vo = voices_[idx];
    if (!vo.active) { vo.p1 = 0.f; vo.p2 = 0.37f; vo.env = 0.f; vo.f.reset(); }
    vo.active = 1; vo.note = note; vo.stage = 1; vo.gateLeft = gateSamples;
    vo.fenv = 1.f; vo.vel = 0.3f + 0.7f * vel; vo.age = ++voiceAge_;
    ctrlCounter_ = 0;                                 /* Pitch/Filter sofort setzen */
}

void Engine::noteOff(int note) {
    for (int i = 0; i < kSynthVoices; ++i)
        if (voices_[i].active && voices_[i].note == note && voices_[i].gateLeft < 0)
            voices_[i].stage = 3;
}

void Engine::allNotesOff() {
    for (int i = 0; i < kSynthVoices; ++i) if (voices_[i].active) voices_[i].stage = 3;
}

void Engine::updateControl() {
    dcoef_ = coefForTau(params_[P_DECAY] * 0.4f);
    rcoef_ = coefForTau(0.03f);
    aInc_  = 1.f / (0.003f * sr_);
    float k = 2.f - 1.95f * params_[P_RESO];
    float detune = (float)exp2d(params_[P_DETUNE] / 1200.0);
    for (int i = 0; i < kSynthVoices; ++i) {
        Voice& v = voices_[i];
        if (!v.active) continue;
        float f = (float)(440.0 * exp2d((v.note - 69 + bend_) / 12.0));
        v.dt1 = clampf(f / sr_, 0.f, 0.45f);
        v.dt2 = clampf(v.dt1 * detune, 0.f, 0.45f);
        float fc = (float)(params_[P_CUTOFF] * exp2d(params_[P_ENVMOD] * 5.0 * v.fenv));
        fc = clampf(fc, 20.f, 0.45f * sr_);
        v.f.set(tanApprox(kPi * fc / sr_), k);
    }
    double dl = 3.0 * sr_ * 60.0 / (estimatedBpm() * 4.0);   /* 3/16 Delay */
    dtime_ = (int)dl;
    if (dtime_ < 1) dtime_ = 1;
    if (dtime_ > kDelayLen - 1) dtime_ = kDelayLen - 1;
}

float Engine::renderSynth() {
    float sum = 0.f, sus = params_[P_SUSTAIN];
    int square = params_[P_WAVE] > 0.5f;
    for (int i = 0; i < kSynthVoices; ++i) {
        Voice& v = voices_[i];
        if (!v.active) continue;
        float o = 0.5f * (osc(v.p1, v.dt1, square) + osc(v.p2, v.dt2, square));
        v.p1 += v.dt1; if (v.p1 >= 1.f) v.p1 -= 1.f;
        v.p2 += v.dt2; if (v.p2 >= 1.f) v.p2 -= 1.f;

        if (v.gateLeft > 0 && --v.gateLeft == 0 && v.stage < 3) v.stage = 3;
        switch (v.stage) {
        case 1: v.env += aInc_; if (v.env >= 1.f) { v.env = 1.f; v.stage = 2; } break;
        case 2: v.env = sus + (v.env - sus) * dcoef_; break;
        default:
            v.env *= rcoef_;
            if (v.env < 1e-4f) { v.active = 0; v.note = -1; continue; }
            break;
        }
        v.fenv *= dcoef_;

        float lp, bp;
        v.f.tick(o * 0.7f + 1e-20f, lp, bp);
        sum += lp * v.env * v.vel;
    }
    return sum;
}

/* ----------------------------- Render ------------------------------ */

void Engine::render(float* out, int frames) {
    processMidi();
    if (playReq_ >= 0) {
        int req = playReq_;
        playReq_ = -1;
        if (req && !playing_) { playing_ = 1; step_ = -1; toNext_ = 0.0; clockTicks_ = 0; }
        else if (!req) playing_ = 0;
    }

    const int   ext  = params_[P_EXT_CLOCK] > 0.5f;
    const float lk = params_[P_LVL_KICK], ls = params_[P_LVL_SNARE], lh = params_[P_LVL_HAT];
    const float lc = params_[P_LVL_CLAP], lsy = params_[P_LVL_SYNTH];
    const float master = params_[P_MASTER];
    const float dmix = params_[P_DELAY_MIX], dfb = params_[P_DELAY_FB];
    const float kickBase = 45.f / sr_, kickRange = 115.f / sr_;
    const float snareDt = 185.f / sr_;
    const u32 mask = kDelayLen - 1;

    for (int i = 0; i < frames; ++i) {
        if (--ctrlCounter_ <= 0) { ctrlCounter_ = kCtrlRate; updateControl(); }

        if (playing_ && !ext) {
            toNext_ -= 1.0;
            if (toNext_ <= 0.0) {
                advanceStep();
                toNext_ += stepLength(step_);
            }
        }
        samplesSinceTick_ += 1.0;

        float l = 0.f, r = 0.f, x;

        if (kick_.on) {
            x = sinCycle(kick_.phase);
            kick_.phase += kickBase + kickRange * kick_.penv;
            if (kick_.phase >= 1.f) kick_.phase -= 1.f;
            kick_.penv *= kick_.pcoef;
            x = x * kick_.amp + noise(rng_) * kick_.click * 0.3f;
            kick_.click *= 0.9f;
            kick_.amp *= kick_.acoef;
            x = softclip(x * 1.6f) * kick_.vel * lk;
            if (kick_.amp < 1e-4f) kick_.on = 0;
            l += x * kPanL[0]; r += x * kPanR[0];
        }
        if (snare_.on) {
            float in = noise(rng_), lp, bp;
            snare_.hp.tick(in, lp, bp);
            float hp = in - snare_.hp.k * bp - lp;   /* Hochpass-Rauschen */
            x = sinCycle(snare_.phase) * snare_.tamp * 0.45f + hp * snare_.namp * 0.6f;
            snare_.phase += snareDt; if (snare_.phase >= 1.f) snare_.phase -= 1.f;
            snare_.tamp *= snare_.tcoef; snare_.namp *= snare_.ncoef;
            if (snare_.namp < 1e-4f) snare_.on = 0;
            x *= snare_.vel * ls;
            l += x * kPanL[1]; r += x * kPanR[1];
        }
        if (hat_.on) {
            float in = noise(rng_), lp, bp;
            hat_.hp.tick(in, lp, bp);
            float hp = in - hat_.hp.k * bp - lp;
            x = hp * hat_.amp * hat_.vel * lh * 0.8f;
            hat_.amp *= hat_.coef;
            if (hat_.amp < 1e-4f) hat_.on = 0;
            l += x * kPanL[2]; r += x * kPanR[2];
        }
        if (clap_.on) {
            float lp, bp;
            clap_.bp.tick(noise(rng_), lp, bp);
            /* 3 kurze Bursts, danach Ausklang. Ohne Division pro Sample
               (Cortex-A8 hat keinen Hardware-Divider). */
            if (clap_.t <= 3) {
                if (--clap_.left <= 0) {
                    if (clap_.t < 3) { clap_.benv = 1.f; clap_.left = clapBurst_; }
                    else             { clap_.tail = 1.f; }   /* nach Burst 3: Ausklang */
                    ++clap_.t;
                }
                clap_.benv *= clap_.bcoef;
            } else {
                clap_.benv = 0.f;
                clap_.tail *= clap_.tcoef;
                if (clap_.tail < 1e-4f) clap_.on = 0;
            }
            x = bp * (clap_.benv + clap_.tail * 0.8f) * 2.2f * clap_.vel * lc;
            l += x * kPanL[3]; r += x * kPanR[3];
        }

        float sy = renderSynth() * lsy;
        l += sy; r += sy;

        /* Ping-Pong-Delay (Synth-Send), Feedback leicht bedämpft */
        float yl = delayL_[(dpos_ - (u32)dtime_) & mask];
        float yr = delayR_[(dpos_ - (u32)dtime_) & mask];
        damp_ += 0.35f * (yr - damp_);
        delayL_[dpos_] = sy * dmix + damp_ * dfb + 1e-20f;
        delayR_[dpos_] = yl * dfb;
        dpos_ = (dpos_ + 1) & mask;
        l += yl; r += yr;

        out[2 * i]     = softclip(l * master);
        out[2 * i + 1] = softclip(r * master);
        ++clock_;
    }
}

/* ---------------------------- Wandlung ----------------------------- */

void convertToS16(const float* in, s16* out, int n, u32& rng) {
    const float lsb = 1.f / 32768.f;
    for (int i = 0; i < n; ++i) {
        float d = (noise(rng) + noise(rng)) * 0.5f * lsb;   /* TPDF, +-1 LSB */
        int v = roundToInt((in[i] + d) * 32767.f);
        out[i] = (s16)(v > 32767 ? 32767 : (v < -32768 ? -32768 : v));
    }
}

void convertToS24(const float* in, u8* out, int n) {
    for (int i = 0; i < n; ++i) {
        int v = roundToInt(clampf(in[i], -1.f, 1.f) * 8388607.f);
        out[3 * i]     = (u8)(v & 0xFF);
        out[3 * i + 1] = (u8)((v >> 8) & 0xFF);
        out[3 * i + 2] = (u8)((v >> 16) & 0xFF);
    }
}

void convertToS32(const float* in, s32* out, int n) {
    for (int i = 0; i < n; ++i) {
        int v = roundToInt(clampf(in[i], -1.f, 1.f) * 8388607.f);
        out[i] = (s32)((u32)v << 8);
    }
}

void simulate16Bit(float* io, int n, u32& rng) {
    const float lsb = 1.f / 32768.f;
    for (int i = 0; i < n; ++i) {
        float d = (noise(rng) + noise(rng)) * 0.5f * lsb;
        int v = roundToInt((io[i] + d) * 32767.f);
        if (v > 32767) v = 32767; else if (v < -32768) v = -32768;
        io[i] = v / 32767.f;
    }
}

} /* namespace wg */
