// Dirt Echo – DSP core (header-only, no JUCE dependency so it can be tested standalone).
//
// Signal flow per channel (runs at the oversampled rate):
//
//   in ──► Input gain ──► Preamp drive (tape: asymmetric tanh / BBD: harder clip) ─┐
//                                                                                  ▼
//        ┌──────────────────────── feedback (× Feedback, ping-pong crossfeed) ◄── (+) ◄── hiss
//        ▼                                                                         │
//   delay line (modulated read: wow, flutter, drift; tape-style time glide) ───────┘
//        │
//        ▼  "repro head" chain, applied to every pass:
//   dropouts ► Low Cut ► High Cut (tape 2 gentle poles / BBD 2 darker poles)
//            ► Diffusion (4 allpasses) ► Burn (saturation in the loop, gets dirtier each pass)
//        │
//        └──► wet out (× ducking)
#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

namespace dirtecho
{
constexpr float kPi = 3.14159265358979323846f;

inline float clampf (float x, float lo, float hi) { return std::min (hi, std::max (lo, x)); }

// ---------------------------------------------------------------------------------------------
struct Rng
{
    uint32_t s = 0x9E3779B9u;
    float next() // uniform in [-1, 1]
    {
        s ^= s << 13; s ^= s >> 17; s ^= s << 5;
        return (float) s * (2.0f / 4294967295.0f) - 1.0f;
    }
    float uni() { return 0.5f * (next() + 1.0f); } // [0, 1]
};

// TPT one-pole (zero-delay feedback), stable under modulation.
struct OnePole
{
    float g = 0.5f, s = 0.0f;
    void setCutoff (float fc, float fs)
    {
        fc = clampf (fc, 5.0f, 0.45f * fs);
        const float wd = std::tan (kPi * fc / fs);
        g = wd / (1.0f + wd);
    }
    float lp (float x)
    {
        const float v = (x - s) * g;
        const float y = v + s;
        s = y + v;
        return y;
    }
    float hp (float x) { return x - lp (x); }
    void reset() { s = 0.0f; }
};

struct Smoother
{
    float v = 0.0f, a = 0.0f;
    void setTime (float seconds, float fs) { a = std::exp (-1.0f / std::max (1.0f, seconds * fs)); }
    void snap (float x) { v = x; }
    float next (float target) { v = target + a * (v - target); return v; }
};

struct DelayLine
{
    std::vector<float> buf;
    int mask = 0, w = 0;

    void prepare (int maxSamples)
    {
        int n = 1;
        while (n < maxSamples + 8) n <<= 1;
        buf.assign ((size_t) n, 0.0f);
        mask = n - 1;
        w = 0;
    }
    void clear() { std::fill (buf.begin(), buf.end(), 0.0f); }
    void write (float x) { buf[(size_t) w] = x; w = (w + 1) & mask; }

