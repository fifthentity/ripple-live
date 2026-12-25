// Selbsttest der Desktop-App (nur Feature „selftest“).
(() => {
  if (window.top !== window || location.href === 'about:blank' || window.__st) return; window.__st = 1;
  const MAC = /Mac/.test(navigator.platform), R = { errors: [] }, inv = (...a) => window.__TAURI__.core.invoke(...a), wait = ms => new Promise(r => setTimeout(r, ms));
  const ce = console.error; console.error = (...a) => { R.errors.push(a.map(String).join(' ').slice(0, 400)); ce.apply(console, a); };
  addEventListener('error', e => R.errors.push('error: ' + e.message + ' @' + e.lineno));
  addEventListener('unhandledrejection', e => R.errors.push('rejection: ' + String(e.reason && e.reason.message || e.reason)));
  const save = (name, bytes) => inv('selftest_save', bytes, { headers: { 'x-name': name } });
  const flush = () => save('report.json', new TextEncoder().encode(JSON.stringify(R, null, 1)));
  const limit = (p, ms) => Promise.race([p, wait(ms).then(() => { throw new Error('Zeitüberschreitung'); })]);
  let NUR = null; // „nur=gif,sperre“: einzelne Schritte schnell prüfen
  const step = async (n, f, ms = 30000) => { if (NUR && !NUR.includes(n)) return; try { R[n] = await limit(f(), ms) ?? 'ok'; } catch (e) { R[n] = 'FEHLER ' + (e && (e.name + ': ' + e.message) || e); } await flush(); };
  const shot = name => new Promise((ok, no) => requestAnimationFrame(() => { // läuft im selben Bild nach dem Zeichnen
    const c = document.createElement('canvas'); c.width = 960; c.height = Math.round(960 * cv.height / cv.width);
    const x = c.getContext('2d'); x.drawImage(cv, 0, 0, c.width, c.height);
    const d = x.getImageData(0, 0, c.width, c.height).data; let s = 0; for (let i = 0; i < d.length; i += 4) s += d[i] + d[i + 1] + d[i + 2];
    c.toBlob(async b => { try { await save(name, new Uint8Array(await b.arrayBuffer())); ok(+(s / d.length * 4 / 3).toFixed(2)); } catch (e) { no(e); } }, 'image/png');
  }));
  // Teil 2 (nach dem absichtlich herbeigeführten Absturz): Kommt alles von selbst zurück?
  const nachAbsturz = async () => {
    const alt = JSON.parse(localStorage['st-alt']); Object.assign(R, alt.R); const n = R.errors; R.errors = []; localStorage.removeItem('st-alt');
    if (alt.haengt) { // zweite Runde: Die gesperrte Seite hing. Die App hat sie neu gestartet, und zu ist sie immer noch
      await step('nachHaenger', async () => { await wait(4000); const zu = await inv('selftest_lock'), o = { sekunden: +((Date.now() - alt.t) / 1000).toFixed(1), gesperrt: SP.on === 1 && !SP.neu && zu.zu && !!zu.system && zu.system.alles, oberflaeche: getComputedStyle(ui).display, live: LV.live, bild: await shot('nach-haenger.png') };
        for (const k of '1357') dispatchEvent(new KeyboardEvent('keydown', { key: k, bubbles: true, cancelable: true })); await wait(2500); const auf = await inv('selftest_lock'); o.offen = !SP.on && !auf.zu && !auf.system.alles; R.haengerZurueck = o.gesperrt && o.offen && o.live === 1 && o.bild > 0; SP.c = null; spSich(); if (!R.haengerZurueck) throw new Error(JSON.stringify(o)); return o; });
      R.fehlerVorher = (R.fehlerVorher || []).concat(n); return schluss(); }
    await step('nachAbsturz', async () => { for (let i = 0; i < 60 && !REC.on; i++) await wait(200); await wait(3000);
      const zurueck = mode === 3 && Math.abs(v[5] - .22) < .001 && LV.lock === 1 && LV.live === 1 && !!REC.on && REC.name !== alt.rec; R.allesZurueck = zurueck;
      return { sekundenBisHier: +((Date.now() - alt.t) / 1000).toFixed(1), modus: MN[mode], speed: v[5], sperre: LV.lock, live: LV.live, aufnahmeLaeuft: !!REC.on, neueDatei: REC.name !== alt.rec, frei: LV.free, bild: await shot('nach-absturz.png') }; });
    R.fehlerVorher = n;
    if (MAC) { SP.c = { s: 'ab', h: spHash('1357', 'ab'), l: 4, b: 0, m: 1 }; spSich(); spAn(); await wait(3500); localStorage['st-alt'] = JSON.stringify({ t: Date.now(), rec: REC.name, haengt: 1, R }); await wait(800); for (;;) {} }
    await schluss();
  };
  const schluss = async () => {
    setLive(0, 1); await wait(1200); R.protokoll = LV.log.slice(-25); R.fertig = true; R.schliessenDatei = REC.name; await flush();
    await inv('selftest_close_main'); // Fenster während laufender Aufnahme schließen
  };
  // Eigener Durchlauf „update“: altes Programm findet eine neue Version, installiert sie, startet neu und macht genauso weiter.
  const updateProbe = async () => {
    const neu = await inv('selftest_marke'), U = window.RLT.upd, S = async () => save('update.json', new TextEncoder().encode(JSON.stringify(R, null, 1)));
    if (!neu) {
      try {
        localStorage.removeItem('st-upd'); // Rest des vorigen Durchlaufs
        R.vorher = { marke: neu, version: await inv('app_version') };
        setLive(1, 1); await wait(1200); const n = await inv('update_check').then(() => 'erlaubt', e => String(e)); R.waehrendShow = n; setLive(0, 1); await wait(1200);
        R.gefunden = await U.check(true); R.neueVersion = U.found && U.found.version; await S();
        const t = performance.now(); let lang = 0, l = t, on = 1; const f = x => { lang = Math.max(lang, x - l); l = x; if (on) requestAnimationFrame(f); }; requestAnimationFrame(x => { l = x; f(x); });
        R.installiert = await U.install(); on = 0; R.dauer = Math.round(performance.now() - t); R.laengstesBildDabei = Math.round(lang); R.zeile = document.querySelector('.upb').previousElementSibling.textContent;
        // Jeder Durchlauf stellt etwas anderes ein, und zwar kurz vor dem Neustart: Nur wenn die App wirklich sichert, ist es danach da
        R.tempo = +(.2 + Math.random() * .5).toFixed(3); setMode(4); setP(5, R.tempo); await wait(300); localStorage['st-upd'] = JSON.stringify(R); await S();
        if (R.installiert === 'ready') return void await U.restart(true);
      } catch (e) { R.fehler = String(e && e.message || e); }
      R.fertig = true; await S(); return inv('app_quit');
    }
    try { Object.assign(R, JSON.parse(localStorage['st-upd'] || '{}')); } catch (x) {} localStorage.removeItem('st-upd'); await wait(1500);
    R.nachher = { marke: neu, modus: mode, speed: v[5], bild: await shot('nach-update.png') };
    R.updateOk = /^!/.test(R.waehrendShow) && R.installiert === 'ready' && mode === 4 && Math.abs(v[5] - R.tempo) < .001; R.fertig = true; await S(); return inv('app_quit');
  };
  addEventListener('load', async () => {
    await wait(2500);
    // Zuerst festhalten, womit wir es zu tun haben: Ohne WebGL2 (Rechner ohne Grafik) startet die App nicht, und kein weiterer Schritt käme je zu Wort.
    { const d = document.createElement('canvas').getContext('webgl2'), i = d && d.getExtension('WEBGL_debug_renderer_info');
      await save('start.json', new TextEncoder().encode(JSON.stringify({ webgl2: !!d, fliess: !!(d && d.getExtension('EXT_color_buffer_float')), gpu: i ? d.getParameter(i.UNMASKED_RENDERER_WEBGL) : '', text: (document.body.innerText || '').slice(0, 200), fehler: R.errors, ua: navigator.userAgent }))).catch(() => {}); }
    const modus = await inv('selftest_mode').catch(() => ''); if (modus === 'update') return updateProbe(); if (modus.startsWith('nur=')) NUR = modus.slice(4).split(',');
    // „helfer“: Es läuft eine Show, dann schießt der Test die App ab. „helfer-ende“: Sie wird ordentlich beendet und muss zubleiben
    if (modus.startsWith('helfer')) { setLive(1, 1); await wait(3000); await save(modus + '.json', new TextEncoder().encode(JSON.stringify({ bereit: true, live: LV.live }))); return modus === 'helfer-ende' && inv('app_quit'); }
    if (localStorage['st-alt']) return nachAbsturz();
    LV.aq = 0; // Messungen mit fester Auflösung
    if (NUR && !MAC) { window.recL = 480; sizeCv(); } // ohne Grafikkarte: klein genug, dass etwas zu messen ist
    await step('umgebung', async () => { const d = document.createElement('canvas').getContext('webgl2'), i = d && d.getExtension('WEBGL_debug_renderer_info');
      return { ua: navigator.userAgent, secure: isSecureContext, origin: location.origin, media: !!navigator.mediaDevices, getUserMedia: !!(navigator.mediaDevices && navigator.mediaDevices.getUserMedia), rtc: !!window.RTCPeerConnection,
        clipboard: !!navigator.clipboard, rvfc: 'requestVideoFrameCallback' in HTMLVideoElement.prototype, captureStream: !!HTMLCanvasElement.prototype.captureStream, gpu: i ? d.getParameter(i.UNMASKED_RENDERER_WEBGL) : '?',
        floatBuf: !!(d && d.getExtension('EXT_color_buffer_float')), formate: Object.values(RMT).flat().filter(t => MediaRecorder.isTypeSupported(t)), formatAuswahl: [...document.querySelectorAll('#rcM option')].map(o => o.value) }; });
    await step('modi', async () => { const o = {}; for (const m of MODES) { setMode(m); xf = 1; for (let i = 0; i < 3; i++) fire('drop', .9); await wait(2500); o[MN[m]] = { hell: await shot('modus-' + m + '.png'), fps: Math.round(fp) }; } setMode(5); xf = 1; return o; }, 60000);
    await step('kameraBild', async () => { // Kamera durch ein bewegtes Canvas ersetzen (die CI hat keine Kamera)
      const c = document.createElement('canvas'); c.width = 640; c.height = 360; const x = c.getContext('2d');
      window.__ci = setInterval(() => { x.fillStyle = '#111'; x.fillRect(0, 0, 640, 360); x.fillStyle = '#fff'; x.beginPath(); x.arc(320 + 90 * Math.sin(performance.now() / 700), 180, 90, 0, 7); x.fill(); }, 33);
      const g = navigator.mediaDevices.getUserMedia.bind(navigator.mediaDevices); navigator.mediaDevices.getUserMedia = async k => k.video ? c.captureStream(30) : g(k);
      await camStart(); const o = {}; for (const dm of [0, 3]) { CAM.dm = dm; await wait(4000); o['darstellung' + dm] = await shot('kamera-' + dm + '.png'); } o.bereit = !!CAM.ready; return o; });
    // Bildrate getrennt messen: nur Zeichnen in Aufnahmegröße / mit laufendem Rekorder.
    const rate = async ms => { let n = 0, on = 1; const t0 = performance.now(), f = () => { n++; if (on) requestAnimationFrame(f); }; requestAnimationFrame(f); await wait(ms); on = 0; return +(n / (performance.now() - t0) * 1000).toFixed(1); };
    await step('bildrate', async () => { const o = { kerne: navigator.hardwareConcurrency }; CAM.dm = 0; for (const L of [1280, 1920, 3840]) { window.recL = L; sizeCv(); await wait(500); o['nurZeichnen_' + cv.width + 'x' + cv.height] = await rate(3000); } window.recL = 0; sizeCv(); return o; });
    await step('rekorderAllein', async () => { // schlichtes 1080p-Canvas ohne Visuals: Tempo des Encoders dieses Rechners
      const c = document.createElement('canvas'); c.width = 1920; c.height = 1080; const x = c.getContext('2d'); let on = 1; const f = () => { x.fillStyle = `hsl(${performance.now() / 10 % 360} 80% 50%)`; x.fillRect(0, 0, 1920, 1080); x.fillStyle = '#fff'; x.fillRect(performance.now() / 3 % 1900, 300, 200, 200); if (on) requestAnimationFrame(f); }; f();
      const p = [], mr = new MediaRecorder(new MediaStream(c.captureStream(30).getVideoTracks()), { mimeType: 'video/mp4', videoBitsPerSecond: 15e6 }); mr.ondataavailable = e => p.push(e.data); const st = new Promise(r => mr.onstop = r); mr.start(1000); await wait(4000); mr.stop(); await st; on = 0;
      await save('encoder.mp4', new Uint8Array(await new Blob(p).arrayBuffer())); });
    await step('aufnahme', async () => {
      const ac = new AudioContext(), os = ac.createOscillator(), dst = ac.createMediaStreamDestination(); os.frequency.value = 440; os.connect(dst); os.start(); await ac.resume(); AUD.st = dst.stream;
      document.getElementById('rcR').value = '1920'; document.getElementById('rcP').value = '30';
      await recStart(); if (!REC.on) return 'NICHT GESTARTET: ' + document.getElementById('rcSt').textContent;
      const o = { mime: REC.mime, audio: ac.state, datei: REC.name }; const r1 = rate(5000); await wait(6000); o.bildrateDabei = await r1; await inv('selftest_partial', { name: REC.name }); await wait(4000); recStop();
      for (let i = 0; i < 100 && REC.on; i++) await wait(100); o.fertig = !REC.on; o.liste = (await inv('rec_list')).find(x => x.name === o.datei); o.status = document.getElementById('rcSt').textContent; return o; });
// Modi pro Projekt: ausgeschaltet verschwindet, eingeschaltet kommt zurück
    await step('modi', async () => { const da = () => [...mdE.children].filter(q => q.style.display !== 'none').length, vor = da(); moSet(8); const weg = da(); moSet(8); if (weg !== vor - 1 || da() !== vor) throw new Error([vor, weg, da()].join()); return { modi: vor }; });
    // Projektdatei: packen, in Stücken schreiben, zurücklesen, prüfen. Und ein abgebrochenes Sichern lässt die alte Datei stehen
    await step('projektdatei', async () => { const h = RLT.file('/tmp/ripple projekt ü.ripple'), [b, fehlt, o] = await pjPack(); let w = await h.createWritable(); await w.write(b); await w.close();
      w = await h.createWritable(); await w.write(new Blob(['halb'])); await w.abort(); const f = await h.getFile(), z = await zipR(f), p = JSON.parse(await (await z('projekt.json')).text()); let fremd = 0; try { await RLT.file('/etc/hosts').getFile(); } catch (x) { fremd = 1; }
      if (f.size !== b.size || p.szenen.length !== o.szenen.length || !fremd) throw new Error([f.size, b.size, p.szenen.length, fremd].join()); return { groesse: f.size, szenen: p.szenen.length, modi: p.modi.length, fehlt }; });
    await step('midi', async () => { const a = await navigator.requestMIDIAccess(), names = () => [...a.inputs.values()].map(i => i.name), o = { vorher: names() }, got = []; const old = onMidi;
      const p = inv('selftest_midi'); let port; for (let i = 0; i < 38 && !port; i++) { await wait(100); port = [...a.inputs.values()].find(x => x.name.includes('Selbsttest')); }
      o.angesteckt = names(); if (port) port.addEventListener('midimessage', e => got.push([...e.data])); await p; o.empfangen = got; await wait(3000); o.abgezogen = names(); return o; });
    await step('interfaceFenster', async () => { const o = {}; await openWin(false); await wait(2000); o.fenster = await inv('selftest_windows'); o.imFenster = !!pw && ui.ownerDocument === pw.document; o.groesse = pw && [pw.innerWidth, pw.innerHeight];
      // Vorschau: kommen Bilder an, sind sie hell, und laufen sie weiter, wenn das Hauptfenster verdeckt ist?
      const vs = async ms => { const n = PV.n, t = tm, d = pctx.getImageData(0, 0, pv.width, pv.height).data; let h = 0; for (let i = 0; i < d.length; i += 404) h += d[i] + d[i + 1] + d[i + 2]; await wait(ms); return { bilder: PV.n - n, zeit: +(tm - t).toFixed(2), hell: Math.round(h * 404 / d.length / 3), einfach: PV.bad }; };
      setMode(5); xf = 1; fire('drop', .9); await wait(800); o.vorschau = await vs(2000); o.gelegt = await inv('selftest_cover'); await wait(1500); o.verdeckt = { ...await vs(3000), versteckt: document.hidden };
      if (!o.vorschau.bilder && !o.vorschau.einfach) throw new Error('Vorschau steht: ' + JSON.stringify(o)); if (o.verdeckt.zeit < .5) throw new Error('Bild steht, wenn das Fenster verdeckt ist: ' + JSON.stringify(o));
      await inv('selftest_close_ui'); await wait(1500); o.danach = await inv('selftest_windows'); o.zurueck = ui.ownerDocument === document && !pw;
      await openWin(true); await wait(1500); o.nochmal = !!pw && ui.ownerDocument === pw.document; if (pw) { pw.close(); await wait(1500); } o.nachClose = await inv('selftest_windows'); await inv('ui_destroy'); await wait(500); return o; });
    await step('leistung', async () => { const q = await RLT.power(); if (!q || typeof q.low !== 'boolean') throw new Error(JSON.stringify(q)); return { ...q, grund: pwrWhy(q) }; });
    await step('clips', async () => { // zwei selbst aufgenommene Clips laden, überblenden, Schleife, Landschaft
      const mach = async (f, n) => { const c = document.createElement('canvas'); c.width = 640; c.height = 360; const x = c.getContext('2d'), mt = ['video/mp4', 'video/webm'].find(t => MediaRecorder.isTypeSupported(t)), r = new MediaRecorder(c.captureStream(30), { mimeType: mt }), T = [];
        r.ondataavailable = e => T.push(e.data); r.start(); for (let i = 0; i < 75; i++) { x.fillStyle = f; x.fillRect(0, 0, 640, 360); x.fillStyle = '#fff'; x.fillRect(i * 7, 120, 90, 90); await wait(33); } await new Promise(q => { r.onstop = q; r.stop(); }); return new File(T, n, { type: mt.split(';')[0] }); };
      const alt = VID.list.length, o = {}, P = [], t0 = performance.now(), hor = (k, x) => P.length < 140 && P.push(Math.round((performance.now() - t0) / 100) / 10 + ' ' + k + (x ? ' ' + x : ''));
      VID.P.forEach(p => ['loadstart', 'loadedmetadata', 'loadeddata', 'canplay', 'playing', 'pause', 'ended', 'seeking', 'seeked', 'stalled', 'waiting', 'error', 'emptied'].forEach(k => p.el.addEventListener(k, () => hor('ab'[p.i] + ' ' + k, p.el.currentTime.toFixed(2) + '/' + (p.el.duration || 0).toFixed(2) + ' r' + p.el.readyState + (p.el.paused ? ' p' : '')))));
      // Die Ersatzkamera von oben läuft noch. Solange sie an ist, ruhen Clips; in der App schaltet das Antippen eines Clips sie aus
      const kam = CAM.on; if (kam) camStop(1);
      setMode(5); xf = 1; await addVids([await mach('#c22', 'st-rot.mp4'), await mach('#26c', 'st-blau.mp4')]); vBmSet(9); setP(56, .9); for (let i = 0; i < 60 && !VID.ready; i++) await wait(100);
      if (!VID.ready) throw new Error('Clip lädt nicht: ' + stEl.textContent); o.info = VID.list.slice(alt).map(c => [c.d, c.lp, (c.th || '').length]); const wechsel = async i => { const t = performance.now(); playVid(i, .4); for (let k = 0; k < 200 && (VID.idx !== i || VID.x < 1); k++) await wait(60); return VID.idx === i ? Math.round(performance.now() - t) : 'hängt'; };
      VID.nx = 0; hor('WECHSEL'); o.wechsel = [await wechsel(alt + 1), await wechsel(alt), await wechsel(alt + 1)]; hor('SCHLEIFE'); const S = []; for (let i = 0; i < 16; i++) { await wait(600); S.push(+VID.el.currentTime.toFixed(1)); } o.schleife = S; o.bild = await shot('clips.png'); R.clipsProtokoll = P;
      const weg = VID.list.splice(alt); vClr(); setP(56, 0); weg.forEach(c => mdTx(1, s => s.delete(c.id)).catch(() => {})); PJ.q = PJ.q.filter(q => !weg.some(c => c.id === q)); pjPut(); if (kam) await camStart(); if (o.wechsel.includes('hängt') || new Set(S.slice(-6)).size < 2) throw new Error(JSON.stringify(o)); return o; }, 90000);
    // Tiefe & Traum: Startet die KI in der echten App, und wie schnell ist sie hier? Danach muss alles wieder frei sein
    await step('traum', async () => {
      const c = document.createElement('canvas'); c.width = 640; c.height = 360; const x = c.getContext('2d'), mt = ['video/mp4', 'video/webm'].find(t => MediaRecorder.isTypeSupported(t)), r = new MediaRecorder(c.captureStream(30), { mimeType: mt }), T = [];
      r.ondataavailable = e => T.push(e.data); r.start(); for (let i = 0; i < 60; i++) { const g = x.createLinearGradient(0, 0, 0, 360); g.addColorStop(0, '#9cf'); g.addColorStop(.45, '#eef'); g.addColorStop(.46, '#465'); g.addColorStop(1, '#132'); x.fillStyle = g; x.fillRect(0, 0, 640, 360); x.fillStyle = '#021'; for (let k = 0; k < 9; k++) x.fillRect((k * 90 + i * 4) % 700 - 40, 200 + k * 12, 22, 150); await wait(33); }
      await new Promise(q => { r.onstop = q; r.stop(); }); const kam = CAM.on, alt = VID.list.length, o = {}; if (kam) camStop(1); const pv = KIP.map(i => v[i]), v56 = v[56];
      try { setMode(5); xf = 1; await addVids([new File(T, 'st-tal.mp4', { type: mt.split(';')[0] })]); setP(56, .9); for (let i = 0; i < 60 && !VID.ready; i++) await wait(100); const c = VID.list[alt]; if (!c) throw new Error('Clip lädt nicht');
        const lauf = async s => { const t = performance.now(), z = () => s ? (KI.M.get(c.id + '|' + s) || {}) : (KI.R.get(c.id) || {}); let t1 = 0; kiWant(c, s); while (!kiFertig(c, s) && !KI.er && performance.now() - t < 80000) { if (!t1 && z().n > 0) t1 = performance.now(); await wait(50); } if (KI.er || !kiFertig(c, s)) throw new Error((s || 'Tiefe') + ': ' + (KI.er || 'nicht fertig') + ' ' + z().n + '/' + z().K); return { bilder: z().K, start: Math.round((t1 || performance.now()) - t), jeBild: Math.round((performance.now() - (t1 || t)) / Math.max(1, z().K - 1)) }; };
        o.tiefe = await lauf(''); o.himmel = +KI.R.get(c.id).him.toFixed(2); o.malen = await lauf('neon'); KI.sty = 'neon'; v[37] = 0; setP(67, .5); setP(68, .3); setP(70, 1); for (let i = 0; i < 100 && !(KI.P[VID.k] && KI.P[VID.k].s > .8); i++) await wait(100);
        o.traum = KI.P[VID.k] ? +KI.P[VID.k].s.toFixed(2) : -1; o.tiefeAn = KI.P[VID.k] ? +KI.P[VID.k].a.toFixed(2) : -1; o.glFehler = gl.getError(); o.bild = await shot('traum.png'); if (o.traum < .8 || o.glFehler) throw new Error(JSON.stringify(o));
        const el = () => VID.el, b0 = bpm, tb = TB.on; setP(70, 0); setP(71, .8); bpm = 124; TB.on = 1; await wait(4500); o.takt = { schlaege: TB.n, tempo: +el().playbackRate.toFixed(2), laeuft: !el().paused, phase: +TB.er.toFixed(2) };
        fire('ten'); for (let i = 0; i < 80 && !TB.fz; i++) await wait(100); await wait(600); const t0 = el().currentTime, g0 = KI.sw; await wait(700); o.schweben = { steht: !!TB.fz && el().paused && el().currentTime === t0, gleitet: +(KI.sw - g0).toFixed(2) }; o.bildSchweben = await shot('schweben.png');
        unfire('ten'); for (let i = 0; i < 80 && (TB.fz || el().paused); i++) await wait(100); const S = []; for (let i = 0; i < 8; i++) { await wait(150); S.push(+el().currentTime.toFixed(2)); } o.schweben.weiter = !TB.fz && new Set(S).size > 3; bpm = b0; TB.on = tb; o.glFehler = gl.getError();
        if (!o.takt.schlaege || !o.takt.laeuft || !o.schweben.steht || !(o.schweben.gleitet > .02) || !o.schweben.weiter || o.glFehler) throw new Error(JSON.stringify(o)); return o; }
      finally { if (MO.th) unfire('ten'); KIP.forEach((i, j) => setP(i, pv[j])); const w = VID.list.splice(alt); vClr(); setP(56, v56); for (const c of w) { mdTx(1, s => s.delete(c.id)).catch(() => {}); await kiDel(c.id); PJ.q = PJ.q.filter(q => q !== c.id); } pjPut(); if (kam) await camStart(); } }, 230000);
    await step('bewegung', async () => { // einen Regler vier Schläge lang mitschneiden, dann muss er sich von selbst bewegen
      const frei = TK.T.findIndex(q => !q), n0 = BK.n, o = {}; if (frei < 0) throw new Error('kein freier Platz'); BK.bp = Math.ceil(BK.bp); tkStart(frei); for (let i = 0; i < 24; i++) { const y = .5 + .4 * Math.sin(i / 4); setP(0, y); tkHand(0, v[0], y); await wait(90); } tkClose(); for (let i = 0; i < 80 && TK.rec; i++) await wait(100);
      const q = TK.T[frei]; if (!q) throw new Error('nichts aufgenommen'); o.laenge = +q.len.toFixed(2); o.punkte = (q.P[0] || []).length / 2; setP(0, .5); let mi = 1, ma = 0; for (let i = 0; i < 60; i++) { await wait(80); mi = Math.min(mi, tkV(0)); ma = Math.max(ma, tkV(0)); } o.spanne = +(ma - mi).toFixed(2); o.ruht = v[0]; tkStop(frei); TK.T[frei] = null; tkSave(); tkUI(); if (o.spanne < .3 || o.ruht !== .5) throw new Error(JSON.stringify(o)); return o; }, 60000);
    await step('vollbild', async () => { const w = window.__TAURI__.window.getCurrentWindow(), o = { vorher: [innerWidth, innerHeight] }; await toggleFS(); await wait(3000); o.an = await w.isFullscreen(); o.gross = [innerWidth, innerHeight]; o.bild = await shot('vollbild.png'); await toggleFS(); await wait(3000); o.aus = !(await w.isFullscreen()); return o; });
    await step('koppeln', async () => rcBase());
    await step('dauerlauf', async () => { const o = { fps: [] }, ende = Date.now() + 40000; let i = 0; while (Date.now() < ende) { i++; if (i % 8 == 0) setMode(MODES[(i / 8 | 0) % MODES.length]); if (i % 5 == 0) loadPreset(i % 8); if (i % 7 == 0) CAM.dm = (CAM.dm + 1) % 4; if (i % 11 == 0) fire('random'); if (i % 13 == 0) { aqS = [1, .7, .5][i % 3]; sizeCv(); }
        for (let k = 0; k < 20; k++) onMidi({ data: [176, 70 + (i * 3 + k) % 60, (i * 7) % 128] }); await wait(250); if (i % 16 == 0) o.fps.push(Math.round(LV.rate)); }
      aqS = 1; sizeCv(); fire('safe'); await wait(2500); o.glFehler = gl.getError(); o.gesund = [v, s, e].every(a => [...a].every(isFinite)); o.bild = await shot('nach-dauerlauf.png'); return o; }, 60000);
    await step('blackout', async () => { fire('black'); await wait(1500); const a = await shot('blackout.png'); fire('black'); await wait(1500); return { dunkel: a, wiederDa: await shot('blackout-ende.png') }; });
    // Dauerbetrieb: Uhr-Reset, stündlicher Aufnahme-Schnitt (hier nach 5 s), Techno-Spur durch die echte Audio-Kette.
    await step('uhr', async () => { tv = 3599.8; await wait(1500); if (tv > 60) throw new Error('Uhr nicht zurückgesetzt: ' + tv); return +tv.toFixed(1); });
    await step('techno', async () => {
      const ac = new AudioContext({ sampleRate: 48000 }), len = 60 / 130 * 4, b = ac.createBuffer(1, Math.round(len * 48000), 48000), d = b.getChannelData(0), beat = 60 / 130;
      for (let i = 0; i < d.length; i++) { const t = i / 48000, q = t % beat, u = t % (beat / 4), n = Math.floor(q / (beat / 4)); let x = Math.sin(6.2832 * (48 * q + 5 * (1 - Math.exp(-q * 25)))) * Math.exp(-q * 14); if (n) x += .3 * Math.sign(Math.sin(6.2832 * 52 * t)) * Math.exp(-u * 18); x += (Math.random() - .5) * .3 * Math.exp(-u * 70); d[i] = Math.max(-.98, Math.min(.98, x * 1.3)); }
      const s = ac.createBufferSource(), o = ac.createMediaStreamDestination(); s.buffer = b; s.loop = true; s.connect(o); s.start(); await ac.resume(); AUD.st = o.stream; await audToggle(); if (!AE.on) throw new Error('Audio-Reaktion startet nicht: ' + document.querySelector('#hs, .hs')?.textContent);
      await wait(11000); let k = 0, kt = AE.kT, mn = 1, mx = 0; for (let i = 0; i < 300; i++) { await wait(16); if (AE.kT !== kt) { kt = AE.kT; k++; } mn = Math.min(mn, AE.o[0]); mx = Math.max(mx, AE.o[0]); }
      const r = { bpm: +AE.bpm.toFixed(1), kicks: k, bassMin: +mn.toFixed(2), bassMax: +mx.toFixed(2) };
      if (Math.abs(r.bpm - 130) <= 2) { const an = ST.an, bis = async (f, ms) => { const t = performance.now(); while (!f() && performance.now() - t < ms) await wait(30); return f() ? Math.round(performance.now() - t) : -1; }; ST.an = 1; await bis(() => ST.hd > 5.2, 9000); s.disconnect(o); r.stille = { erkannt: await bis(() => ST.q, 7000), linie: await bis(() => ST.a >= 1, 7000) }; await wait(900); r.stille.bild = await shot('stille.png'); s.connect(o); r.stille.zurueck = await bis(() => ST.a <= 0, 5000); r.stille.glFehler = gl.getError(); ST.an = an; if (r.stille.erkannt < 0 || r.stille.linie < 0 || r.stille.zurueck < 0 || r.stille.glFehler || ST.bad) { await audToggle(); ac.close(); throw new Error(JSON.stringify(r)); } }
      await audToggle(); ac.close(); if (Math.abs(r.bpm - 130) > 2) throw new Error('Tempo falsch ' + JSON.stringify(r)); return r; }, 60000);
    // Klangskulptur: vier Gestalten, dann zerfallen lassen und wieder zusammensetzen
    await step('gestalt', async () => { const o = {}, m0 = mode, v0 = v.slice(), ob = OB.on, cs = CAM.show; OB.on = 0; CAM.show = 0; setMode(9); xf = 1; setP(73, 0);
      for (let i = 0; i < 4; i++) { setP(72, i / 3); await wait(1800); o[KGN[i]] = { hell: await shot('gestalt-' + i + '.png'), fps: Math.round(fp) }; if (i === 2) { fire('zf'); await wait(1500); o.staub = { menge: +KS.z.toFixed(2), hell: await shot('zerfall.png'), fps: Math.round(fp) }; unfire('zf'); for (let k = 0; k < 40 && KS.z > .01; k++) await wait(200); o.wiederGanz = +KS.z.toFixed(3); } }
      if (!(o.staub.menge > .95)) R.errors.push('Zerfall kommt nicht: ' + o.staub.menge); if (o.wiederGanz > .01) R.errors.push('Skulptur findet nicht zusammen: ' + o.wiederGanz); if (KS.bad) R.errors.push('Klangskulptur meldet Fehler');
      if (Object.values(o).some(q => q.hell === 0)) R.errors.push('Eine Gestalt ist schwarz'); v0.forEach((x, i) => setP(i, x)); setMode(m0); OB.on = ob; CAM.show = cs; return o; }, 60000);
    // Live-Ansicht: Klartext sagt, warum es dunkel ist, und ein Tipp hilft; Zurück macht einen Fehlgriff ungeschehen
    await step('liveHilfe', async () => { const o = {}; setLive(1, 1); await wait(700); const t = () => { lvTick(); return document.querySelector('#lvp .lwa').textContent; };
      fire('black'); o.blackout = t(); lvKlar(); o.bildDa = !LV.bk; setP(65, 0); o.master = t(); lvKlar(); o.offen = v[65] === 1; const a = v[7]; lvMerk(); setP(7, a > .5 ? .1 : .9); fire('undo'); o.zurueck = Math.abs(v[7] - a) < .001;
      const p = lvp.getBoundingClientRect(); o.passt = p.top >= 0 && lvp.scrollHeight - lvp.clientHeight <= 1; o.groesse = [innerWidth, innerHeight]; o.kleinsteTaste = Math.min(...[...lvp.querySelectorAll('.pd,.bt,#md2 button,.f')].filter(x => x.offsetWidth).map(x => x.offsetHeight)); setLive(0, 1);
      if (!/^Blackout/.test(o.blackout) || !o.bildDa || !/^Master/.test(o.master) || !o.offen || !o.zurueck) R.errors.push('Live-Hilfe: ' + JSON.stringify(o)); return o; });
    await step('einmessen', async () => { const W = 1280, H = 720, c = document.createElement('canvas'); c.width = W; c.height = H; const x = c.getContext('2d', { willReadFrequently: true }); x.fillStyle = '#d8d4cc'; x.fillRect(0, 0, W, H); x.fillStyle = '#2c3848'; x.fillRect(620, 180, 200, 260); x.fillStyle = '#5c3c2a'; x.fillRect(960, 300, 150, 420);
      const I = x.getImageData(0, 0, W, H); for (let i = 0; i < I.data.length; i += 4) { const z = (Math.random() - .5) * 14, l = 1 - .3 * ((i / 4 % W) / W - .5) ** 2; for (let k = 0; k < 3; k++) I.data[i + k] = I.data[i + k] * l + z; }
      const NX = 256, NY = 128, X = new Float32Array(NX * NY), Y = new Float32Array(NX * NY), ok = new Uint8Array(NX * NY).fill(1); for (let q = 0; q < NX * NY; q++) { const u = (q % NX + .5) / NX, v_ = ((q / NX | 0) + .5) / NY, z = u > .16 && u < .3 ? 3.8 : 4, px = (u - .5) * z, py = (v_ - .5) * .5625 * z, dx = px - .7, qx = .987 * dx + .16 * z, qz = -.16 * dx + .987 * z; X[q] = 640 + qx / qz * 1000 + (Math.random() - .5) * .6; Y[q] = 360 + (py - .2) / qz * 1000 + (Math.random() - .5) * .6; }
      const t = performance.now(), F = await flKern(I, W / H, { NX, NY, X, Y, ok }), ms = Math.round(performance.now() - t), px = P => P.map(([a, b]) => [a / W, 1 - b / H]), soll = [px([[620, 440], [820, 440], [820, 180], [620, 180]]), px([[960, 720], [1110, 720], [1110, 300], [960, 300]]), [[.16, 0], [.3, 0], [.3, 1], [.16, 1]]], o = { ms, gefunden: F.length, deckung: soll.map(P => +Math.max(0, ...F.map(f => flIou(P, f.P)[0])).toFixed(2)) }; if (o.deckung.some(q => q < .88) || F.length > 5) throw new Error(JSON.stringify(o)); return o; }, 40000);
    await step('schnitt', async () => { LV.cutMs = 5000; await recStart(); const a = REC.name; for (let i = 0; i < 120 && (REC.name === a || !REC.on); i++) await wait(100); const b = REC.name; LV.cutMs = 36e5; await wait(2500); recStop(); for (let i = 0; i < 80 && REC.on; i++) await wait(100);
      if (a === b) throw new Error('keine neue Datei'); return { a, b, gestoppt: !REC.on }; });
    const fr = n => new Promise(r => { const f = () => n-- > 0 ? requestAnimationFrame(f) : r(); f(); }); // n Bilder abwarten
    // Flächen: Fenster = Ausschnitt des Gesamtbildes, Bild-Ansicht des Editors zeigt das ganze Bild.
    await step('flaechen', async () => { const alt = JSON.stringify(surf), al = editM; surf = cleanS([{ t: 0, p: [[.1, .2], [.4, .2], [.4, .8], [.1, .8]] }, { t: 0, p: [[.6, .3], [.9, .35], [.9, .75], [.6, .7]], c: [.1, .1, .4, .5] }]); editM = 0; openEd(); tpOn = 1; edV = 1; draw(); await wait(1500); xf = 1; await fr(4);
      const hell = (c, x0, x1) => { const k = document.createElement('canvas'); k.width = 200; k.height = 100; const g = k.getContext('2d'); g.drawImage(c, 0, 0, 200, 100); const d = g.getImageData(x0, 40, x1 - x0, 20).data; let s = 0; for (let i = 0; i < d.length; i += 4) s += d[i] + d[i + 1] + d[i + 2]; return Math.round(s / d.length * 4 / 3); };
      const w = await new Promise(r => requestAnimationFrame(() => r({ flaeche: hell(cv, 30, 70), luecke: hell(cv, 90, 110), ausschnitt: hell(cv, 130, 170) }))), b = { links: hell(edc, 30, 70), mitte: hell(edc, 90, 110) }; await shot('flaechen.png'); closeEd(); tpOn = 0; surf = cleanS(JSON.parse(alt)); editM = al; saveS();
      if (w.flaeche < 20 || w.ausschnitt < 20 || w.luecke > 3 || b.mitte < 20) throw new Error('Zuordnung falsch ' + JSON.stringify({ w, b })); return { w, b }; });
    // Netz: verformte Fläche passt zur Rechnung
    const bild = () => { const k = document.createElement('canvas'); k.width = 320; k.height = 180; const g = k.getContext('2d'); g.drawImage(cv, 0, 0, 320, 180); return g.getImageData(0, 0, 320, 180).data; };
    await step('netz', async () => { const alt = JSON.stringify(surf), al = editM; closeEd(); if (!pMp.ok || !pMk.ok) throw new Error('Shader ' + pMp.ok + pMk.ok);
      tpOn = 1; surf = []; editM = 1; OB.on = 0; xf = 1; await fr(40); const F = bild(), s = cleanS([{ t: 0, p: [[.1, .12], [.85, .2], [.9, .9], [.15, .8]] }])[0]; s.lv = 1; meshTo(s, 4, 4); bulge(s, .5); surf = [s]; editM = 0; await fr(4); const B = bild(), W = warpF(s); let d = 0, e = 0, n = 0;
      const at = (A, x, y) => { const i = (Math.min(179, (1 - y) * 180 | 0) * 320 + Math.min(319, x * 320 | 0)) * 4; return [A[i], A[i + 1], A[i + 2]]; };
      for (let a = 4; a < 36; a++) for (let b = 4; b < 36; b++) { const o = W(a / 40, b / 40), r = W(a / 40, b / 40, 1), x = at(B, ...o), y = at(F, ...r), z = at(F, ...o); for (let k = 0; k < 3; k++) { d += Math.abs(x[k] - y[k]); e += Math.abs(z[k] - y[k]); } n += 3; }
      const netz = { fehler: +(d / n).toFixed(1), unverzerrt: +(e / n).toFixed(1), err: [MW.err || 0, MW.bad ? 1 : 0] }; tpOn = 0; surf = cleanS(JSON.parse(alt)); editM = al; saveS();
      if (netz.err.some(x => x) || netz.fehler > netz.unverzerrt * .6) throw new Error('Netz ' + JSON.stringify(netz)); return netz; });
    // Alle Objektarten: jede muss übersetzen und leuchten. Dabei: Wie lange steht das Bild, wenn alle auf einmal kommen?
    await step('objekte', async () => { const alt = JSON.stringify(surf), al = editM, N = OT.length; const t0 = performance.now(); for (let i = 0; i < 300 && !WQ.ok; i++) await wait(100); const warm = Math.round(performance.now() - t0), ohne = OT.filter((_, i) => !OP[i] || OP[i].st !== 2).map(q => q.n);
      surf = []; for (let k = 0; k < N; k++) { const o = shapeO(k, (k % 9 + .5) / 9, 1 - ((k / 9 | 0) + .5) / 4, .22); o.o.r = 7; o.o.mn = Math.max(.6, o.o.mn); o.lv = 1; surf.push(o); } editM = 1; OB.on = 1; OB.so = 1; let l = performance.now(), lang = 0; for (let i = 0; i < 90; i++) { await fr(1); const n = performance.now(); lang = Math.max(lang, n - l); l = n; }
      await wait(2500); await fr(1); const O = bild(), dunkel = [];
      for (let k = 0; k < N; k++) { let m = 0; const cx = 320 * (k % 9 + .5) / 9, cy = 180 * ((k / 9 | 0) + .5) / 4; for (let y = cy - 16 | 0; y < cy + 16; y++) for (let x = cx - 16 | 0; x < cx + 16; x++) { const i = (y * 320 + x) * 4; m = Math.max(m, O[i], O[i + 1], O[i + 2]); } if (m < 45) dunkel.push(OT[k].n + ' ' + m); }
      await shot('objekte.png'); const fps = Math.round(LV.rate), err = OB.err; surf = cleanS(JSON.parse(alt)); editM = al; OB.on = 0; OB.so = 0; saveS(); await fr(2);
      if (ohne.length || dunkel.length > 2 || err) throw new Error('Objekte ' + JSON.stringify({ ohne, dunkel, err })); return { arten: N, dunkel, vorgewaermtMs: warm, fertig: WQ.ok, laengstesBildBeimErscheinen: Math.round(lang), fps }; }, 60000);
    // Klangskulptur: läuft mit Ton, Spannung und Drop; der Abend lässt sich als Bild und 3D-Datei erzeugen
    await step('klang', async () => { for (let i = 0; i < 100 && KS.st != 2; i++) { ksPrg(); await wait(100); } if (KS.st != 2) throw new Error('Shader ' + KS.st); setMode(9); xf = 1; await wait(3500); const hell = await shot('klang.png'); tenOn(); await wait(1200); await shot('klang-spannung.png'); tenOff(); await wait(500); await shot('klang-drop.png');
      const n0 = KE.n, B = new Float32Array(KB); for (let j = 0; j < 300; j++) { for (let i = 0; i < KB; i++) B[i] = .4 + .4 * Math.sin(j * .11 + i * .3); keAdd(B, KE.iv); } if (KE.n < 100) throw new Error('Abend ' + n0 + ' → ' + KE.n); if (!ksEvOk()) throw new Error('Abend-Textur');
      const t0 = performance.now(), c = keImg(1500, 2000, .07, Math.PI, { zo: 1.5, ln: 3.9, cy: .13, of: .5 }), ms = Math.round(performance.now() - t0), d = c.getContext('2d').getImageData(600, 200, 300, 1400).data; let l = 0; for (let i = 0; i < d.length; i += 4) l = Math.max(l, d[i]); const stl = keStl(KE.v), dv = new DataView(stl), dr = dv.getUint32(80, true);
      const o = { hell, fps: Math.round(fp), analyse: !!KS.an, fehler: KS.bad, bildMs: ms, bildHell: l, dreiecke: dr }; keNew(); KE.v = KE; setMode(5); xf = 1; if (KS.bad || l < 60 || stl.byteLength != 84 + dr * 50) throw new Error('Klang ' + JSON.stringify(o)); return o; }, 45000);
    // Crossfader: zwei Looks gleichzeitig, Schieberegler zittert, Automatik, Aus-Schalter
    await step('crossfader', async () => { const t = SC.t; xfOn(1); setMode(5); xf = 1; SC.t = .8; xfMode(9); await wait(1800); const da = [mode, XF.m, XF.act]; XF.r = null; v[66] = .5; await wait(1500); const zwei = XF.two, hell = await shot('crossfader.png'), fps = Math.round(LV.rate);
      let min = 9, max = -9; mdCalm('selbsttest', 63, performance.now(), 1); for (let i = 0; i < 120; i++) { const y = mdCalm('selbsttest', 62 + (Math.random() * 3 | 0), performance.now(), 1); if (y != null) { min = Math.min(min, y); max = Math.max(max, y); } await wait(10); }
      xfOn(0); await wait(300); const aus = [XF.act, XF.S.filter(q => q).length]; xfOn(1); loadPreset(0); await wait(1800); const e = gl.getError(); SC.t = t; setMode(5); xfReset(); xf = 1; const o = { da, zwei, hell, fps, ruhe: [min, max], aus, fehler: e }; if (da[0] != 9 || !zwei || aus[0] || aus[1] || e || max > min) throw new Error('Crossfader ' + JSON.stringify(o)); return o; }, 30000);
    // Neu in 0.61: GIF als Clip und als Objekt auf der Bühne. Kommen alle Bilder, und ist hinterher alles wieder weg?
    await step('gif', async () => { const f = new File([Uint8Array.from(atob('R0lGODlhMAAbAIAAAAgIFP/ryCH/C05FVFNDQVBFMi4wAwEAAAAh+QQECgAAACwAAAAAMAAbAAACPoSPqcvtD6OctNprgt64g815F6iJI2laZJBWa0u9sCTPUG07eM7svOL7IYLCDKq4IBaVQubPyYMip9SqlVoAACH5BAQKAAAALAAAAAAwABsAAAJBhI+py+0Po5y02suC3riDzXkXqIkjaVpkkFZrS72wJM9QbTt4nqG87vv1QMLGrng4Ij/BZbLpZBKjzyn1is1qOwUAIfkEBAoAAAAsAAAAADAAGwAAAkGEj6nL7Q+jnLTaK4PeuIPNeReoiSNpWmSQVmtLvXCGzpFsP3je7Pzi+yWCwgOx+Kkhh8qlselMgqKII/WKzWobBQAh+QQECgAAACwAAAAAMAAbAAACPYSPqcvtD6OctNqLg964g815F6iJI2laZJBWa0u9sCTPUG07eM7svOL7IYJCA7F4FCZ/S14z9yxKp9SqqAAAIfkEBAoAAAAsAAAAADAAGwAAAj6Ej6nL7Q+jnLTai1XYPGfeeRe4iSNpWmSQVmtLvbAkz1BtO3jO7LyG+jV8wgOxCDgWlULmz8mDIqfUqjVSAAAh+QQECgAAACwAAAAAMAAbAAACP4SPqcvtD6OctNqLYdg8Z955F7iJI2laZJBWa0u9sCTPGmrfYK6HfFP7LYLCBLF4OCIBSmSz+BRGl9Sq9YooAAAh+QQECgAAACwAAAAAMAAbAAACPoSPqcvtD6OctNqLbdg8Z955F7iJI2lqaEqRAduucOTOUm1DeO7sPOP7KYJCBLFoOCKVRabQ+YMip9Sq1VAAACH5BAQKAAAALAAAAAAwABsAAAJBhI+py+0Po5y02ovzCbxr3HmfFXIjWZ5VGagU605wHM30Y99Nri98n/gBN6mhr2gMIpPEEFPpfDZFUoCwis1qLwUAOw=='), c => c.charCodeAt(0))], 'st.gif', { type: 'image/gif' }), alt = VID.list.length, v56 = v[56], kam = CAM.on, o = {}, sf = JSON.stringify(surf), ob = OB.on; if (kam) camStop(1);
      const zahl = async (e, ms) => { const S = new Set(), t = performance.now(); while (performance.now() - t < ms) { if (!MAC) gfTick(); if (e().gf) S.add(e().gf.i); await wait(25); } return S.size; }; await wait(500); o.fps = Math.round(LV.rate);
      try { setMode(5); xf = 1; await addVids([f]); setP(56, .9); for (let i = 0; i < 80 && !(VID.ready && VID.el.gf); i++) await wait(100); if (!VID.el.gf) throw new Error('GIF läuft nicht: ' + stEl.textContent); o.clip = [await zahl(() => VID.el, 1800), VID.el.gf.n]; o.hell = await shot('gif.png');
        const id = await mdAdd([f]); zhLeg([id], {}); for (let i = 0; i < 80 && !(MD.A.get(id) && MD.A.get(id).ok); i++) await wait(100); const m = MD.A.get(id); if (!m || !m.ok) throw new Error('GIF erscheint nicht als Objekt'); o.objekt = [await zahl(() => m.el || {}, 1800), surf.length]; closeEd(); await wait(300); o.hellObjekt = await shot('gif-objekt.png'); o.glFehler = gl.getError();
        if (o.clip[0] < 7 || o.objekt[0] < 7 || o.glFehler) throw new Error(JSON.stringify(o)); return o; }
      finally { surf = cleanS(JSON.parse(sf)); OB.on = ob; saveS(); for (const c of VID.list.splice(alt)) { mdTx(1, s => s.delete(c.id)).catch(() => {}); PJ.q = PJ.q.filter(q => q !== c.id); } vClr(); setP(56, v56); pjPut(); if (kam) await camStart(); } }, 40000);
    // Zerfall über acht Takte: beginnt von selbst, frisst sich langsam hinein, ist zur nächsten Runde wieder ganz
    await step('zerfallLang', async () => { const o = {}, b0 = bpm, v0 = v.slice(), m0 = mode, S = [], t0 = performance.now(); let b; KS.z = KS.zl = KS.zw = 0; KS.zn = 1e9; setMode(9); xf = 1; bpm = 240; setP(72, 2 / 3); setP(73, .9); setP(74, 1 / 3);
      while (performance.now() - t0 < 30000) { S.push([+((performance.now() - t0) / 1000).toFixed(1), KS.z]); if (!b && KS.z > .5) b = await shot('zerfall-lang.png'); if (KS.z > .9) o.da = 1; if (o.da && KS.z < .02) break; await wait(80); }
      const an = S.find(q => q[1] > .02) || [0], voll = S.find(q => q[0] > an[0] && q[1] > .9) || [0], ganz = S.find(q => q[0] > voll[0] && q[1] < .02) || [0]; o.sekunden = [an[0], voll[0], ganz[0]]; o.hell = b; o.takte = [0, 1 / 3, 2 / 3, 1].map(ksDa); o.fps = Math.round(fp); o.messungen = S.length;
      bpm = b0; v0.forEach((x, i) => setP(i, x)); setMode(m0); if (!an[0] || voll[0] - an[0] < 1.5 || ganz[0] - an[0] < 5 || ganz[0] - an[0] > 9 || !b || o.takte + '' !== '4,8,16,32') throw new Error(JSON.stringify(o)); return o; }, 40000);
    // Evolve: bewegt sich, wechselt den Look auf Wunsch, misst die Helligkeit und steht still, wenn es aus ist
    await step('evolve', async () => { const o = {}, v0 = v.slice(), m0 = mode; setMode(9); xf = 1; setP(38, .9); await wait(400); if (!evo) fire('evo'); await wait(1500); fire('evn'); const n = MI.n; await wait(5000); const a = DI.nm, w = v.slice(); fire('evn'); await wait(9000);
      o.look = a; o.bewegt = v.filter((x, i) => Math.abs(x - w[i]) > .002).length; o.messungen = MI.n - n; o.helligkeit = +MI.lum.toFixed(3); o.weiter = DI.nm; o.anzeige = rgZeile(); o.hell = await shot('evolve.png'); o.fps = Math.round(fp);
      fire('evo'); await wait(400); const z = v.slice(); await wait(1500); o.ruht = !evo && v.every((x, i) => x === z[i]); v0.forEach((x, i) => setP(i, x)); setMode(m0); xfReset(); xf = 1; if (!a || o.weiter === a || !o.bewegt || o.messungen < 3 || !o.ruht || o.hell < .5) throw new Error(JSON.stringify(o)); return o; }, 40000);
    // Nachgebautes Launchpad: erkannt, gezeichnet, eigene Farbe kommt mit allen drei Farbwerten an, Taste wirkt
    await step('pult', async () => { const o = {}, c0 = CTL.col.lpm; CTL.col.lpm = { ...(c0 || {}), n81: ['#ff8000', 1] }; const q = inv('selftest_launchpad', { pad: 82 }), l = document.documentElement; let d; for (let i = 0; i < 50 && !d; i++) { await wait(100); d = CTL.D.get('lpm'); } if (!d) throw new Error('Launchpad nicht erkannt: ' + CTL.names);
      await wait(600); mdShow(d, 'n81'); await wait(500); o.pult = !!PU.el; o.tasten = PU.el ? PU.el.querySelectorAll('.pus [data-k]').length : 0; puZu(); goScene(0); await wait(300); o.vorher = curP; const L = (await q).map(m => m.map(x => x.toString(16).padStart(2, '0')).join(' ')); o.nachher = curP;
      o.anmeldung = L.some(x => x.startsWith('f0 00 20 29 02 0d 0e 01')); const F = L.filter(x => x.startsWith('f0 00 20 29 02 0d 03')); o.farbPakete = F.length; const i = F.map(x => x.indexOf(' 03 51 ')).findIndex(j => j > 0); o.farbe = i < 0 ? '' : F[i].substr(F[i].indexOf(' 03 51 ') + 7, 8); await wait(2500); o.abgezogen = !CTL.D.has('lpm');
      if (c0) CTL.col.lpm = c0; else delete CTL.col.lpm; if (!o.pult || o.tasten < 70 || !o.anmeldung || !o.farbe || o.nachher !== 1 || !o.abgezogen) throw new Error(JSON.stringify(o)); return o; }, 30000);
    // Mauszeiger: über dem Bild unsichtbar, über dem Kontrollfenster nicht. Gefragt wird macOS selbst
    await step('zeiger', async () => { const o = {}, hin = (l, x, y) => inv('selftest_mouse', { label: l, x, y }), L = async () => { await wait(500); const q = (await inv('selftest_lock')).system || {}; return [q.zeiger_weg, q.zeiger_sichtbar, ...(q.maus || []).map(Math.round)]; };
      ZG.n = 0; o.gesetzt = await hin('main', .5, .5); await RLT.zeiger(0); o.normal = await L(); await RLT.zeiger(1); o.ueberDemBild = await L(); await RLT.zeiger(0); o.wiederDa = await L();
      await openWin(false); await wait(2000); await hin('ui-', .4, .5); await RLT.zeiger(1); o.ueberDerBedienung = await L(); await RLT.zeiger(2); o.gesperrt = await L(); await RLT.zeiger(0); o.zuletzt = await L(); if (pw) pw.close(); await wait(1500);
      const weg = [o.normal, o.ueberDemBild, o.wiederDa, o.ueberDerBedienung, o.gesperrt, o.zuletzt].map(q => q[0]).join(); if (weg !== 'false,true,false,false,true,false') throw new Error(JSON.stringify(o)); return o; }, 30000);
    // Sperre: Code festlegen, Beenden und Schließen wirken nicht, falscher Code öffnet nicht, richtiger schon, und macOS ist danach wie vorher
    await step('sperre', async () => { const o = {}, L = () => inv('selftest_lock'), T = t => { for (const k of [].concat(t)) (pw && !pw.closed ? pw : window).dispatchEvent(new KeyboardEvent('keydown', { key: k, bubbles: true, cancelable: true })); }, gr = q => (q.fenster.find(w => w.name === 'main') || {}).groesse + '';
      o.kann = await RLT.bioKann(); o.akku = await RLT.akku(); o.schirme = await RLT.schirme(); const vor = await L(), c0 = SP.c, ein = o.schirme.anzahl < 2, F = []; const muss = (n, x) => { o[n] = x; if (!x) F.push(n); }; SP.c = null; spNeu(1); T([...'1357', 'Enter', ...'1357', 'Enter']);
      try { muss('festgelegt', !!SP.c && SP.on === 1 && !SP.neu); await wait(3500); const zu = await L(); o.zu = zu; muss('macosZu', !MAC || zu.system.alles); muss('fuelltBildschirm', !MAC || gr(zu) === zu.bildschirm + ''); o.bild = await shot('sperre.png');
        const f0 = LV.frT, m0 = mode; await inv('selftest_quit'); await inv('selftest_close_main'); T(['b', 'Escape', '3', 'Escape']); await wait(1500); const da = await L(); muss('haelt', da.zu && gr(da) === gr(zu) && mode === m0 && !LV.bk && SP.on === 1); muss('laeuftWeiter', LV.frT - f0 > 1000);
        T([...'9999']); await wait(200); muss('falscherCode', SP.on === 1 && SP.f === 1); T([...'1357']); await wait(3000); const auf = await L(); o.auf = auf; muss('offen', !SP.on && !auf.zu); muss('macosWieVorher', !MAC || auf.system.schalter === vor.system.schalter && gr(auf) === gr(vor));
        // Bild im Vollbild von macOS, wie auf dem Beamer
        await toggleFS(); await wait(3000); spAn(); await wait(3000); const v1 = await L(); o.vollbild = v1.system; muss('vollbildZu', !MAC || v1.system.alles && v1.fenster.some(w => w.name === 'main' && w.vollbild)); spAuf('Selbsttest'); await wait(2000); const v2 = await L(); muss('vollbildBleibt', !MAC || !v2.system.alles && v2.fenster.some(w => w.name === 'main' && w.vollbild)); await toggleFS(); await wait(3000);
        // Mit Kontrollfenster: Bei einem Bildschirm kommt es ins Bild zurück, bei zweien liegt darüber die Uhr
        await openWin(false); await wait(2000); spAn(); await wait(3000); o.mitFenster = (await L()).fenster; muss('uhrNieAufDemBild', ein ? !pw && ui.ownerDocument === document : !!pw && !!pw.document.querySelector('#sp.voll')); spAuf('Selbsttest'); await wait(3000); muss('fensterWieder', !MAC || !!pw && !pw.closed && ui.ownerDocument === pw.document); if (pw) pw.close(); await wait(1500);
        muss('zuletztFrei', !(await L()).zu); } finally { if (SP.on) spAuf('Selbsttest'); SP.c = c0; spSich(); }
      if (F.length) throw new Error(F.join(', ') + ' ' + JSON.stringify(o)); return o; }, 70000);
    // Der eingebaute Stresstest in halber Länge
    await step('stresstest', async () => { LV.live = 0; const o = await strRun(1, .5, 1); if (!o) throw new Error('nicht gelaufen'); if (o.er) throw new Error(o.er + ' Fehler'); return { groesse: o.w, teile: o.L.map(q => q.n + ' ' + q.f.toFixed(0) + ' fps, längstes ' + q.x.toFixed(0) + ' ms' + (q.g ? ', Grafik ' + q.g.toFixed(1) : '')) }; }, 70000);
    await step('updateAnzeige', async () => { const t = document.querySelector('.upb').previousElementSibling.textContent; if (!/^Version \d/.test(t)) throw new Error(t); return t; });
    if (NUR) { R.protokoll = LV.log.slice(-25); R.fertig = true; await flush(); return inv('app_quit'); }
    // Zum Schluss: Web-Prozess während einer Aufnahme abschießen. Weiter geht es in nachAbsturz().
    await flush(); setMode(3); setP(5, .22); setLive(1, 1); await wait(800); R.liveModus = { an: LV.live, leiste: getComputedStyle(lvp).display, interfaceWeg: getComputedStyle(ui).display === 'none' }; await recStart(); await wait(4500); R.absturzDatei = REC.name;
    localStorage['st-alt'] = JSON.stringify({ t: Date.now(), rec: REC.name, R }); await wait(500); await inv('selftest_kill_web');
  });
})();
