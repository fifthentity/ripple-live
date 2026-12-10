# Wave Groovebox

Groovebox und Synthesizer für das **Samsung Wave S8500 (bada 1.2)**, mit eigenem
Browser-Emulator im 480×800-Format.

```
engine/      Audio-Engine, portables C++98, ohne libc/libm/STL/Heap   (getestet)
host/        PC-Selbsttests, rendert Demo als 24-Bit- und 16-Bit-WAV  (getestet)
emulator/    Browser-Emulator, dieselbe Engine als WebAssembly        (getestet)
platform/    bada-Backends: AudioOut-Thread, Bluetooth-SPP-MIDI       (UNGETESTET)
tools/       PC-Bridge: MIDI-Gerät/DAW -> Bluetooth-SPP -> Wave
build.sh     baut und testet alles (clang mit wasm32, g++, python3)
```

## Funktionen

- **Sequencer:** 16 Steps, 5 Spuren (Kick, Snare, Hat, Clap, Synth), Swing 50–75 %, Akzente
  (langer Druck auf ein Pad), Mute (langer Druck auf eine Spur)
- **Synth:** 4 Stimmen, 2 Oszillatoren (Sägezahn/Rechteck, PolyBLEP gegen Aliasing, Detune),
  resonantes 12-dB-Tiefpassfilter mit Hüllkurve, ADSR-artige Amp-Hüllkurve
- **Drums:** vollständig synthetisch, ohne Samples und damit ohne RAM-Bedarf
- **Effekt:** tempo-synchrones Ping-Pong-Delay (3/16)
- **MIDI:** vollständiger Byte-Parser (Running Status, SysEx wird übersprungen, Realtime-Bytes
  mitten in Nachrichten), 2 getrennte Eingänge (Touch und extern), Noten, CCs, Pitchbend,
  **MIDI-Clock-Sync** mit Tempo-Erkennung, Start/Stop/Continue
- **Audio:** 44,1 kHz, intern 32-Bit-Float; Ausgabe als 16 Bit mit TPDF-Dither, 24 Bit gepackt
  oder 24-in-32

## Emulator

`emulator/dist/index.html` ist eine einzelne, eigenständige Datei.

- Am besten über einen lokalen Webserver öffnen, dann läuft das Audio im **AudioWorklet**:
  `cd emulator/dist && python3 -m http.server`, danach http://localhost:8000
- Per Doppelklick (`file://`) funktioniert es auch, dann aber mit ScriptProcessor-Fallback.
- **Web MIDI** (Chrome/Edge) ersetzt im Emulator die Bluetooth-Verbindung, z.B. für ein
  USB-Keyboard am PC.
- **Gerätemodus** (MIDI-Seite): quantisiert auf 16 Bit und verzögert Live-Eingaben um 100 ms.
  So klingt und fühlt es sich ungefähr an wie auf dem echten Wave.

## Was auf dem echten Wave geht und was nicht

| Wunsch | Status | Grund |
|---|---|---|
| 44,1 kHz | ✅ | `AudioOut::Prepare(..., 44100)` |
| 24 Bit | ⚠️ nur intern | bada 1.2 `AudioOut` kennt nur 8/16 Bit. Die Engine rechnet in 32-Bit-Float und dithert auf 16 Bit. Echte 24 Bit am Ausgang gehen nur mit eigenem Treiberzugriff. |
| Kopfhörerausgang | ✅ | Standard-Ausgabe von `AudioOut`, die 3,5-mm-Buchse wird automatisch benutzt |
| Bluetooth-Audio (A2DP) | ⚠️ | Routet das System selbst, aber mit ca. 150–250 ms Latenz. Zum Live-Spielen ungeeignet. |
| MIDI über Bluetooth | ⚠️ über SPP | BLE-MIDI braucht Bluetooth 4.0 LE, das Wave hat BT 3.0. Stattdessen rohe MIDI-Bytes über SPP; Gegenstelle ist `tools/spp_midi_bridge.py` oder ein ESP32 mit DIN-MIDI. |
| USB-MIDI | ❌ | Kein USB-Host am Wave, und bada bietet keine USB-API für Apps |
| Eigene Firmware | ❌ | bada ist Closed Source, es gibt weder Treiber-Quellen noch einen Hardware-Emulator, und Fehler beim Flashen können das Gerät dauerhaft unbrauchbar machen. Die realistische Alternative ist der Community-Port *Badadroid* (Android) mit Linux-Kernel. Dort wären USB-Gadget-MIDI und ALSA mit 24 Bit denkbar, sein Zustand ist aber unvollständig. |

## Auf das Gerät bringen (offene Punkte)

1. **bada SDK 1.2** besorgen (Windows, Eclipse-basiert; offiziell nicht mehr erhältlich, nur aus Archiven).
2. Neues bada-Formularprojekt anlegen und `engine/wg_engine.*` sowie `platform/bada/*` hinzufügen.
3. In der App: `wg::Engine` mit `new` anlegen (ca. 0,5 MB), `init(44100)`, dann
   `WgAudioThread::Construct(engine)` und `Start()` sowie `WgBluetoothMidi::Construct/Start`.
4. Die Oberfläche (4×4-Raster, Tastatur) mit bada-UI-Controls nach dem Vorbild des Emulators nachbauen.
   Touch-Eingaben gehen als MIDI-Bytes an Quelle 0, genau wie im Emulator.
5. **Größte Hürde:** Zum Installieren auf dem Gerät brauchte man ein Zertifikat vom inzwischen
   abgeschalteten Samsung-Entwicklerportal. Der Simulator im SDK läuft ohne.

Der bada-Code in `platform/bada` ist **nicht kompiliert und nicht getestet**. Er folgt der
bada-1.x-API (`Osp::Media::AudioOut`, `Osp::Net::Bluetooth::BluetoothSppAcceptor`). Einzelne
Namen, z.B. die SPP-UUID-Konstante, müssen beim ersten Kompilieren gegen die SDK-Header geprüft werden.

### Compiler-Hinweise für bada (GCC 4.4, Cortex-A8)

`-O2 -mcpu=cortex-a8 -mfpu=neon -mfloat-abi=softfp -ffast-math`. Der VFP-Teil des A8 ist langsam;
mit `-ffast-math` darf GCC Float-Operationen auf NEON legen. Die Engine vermeidet Divisionen pro
Sample, weil der A8 keinen Hardware-Divider hat.