    // Hermite (4-point, 3rd order) interpolated read, d = delay in samples (>= 2).
    float read (float d) const
    {
        const float pos = (float) w - d;
        const float fl = std::floor (pos);
        const float t = pos - fl;
        const int i = (int) fl;
        const float xm1 = buf[(size_t) ((i - 1) & mask)];
        const float x0  = buf[(size_t) ( i      & mask)];
        const float x1  = buf[(size_t) ((i + 1) & mask)];
        const float x2  = buf[(size_t) ((i + 2) & mask)];
        const float c1 = 0.5f * (x1 - xm1);
        const float c2 = xm1 - 2.5f * x0 + 2.0f * x1 - 0.5f * x2;
        const float c3 = 0.5f * (x2 - xm1) + 1.5f * (x0 - x1);
        return ((c3 * t + c2) * t + c1) * t + x0;
    }
};

struct Allpass
{
    std::vector<float> buf;
    int idx = 0;
    void prepare (int len) { buf.assign ((size_t) std::max (1, len), 0.0f); idx = 0; }
    void clear() { std::fill (buf.begin(), buf.end(), 0.0f); }
    float process (float x, float g)
    {
        const float d = buf[(size_t) idx];
        const float w = x + g * d;
        const float y = d - g * w;
        buf[(size_t) idx] = w;
        if (++idx >= (int) buf.size()) idx = 0;
        return y;
    }
};

// ---------------------------------------------------------------------------------------------
enum class Mode { Tape = 0, BBD = 1 };

struct Params
{
    float inputGain  = 1.0f;    // linear
    float drive      = 0.3f;    // 0..1 preamp saturation
    Mode  mode       = Mode::Tape;
    float timeMs     = 375.0f;  // delay time
    float feedback   = 0.55f;   // 0..1.1 (over 100 % = runaway, bounded by loop saturation)
    float burn       = 0.2f;    // 0..1 saturation inside the feedback loop
    float dirt       = 0.25f;   // 0..1 wow / flutter / drift / dropouts / hiss
    float lowCutHz   = 120.0f;
    float highCutHz  = 4500.0f;
    float diffusion  = 0.0f;    // 0..1
    float pingPong   = 0.5f;    // 0 = stereo, 1 = full ping-pong
    float duck       = 0.0f;    // 0..1 wet ducking by input
};

class Engine
{
public:
    static constexpr float kMaxDelaySeconds = 5.0f;

    void prepare (double sampleRate)
    {
        fs = (float) sampleRate;
        const int maxSamples = (int) std::ceil (kMaxDelaySeconds * fs) + 64;

        static const float apMs[2][4] = { { 4.13f, 6.71f, 9.37f, 13.91f },
                                          { 4.61f, 7.19f, 10.03f, 14.57f } };
        for (int c = 0; c < 2; ++c)
        {
            auto& ch = chans[c];
            ch.line.prepare (maxSamples);
            for (int k = 0; k < 4; ++k)
                ch.ap[k].prepare ((int) (apMs[c][k] * 0.001f * fs));
            ch.rng.s = c == 0 ? 0x1234567u : 0x89ABCDEu;
            ch.wowPhase = c == 0 ? 0.0f : 0.25f;
            ch.flutPhase = c == 0 ? 0.0f : 0.37f;
            ch.flut2Phase = c == 0 ? 0.11f : 0.63f;
        }
        envAtt = std::exp (-1.0f / (0.005f * fs));
        envRel = std::exp (-1.0f / (0.250f * fs));
        dropCoeff = std::exp (-1.0f / (0.006f * fs));
        sInGain.setTime (0.02f, fs);
        sDrive.setTime (0.02f, fs);
        sFb.setTime (0.03f, fs);
        sBurn.setTime (0.03f, fs);
        sPP.setTime (0.05f, fs);
        sDiff.setTime (0.05f, fs);
        reset();
    }

    void reset()
    {
        for (auto& ch : chans)
        {
            ch.line.clear();
            for (auto& a : ch.ap) a.clear();
            ch.lp1.reset(); ch.lp2.reset(); ch.hp.reset(); ch.drift.reset();
            ch.dropGain = 1.0f; ch.dropTarget = 1.0f; ch.dropLeft = 0;
            ch.driftTarget = 0.0f; ch.driftLeft = 0;
        }
        env = 0.0f;
        primed = false;
    }

    // Call once per block before process().
    void setParams (const Params& p)
    {
        prm = p;
        const bool tape = p.mode == Mode::Tape;
        const float hc = clampf (p.highCutHz, 200.0f, 20000.0f);
        for (auto& ch : chans)
        {
            ch.hp.setCutoff (clampf (p.lowCutHz, 10.0f, 4000.0f), fs);
            ch.lp1.setCutoff (tape ? hc : hc * 0.75f, fs);
            ch.lp2.setCutoff (tape ? hc * 2.0f : hc * 0.8f, fs);
            ch.drift.setCutoff (tape ? 0.6f : 0.3f, fs);
        }
        // Tape: slow, "heavy reel" glide when the time changes (the classic dub pitch dive).
        sDelay.setTime (tape ? 0.35f : 0.15f, fs);

        targetDelay = clampf (p.timeMs, 1.0f, kMaxDelaySeconds * 1000.0f - 20.0f) * 0.001f * fs;
        if (! primed)
        {
            sDelay.snap (targetDelay);
            sInGain.snap (p.inputGain);
            sDrive.snap (p.drive);
            sFb.snap (p.feedback);
            sBurn.snap (p.burn);
            sPP.snap (p.pingPong);
            sDiff.snap (p.diffusion);
            primed = true;
        }
    }

