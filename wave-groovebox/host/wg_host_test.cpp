/*
 * PC-Test der Engine: Selbsttests + Render in 24-Bit- und 16-Bit-WAV.
 *   ./wg_host_test [ausgabe-verzeichnis]
 */
#include "../engine/wg_engine.h"
#include <cstdio>
#include <cstdlib>
#include <cmath>
#include <ctime>
#include <string>
#include <vector>

static int g_fail = 0;
#define CHECK(c, msg) do { if (c) std::printf("  ok    %s\n", msg); \
    else { std::printf("  FEHLER %s\n", msg); ++g_fail; } } while (0)

static void put32(FILE* f, unsigned v) { for (int i = 0; i < 4; ++i) fputc((v >> (8 * i)) & 0xFF, f); }
static void put16(FILE* f, unsigned v) { fputc(v & 0xFF, f); fputc((v >> 8) & 0xFF, f); }

static bool writeWav(const std::string& path, const void* data, unsigned bytes, int sr, int bits) {
    FILE* f = std::fopen(path.c_str(), "wb");
    if (!f) return false;
    unsigned blockAlign = 2 * bits / 8;
    std::fwrite("RIFF", 1, 4, f); put32(f, 36 + bytes);
    std::fwrite("WAVEfmt ", 1, 8, f); put32(f, 16); put16(f, 1); put16(f, 2);
    put32(f, sr); put32(f, sr * blockAlign); put16(f, blockAlign); put16(f, bits);
    std::fwrite("data", 1, 4, f); put32(f, bytes);
    std::fwrite(data, 1, bytes, f);
    std::fclose(f);
    return true;
}

static void midi(wg::Engine& e, int src, const unsigned char* b, int n) {
    e.midiPushBytes(src, b, n);
}

