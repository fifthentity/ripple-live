// Standalone sanity tests for the Dirt Echo DSP core. Build: see CMakeLists (DIRTECHO_BUILD_TESTS).
#include "../Source/DirtEchoDSP.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>

using namespace dirtecho;

static int failures = 0;
#define CHECK(cond, ...)                                  \
    do {                                                  \
        if (! (cond)) { std::printf ("FAIL: " __VA_ARGS__); std::printf ("\n"); ++failures; } \
        else          { std::printf ("ok:   " __VA_ARGS__); std::printf ("\n"); }             \
    } while (0)

static const double fs = 96000.0; // 48 kHz host × 2 oversampling

// 1) Clean settings: an impulse must come back once per delay time, decaying with feedback.
static void testImpulseTiming()
{
    Engine e; e.prepare (fs);
    Params p; p.dirt = 0; p.drive = 0; p.burn = 0; p.feedback = 0.5f; p.pingPong = 0;
    p.lowCutHz = 20; p.highCutHz = 18000; p.timeMs = 100; p.inputGain = 0.25f;
    e.setParams (p);

    const int n = (int) (fs * 0.35);
    int firstPeak = -1, secondPeak = -1;
    float firstVal = 0, secondVal = 0;
    for (int i = 0; i < n; ++i)
    {
        float l = i == 0 ? 1.0f : 0.0f, r = l;
        e.process (l, r);
        const float a = std::abs (l);
        if (i < (int) (fs * 0.15)) { if (a > firstVal)  { firstVal = a;  firstPeak = i; } }
        else                       { if (a > secondVal) { secondVal = a; secondPeak = i; } }
    }
    const int expect = (int) (fs * 0.1);
    CHECK (std::abs (firstPeak - expect) < 8, "first echo at %d samples (expected ~%d)", firstPeak, expect);
    CHECK (std::abs (secondPeak - 2 * expect) < 16, "second echo at %d samples (expected ~%d)", secondPeak, 2 * expect);
    CHECK (secondVal < firstVal && secondVal > 0.2f * firstVal, "second echo decays (%.3f -> %.3f)", firstVal, secondVal);
}

// 2) Worst case: max drive, max burn, 110 % feedback, max dirt, loud noise. Must stay finite and bounded.
static void testStabilityWorstCase (Mode mode)
{
    Engine e; e.prepare (fs);
    Params p; p.mode = mode; p.inputGain = 15.8f; p.drive = 1; p.burn = 1; p.feedback = 1.1f;
    p.dirt = 1; p.diffusion = 1; p.pingPong = 1; p.timeMs = 50; p.lowCutHz = 20; p.highCutHz = 18000;
    e.setParams (p);

    Rng rng;
    float peak = 0; bool finite = true;
    for (int i = 0; i < (int) (fs * 20); ++i)
    {
        float l = i < fs * 2 ? rng.next() : 0.0f, r = l;
        // sweep delay time like a dub engineer twisting the knob
        if (i % 4800 == 0) { p.timeMs = 20.0f + 600.0f * (0.5f + 0.5f * std::sin (i * 1e-5f)); e.setParams (p); }
        e.process (l, r);
        if (! std::isfinite (l) || ! std::isfinite (r)) { finite = false; break; }
        peak = std::max (peak, std::max (std::abs (l), std::abs (r)));
    }
    CHECK (finite, "%s worst case stays finite", mode == Mode::Tape ? "Tape" : "BBD");
    CHECK (peak < 4.0f, "%s worst case bounded (peak %.2f)", mode == Mode::Tape ? "Tape" : "BBD", peak);
}

// 3) Feedback < 100 %: the tail must actually die out.
static void testDecay()
{
    Engine e; e.prepare (fs);
    Params p; p.feedback = 0.8f; p.burn = 0.5f; p.dirt = 0.5f; p.timeMs = 120; p.drive = 0.6f;
    e.setParams (p);
    Rng rng;
    float tail = 0;
    for (int i = 0; i < (int) (fs * 30); ++i)
    {
        float l = i < fs * 0.5 ? 0.5f * rng.next() : 0.0f, r = l;
        e.process (l, r);
        if (i > fs * 28) tail = std::max (tail, std::abs (l));
    }
    CHECK (tail < 0.005f, "tail dies out with 80 %% feedback (residual %.5f, incl. hiss)", tail);
}

// 4) Feedback > 100 %: self-oscillation sustains (the dub "spin out").
static void testRunaway()
{
    Engine e; e.prepare (fs);
    Params p; p.feedback = 1.1f; p.burn = 0.3f; p.dirt = 0.2f; p.timeMs = 250;
    e.setParams (p);
    Rng rng;
    float late = 0;
    for (int i = 0; i < (int) (fs * 15); ++i)
    {
        float l = i < fs * 0.3 ? 0.5f * rng.next() : 0.0f, r = l;
        e.process (l, r);
        if (i > fs * 13) late = std::max (late, std::abs (l));
    }
    CHECK (late > 0.05f && late < 2.0f, "110 %% feedback sustains, bounded (late peak %.3f)", late);
}

// 5) More drive = more harmonics: feed a sine, measure deviation from scaled sine.
static void testDriveAddsHarmonics()
{
    auto thdProxy = [] (float drive)
    {
        Engine e; e.prepare (fs);
        Params p; p.drive = drive; p.feedback = 0; p.burn = 0; p.dirt = 0; p.timeMs = 10;
        p.lowCutHz = 10; p.highCutHz = 20000; p.inputGain = 1.0f;
        e.setParams (p);
        // Goertzel at f0 and 3*f0
        const float f0 = 200.0f;
        double s1[2] = {0, 0}, s3[2] = {0, 0};
        const double c1 = 2 * std::cos (2 * 3.141592653589793 * f0 / fs), c3 = 2 * std::cos (2 * 3.141592653589793 * 3 * f0 / fs);
        for (int i = 0; i < (int) fs; ++i)
        {
            float l = 0.5f * std::sin (2 * kPi * f0 * i / (float) fs), r = l;
            e.process (l, r);
            if (i < fs / 2) continue;
            double t = l + c1 * s1[0] - s1[1]; s1[1] = s1[0]; s1[0] = t;
            t = l + c3 * s3[0] - s3[1]; s3[1] = s3[0]; s3[0] = t;
        }
        auto mag = [] (double* s, double c) { return std::sqrt (s[0] * s[0] + s[1] * s[1] - c * s[0] * s[1]); };
        return mag (s3, c3) / mag (s1, c1);
    };
    const double clean = thdProxy (0.0f), hot = thdProxy (1.0f);
    CHECK (hot > 5 * clean && hot > 0.05, "drive adds harmonics (H3/H1 %.4f -> %.4f)", clean, hot);
}

int main()
{
    testImpulseTiming();
    testStabilityWorstCase (Mode::Tape);
    testStabilityWorstCase (Mode::BBD);
    testDecay();
    testRunaway();
    testDriveAddsHarmonics();
    std::printf (failures ? "\n%d FAILURE(S)\n" : "\nall tests passed\n", failures);
    return failures ? EXIT_FAILURE : EXIT_SUCCESS;
}
