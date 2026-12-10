# Dirt Echo

Ein Tape-/BBD-Delay, das dafür gebaut ist, **reingefahren** zu werden. Die Idee kommt aus
dem Dub-Techno-Workflow: ein sauberes Delay als Return-Kanal, daneben eines, das man mit
Input-Gain in die Sättigung schiebt und dessen Echos bei jedem Durchlauf dreckiger werden.

![Dirt Echo](docs/screenshot.png)

Formate: **VST3** (macOS / Windows / Linux), **AU** (macOS) und eine **Standalone**-App.
Läuft in Ableton Live, Bitwig, Reaper, Logic (AU) und so weiter.

## Signalfluss

```
In ─► INPUT ─► DRIVE (Preamp-Sättigung) ─► Delay-Band ─► Wiedergabekopf ─► DUCK ─► MIX ─► OUTPUT
                                             ▲              │
                                             │   LOW CUT · HIGH CUT · DIFFUSION · BURN
                                             └── FEEDBACK ◄─┘   (pro Durchlauf, wie bei Roar)
```

Alles im Wet-Pfad läuft mit 2-fachem Oversampling, damit die Sättigung nicht aliast.

## Regler

| Sektion | Regler | Was er macht |
|---|---|---|
| INPUT | **Input** (−24 … +24 dB) | Pegel in den Preamp. Das ist der „Reinfahren“-Regler. Die **HEAT**-LED zeigt an, wie hart der Preamp getrieben wird (grün → orange → rot). |
| | **Drive** (0 … 100 %) | Verstärkung im Preamp, bis etwa +28 dB in den Clipper, mit automatischer Pegelkorrektur. Bei 0 % praktisch clean. |
| | **Mode** | **Tape**: asymmetrische, weiche Sättigung (gerade und ungerade Obertöne), zwei sanfte Höhenpole, Wow, Flutter, Drift und Dropouts. **BBD**: Eimerketten-Charakter mit härterem Knie, dunkler und steiler gefiltert, Chorus-artige Dreiecksmodulation, keine Dropouts. |
| TIME | **Time** (1 … 2000 ms) | Freie Zeit. Bei Änderungen gleitet die Tonhöhe wie bei einem echten Bandgerät (Tape träger, BBD schneller). Das ist der klassische Dub-Pitch-Dive. |
| | **Sync + Teiler** | Tempo-Sync zum Host: 1/32 bis 1/1, inklusive triolischer (T) und punktierter (D) Werte. Rechts daneben steht die tatsächlich genutzte Zeit in ms. |
| | **Ping-Pong** | 0 % = Stereo (L und R getrennt), 100 % = volles Ping-Pong. Die Werte dazwischen drehen die Echos energieerhaltend durchs Stereobild. |
| LOOP | **Feedback** (0 … 110 %) | Über 100 % (der Bogen wird rot) schaukelt sich das Delay auf und oszilliert („Spin Out“). Das bleibt hörbar, wird aber nie unendlich laut, weil Burn die Rückkopplung begrenzt. |
| | **Burn** | Sättigung in der Feedback-Schleife. Jede Wiederholung wird erneut angezerrt: die Grenze sinkt, die Asymmetrie steigt, und die Echos werden leicht verdichtet. Das ist die Roar-Feedback-Idee direkt im Delay. |
| | **Diffusion** | Vier Allpässe in der Schleife verschmieren die Echos bis hin zu Ambient-Flächen. Gut für Dub-Chords. |
| TONE | **Low Cut / High Cut** | Filter im Wiedergabekopf, wirken auf jeden Durchlauf. Die Echos werden also mit der Zeit immer dünner und dunkler. |
| | **Dirt** | Wow, Flutter, langsame Drift, Banddropouts (nur Tape) und leises Rauschen, das sich im Feedback mit aufsammelt. |
| OUTPUT | **Duck** | Senkt das Wet-Signal, solange Input anliegt. So bleibt der Mix sauber und die Echos blühen in den Pausen auf. |
| | **Mix** | Dry/Wet mit Equal-Power-Kurve. Für Return-Kanäle **100 %** einstellen. |
| | **Output** | Ausgangspegel. |

