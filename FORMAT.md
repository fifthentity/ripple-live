# Das Projektformat `.ripple`

Eine `.ripple`-Datei ist ein kompletter Auftritt: Szenen, Mapping, Modi, Controller, Bilder und Clips.
Sie lässt sich kopieren, verschicken und auf einem anderen Rechner öffnen.

Technisch ist sie ein gewöhnliches **ZIP ohne Kompression**. Endung in `.zip` ändern, entpacken, hineinsehen:

```
Mein Abend.ripple
├── projekt.json      alles in lesbarem Text (UTF-8)
├── bilder/           Vorschaubilder der Szenen und Medien, Foto der Wand
└── medien/           deine Bilder, unverändert. Videos sind nur verknüpft, siehe unten
```

Wer etwas geändert hat, packt den Ordner wieder ein und benennt ihn um. Ripple Live liest auch komprimierte ZIPs
und solche mit einem zusätzlichen Ordner außen herum. Beim Öffnen wird jede benutzte Datei per Prüfsumme (CRC-32) geprüft.

## Was nicht drin ist

Alles, was zum Rechner gehört und nicht zum Auftritt: Grafikstufe, Bildrate, Auflösung, gewählte Kamera, Audio-Eingang,
MIDI-Freigabe, Aufnahme-Einstellungen, iPad-Kopplung und der Code der Sperre. Auch die gespeicherten Klangskulptur-Abende bleiben auf dem Rechner.

## `projekt.json`

| Feld | Bedeutung |
| --- | --- |
| `format` | immer `"ripple-live"` |
| `version` | Version des Formats: `2`, wenn Videos verknüpft sind (seit App-Version 0.67), sonst `1`. Eine höhere Version als sie kennt öffnet die App nicht, sondern bittet um ein Update |
| `app` | Version der App, die gesichert hat (nur zur Information) |
| `name` | Name beim Sichern. Angezeigt wird der Dateiname |
| `id`, `erstellt`, `gesichert` | Kennung und Zeitpunkte (ISO 8601, UTC) |
| `modi` | die Modi, die das Projekt anbietet, siehe unten |
| `start` | das Startbild: so sah es beim Sichern aus |
| `szenen` | Liste der Szenen |
| `mapping` | Flächen und Objekte, ihre Lagen, die Mapping-Speicher, Bildformat, Foto der Wand |
| `beamer2` | Zustand des zweiten Beamers, siehe unten. Fehlt, wenn nie einer benutzt wurde (seit App-Version 0.68) |
| `ablauf`, `stimmung`, `crossfader` | Überblenden, Autopilot, House/Techno-Einstellungen, Crossfader |
| `regler` | gesperrte und angeheftete Regler. `festGesperrt`: von Hand gesperrte, die auch Evolve in Ruhe lässt |
| `evolve` | Set & Forget: `w` Welt (`0` nur Klangskulptur, `1` nur Prisma Legacy, `2` beide), `f` Farben wandern mit, `e` eigene Szenen kommen vor (jeweils `1` oder `0`) |
| `oberflaeche` | `stimmungen`: House und Techno zeigen (`1`) oder ausblenden (`0`). `aura`: Zusatz zur Skulptur an (`1`) oder aus (`0`, ab Werk). `gamepad`: `o` Gamepad benutzen, `r` Zittern (jeweils `1` oder `0`). Seit App-Version 0.69 `menues`: Karten, die anders stehen als ab Werk, mit Namen und `1` (offen) oder `0` (zu), und `seite`: die zuletzt offene Seite |
| `reaktion` | Audio- und Sensor-Reaktion. `audio.ab`: Tempo automatisch erkennen (`1`, ab Werk) oder nur von Hand (`0`), seit App-Version 0.70. `stille`: Bild wird bei Stille zur Linie. `verwandeln`: Klangskulptur nimmt nach Drop und Zerfall die nächste Gestalt an. `kontrolle`: `au` Zerfall von selbst (`0` aus, `1` bei Drops, `2` im Takt), `wt` Welle von selbst (`0` aus, `1` jeden Takt, `2` alle vier Takte, `3` bei Drops), `wa` Wirkung der Welle (`0` Energie, `1` bricht, `2` heilt, `3` Wechsel), `wd` Richtung (`-1` rundum, sonst `0` bis `1` gegen den Uhrzeiger, `0` von rechts) |
| `bewegungen` | aufgenommene Bewegungen der Regler, siehe unten |
| `video` | Mischung und Einstellungen für Video und Kamera. `traum`: gewählter Mal-Stil und eigene Stile. `imTakt`: Clips laufen im Takt der Musik |
| `controller` | MIDI-Zuordnung, eigene Belegung und eigene Farben der Controller, siehe unten |
| `parameter` | alle Reglernamen, zum Nachschlagen |
| `medien` | Liste der Bilder und Clips |
| `stand` | `true` bei einer automatischen Kopie, siehe „Frühere Stände“. Fehlt sonst |

