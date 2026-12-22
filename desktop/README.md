# Ripple Live – Desktop-App (Tauri)

Die Desktop-App ist die unveränderte Web-App (Repo-Hauptverzeichnis) in einem eigenen macOS-Fenster.
`scripts/copy-web.mjs` kopiert die Web-Dateien vor jedem Build nach `dist/`; es gibt nur eine Quelle.
Was der macOS-WebView fehlt, ergänzt `../tauri-bridge.js` (im Browser inaktiv) zusammen mit `src-tauri/src/lib.rs`:

- MIDI über natives CoreMIDI (midir) als Ersatz für Web-MIDI, inkl. Hot-Plug
- Aufnahmen landen direkt in **Filme/Ripple Live** (jede Sekunde auf die Platte geschrieben)
- Speichern-Dialoge für Aufnahmen und Preset-Export
- Vollbild über das App-Fenster, Interface-Fenster als zweites Fenster („Schwebend“ = immer im Vordergrund)
- Bildschirm bleibt wach, solange die App läuft

## Bauen
Die .dmg baut GitHub Actions (`.github/workflows/desktop.yml`) bei jedem Push auf den Branch `tauri`.
Ein Tag `desktop-vX.Y.Z` erzeugt zusätzlich ein GitHub-Release.

Lokal (mit Rust + Node): `cd desktop && npm ci && npx tauri dev`

## Erster Start auf dem Mac
Die App ist nicht von Apple notarisiert, macOS blockiert sie beim ersten Start. Nach dem Kopieren in „Programme“:

- **macOS 15 und neuer:** App doppelklicken, Meldung schließen, dann **Systemeinstellungen → Datenschutz & Sicherheit → „Dennoch öffnen“**.
- **macOS 14 und älter:** Rechtsklick → **Öffnen** → **Öffnen**.
- Oder im Terminal: `xattr -cr "/Applications/Ripple Live.app"`.

## Selbsttest
`cargo build --features selftest` baut eine Variante, die beim Start Rendering, Aufnahme, MIDI-Hot-Plug, Interface-Fenster
und Vollbild prüft (`src-tauri/selftest.js`). Die CI führt sie auf einem echten Mac aus.
