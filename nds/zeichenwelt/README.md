# Zeichenwelt für Nintendo DS / DS Lite

Ein Jump 'n' Run, in dem du fast alles selbst malst und einstellst: den Helden, den Gegner, das Wurfgeschoss, alle Blöcke, die Fähigkeiten, die Musik und drei Level.
Homebrew-App (`.nds`) für den Nintendo DS (Lite) mit Flashkarte (z. B. R4).

![Vorschau](preview.png)

![Alle Bildschirme](screenshots.png)

![Musik](musik.png)

![Gegner](gegner.png)

## Installation

1. `zeichenwelt.nds` auf die microSD-Karte der R4 kopieren.
2. Im R4-Menü **Zeichenwelt** starten.

Zum Speichern braucht die App einen DLDI-Patch für die R4. Den spielen die meisten R4-Menüs automatisch ein.
Ohne SD-Zugriff funktioniert alles, aber deine Welt bleibt nur bis zum Ausschalten erhalten.

## Hauptmenü

| Knopf | Was passiert |
|---|---|
| Spielen | Abenteuer: alle 3 Level der Welt hintereinander |
| Level bauen | Level-Editor für die 3 Level |
| Held malen | 4 Bilder: Stehen, Laufen 1, Laufen 2, Springen |
| Gegner malen | 3 Gegnertypen mit je 2 Bildern: Blubb (läuft), Flieger (fliegt in Wellen), Hüpfer (springt dir entgegen) |
| Blöcke malen | 14 Blöcke: Gras, Erde, Stein, Plattform, Stacheln, Münze, Feder, Ziel, Eis, Lava, Fahne und 3 Deko-Blöcke |
| Wurf malen | dein Wurfgeschoss (8 × 8 Pixel) |
| Fähigkeiten | Spielregeln für deinen Helden |
| Musik | Song für jedes Level, Lautstärke, eigene Melodie malen |
| Welten | 6 Speicherplätze für komplette Welten |

## Malstudio

Unten malst du mit dem Stift, oben siehst du dein Bild groß, als Animation und im Spiel.

- **Werkzeuge:** Stift, Füllen, Pipette, Radierer, Spiegeln (malt links und rechts gleichzeitig), Leeren.
- **Farben:** 16 Farbfelder. Mit den Reglern R, G und B mischst du die Farbe des gewählten Felds neu.
- **Tasten:**
  - L / R: Bild wechseln
  - A: zwischen Stift und Radierer wechseln
  - B: rückgängig (bis zu 16 Schritte)
  - X: Standard-Bild wiederherstellen
  - Y: Gitter an/aus
  - SELECT: das Bild davor kopieren, praktisch für Animationen
  - Steuerkreuz: ganzes Bild verschieben (läuft am Rand rundherum)
  - START: zurück zum Menü

Die Trefferfläche des Gegners richtet sich nach deiner Zeichnung. Ein großer Gegner ist also auch schwerer zu überspringen.

## Fähigkeiten

| Fähigkeit | Einstellung |
|---|---|
| Tempo | 1–5 |
| Sprungkraft | 1–5 |
| Luftsprünge | 0–2 zusätzliche Sprünge in der Luft |
| Gleiten | Sprungtaste halten: langsam fallen |
| Herzen | 1–5 Treffer, bevor du von vorn beginnst |
| Münzmagnet | Münzen in der Nähe fliegen zu dir |
| Werfen | mit X das gemalte Wurfgeschoss werfen; besiegt Gegner |
| Schwerkraft | Mond, Normal oder Stark |
| Gegner-Tempo | 1–3 |

## Musik

Die Musik kommt aus den Klangkanälen des DS: Melodie, Bass und Arpeggio auf Rechteckwellen, Trommeln auf dem Rauschkanal. Die Songs komponiert das Spiel selbst.

- **Song pro Level:** Nummer 1–99 wählen. Jede Nummer ist ein anderer Song, immer gleich klingend.
  - 1–6 haben Namen und passen zu den Hintergründen: Sonnenwiese, Abendrot, Sternenlicht, Schneeflocke, Tropfstein, Neonnacht.
  - 0 schaltet die Musik aus.
  - 100 spielt **deine eigene Melodie**.