Pflicht sind nur `format`, `version` und `szenen`. Was fehlt, startet mit den Werkseinstellungen. Unbekannte Felder werden ignoriert.

### Modi

`legacy` · `welle` · `tiefe` · `wolken` · `schwarm` · `prisma` · `retro` · `klang` · `encephalon`

Was nicht in der Liste steht, taucht in der App nicht auf. Szenen mit einem solchen Modus bleiben erhalten und sind abgedunkelt.
Fehlt das Feld, sind alle Modi an. Bei Projekten von vor 0.65 bleiben `legacy`, `klang` und `encephalon` immer sichtbar, auch wenn sie nicht in der Liste stehen.

### Eine Szene

```json
{
  "stimmung": "frei",
  "platz": 9,
  "name": "Klang im Prisma",
  "modus": "legacy",
  "regler": { "Freq": 0.45, "Speed": 0.9, "Rot": 0.35 },
  "mischung": { "anteil": 0.5, "name": "Klang", "modus": "klang", "regler": { "Freq": 0.5 } },
  "bild": "bilder/szene-frei-9.jpg"
}
```

- `stimmung` ist `frei`, `house` oder `techno`, `platz` zählt von 1 bis 16.
- `regler` haben Namen statt Nummern und gehen von 0 bis 1. Fehlt einer, gilt sein Werkswert. Werte außerhalb werden begrenzt.
- `farbe` ist die eigene LED-Farbe der Szene auf den Controllern, zum Beispiel `"#1f8bff"`. Optional: Ohne sie nimmt die App eine Farbe aus dem Vorschaubild.
- `mischung` ist die zweite Seite des Crossfaders, `anteil` ihre Stärke. Nur bei gemischten Szenen.
- `clip` ist die Kennung des Clips (Medium der Art `quelle`), der mit der Szene erscheint, `einblenden` die Art: `landschaft`, `wasser`, `wolke`, `tropfen`, `mischen`, `screen`, `overlay`, `differenz`, `hell-key` oder `dunkel-key`. Beides ist optional: Ohne Angabe läuft der Clip weiter, der gerade zu sehen ist.
- `stil` und `tiefe` gehören zum Clip und sind optional: `"stil": "neon"`, `"tiefe": { "himmel": 0.4, "nebel": 0.2, "lichtwelle": 0, "traum": 0.9, "schweben": 0.5 }`.
  Mitgelieferte Stile: `neon`, `oel`, `tiefsee`, `mond`, `abend`, `welle`, `sterne`, `kandinsky`. Was die KI aus einem Clip berechnet, steht nicht in der Datei: Jeder Rechner macht das einmal selbst.
- Ein Platz, der in der Liste fehlt, bleibt beim Öffnen leer. Auch die Plätze 1 bis 9 füllt die App dann nicht mit ihren eigenen Szenen.
- Optional: `schnell`, `lfo`, `mapping` mit `mappingSchalter` (wenn die Szene ihr eigenes Mapping mitbringt), `bild`.

`start` ist genauso aufgebaut und merkt sich zusätzlich Stimmung, aktive Szene, sichtbare Objekte und Tempo (`bpm`).

Neu seit Version 0.61 sind bei der Klangskulptur `Zerfallsdauer` (0, ⅓, ⅔, 1 für 4, 8, 16, 32 Takte), `Teilung`, `Kristall` und `Muster`, dazu mit eingeschalteter Aura `Haut` und `Trance`. Eine Szene, die ohne Aura gesichert wurde, enthält `Haut` und `Trance` nicht und lässt beide beim Laden, wie sie sind.
Fehlen die anderen, sieht eine Szene genauso aus wie vorher.

