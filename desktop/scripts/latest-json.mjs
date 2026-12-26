// Schreibt latest.json: daran erkennen installierte Apps, dass es eine neue Version gibt.
// node latest-json.mjs <version> <owner/repo> <tag> <ordner>
import { readFileSync, writeFileSync } from 'node:fs';
import { join, dirname } from 'node:path';
import { fileURLToPath } from 'node:url';
const [, , version, repo, tag, dir] = process.argv;
const name = 'Ripple-Live.app.tar.gz';
const entry = {
  signature: readFileSync(join(dir, name + '.sig'), 'utf8').trim(),
  url: `https://github.com/${repo}/releases/download/${tag}/${name}`,
};
// In der App steht nur die erste Zeile von NEU.md.
const notes = readFileSync(join(dirname(fileURLToPath(import.meta.url)), '..', 'NEU.md'), 'utf8').split('\n').find(l => l.trim()) || '';
const out = { version, notes: notes.trim(), pub_date: new Date().toISOString(), platforms: { 'darwin-aarch64': entry, 'darwin-x86_64': entry } };
writeFileSync(join(dir, 'latest.json'), JSON.stringify(out, null, 1));
console.log(JSON.stringify({ ...out, platforms: Object.keys(out.platforms) }));
