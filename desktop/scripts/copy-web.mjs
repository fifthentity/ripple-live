// Kopiert die Web-App (eine Quelle: das Repo-Hauptverzeichnis) nach desktop/dist für Tauri.
import { cpSync, mkdirSync, rmSync, existsSync } from 'node:fs';
import { dirname, join } from 'node:path';
import { fileURLToPath } from 'node:url';
const here = dirname(fileURLToPath(import.meta.url));
const root = join(here, '..', '..');
const dist = join(here, '..', 'dist');
const files = ['index.html', 'remote.html', 'link.js', 'tauri-bridge.js', 'lib', 'icon-180.png', 'icon-192.png', 'icon-512.png', 'manifest.webmanifest', 'manifest-remote.webmanifest', 'handbuch.pdf'];
rmSync(dist, { recursive: true, force: true });
mkdirSync(dist, { recursive: true });
for (const f of files) {
  const src = join(root, f);
  if (!existsSync(src)) throw new Error('fehlt: ' + f);
  cpSync(src, join(dist, f), { recursive: true });
}
console.log('Web-App nach desktop/dist kopiert (' + files.length + ' Einträge)');