Neu seit Version 0.62 sind `Zeit` (0,5 = normal, 0 = 64-mal langsamer, 1 = 4-mal schneller), `Figur` (0 = klassische Skulptur, dann in Schritten von 1/31 die Formen Schleier, Globus, Turm, Reif, Blüte, Horn, Tropfen, Band, Tunnel, Zellen, Glocke, Nerv, Schwinge, Auge und Argus; im Encephalon die Köpfe) und `Dichte` (0,5 = normal). Fehlen sie, bleibt alles wie vorher.

Seit Version 0.63 geht `Figur` weiter: in der Klangskulptur DNA (16/31) und Neuron (17/31), im Encephalon Gehirn, Im Kopf, Hälften, Neuronen, Bahnen, Pyramidal, Purkinje und Sternzelle (6/31 bis 13/31). Im Mapping sind die Objektarten 43 bis 62 dazugekommen: Gehirn, Neuron, DNA, Magnetfeld, Orbital, Schwarzes Loch, Galaxie, Polarlicht, Entladung, Blasenkammer, Attraktor, Klangfigur, Wellen, Amplitude, Spektrallinien, Laserfächer, Beugung, Faden, Raumzeit und Moiré. Die bisherigen Nummern gelten unverändert.

Seit Version 0.65 kommen in der Klangskulptur zwölf Formen dazu: Schwarzes Loch, Schwerewellen, Galaxie, Sonne, Polarlicht, Magnetfeld, Orbital, Attraktor, Blasenkammer, Entladung, Synapsen und Radiolarie (18/31 bis 29/31), im Encephalon Synapsen (14/31). Die Gruppen in der Oberfläche (Klang, Kosmos, Teilchen, Leben, Wesen) stehen nicht in der Datei, die Nummern der Formen bleiben gleich.

Seit Version 0.66 kommen in der Klangskulptur acht Formen dazu: Facettenauge, Mantis, Libelle, Fühler, Glühwürmchen, Qualle, Quallen und Freie Skulptur. Die Schritte von 1/31 sind aufgebraucht, deshalb liegen sie dazwischen: `Figur` ist (0,37 bis 7,37) geteilt durch 31, also rund 0.012, 0.044, 0.076, 0.109, 0.141, 0.173, 0.206 und 0.238. Drei Stellen nach dem Komma genügen. Bei der Freien Skulptur wirken vier Regler anders: `Verdrehung` und `Gestalt` verschieben den Lichtpunkt nach links und rechts, hoch und runter, `Verbiegen` ist die Weite seiner eigenen Bahn, `Länge` die Länge der Schlieren. Eine ältere Version der App zeigt statt der neuen Formen eine der alten. Im Mapping sind die Objektarten 63 bis 66 dazugekommen: Facettenauge, Libelle, Qualle und Glühwürmchen.

Seit Version 0.64 gibt es den Regler `Kaputt` (`0` ganz bis `1` Staub). Der Regler `Zerfall` wirkt nur noch, wenn `kontrolle.au` nicht `0` ist. In `belegung` und `farben` steht `xb` für Gamepads: `n0` bis `n16` Tasten, `c0` und `c1` Abzüge, `j0` und `j1` Sticks.

### Der zweite Beamer

`beamer2` enthält alles, was Beamer 2 für sich hat, in denselben Feldern wie oben:

```json
"beamer2": {
  "inhalt": "eigener",
  "start": { … },
  "mapping": { … },
  "ablauf": { … }
}
```

- `inhalt`: `eigener` Look, `wieBeamer1`, `nurObjekte` oder `schwarz`.
- `start` ist das Startbild von Beamer 2, `mapping` seine Flächen, Objekte, Ecken und sein Foto der Wand.
- Szenen, Medien, Controller und Musik-Reaktion gelten für beide Beamer und stehen nur einmal in der Datei.
- Eine Szene, die auf Beamer 2 samt Mapping gespeichert wurde, trägt `"beamer": 2`. Auf Beamer 1 geladen ändert sie dort nur den Look, nicht das Mapping.
- Ältere App-Versionen überspringen den Abschnitt und öffnen Beamer 1 wie gewohnt.