    // Peak "heat" (input level into the preamp, scaled by drive) since last call – for the UI LED.
    float takeHeat() { const float h = heat; heat = 0.0f; return h; }

    void process (float& l, float& r)
    {
        const bool tape = prm.mode == Mode::Tape;
        const float inGain = sInGain.next (prm.inputGain);
        const float drive  = sDrive.next (prm.drive);
        const float fb     = sFb.next (prm.feedback);
        const float burn   = sBurn.next (prm.burn);
        const float pp     = sPP.next (prm.pingPong);
        const float diff   = sDiff.next (prm.diffusion);
        const float dly    = sDelay.next (targetDelay);
        const float dirt   = prm.dirt;

        // ---- ducking envelope (on the raw input) -------------------------------------------
        const float lvl = 0.5f * (std::abs (l) + std::abs (r));
        env = lvl + (lvl > env ? envAtt : envRel) * (env - lvl);
        const float duckGain = 1.0f - prm.duck * clampf (env * 4.0f, 0.0f, 1.0f) * 0.9f;

        // ---- preamp ---------------------------------------------------------------------------
        // k: gain into the clipper (0.4 = very clean ... 25 = ~+28 dB, fully "reingefahren")
        const float k = 0.4f + drive * drive * 24.6f;
        const float makeup = k <= 1.0f ? 1.0f / k : 1.0f / std::sqrt (k);
        float pre[2] = { l * inGain, r * inGain };
        for (int c = 0; c < 2; ++c)
        {
            const float x = pre[c] * k;
            heat = std::max (heat, std::abs (x));
            pre[c] = (tape ? satTape (x, 0.05f + 0.3f * drive) : satBBD (x)) * makeup;
        }

        // ---- ping-pong input routing -------------------------------------------------------------
        const float mid = 0.5f * (pre[0] + pre[1]);
        const float inL = pre[0] + pp * (mid - pre[0]);
        const float inR = pre[1] * (1.0f - pp);

        // ---- read + repro chain ---------------------------------------------------------------
        const float msToS = 0.001f * fs;
        float out[2];
        for (int c = 0; c < 2; ++c)
        {
            auto& ch = chans[c];

            // modulation
            float mod;
            if (tape)
            {
                ch.wowPhase   = wrap (ch.wowPhase   + 0.43f / fs);
                ch.flutPhase  = wrap (ch.flutPhase  + 6.3f  / fs);
                ch.flut2Phase = wrap (ch.flut2Phase + 11.7f / fs);
                const float drift = nextDrift (ch);
                mod = dirt * (2.4f  * std::sin (2.0f * kPi * ch.wowPhase)
                            + 1.6f  * drift
                            + 0.22f * std::sin (2.0f * kPi * ch.flutPhase)
                            + 0.07f * std::sin (2.0f * kPi * ch.flut2Phase)) * msToS;
            }
            else
            {
                ch.wowPhase = wrap (ch.wowPhase + 0.71f / fs);
                const float tri = 4.0f * std::abs (ch.wowPhase - 0.5f) - 1.0f; // BBD-chorus triangle
                const float drift = nextDrift (ch);
                mod = dirt * (1.3f * tri + 0.4f * drift) * msToS;
            }

            const float d = std::max (3.0f, dly + mod + (dirt > 0.0f ? 2.6f * dirt * msToS : 0.0f));
            float y = ch.line.read (d);

            // tape dropouts
            if (tape && dirt > 0.0f)
            {
                if (ch.dropLeft <= 0)
                {
                    ch.dropTarget = 1.0f;
                    if (ch.rng.uni() < dirt * dirt * 1.2f / fs)
                    {
                        ch.dropLeft = (int) ((0.03f + 0.12f * ch.rng.uni()) * fs);
                        ch.dropTarget = 0.25f + 0.5f * ch.rng.uni();
                    }
                }
                else
                    --ch.dropLeft;
                ch.dropGain = ch.dropTarget + dropCoeff * (ch.dropGain - ch.dropTarget);
                y *= ch.dropGain;
            }

            y = ch.hp.hp (y);
            y = ch.lp2.lp (ch.lp1.lp (y));

            if (diff > 0.001f)
            {
                const float g = 0.35f + 0.35f * diff;
                float a = y;
                for (auto& ap : ch.ap) a = ap.process (a, g);
                y += diff * (a - y);
            }

            // Burn: saturation inside the loop. Small-signal gain rises slightly with burn
            // (more sustain = hypnotic), the ceiling drops, so each pass is crushed a bit more.
            const float ceil = 1.4f - 1.1f * burn;            // 1.4 .. 0.3
            const float bias = (tape ? 0.10f : 0.04f) + 0.2f * burn;
            const float g = 1.0f + 0.45f * burn;
            y = ceil * (std::tanh (g * y / ceil + bias) - std::tanh (bias));
            out[c] = y;
        }

        // ---- write with feedback + crossfeed -------------------------------------------------
        // Energy-preserving rotation (a plain crossfade would be singular at 50 % and lose 3 dB per
        // pass on decorrelated L/R). pp = 1 is a full swap; polarity alternates every 2nd bounce.
        const float th = 0.5f * kPi * pp;
        const float cs = std::cos (th), sn = std::sin (th);
        const float fbL = cs * out[0] + sn * out[1];
        const float fbR = cs * out[1] - sn * out[0];
        const float hiss = dirt * (tape ? 0.0004f : 0.0007f);
        chans[0].line.write (inL + fb * fbL + hiss * chans[0].rng.next());
        chans[1].line.write (inR + fb * fbR + hiss * chans[1].rng.next());

        l = out[0] * duckGain;
        r = out[1] * duckGain;
    }

private:
    struct Channel;
    static float wrap (float p) { return p >= 1.0f ? p - 1.0f : p; }

