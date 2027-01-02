// Ripple Live – Brücke zur Desktop-App (Tauri). Im Browser (GitHub Pages, Chrome, iPad) passiert hier NICHTS.
// In der Desktop-App ersetzt sie, was der macOS-WebView fehlt, ohne die Web-App selbst zu ändern:
// Web-MIDI (über natives CoreMIDI), Speichern-Dialoge, Aufnahme direkt in eine Datei (Filme/Ripple Live),
// Vollbild über das Fenster, Interface-Fenster, iPad-Kopplungslink und Updates der App.
(() => {
  const T = window.__TAURI__;
  if (!T || !T.core || !T.event) return;
  // Zweiter Beamer: Die zweite Bildmaschine läuft in einem Rahmen und benutzt die Brücke der ersten
  try { if (window.frameElement && window.frameElement.zbm) return; } catch (x) {}
  const inv = T.core.invoke, listen = T.event.listen;
  // crashed(): Wurde die App zuletzt nicht sauber beendet (oder die Seite im Betrieb neu geladen)? Dann stellt die Web-App alles wieder her.
  window.RLT = {
    desktop: true, crashed: () => inv('was_crash'), power: () => inv('power'),
    // Sperre: bildschirmfüllend, ohne Dock, Menü und Programmwechsel. Touch ID und Mac-Passwort fragt macOS selbst ab, hier kommt nur die Antwort an.
    lock: on => inv('set_locked', { on: !!on }), puls: () => inv('pulse'), schirme: () => inv('screens'), akku: () => inv('battery'),
    bioKann: () => inv('bio_info'), bioAus: () => inv('bio_cancel'), bio: (kind, reason) => inv('bio_ask', { kind, reason }).then(r => r === 'ja' || r),
    // Mauszeiger: 0 normal, 1 über dem Bild unsichtbar, 2 überall unsichtbar
    zeiger: mode => inv('pointer', { mode }),
    // Ausgabe: Wo liegen Bild und Kontrollfenster? Änderungen kommen von selbst (Beamer weg, wieder da, andere Auflösung).
    lage: cb => Promise.resolve(listen('lage', e => cb(e.payload))).then(() => inv('lage')).then(cb).catch(() => {}),
    bildAuf: (schirm, voll) => inv('bild_auf', { schirm: schirm == null ? null : schirm, voll }), zurueck: () => inv('zurueckholen'),
    anstoss: stark => inv('bild_anstoss', { stark: !!stark }), vorn: was => inv('vorn', { was }), wechseln: () => inv('wechseln'),
    // Zweiter Beamer: ausAn kündigt sein Fenster an, ausAuf legt es auf einen Bildschirm (Antwort: dessen Name, leer = keiner frei)
    ausAn: an => inv('aus_an', { an: !!an }), ausAuf: (schirm, voll, name) => inv('aus_auf', { schirm: schirm == null ? null : schirm, voll: !!voll, name: name || null }),
    ausAnstoss: stark => inv('aus_anstoss', { stark: !!stark }), ausDa: () => inv('aus_da'), ausWeg: () => inv('aus_weg'),
    // Controller-Editor: edAn kündigt sein Fenster an, edDa legt es hin, edOben hält es über dem Kontrollfenster (oder darunter, solange dort eine Frage offen ist)
    edAn: an => inv('ed_an', { an: !!an }), edDa: () => inv('ed_da'), edOben: an => inv('ed_oben', { an: !!an }), edZu: () => inv('ed_zu'),
    // Protokoll in einer Datei auf diesem Rechner
    protokoll: zeilen => inv('protokoll', { zeilen }), protokollLesen: kb => inv('protokoll_lesen', { kb }), protokollZeigen: () => inv('protokoll_zeigen'),
    // Zwischenablage ohne den Umweg über den Browser, der nur gleich nach einem Klick kopieren darf
    kopieren: text => inv('kopieren', { text }),
    // Beenden: gesehen = die Warnung steht, nein = weiterspielen, ja = lange genug gehalten
    uiZu: () => inv('ui_destroy'),
    endeGesehen: () => inv('ende_gesehen'), endeNein: () => inv('ende_nein'), endeJa: () => inv('ende_ja'),
    // Gamepad: macOS liest mit, egal welches Fenster vorn ist. Auf anderen Systemen kommt null, dann fragt die Web-App den Browser.
    gamepad: cb => Promise.resolve(listen('gamepad', e => cb(e.payload))).then(() => inv('gamepad')).then(p => p && cb(p)).catch(() => {}),
  };
  document.documentElement.classList.add('tauri');

  // ---------- 1) Web-MIDI-Ersatz ----------
  const evt = () => ({
    _l: {},
    addEventListener(t, f) { (this._l[t] = this._l[t] || []).push(f); },
    removeEventListener(t, f) { this._l[t] = (this._l[t] || []).filter(x => x !== f); },
    dispatchEvent(ev) { const h = this['on' + ev.type]; if (h) h.call(this, ev); (this._l[ev.type] || []).forEach(f => f.call(this, ev)); return true; },
  });
  const mkPort = (type, name) => {
    const p = Object.assign(evt(), {
      id: type + ':' + name, name, manufacturer: '', version: '', type, state: 'connected', connection: 'open',
      onmidimessage: null, onstatechange: null,
      open() { return Promise.resolve(this); }, close() { return Promise.resolve(this); },
    });
    if (type === 'output') {
      p.send = d => { inv('midi_send', { port: name, data: Array.from(d) }).catch(() => {}); };
      p.clear = () => {};
    }
    return p;
  };
  const acc = Object.assign(evt(), { inputs: new Map(), outputs: new Map(), sysexEnabled: true, onstatechange: null });
  const sync = (P, quiet) => {
    const changed = [];
    [['input', acc.inputs, P.inputs || []], ['output', acc.outputs, P.outputs || []]].forEach(([type, map, names]) => {
      for (const n of names) if (!map.has(type + ':' + n)) { const p = mkPort(type, n); map.set(p.id, p); changed.push(p); }
      for (const [id, p] of [...map]) if (!names.includes(p.name)) { p.state = 'disconnected'; p.connection = 'closed'; map.delete(id); changed.push(p); }
    });
    if (!quiet) changed.forEach(port => { const ev = { type: 'statechange', port }; port.dispatchEvent(ev); acc.dispatchEvent(ev); });
  };
  let midiReady = null;
  navigator.requestMIDIAccess = () => midiReady || (midiReady = (async () => {
    sync(await inv('midi_ports'), true);
    await listen('midi-ports', e => sync(e.payload));
    await listen('midi-msg', e => {
      const p = acc.inputs.get('input:' + e.payload.port);
      if (!p) return;
      const t = performance.now();
      p.dispatchEvent({ type: 'midimessage', data: new Uint8Array(e.payload.data), timeStamp: t, receivedTime: t, target: p, currentTarget: p });
    });
    return acc;
  })());

  // ---------- 2) Dateien: Öffnen- und Speichern-Dialog, Projekte (.ripple) ----------
  const filters = types => (types || []).map(t => ({
    name: t.description || 'Datei',
    extensions: Object.values(t.accept || {}).flat().map(x => String(x).replace(/^\./, '')),
  }));
  // Alle Dialoge hängen am Kontrollfenster, nie am Bild. Füllt das Bild den Beamer und gibt es kein Kontrollfenster, holt die Web-App es zuerst.
  const dialog = async (sichern, filter, name, mehrere) => { if (window.dlHin) await window.dlHin(); return inv('datei_dialog', { sichern, mehrere: !!mehrere, name: name || null, filter }); };
  const saveDialog = async (name, types) => (await dialog(true, filters(types), name))[0];
  const STUECK = 8 << 20; // in Stücken übertragen, damit große Clips den Speicher nicht füllen
  // Eine Datei auf der Platte, die sich wie ein Blob in Stücke teilen lässt. Gelesen wird erst, was wirklich gebraucht wird:
  // Ein Projekt mit Gigabytes an Clips öffnet so, ohne einmal ganz durch den Arbeitsspeicher zu gehen. „echt“ macht einen Blob daraus.
  const stueck = (lies, a, b, type, name) => {
    const n = b - a, k = q => q < 0 ? Math.max(0, n + q) : Math.min(q, n);
    const alle = async f => { for (let o = 0; o < n;) { const r = new Uint8Array(await lies(a + o, Math.min(STUECK, n - o))); if (!r.length) throw new Error('Die Datei ist kürzer als erwartet'); f(r, o); o += r.length; } };
    return {
      size: n, type: type || '', name,
      slice(x = 0, y = n, t) { x = k(x); y = Math.max(x, k(y)); return stueck(lies, a + x, a + y, t); },
      async arrayBuffer() { const u = new Uint8Array(n); await alle((r, o) => u.set(r, o)); return u.buffer; },
      async text() { return new TextDecoder().decode(await this.arrayBuffer()); },
      async echt() { const T = []; await alle(r => T.push(new Blob([r]))); return name ? new File(T, name, { type: this.type }) : new Blob(T, { type: this.type }); },
    };
  };
  // Datei mit bekanntem Ort: lesen und schreiben ohne neuen Dialog
  const fileAt = path => {
    path = String(path);
    const name = path.split(/[\\/]/).pop();
    const part = (step, body) => inv('file_part', body || new Uint8Array(0), { headers: { 'x-path': encodeURIComponent(path), 'x-step': step } });
    return {
      kind: 'file', name, path,
      async getFile() {
        return stueck((start, len) => inv('file_read', { path, start, len }), 0, await inv('file_size', { path }), '', name);
      },
      async createWritable() {
        await part('neu');
        return {
          async write(d) { const b = d instanceof Blob ? d : new Blob([d]); for (let o = 0; o < b.size; o += STUECK) await part('dazu', new Uint8Array(await b.slice(o, o + STUECK).arrayBuffer())); },
          async close() { await part('fertig'); },
          async abort() { await part('weg').catch(() => {}); },
        };
      },
    };
  };
  RLT.file = fileAt;
  // Videos, die nur verknüpft sind: Ort finden, Video erkennen, lesen, von Hand wählen
  const VIDEO = { mp4: 'video/mp4', m4v: 'video/x-m4v', mov: 'video/quicktime', webm: 'video/webm', mkv: 'video/x-matroska' };
  RLT.clipOrte = (liste, orte) => inv('clip_orte', { liste, orte });
  RLT.clipAusweis = pfad => inv('clip_ausweis', { pfad });
  RLT.clipDatei = (pfad, groesse) => stueck((start, len) => inv('clip_lesen', { pfad, start, len }), 0, groesse, VIDEO[pfad.split('.').pop().toLowerCase()] || 'video/mp4', pfad.split(/[\\/]/).pop());
  RLT.clipWahl = () => dialog(false, [{ name: 'Videos', extensions: Object.keys(VIDEO) }], '', true);
  // Render-Datei neben dem Video (Tiefe, Bewegung, gemalte Bilder): finden, lesen, in Stücken schreiben
  RLT.renderDatei = async ({ pfad, groesse, kopf, ende }) => { const r = await inv('render_finden', { pfad, ausweis: { groesse, kopf, ende } }); return r ? stueck((start, len) => inv('render_lesen', { pfad: r.pfad, start, len }), 0, r.groesse, '', '') : null; };
  RLT.renderTeil = (pfad, step, body) => inv('render_teil', body || new Uint8Array(0), { headers: { 'x-path': encodeURIComponent(pfad), 'x-step': step } });
  // Frühere Stände: eine Kopie des Projekts ablegen (neben dem Projekt oder im Ordner der App), auflisten, zuordnen
  RLT.stand = async (projekt, zeit, neben, b) => {
    const teil = (step, body) => inv('stand_teil', body || new Uint8Array(0), { headers: { 'x-projekt': encodeURIComponent(projekt), 'x-zeit': encodeURIComponent(zeit), 'x-ort': neben ? 'neben' : 'app', 'x-step': step } });
    await teil('neu');
    try { for (let o = 0; o < b.size; o += STUECK) await teil('dazu', new Uint8Array(await b.slice(o, o + STUECK).arrayBuffer())); return await teil('fertig'); }
    catch (x) { await teil('weg').catch(() => {}); throw x; }
  };
  RLT.standFrei = projekt => inv('stand_frei', { projekt });
  RLT.staende = projekt => inv('staende', { projekt });
  RLT.standProjekt = pfad => inv('stand_projekt', { pfad });
  RLT.opened = () => inv('opened');
  RLT.onOpen = f => listen('open-file', f);
  RLT.onMenu = f => listen('menu', e => f(e.payload));
  window.showSaveFilePicker = async (o = {}) => {
    const path = await saveDialog(o.suggestedName, o.types);
    if (!path) throw new DOMException('Abgebrochen', 'AbortError');
    return fileAt(path);
  };
  window.showOpenFilePicker = async (o = {}) => {
    const [path] = await dialog(false, [{ name: 'Ripple Live', extensions: filters(o.types).flatMap(f => f.extensions) }]);
    if (!path) throw new DOMException('Abgebrochen', 'AbortError');
    return [fileAt(path)];
  };

  // ---------- 3) Aufnahme-Speicher: statt Browser-Speicher direkt in „Filme/Ripple Live“ ----------
  // Die Web-App schreibt jede Sekunde ein Stück über einen Worker; hier geht jedes Stück sofort auf die Platte.
  const NativeWorker = window.Worker;
  window.Worker = function (url, opt) {
    // Nur den Aufnahme-Teil ersetzen. Alles andere (KI für Tiefe und Traum) braucht einen echten Worker.
    if (!(opt && opt.name === 'aufnahme')) return new NativeWorker(url, opt);
    let chain = Promise.resolve(); // strikt nacheinander: vertauschte Stücke würden die Datei zerstören
    const w = {
      onmessage: null, onerror: null, terminate() {}, addEventListener() {}, removeEventListener() {},
      postMessage(m) {
        chain = chain.then(async () => {
          try {
            if (m.t === 'open') await inv('rec_open', { name: m.n });
            else if (m.t === 'w') await inv('rec_append', new Uint8Array(m.b), { headers: { 'x-name': m.n } });
            else if (m.t === 'close') await inv('rec_close', { name: m.n });
            if (w.onmessage) w.onmessage({ data: { id: m.id, ok: 1 } });
          } catch (er) {
            if (w.onmessage) w.onmessage({ data: { id: m.id, err: String((er && er.message) || er) } });
          }
        });
      },
    };
    return w;
  };
  const fileH = it => ({ kind: 'file', name: it.name, getFile: async () => ({ name: it.name, size: it.size, type: '' }) });
  const recDir = {
    kind: 'directory', name: 'Ripple Live',
    async *entries() { for (const it of await inv('rec_list')) yield [it.name, fileH(it)]; },
    async getFileHandle(n) { const it = (await inv('rec_list')).find(x => x.name === n); if (!it) throw new DOMException('Nicht gefunden', 'NotFoundError'); return fileH(it); },
    async removeEntry(n) { await inv('rec_remove', { name: n }); },
  };
  try {
    Object.defineProperty(navigator, 'storage', {
      configurable: true,
      value: { getDirectory: async () => recDir, persist: async () => true, persisted: async () => true, estimate: async () => ({ usage: 0, quota: await inv('disk_free').catch(() => 0) }) },
    });
  } catch (x) {}

  // Neue Formen und Vorschläge für den Creator: geladen und geprüft wird im nativen Teil
  RLT.formen = alt => inv('formen_holen', { alt });

  // „Mit Worten“: Bilder aus Text, gemalt im nativen Teil. Zurück kommen die reinen RGB-Werte
  RLT.worte = {
    stand: () => inv('worte_stand'),
    laden: () => inv('worte_laden'),
    malen: w => inv('worte_malen', { w }),
    halt: () => inv('worte_halt').catch(() => {}),
    frei: () => inv('worte_frei').catch(() => {}),
    weg: () => inv('worte_weg'),
  };

  // ---------- 4) Updates: selbst finden, auf Klick installieren, nie während einer Show ----------
  function updates(say) {
    const U = RLT.upd = { state: 'idle', found: null, version: '' };
    let card, line, go, bar, dot, told = '', timer = 0;
    // Show läuft: kein Netz, kein Herunterladen, keine Meldung.
    const busy = () => !!(LV.lock || LV.live || REC.on || REC.busy || STR.on);
    const keep = cg; // Einfügepunkt der Web-App danach wiederherstellen
    card = grp('App', 1, 'set'); PG.set.querySelector('.pj').after(card);
    line = hint(''); bar = el('div', 'upb', '<i></i>', cg);
    go = btn('', 'Nach Updates suchen', () => {
      if (U.state === 'ready') return restart();
      if (U.state === 'found') return install();
      return check(true);
    });
    cg = keep;
    const css = document.createElement('style');
    css.textContent = '.upb{height:4px;border-radius:2px;background:var(--c2);overflow:hidden;margin:2px 0 8px;display:none}.upb i{display:block;height:100%;width:0;background:var(--a);transition:width .2s}.upb.on{display:block}#nav .upd{position:absolute;top:6px;right:calc(50% - 15px);width:7px;height:7px;border-radius:50%;background:var(--a)}';
    document.head.appendChild(css);
    const show = (state, text, button) => {
      U.state = state;
      line.textContent = text;
      go.querySelector('span').textContent = button || 'Nach Updates suchen';
      go.disabled = state === 'search' || state === 'load';
      go.classList.toggle('on', state === 'found' || state === 'ready');
      bar.classList.toggle('on', state === 'load');
      const want = state === 'found' || state === 'ready';
      if (want && !dot) dot = el('i', 'upd', null, navB.set);
      else if (!want && dot) { dot.remove(); dot = null; }
    };
    const me = () => 'Version ' + (U.version || '?');
    const why = er => {
      const t = String((er && er.message) || er);
      if (/^!/.test(t)) return t.slice(1); // eigene, schon verständliche Meldung des nativen Teils
      if (/signature|minisign/i.test(t)) return 'Das Update ist nicht richtig unterschrieben und wurde verworfen.';
      if (/request|dns|connect|network|timed? ?out|sending/i.test(t)) return 'Keine Verbindung zum Update-Server.';
      if (/valid release|404|not found/i.test(t)) return 'Es ist noch kein Update veröffentlicht.';
      return t.slice(0, 160);
    };
    async function check(byHand) {
      if (U.state === 'search' || U.state === 'load' || U.state === 'ready') return U.state;
      if (busy()) { if (byHand) say('Updates sind während Live-Modus, Sperre und Aufnahme aus'); return U.state; }
      const before = U.state;
      if (byHand) show('search', me() + ' · suche …', 'Suche …');
      try {
        U.found = await inv('update_check');
        if (U.found) {
          show('found', me() + ' · neu: ' + U.found.version + (U.found.notes ? ' – ' + U.found.notes : ''), 'Version ' + U.found.version + ' installieren');
          if (told !== U.found.version && !busy()) { told = U.found.version; say('Version ' + told + ' ist da – im Setup installieren'); }
        } else show('idle', me() + ' · aktuell');
      } catch (er) {
        // Von selbst gesucht und kein Netz (im Club normal): still bleiben.
        if (byHand) show('idle', me() + ' · ' + why(er)); else show(before, line.textContent, before === 'found' ? go.textContent : '');
      }
      return U.state;
    }
    async function install() {
      if (busy()) return say('Erst Live-Modus, Sperre und Aufnahme beenden');
      const i = bar.firstChild; i.style.width = '0';
      show('load', 'Lade Version ' + U.found.version + ' …', 'Lade …');
      try {
        await inv('update_install');
        show('ready', 'Version ' + U.found.version + ' ist installiert und startet beim nächsten Öffnen.', 'Jetzt neu starten');
        say('Update installiert – Neustart, wann du willst');
      } catch (er) { show('found', 'Update nicht installiert: ' + why(er) + ' Die jetzige Version läuft weiter.', 'Nochmal versuchen'); }
      return U.state;
    }
    async function restart(yes) {
      if (busy()) return say('Erst Live-Modus, Sperre und Aufnahme beenden');
      if (!yes && !await ask('Ripple Live neu starten? Das Bild ist ein paar Sekunden weg, danach geht es genauso weiter.', 'Neu starten')) return;
      if (busy()) return;
      try { saveSn(); LV.json = ''; saveLive(); } catch (x) {}
      // Der Browser-Speicher landet erst mit etwas Verzug auf der Platte. Ohne diese Pause fehlt nach dem Neustart das Letzte
      say('Sichere den Stand …'); await new Promise(r => setTimeout(r, 1800)); if (busy()) return;
      try { await inv('update_restart'); } catch (er) { say('Neustart: ' + why(er)); }
    }
    listen('update-progress', e => {
      const p = e.payload; if (U.state !== 'load') return;
      bar.firstChild.style.width = p.total ? Math.min(100, p.done / p.total * 100) + '%' : '50%';
      line.textContent = 'Lade Version ' + U.found.version + ' · ' + (p.done / 1e6).toFixed(1) + (p.total ? ' von ' + (p.total / 1e6).toFixed(1) : '') + ' MB';
    });
    Object.assign(U, { check, install, restart });
    show('idle', 'Ripple Live');
    inv('app_version').then(x => { U.version = x; if (U.state === 'idle') show('idle', me()); }).catch(() => {});
    // 20 s nach dem Start, danach alle 3 Stunden. Läuft gerade eine Show, wird der Termin einfach übersprungen.
    if (!window.__st) { timer = setTimeout(function again() { check().catch(() => {}); timer = setTimeout(again, busy() ? 6e5 : 108e5); }, 2e4); }
  }

  // ---------- Anpassungen, sobald die Web-App geladen ist ----------
  document.addEventListener('DOMContentLoaded', () => {
    const say = t => { try { msg(t); } catch (x) {} };

    // Aufnahme „💾 Sichern“: Datei liegt schon auf der Platte → nur noch an den gewählten Ort kopieren.
    window.recExport = async n => {
      const st = t => { try { recSt(t); } catch (x) {} };
      const ext = n.split('.').pop();
      const [dest] = await dialog(true, [{ name: 'Video', extensions: [ext] }], n);
      if (!dest) return;
      st('Sichere ' + n + ' …');
      try { await inv('rec_export', { name: n, dest }); st('✓ Gesichert: ' + dest + ' (das Original bleibt in Filme/Ripple Live).'); }
      catch (er) { st('⚠ Sichern fehlgeschlagen: ' + er); }
    };
    const rcL = document.getElementById('rcL');
    if (rcL && rcL.previousElementSibling) {
      const h = rcL.previousElementSibling;
      h.innerHTML = 'Aufnahmen · liegen in Filme → Ripple Live';
      const b = document.createElement('button');
      b.className = 'bt'; b.innerHTML = ico('film') + '<span>Ordner öffnen</span>';
      rcL.after(b);
      b.onclick = () => inv('rec_reveal').catch(er => say('Ordner: ' + er));
    }
    // Die Hinweise der Web-App sprechen vom Browser-Speicher; hier liegt die Datei schon auf der Platte.
    const rcSt = document.getElementById('rcSt');
    if (rcSt) new MutationObserver(() => {
      const t = rcSt.textContent, n = t.replace(/Unten mit „Sichern“ auf die Festplatte holen\./, 'Liegt in Filme → Ripple Live.');
      if (n !== t) rcSt.textContent = n;
    }).observe(rcSt, { childList: true, characterData: true, subtree: true });
    // Nur Formate anbieten, die dieser WebView wirklich aufnehmen kann (macOS: MP4 ja, MKV nein).
    try {
      const sel = document.getElementById('rcM');
      if (sel && window.MediaRecorder && typeof RMT !== 'undefined' && Object.values(RMT).flat().some(t => MediaRecorder.isTypeSupported(t))) {
        for (const o of [...sel.options]) if (RMT[o.value] && !RMT[o.value].some(t => MediaRecorder.isTypeSupported(t))) o.remove();
        const alt = [...sel.options].find(o => o.value === 'mkv');
        if (alt && !RMT.mkv.some(t => /matroska/.test(t) && MediaRecorder.isTypeSupported(t))) alt.textContent = 'WebM (VP9)';
        if (!sel.value && sel.options.length) sel.value = sel.options[0].value;
      }
    } catch (x) {}

    // Der native Teil muss wissen, ob gerade eine Show läuft: dann fragt Beenden (⌘Q, roter Knopf) nach.
    let live = null;
    setInterval(() => { try { const n = LV.lock || LV.live ? 1 : 0; if (n !== live) { live = n; inv('set_live', { on: !!live }).catch(() => { live = null; }); } } catch (x) {} }, 500);

    updates(say);

    // iPad-Kopplung: der QR-Code muss auf die Online-Version zeigen, nicht auf die App-interne Adresse.
    window.rcBase = () => 'https://fifthentity.github.io/ripple-live/';

    // Bildschirm füllen (F, Doppelklick, Knopf). Esc gibt ihn wieder frei, aber nie im Live-Modus.
    window.toggleFS = async () => { try { if (agVoll() && LV.lock) return lockMsg(); await agAuf(null, !agVoll()); } catch (er) { say('Bildschirm füllen: ' + er); } };
    addEventListener('keydown', e => { try { if (e.key === 'Escape' && !e.defaultPrevented && !LV.lock && agVoll() && !document.querySelector('.dlg,.ende')) agAuf(null, 0); } catch (x) {} });
    listen('menu', e => { try { if (e.payload === 'wechsel') agTab(); else if (e.payload === 'voll') toggleFS(); else if (e.payload === 'holen') agHol(); } catch (x) {} });
    listen('aus-close-req', () => { try { zbAus(); } catch (x) {} });
    listen('quit-ask', () => { try { enFrage(); } catch (x) {} });
    listen('ed-close-req', () => { try { if (!SP.on) pfZu(); } catch (x) {} });
    // Reste von vor einem Neustart des Web-Teils: Diese Fenster gehören zu keiner Seite mehr
    inv('ed_zu').catch(() => {});
    inv('ui_destroy').catch(() => {});

    // Fenster wird während einer Aufnahme geschlossen: erst sauber beenden, dann die App verlassen.
    listen('app-close-req', async () => {
      try { if (REC.on) { recStop(); for (let i = 0; i < 50 && REC.on; i++) await new Promise(r => setTimeout(r, 100)); } } catch (x) {}
      inv('app_quit').catch(() => {});
    });

    // Interface-Fenster / Schwebend → echtes zweites App-Fenster („Schwebend“ = bleibt im Vordergrund).
    const openOrig = window.openWin;
    if (typeof openOrig === 'function') {
      let letzt = null;
      window.openWin = async pipWanted => {
        // window.open muss direkt im Klick passieren (sonst Popup-Blocker) – „Schwebend“ wird danach gesetzt.
        const r = await openOrig(false);
        try { await inv('ui_window_mode', { onTop: !!pipWanted }); } catch (x) {}
        if (typeof pw !== 'undefined' && pw && pw !== letzt) {
          letzt = pw;
          pw.close = () => { inv('ui_destroy').catch(() => {}); }; // window.close() schließt das App-Fenster sonst nicht
        }
        return r;
      };
      listen('ui-close-req', () => {
        // Das Bild liegt auf dem Beamer: Ohne Kontrollfenster erschiene die Oberfläche dort. Also bleibt es offen.
        try { if (LV.live || (AG.L && AG.L.voll && AG.L.schirme.length > 1 && AG.L.bild !== AG.L.ui)) { msg('Das Kontrollfenster bleibt offen, solange das Bild auf dem Beamer liegt'); return; } } catch (x) {}
        try { if (typeof pw !== 'undefined' && pw) pw.dispatchEvent(new Event('pagehide')); } catch (x) {}
        inv('ui_destroy').catch(() => {});
      });
    }
  });
})();