### Controller

```json
"controller": {
  "belegung": { "lpm": { "n81": "s0", "^n81": "f:zf", "c19": "-" } },
  "farben": { "f": { "lpm": { "n81": ["#ff8000", 1] } }, "h": 0.8, "b": 0 }
}
```

- Geräte: `apc` (APC40 mkII), `lpm` (Launchpad Mini MK3), `lcx` (Launch Control XL), `lcs` (Launch Control), `kb` (Computertastatur, seit Version 0.66: `nq` ist die Taste Q, `n3` die Drei, `^nq` ⇧Q). Tasten heißen `n` mit Notennummer, Regler `c` mit Controller-Nummer.
- `^` vor der Taste ist die zweite Ebene, solange Umschalt gehalten wird. `-` heißt: Diese Taste tut nichts.
- Ziele: `s0` bis `s15` Szene, `z0` bis `z3` Gestalt, `p5` Regler (Stelle in `parameter`), `m0` Modus, `f:zf` Taste „Zerfall“ und so weiter. Am einfachsten im Setup anklicken und nachsehen.
- `farben.f` enthält je Taste eine Farbe und wie sie leuchtet: `0` nach Zustand, `1` immer, `2` pulsiert, `3` blinkt. `h` ist die Helligkeit (0.1 bis 1), `b` zeigt das Bild auf den Pads (`1`).

### Bewegungen

```json
"bewegungen": { "l": 8, "T": [ { "n": "Freq", "len": 8, "lp": 1, "s": 0.25, "P": { "0": [0, 0.4, 4, 0.9, 8, 0.4] }, "E": [[4, "drop", 1]] }, null ] }
```

- `T` hat acht Plätze, leere sind `null`. `l` ist die gewählte Länge für neue Aufnahmen in Schlägen, `0` heißt frei.
- `len` ist die Länge in Schlägen, `lp` sagt, ob die Bewegung wiederholt wird (`1`) oder einmal läuft (`0`). `s` ist der Schlag, auf dem der erste Handgriff lag.
- `P` enthält je Regler eine Kurve aus Schlag und Wert im Wechsel. Der Schlüssel ist die Stelle des Reglers in `parameter`, gezählt ab 0; dazu kommen `aa` (Audio), `fa` (Effekt-Stärke), `fl` (Filter) und `gr` (Groove).
- `E` enthält Auslöser als `[Schlag, Name, Stärke]`. Ein `-` vor dem Namen heißt loslassen.

### Ein Medium

```json
{ "id": "my1rr3d3hgnvtba", "name": "Logo", "art": "bild", "datei": "medien/Logo-my1rr3d3hgnvtba.png" }
```

- `art`: `bild` oder `clip` (auf Objekten im Mapping), `quelle` (Clips im Bereich „Quellen“). Alle drei nehmen Videos, bewegte GIFs und Bilder (JPG, PNG, WebP, SVG). Bewegte WebP- und PNG-Dateien stehen still.
- `id` ist die Kennung, mit der ein Objekt im Mapping auf sein Medium zeigt. Erlaubt sind bis zu 40 Buchstaben, Ziffern, `-` und `_`.
- Zum Austauschen eines Bildes reicht es, die Datei in `medien/` zu ersetzen und den Namen zu behalten.
- Fehlt die Datei, öffnet das Projekt trotzdem, und die App nennt, was fehlt.

### Ein verknüpftes Video

Seit Version 0.67 steckt die Mac-App Videos nicht mehr in die Projektdatei. Statt `datei` steht dort, wo das Video liegt:

```json
{ "id": "my4v0h5fcz4sv5c", "name": "Flug", "art": "quelle", "vorschau": "bilder/medium-my4v0h5fcz4sv5c.jpg",
  "verknuepft": { "pfad": "/Users/ich/Movies/Flug.mp4", "name": "Flug.mp4", "groesse": 734003200, "kopf": 1778737864, "ende": 627498518 } }
```

