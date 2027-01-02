# Ripple Live – Desktop-App (Tauri)

Die Desktop-App ist die unveränderte Web-App (Repo-Hauptverzeichnis) in einem eigenen macOS-Fenster.
`scripts/copy-web.mjs` kopiert die Web-Dateien vor jedem Build nach `dist/`; es gibt nur eine Quelle.
Was der macOS-WebView fehlt, ergänzt `../tauri-bridge.js` (im Browser inaktiv) zusammen mit `src-tauri/src/lib.rs`:

- MIDI über natives CoreMIDI (midir) als Ersatz für Web-MIDI, inkl. Hot-Plug
- Aufnahmen landen direkt in **Filme/Ripple Live** (jede Sekunde auf die Platte geschrieben)
- Projekte (`.ripple`, siehe `../FORMAT.md`): Doppelklick im Finder, Menü „Ablage“, Öffnen- und Speichern-Dialog. Videos werden nur verknüpft (`src/clips.rs`).
  Geschrieben wird in eine Zwischendatei, die das Original erst am Ende ersetzt
- Speichern-Dialog für Aufnahmen
- Vollbild über das App-Fenster, Interface-Fenster als zweites Fenster („Schwebend“ = immer im Vordergrund)
- Bildschirm bleibt wach, solange die App läuft
- Updates aus der App heraus (Setup → App), siehe unten

## Bauen
Die .dmg baut GitHub Actions (`.github/workflows/desktop.yml`) bei jedem Push auf den Branch `tauri`.
Besteht der Selbsttest und gibt es die Version noch nicht, wird sie dort auch veröffentlicht.
Der Selbsttest läuft auf einem Apple-Silicon- und einem Intel-Mac. Bekommt einer davon keinen freien Rechner, genügt der andere; ein echter Fehler auf einem der beiden verhindert die Veröffentlichung.

Lokal (mit Rust + Node): `cd desktop && npm ci && npx tauri dev`

## Neue Version veröffentlichen
1. Version in `package.json`, `package-lock.json`, `src-tauri/Cargo.toml`, `src-tauri/Cargo.lock` und `src-tauri/tauri.conf.json` erhöhen, `NEU.md` anpassen (die erste Zeile zeigt die App an).
2. Auf den Branch `tauri` pushen. GitHub Actions baut, testet auf einem Mac und veröffentlicht `desktop-vX.Y.Z` mit `.dmg`, Update-Paket und `latest.json`.

Die installierten Apps suchen 20 Sekunden nach dem Start und danach alle 3 Stunden, nie im Live-Modus, bei Sperre oder Aufnahme.
Installiert wird nur auf Klick; bis zum Neustart läuft die alte Version weiter.

**Schlüssel:** Update-Pakete sind unterschrieben. Der private Schlüssel liegt nur als Actions-Secret `TAURI_SIGNING_PRIVATE_KEY`
(und in deiner eigenen Sicherung), der öffentliche steht in `tauri.conf.json`. Geht der private verloren, muss einmal von Hand
eine App mit neuem Schlüssel installiert werden. Ohne das Secret veröffentlicht die CI nur die `.dmg`; Updates aus der App heraus gehen erst mit Schlüssel.

## Erster Start auf dem Mac
Die App ist nicht von Apple notarisiert, macOS blockiert sie beim ersten Start. Nach dem Kopieren in „Programme“:

- **macOS 15 und neuer:** App doppelklicken, Meldung schließen, dann **Systemeinstellungen → Datenschutz & Sicherheit → „Dennoch öffnen“**.
- **macOS 14 und älter:** Rechtsklick → **Öffnen** → **Öffnen**.
- Oder im Terminal: `xattr -cr "/Applications/Ripple Live.app"`.

## Selbsttest
`cargo build --features selftest` baut eine Variante, die beim Start Rendering, Aufnahme, Projektdatei, MIDI-Hot-Plug, Interface-Fenster
und Vollbild prüft (`src-tauri/selftest.js`). Die CI führt sie auf einem echten Mac aus.
