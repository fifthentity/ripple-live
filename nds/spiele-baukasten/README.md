# Spiele-Baukasten für Nintendo DS / DS Lite

Level-Editor mit eingebautem Jump 'n' Run als Homebrew-App (`.nds`) für den Nintendo DS (Lite) mit Flashkarte (z. B. R4).
Auf dem Touchscreen baust du Level, mit START spielst du sie sofort. Levels werden auf der SD-Karte gespeichert und lassen sich als Datei weitergeben.

![Vorschau](preview.png)

## Installation

1. `spiele-baukasten.nds` auf die microSD-Karte der R4 kopieren.
2. Im R4-Menü **Spiele-Baukasten** starten.

Zum Speichern braucht die App einen DLDI-Patch für die R4. Den spielen die meisten R4-Menüs automatisch ein.
Ohne SD-Zugriff funktioniert alles außer Speichern und Laden. Die App zeigt dann „KEINE SD-KARTE GEFUNDEN“ an.

Beim Start ist ein **Beispiel-Level** geladen: einfach START drücken und losspielen.

## Bausteine

| Block | Wirkung |
|---|---|
| Erde | Boden; bekommt automatisch Gras, wenn nichts darüber liegt |
| Stein | fester Block |
| Plattform | von unten durchspringbar, oben begehbar |
| Stacheln | Berührung kostet einen Versuch |
| Münze | einsammeln |
| Feder | katapultiert hoch nach oben |
| Gegner | „Blubb“ läuft hin und her; von oben draufspringen besiegt ihn |
| Start | hier startet die Spielfigur „Bit“ (nur einmal pro Level) |
| Ziel | Fahne berühren und das Level ist geschafft |

Ein Level ist 128 Blöcke breit (etwa 8 Bildschirme) und 12 Blöcke hoch.

## Bedienung

**Editor** (unten bauen, oben Übersicht mit Mini-Karte):

| Taste | Funktion |
|---|---|
| Stylus | Blöcke malen |
| ◀ / ▶ | Ansicht scrollen |
| L / R (oder ▲ / ▼) | Block wechseln |
| A | Block-Auswahl auf dem Touchscreen |
| B | Rückgängig (bis zu 24 Schritte) |
| Y | Radierer an/aus |
| START | Level testen |
| SELECT | Speichern / Laden (6 Speicherplätze, Neu, Beispiel-Level) |

**Spielen** (oben Spiel, unten Münzen, Zeit, Versuche):

| Taste | Funktion |
|---|---|
| ◀ / ▶ | laufen |
| Y halten | rennen |
| A / B (oder ▲) | springen; länger drücken springt höher |
| SELECT | Neustart |
| START | zurück zum Editor |

## Levels teilen

Gespeicherte Levels liegen auf der SD-Karte unter `/baukasten/level1.lvl` bis `level6.lvl`.
Diese Dateien kannst du kopieren, tauschen und auf einer anderen R4 in denselben Ordner legen.

Dateiformat (1544 Byte): `DSBK`, Version `1`, Breite `128`, Höhe `12`, ein Leerbyte, danach 128 × 12 Bytes (Zeile für Zeile, 0 = leer … 9 = Ziel).

## Selbst bauen

Benötigt devkitPro (devkitARM + libnds + libfat), z. B. per Docker:

```bash
docker run --rm -v "$PWD":/src -w /src devkitpro/devkitarm make
```

- `source/main.c`: Editor, Spiel, Grafik und Speichern
- `source/font.h`: 5×7-Pixelfont, erzeugt mit `python3 tools/mkfont.py source/font.h`
- `icon.bmp`: Menü-Icon, erzeugt mit `python3 tools/mkicon.py icon.bmp`
