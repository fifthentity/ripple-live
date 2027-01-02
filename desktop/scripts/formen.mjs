// Formen-Paket prüfen und die Datei schreiben, an der installierte Apps neue Formen erkennen.
// node formen.mjs pruefen <formen.json> [alte Fassung]
// node formen.mjs schreiben <formen.json> <owner/repo> <ordner>   (im Ordner liegt formen.json.sig)
import { readFileSync, writeFileSync } from 'node:fs';
import { join } from 'node:path';
const [, , was, datei, a, b] = process.argv;
const o = JSON.parse(readFileSync(datei, 'utf8'));
const halt = t => { console.error('::error::' + t); process.exit(1); };
if (o.art !== 'ripple-formen' || !Number.isInteger(o.v) || o.v < 1 || !Number.isInteger(o.api)) halt('Kopf des Pakets stimmt nicht');
if (!Array.isArray(o.p) || !o.p.length || o.p.length > 600) halt('Vorschläge fehlen');
const ids = new Set();
for (const w of o.p) {
  if (!/^[\w-]{3,40}$/.test(w.i) || ids.has(w.i)) halt('Kennung doppelt oder ungültig: ' + w.i);
  ids.add(w.i);
  if (!w.n || w.n.length > 24 || !Number.isInteger(w.m) || !Array.isArray(w.g) || w.g.some(x => !(x >= 0 && x <= 1))) halt('Vorschlag stimmt nicht: ' + w.n);
  if (w.m > 9 && !o.m[w.m]) halt(w.n + ' braucht die Formen-Maschine ' + w.m + ', sie fehlt im Paket');
}
for (const k in o.m) if (!/^[1-9]\d{1,2}$/.test(k) || typeof o.m[k].glsl !== 'string' || typeof o.m[k].js !== 'string') halt('Formen-Maschine ' + k + ' stimmt nicht');
if (was === 'pruefen') {
  if (a && !(o.v > +a)) halt('Fassung ' + o.v + ' gibt es schon. Bitte die Fassung erhöhen');
  console.log(`Fassung ${o.v}: ${o.p.length} Vorschläge, ${Object.keys(o.m).length} neue Maschinen`);
} else if (was === 'schreiben') {
  const e = { signature: readFileSync(join(b, 'formen.json.sig'), 'utf8').trim(), url: `https://github.com/${a}/releases/download/formen/formen-${o.v}.json` };
  writeFileSync(join(b, 'formen-latest.json'), JSON.stringify({ version: o.v + '.0.0', notes: o.neu || '', pub_date: new Date().toISOString(), platforms: { 'darwin-aarch64': e, 'darwin-x86_64': e, 'linux-x86_64': e } }, null, 1));
  console.log('formen-latest.json für Fassung ' + o.v);
} else halt('pruefen oder schreiben');