- **Melodie malen:** 32 Schritte, 10 Tonhöhen auf einer Fünftonleiter, darum klingt fast jede Kombination gut.
  - Bass und Trommeln spielen automatisch dazu.
  - Tempo (1–9) und Klang (spitz, hell, weich) sind einstellbar, „Zufall“ erfindet eine Melodie.
- **Lautstärke:** 0–4.

Im Hauptmenü läuft der Song von Level 1, beim Spielen der Song des jeweiligen Levels.
Die Musik wird mit der Welt gespeichert.

## Level bauen

Jede Welt hat 3 Level, jedes 128 Blöcke breit und 12 Blöcke hoch, mit eigenem Hintergrund (Wiese, Abend, Nacht, Schnee, Höhle, Retro 80).

| Taste | Funktion |
|---|---|
| Stylus | Blöcke setzen |
| ◀ / ▶ | Ansicht scrollen |
| ▲ / ▼ | Level wechseln |
| L / R | Block wechseln |
| A | Block-Auswahl auf dem Touchscreen |
| B | Rückgängig |
| X | Hintergrund wechseln |
| Y | Radierer an/aus |
| START | Level testen |
| SELECT | zurück zum Menü |

Besondere Blöcke:
- **Stacheln** kosten ein Herz.
- **Lava** und Abgründe kosten alle Herzen.
- An der **Fahne** (Checkpoint) geht es nach einem Fehlversuch weiter.
- **Deko-Blöcke** sind nur zum Anschauen; man läuft vor ihnen vorbei.
- **Flieger** gleiten in Wellen hin und her und ignorieren Abgründe.
- **Hüpfer** warten kurz und springen dann in deine Richtung.

## Spielen

| Taste | Funktion |
|---|---|
| ◀ / ▶ | laufen (Y halten: rennen) |
| A / B / ▲ | springen, in der Luft: Luftsprung |
| X | werfen (wenn eingeschaltet) |
| SELECT | Neustart |
| START | zurück |

Gegner besiegst du durch Draufspringen oder mit dem Wurfgeschoss. Das Ziel zählt auch, wenn du über die Zielfahne springst.

## Welten speichern und teilen

Gespeicherte Welten liegen auf der SD-Karte unter `/zeichenwelt/welt1.zw` bis `welt6.zw`.
Eine Datei enthält alles: Zeichnungen, Farben, Fähigkeiten und alle 3 Level. Du kannst sie kopieren und auf einer anderen R4 in denselben Ordner legen.

- **Leere Level** macht aus den 3 Leveln flache Wiesen und behält deine Zeichnungen.
- **Standard** stellt die mitgelieferte Welt wieder her.
- Beide fragen zur Sicherheit nach: einmal tippen, dann noch einmal tippen.

Dateiformat Version 3 (19 688 Byte, little endian). Ältere Dateien lassen sich weiter laden: Version 1 (17 592 Byte, ohne Musik) und Version 2 (17 640 Byte, ohne Flieger und Hüpfer).


| Inhalt | Größe |
|---|---|
| Kennung `ZWLT`, Version `2`, Breite `128`, Höhe `12`, Levelanzahl `3` | 8 Byte |
| Hintergrund-Themen der 3 Level, 10 Fähigkeitswerte, 3 Füllbytes | 16 Byte |
| 16 Farben (RGB555, Bit 15 gesetzt) | 32 Byte |
| Held 4 × 16 × 24, Gegner 2 × 16 × 16, Wurf 8 × 8, Blöcke 17 × 16 × 16 Pixel; je Pixel 2 Byte, 0 = durchsichtig | 13 056 Byte |
| 3 Level × 12 × 128 Blöcke | 4 608 Byte |
| Musik: Song-Nummer je Level, Lautstärke, Tempo, Klang, 32 Melodie-Schritte, 10 Reservebytes | 48 Byte |
| Flieger und Hüpfer, je 2 × 16 × 16 Pixel | 2 048 Byte |

Im Level stehen die Blöcke als Zahlen: 0–15 wie in der Block-Auswahl, 18 = Flieger, 19 = Hüpfer.

## Selbst bauen

Benötigt devkitPro (devkitARM + libnds + libfat), z. B. per Docker:

```bash
docker run --rm -v "$PWD":/src -w /src devkitpro/devkitarm make
```

Alle Grafiken der Standard-Welt werden im Code erzeugt und sind eigene Entwürfe.