    // Slow random wander in [-1, 1]: new random target every 0.4..1.4 s, smoothed by a one-pole.
    float nextDrift (Channel& ch)
    {
        if (--ch.driftLeft <= 0)
        {
            ch.driftTarget = ch.rng.next();
            ch.driftLeft = (int) ((0.4f + ch.rng.uni()) * fs);
        }
        return ch.drift.lp (ch.driftTarget);
    }

    // Tape preamp / head: asymmetric tanh -> even + odd harmonics, soft knee.
    static float satTape (float x, float bias)
    {
        return std::tanh (x + bias) - std::tanh (bias);
    }

    // BBD input stage: harder, more "op-amp" style knee.
    static float satBBD (float x)
    {
        const float a = std::abs (x);
        const float y = x / std::pow (1.0f + std::pow (a, 3.0f), 1.0f / 3.0f);
        return y + 0.03f * y * y; // a touch of asymmetry
    }

    struct Channel
    {
        DelayLine line;
        OnePole hp, lp1, lp2, drift;
        Allpass ap[4];
        Rng rng;
        float wowPhase = 0, flutPhase = 0, flut2Phase = 0;
        float dropGain = 1, dropTarget = 1;
        int dropLeft = 0;
        float driftTarget = 0;
        int driftLeft = 0;
    };

    float fs = 96000.0f;
    Params prm;
    Channel chans[2];
    Smoother sInGain, sDrive, sFb, sBurn, sPP, sDiff, sDelay;
    float targetDelay = 0.0f;
    float env = 0.0f, envAtt = 0.0f, envRel = 0.0f;
    float heat = 0.0f;
    float dropCoeff = 0.0f;
    bool primed = false;
};

} // namespace dirtecho
