# Audio Visualizer für Nintendo DS / DS Lite

Echtzeit-Audio-Visualizer als Homebrew-App (`.nds`) für den Nintendo DS (Lite) mit Flashkarte (z. B. R4).
Das Audiosignal kommt vom **eingebauten Mikrofon** oder über den **Mikrofonanschluss** des DS Lite.

![Vorschau](preview.png)

## Installation

1. `audio-visualizer.nds` auf die microSD-Karte der R4 kopieren (beliebiger Ordner).
2. microSD in die R4, R4 in den DS Lite, im R4-Menü **Audio Visualizer** starten.

Ein DLDI-Patch ist nicht nötig, weil die App nicht auf die SD-Karte zugreift.
Falls die App nicht startet, hilft meist ein aktueller R4-Kernel (z. B. Wood R4) oder der Start über TWiLight Menu++.

## Visualisierungen (oberer Bildschirm)

| Modus | Beschreibung |
|---|---|
| **Balken** | 32 Frequenzbänder (45 Hz bis 8 kHz, logarithmisch) mit Peak-Anzeige und Spiegelung |
| **Spektrogramm** | Wasserfall-Ansicht: Frequenzen über die Zeit (Bass unten) |
| **Oszilloskop** | Wellenform mit Trigger und Nachleuchten |
| **Radial** | Kreisförmiges Spektrum, pulsiert mit dem Bass und rotiert mit der Energie |
| **Retro 80** | Synthwave-Szene: Sonne, Berge aus dem Spektrum, Neon-Gitter mit Beat-Blitzen, CRT-Scanlines |
| **Wellen** | Wassersimulation: Töne und Beats lassen Tropfen fallen (passend zu Ripple Live) |

Farbschemata: Neon, Feuer, Ozean, Synthwave, Matrix, Regenbogen.

## Bedienung

**Touchscreen (unterer Bildschirm):** Modus, Mikrofon-Verstärkung (20/40/80/160), Pegel (manuell oder AUTO),
Farbe, Beat-Empfindlichkeit, Demo, Pause, Bildschirme tauschen.
Oben auf dem Touchscreen siehst du die **Eingangspegel-Anzeige** mit **CLIP-Warnung** und eine **Beat-Lampe**.

| Taste | Funktion |
|---|---|
| L / R oder ◀ / ▶ | Modus wechseln |
| ▲ / ▼ | Pegel (Software-Verstärkung) ändern |
| A | Farbschema wechseln |
| B | Pause / Weiter |
| X | Bildschirme tauschen |
| Y | Demo-Signal an/aus (eingebaute Testmusik, ganz ohne Mikrofon) |
| SELECT | Mikrofon-Verstärkung durchschalten |
| START | AUTO-Pegel an/aus |

## Audio-Eingang (DS Lite)

Das Signal wird mit ca. **16 kHz** in **mono** abgetastet. Das Spektrum reicht damit bis ca. 8 kHz.
Ob das Signal vom eingebauten Mikrofon oder vom Mikrofonanschluss kommt, entscheidet der DS selbst:
Steckt etwas im Mikrofonanschluss, wird dieser verwendet.

1. **Eingebautes Mikrofon:** DS neben den Lautsprecher stellen. Funktioniert sofort.
2. **DS-Headset** (DS/DS-Lite-Version, nicht DSi): Mikrofon an die Musikquelle halten.
3. **Line-Signal per Kabel** (Bastelprojekt): Mikrofonstecker eines DS-Lite-Headsets verwenden, links und rechts
   über je 10 kΩ zusammenführen, mit ca. 100 Ω gegen Masse abschwächen (ca. −40 dB) und über einen
   Koppelkondensator (1–10 µF) an den Mikrofon-Signalkontakt anschließen. Die Pinbelegung vorher mit dem Multimeter prüfen!

Einstell-Tipps:
- Die **CLIP**-Lampe leuchtet, wenn das Eingangssignal übersteuert. Dann die Mikrofon-Verstärkung (20/40/80/160)
  oder die Lautstärke der Quelle verringern.
- Bei **AUTO** passt die App die Darstellung automatisch an die Lautstärke an.
- „KEIN SIGNAL VOM MIKROFON!“ bedeutet, dass der Audiotreiber keine Daten liefert.

## Selbst bauen

Benötigt devkitPro (devkitARM + libnds), z. B. per Docker:

```bash
docker run --rm -v "$PWD":/src -w /src devkitpro/devkitarm make
```

- `source/main.c`: App (Mikrofon, FFT, Beat-Erkennung, Darstellung, Touch-UI)
- `source/font.h`: 5×7-Pixelfont, erzeugt mit `python3 tools/mkfont.py source/font.h`
- `icon.bmp`: Menü-Icon, erzeugt mit `python3 tools/mkicon.py icon.bmp`