Doppelklick auf einen Regler setzt ihn auf den Standardwert zurück.

## Presets

Die Presets sind im Plugin als Programme hinterlegt (Preset-Menü oben rechts oder im Host):

- **Clean Dub**: das saubere Dub-Echo, 1/8 punktiert.
- **Hot Tape (reinfahren)**: +9 dB Input, 70 % Drive, Burn und Dirt.
- **Hypnotic BBD**: dunkles Eimerketten-Delay mit 1/8 und viel Ping-Pong.
- **Burning Loop**: 88 % Feedback und 85 % Burn; jede Runde wird dreckiger.
- **Dub Chord Wash**: 1/4 punktiert, Diffusion 70 %, Ducking.
- **Return Send (100% wet)**: als Return-Kanal neben deinem sauberen Delay.
- **Spin Out (>100%)**: 105 % Feedback, schaukelt sich kontrolliert auf.
- **Dark Modular BBD**: stark gefahrenes BBD, 1.8 kHz High Cut.

## Setup in Ableton Live

1. Return **A**: dein sauberes Delay (z. B. EchoBoy) für klassische Dub-Echos.
2. Return **B**: **Dirt Echo** mit dem Preset *Return Send (100% wet)*. Mit **Input** reinfahren, bis die HEAT-LED orange oder rot wird, und dann **Burn** nach Geschmack.
3. Für extra Dreck kannst du Dirt Echo hinter EchoBoy auf denselben Return legen, oder Roar dahinter.
4. Den Send live automatisieren. Feedback kurz über 100 % drehen und wieder zurück ergibt den Dub-Spin-Out.

## Fertige Builds herunterladen

Bei jedem Push baut GitHub Actions das Plugin für macOS (Universal: Apple Silicon und Intel),
Windows und Linux: **Actions → „Build Dirt Echo plugin“ → letzter Lauf → Artifacts**
(`DirtEcho-macOS`, `DirtEcho-Windows`, `DirtEcho-Linux`).

**Installieren:**

- **macOS**: ZIP entpacken und **`Dirt Echo Installer.pkg`** öffnen. Falls macOS ihn blockiert:
  *Systemeinstellungen → Datenschutz & Sicherheit → „Dennoch öffnen“* und den Installer
  erneut starten. Er installiert VST3 und AU nach `/Library/Audio/Plug-Ins/`.
  Wichtig: Kopiere die Bundles **nicht** von Hand aus dem Artifact-ZIP, denn GitHub entfernt
  darin die Ausführungsrechte, und Ableton ignoriert das Plugin dann.
- **Windows**: `Dirt Echo.vst3` nach `C:\Program Files\Common Files\VST3\` kopieren.
- **Linux**: `Dirt Echo.vst3` nach `~/.vst3/` kopieren.

Danach in Ableton unter *Einstellungen → Plug-Ins* neu scannen (VST3 und auf dem Mac AU
müssen aktiviert sein).

## Selbst bauen

Voraussetzungen: CMake ≥ 3.22 und ein C++17-Compiler (Xcode, Visual Studio 2022 oder
GCC/Clang). JUCE wird automatisch heruntergeladen.

```bash
cd plugins/DirtEcho
cmake -B build -DCMAKE_BUILD_TYPE=Release          # macOS universal: -DCMAKE_OSX_ARCHITECTURES="arm64;x86_64"
cmake --build build --config Release
ctest --test-dir build -C Release                  # DSP-Tests
```

Die fertigen Plugins liegen danach unter `build/DirtEcho_artefacts/Release/`.

## Code

- `Source/DirtEchoDSP.h`: der komplette DSP-Kern, ohne JUCE-Abhängigkeit
- `Source/PluginProcessor.*`: Parameter, Tempo-Sync, Oversampling, Presets, State
- `Source/PluginEditor.*`: Oberfläche
- `Tests/DspTest.cpp`: Tests für Echo-Timing, Stabilität im Worst Case (110 % Feedback und
  alles auf Anschlag), Ausklingen, kontrollierte Selbstoszillation und Obertöne durch Drive