- `groesse` ist die Größe in Byte, `kopf` und `ende` sind Prüfsummen (CRC-32) der ersten und letzten 65 536 Byte. Daran erkennt die App das Video, auch wenn es umbenannt oder verschoben wurde.
- Beim Öffnen sucht sie erst am genannten Ort, dann im Ordner des Projekts und in bekannten Ordnern, auf dem Mac zuletzt über Spotlight. Was sie nicht findet, nennt sie mit Namen und lässt es dich im Setup zuordnen.
- Verknüpft wird nur, was beim Sichern wirklich am genannten Ort liegt. Alles andere bleibt in der Datei, die App sagt es dazu. Bilder, GIFs und alle Medien im Browser werden immer eingepackt.
- `pfad` enthält meist den Namen deines Benutzerordners. Wer eine Projektdatei weitergibt, gibt ihn mit weiter.
- „Mit Videos“ im Setup sichert eine Kopie, in der alle Videos stecken, zum Mitnehmen auf einen anderen Rechner.

### Der Weg eines Objekts

Ein Objekt im Mapping kann sich auf einem Weg bewegen: `"w": { "p": [0, 0, 0.02, 0.01], "t": 12.4, "m": 0, "sp": 0.5, "tk": 0, "dr": 1, "on": 1 }`

- `p` enthält abwechselnd den Abstand nach rechts und nach oben, in Bildbreiten und Bildhöhen, in gleichen Zeitschritten (4 bis 200 Punkte). `t` ist die Dauer in Sekunden.
- `m`: `0` Schleife, `1` hin und zurück, `2` Durchlauf. `sp` Tempo (`0.5` = wie aufgezeichnet), `tk` Schub im Takt, `dr` dreht sich mit, `on` bewegt sich.
- Seit Version 0.72 merkt sich jede Szene mit gespeichertem Mapping, ob sich ein Objekt bewegt (`on`). Der Weg selbst bleibt der zuletzt eingerichtete.

## Frühere Stände

Seit Version 0.69 legt die Mac-App alle 5 Minuten eine Kopie des Auftritts ab, wenn sich etwas geändert hat. Die Projektdatei selbst ändert sich nur, wenn du sicherst.

```
Mein Abend.ripple
Mein Abend Sicherungen/
├── Mein Abend 2026-12-31 23-50.ripple
└── Mein Abend 2026-12-31 23-55.ripple
```

- Die letzten 10 Kopien bleiben, ältere löscht die App. Andere Dateien in dem Ordner rührt sie nicht an.
- Eine Kopie ist eine normale Projektdatei mit `"stand": true`. Szenen, Mapping, Regler und Belegungen stehen vollständig darin, Bilder und Clips nur als Verweis: `"hier": true` heißt, das Medium liegt im Projekt daneben.
- Beim Öffnen gehört die Kopie weiter zu ihrem Projekt. „Sichern“ schreibt in die Projektdatei, nicht in die Kopie.
- Gibt es noch keine Projektdatei, liegen die Kopien im Ordner der App.

## Die Render-Datei neben dem Video

Was die KI zu einem Clip gerechnet hat, legt die Mac-App neben das Video: Zu `Flug.mp4` gehört `Flug.mp4.ripple-render`. Auch das ist ein ZIP-Archiv. Löschen schadet nicht, dann rechnet die App bei Bedarf neu.

| Datei | Inhalt |
|---|---|
| `render.json` | `format` `ripple-live-render`, `version` 1, dazu `video` mit `groesse`, `kopf` und `ende` wie beim verknüpften Video. Passen sie nicht zum Video, wird die Datei übergangen |
| `tiefe.gz` | Tiefe je Bild, ein Byte je Punkt, mit gzip gepackt |
| `bewegung.gz` | Bewegung von Bild zu Bild, 32-Bit-Kommazahlen, mit gzip gepackt |
| `traum-<stil>.bin` | gemalte Bilder als JPEG hintereinander, die Längen stehen in `render.json` |

Gelesen und geschrieben wird nie während Live, Aufnahme oder Stresstest. Ein eigener Mal-Stil reist mit. In der Karte „Tiefe & Traum“ lässt sich das Ablegen ausschalten.

## Grenzen

Eine Projektdatei darf höchstens 4 GB groß sein.

## Ältere Dateien

„Öffnen“ liest weiterhin die `.json`-Sicherungen aus früheren Versionen („Alles sichern“ und einzelne Szenen).