int main(int argc, char** argv) {
    std::string outDir = argc > 1 ? argv[1] : ".";
    const int sr = 44100;
    wg::Engine* e = new wg::Engine();   /* ~0,55 MB, nicht auf den Stack */
    std::vector<float> buf(512 * 2);

    std::printf("Engine-Grösse: %u Bytes\n", (unsigned)sizeof(wg::Engine));

    /* 1) Timing: Step-Längen bei 120 BPM und 54 % Swing */
    std::printf("[Timing]\n");
    e->init((float)sr);
    e->loadDemoPattern();
    e->setPlaying(1);
    e->render(&buf[0], 1);                                  /* Step 0 bei Sample 0 */
    CHECK(e->currentStep() == 0 && e->lastStepTime() == 0, "Step 0 startet sofort");
    double base = sr * 60.0 / (120.0 * 4.0), s = 2.0 * 54 / 100.0 - 1.0;
    int expected1 = (int)std::ceil(base * (1.0 + s));
    for (int i = 0; i < expected1 + 10; ++i) e->render(&buf[0], 1);
    char msg[160];
    std::snprintf(msg, sizeof msg, "Step 1 bei Sample %u (erwartet ~%d, Swing 54%%)",
                  e->lastStepTime(), expected1);
    CHECK(std::abs((int)e->lastStepTime() - expected1) <= 1, msg);

    /* 2) MIDI-Parser */
    std::printf("[MIDI]\n");
    e->init((float)sr);
    { unsigned char m[] = { 0x90, 60, 100, 64, 100, 67, 100 };   /* Running Status */
      midi(*e, wg::MIDI_EXTERNAL, m, sizeof m); }
    e->render(&buf[0], 64);
    CHECK(e->activeSynthVoices() == 3, "Running Status: 3 Noten aktiv");
    { unsigned char m[] = { 0x90, 60, 0, 64, 0, 0x80, 67, 0 };   /* Vel 0 = Note Off */
      midi(*e, wg::MIDI_EXTERNAL, m, sizeof m); }
    for (int i = 0; i < 60; ++i) e->render(&buf[0], 512);   /* ~0,7 s Release */
    CHECK(e->activeSynthVoices() == 0, "Note Off / Velocity 0 beendet Noten");
    { unsigned char m[] = { 0xF0, 0x7E, 0x10, 0x20, 0xF7, 0x45, 0x64 };  /* SysEx, dann loses Datenbyte */
      midi(*e, wg::MIDI_EXTERNAL, m, sizeof m); }
    e->render(&buf[0], 64);
    CHECK(e->activeSynthVoices() == 0, "SysEx und Datenbytes ohne Status werden ignoriert");
    { unsigned char a[] = { 0x90, 70 };                      /* Quelle 0 halb fertig ... */
      unsigned char b[] = { 0x91, 72, 90 };                  /* ... Quelle 1 komplett    */
      unsigned char c[] = { 100 };
      midi(*e, wg::MIDI_LOCAL, a, 2); midi(*e, wg::MIDI_EXTERNAL, b, 3); midi(*e, wg::MIDI_LOCAL, c, 1); }
    e->render(&buf[0], 64);
    CHECK(e->activeSynthVoices() == 2, "Zwei Quellen werden getrennt geparst");
    { unsigned char m[] = { 0xB0, 74, 0 };
      midi(*e, wg::MIDI_EXTERNAL, m, sizeof m); }
    e->render(&buf[0], 64);
    CHECK(std::fabs(e->param(wg::P_CUTOFF) - 30.f) < 0.5f, "CC74 steuert Cutoff");

    /* 3) Externe MIDI-Clock */
    std::printf("[MIDI-Clock]\n");
    e->init((float)sr);
    e->loadDemoPattern();
    e->setParam(wg::P_EXT_CLOCK, 1);
    { unsigned char m[] = { 0xFA }; midi(*e, wg::MIDI_EXTERNAL, m, 1); }
    int tickSamples = (int)(sr * 60.0 / (100.0 * 24.0));    /* 100 BPM */
    for (int t = 0; t < 24 * 4; ++t) {
        unsigned char m[] = { 0xF8 };
        midi(*e, wg::MIDI_EXTERNAL, m, 1);
        for (int k = 0; k < tickSamples; ++k) e->render(&buf[0], 1);
    }
    CHECK(e->currentStep() == 15, "4 Beats Clock = 16 Steps");
    std::snprintf(msg, sizeof msg, "Tempo-Erkennung: %.2f BPM (erwartet 100)", e->estimatedBpm());
    CHECK(std::fabs(e->estimatedBpm() - 100.f) < 0.5f, msg);
    { unsigned char m[] = { 0xFC }; midi(*e, wg::MIDI_EXTERNAL, m, 1); }
    e->render(&buf[0], 1);
    CHECK(!e->playing(), "MIDI Stop hält an");

    /* 4) Render + Pegel + Benchmark */
    std::printf("[Render]\n");
    e->init((float)sr);
    e->loadDemoPattern();
    e->setPlaying(1);
    const int seconds = 16;
    const int frames = sr * seconds;
    std::vector<float> all(frames * 2);
    std::clock_t c0 = std::clock();
    for (int pos = 0; pos < frames; pos += 512) {
        int n = frames - pos < 512 ? frames - pos : 512;
        e->render(&all[pos * 2], n);
    }
    double cpu = double(std::clock() - c0) / CLOCKS_PER_SEC;
    float peak = 0.f; double rms = 0.0; bool finite = true;
    for (size_t i = 0; i < all.size(); ++i) {
        if (!std::isfinite(all[i])) finite = false;
        float a = std::fabs(all[i]); if (a > peak) peak = a;
        rms += all[i] * all[i];
    }
    rms = std::sqrt(rms / all.size());
    CHECK(finite, "keine NaN/Inf");
    std::snprintf(msg, sizeof msg, "Pegel: Peak %.2f dBFS, RMS %.1f dBFS",
                  20 * std::log10(peak), 20 * std::log10(rms));
    CHECK(peak > 0.1f && peak <= 1.0f, msg);
    std::printf("  info  %d s Audio in %.3f s CPU (%.0fx Echtzeit auf diesem PC)\n",
                seconds, cpu, seconds / (cpu > 0 ? cpu : 1e-9));

    std::vector<unsigned char> s24(all.size() * 3);
    wg::convertToS24(&all[0], &s24[0], (int)all.size());
    std::vector<short> s16(all.size());
    wg::u32 rng = 1;
    wg::convertToS16(&all[0], &s16[0], (int)all.size(), rng);
    bool w1 = writeWav(outDir + "/wave_groovebox_demo_24bit.wav", &s24[0], (unsigned)s24.size(), sr, 24);
    bool w2 = writeWav(outDir + "/wave_groovebox_demo_16bit.wav", &s16[0], (unsigned)(s16.size() * 2), sr, 16);
    CHECK(w1 && w2, "WAV-Dateien geschrieben (24 Bit und 16 Bit, 44,1 kHz)");

    delete e;
    std::printf(g_fail ? "\n%d Test(s) fehlgeschlagen\n" : "\nAlle Tests bestanden\n", g_fail);
    return g_fail ? 1 : 0;
}
