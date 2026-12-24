// Selbsttest der Desktop-App (nur Feature „selftest“).
(() => {
  if (window.top !== window || location.href === 'about:blank' || window.__st) return; window.__st = 1;
  const R = { errors: [] }, inv = (...a) => window.__TAURI__.core.invoke(...a), wait = ms => new Promise(r => setTimeout(r, ms));
  const ce = console.error; console.error = (...a) => { R.errors.push(a.map(String).join(' ').slice(0, 400)); ce.apply(console, a); };
  addEventListener('error', e => R.errors.push('error: ' + e.message + ' @' + e.lineno));
  addEventListener('unhandledrejection', e => R.errors.push('rejection: ' + String(e.reason && e.reason.message || e.reason)));
  const save = (name, bytes) => inv('selftest_save', bytes, { headers: { 'x-name': name } });
  const flush = () => save('report.json', new TextEncoder().encode(JSON.stringify(R, null, 1)));
  const limit = (p, ms) => Promise.race([p, wait(ms).then(() => { throw new Error('Zeitüberschreitung'); })]);
  const step = async (n, f, ms = 30000) => { try { R[n] = await limit(f(), ms) ?? 'ok'; } catch (e) { R[n] = 'FEHLER ' + (e && (e.name + ': ' + e.message) || e); } await flush(); };
  const shot = name => new Promise((ok, no) => requestAnimationFrame(() => { // läuft im selben Bild nach dem Zeichnen
    const c = document.createElement('canvas'); c.width = 960; c.height = Math.round(960 * cv.height / cv.width);
    const x = c.getContext('2d'); x.drawImage(cv, 0, 0, c.width, c.height);
    const d = x.getImageData(0, 0, c.width, c.height).data; let s = 0; for (let i = 0; i < d.length; i += 4) s += d[i] + d[i + 1] + d[i + 2];
    c.toBlob(async b => { try { await save(name, new Uint8Array(await b.arrayBuffer())); ok(+(s / d.length * 4 / 3).toFixed(2)); } catch (e) { no(e); } }, 'image/png');
  }));
  // Teil 2 (nach dem absichtlich herbeigeführten Absturz): Kommt alles von selbst zurück?
  const nachAbsturz = async () => {
    const alt = JSON.parse(localStorage['st-alt']); Object.assign(R, alt.R); const n = R.errors; R.errors = []; localStorage.removeItem('st-alt');
    await step('nachAbsturz', async () => { for (let i = 0; i < 60 && !REC.on; i++) await wait(200); await wait(3000);
      const zurueck = mode === 3 && Math.abs(v[5] - .22) < .001 && LV.lock === 1 && LV.live === 1 && !!REC.on && REC.name !== alt.rec; R.allesZurueck = zurueck;
      return { sekundenBisHier: +((Date.now() - alt.t) / 1000).toFixed(1), modus: MN[mode], speed: v[5], sperre: LV.lock, live: LV.live, aufnahmeLaeuft: !!REC.on, neueDatei: REC.name !== alt.rec, frei: LV.free, bild: await shot('nach-absturz.png') }; });
    R.fehlerVorher = n; setLive(0, 1); await wait(1200); R.protokoll = LV.log.slice(-25); R.fertig = true; R.schliessenDatei = REC.name; await flush();
    await inv('selftest_close_main'); // Fenster während laufender Aufnahme schließen
  };
  addEventListener('load', async () => {
    await wait(2500);
    if (localStorage['st-alt']) return nachAbsturz();
    LV.aq = 0; // Messungen mit fester Auflösung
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
    await step('presetExport', async () => { await inv('save_bytes', new TextEncoder().encode('ok'), { headers: { 'x-path': encodeURIComponent('/tmp/ripple preset ü.json') } }); });
    await step('midi', async () => { const a = await navigator.requestMIDIAccess(), names = () => [...a.inputs.values()].map(i => i.name), o = { vorher: names() }, got = []; const old = onMidi;
      const p = inv('selftest_midi'); let port; for (let i = 0; i < 38 && !port; i++) { await wait(100); port = [...a.inputs.values()].find(x => x.name.includes('Selbsttest')); }
      o.angesteckt = names(); if (port) port.addEventListener('midimessage', e => got.push([...e.data])); await p; o.empfangen = got; await wait(3000); o.abgezogen = names(); return o; });
    await step('interfaceFenster', async () => { const o = {}; await openWin(false); await wait(2000); o.fenster = await inv('selftest_windows'); o.imFenster = !!pw && ui.ownerDocument === pw.document; o.groesse = pw && [pw.innerWidth, pw.innerHeight];
      await inv('selftest_close_ui'); await wait(1500); o.danach = await inv('selftest_windows'); o.zurueck = ui.ownerDocument === document && !pw;
      await openWin(true); await wait(1500); o.nochmal = !!pw && ui.ownerDocument === pw.document; if (pw) { pw.close(); await wait(1500); } o.nachClose = await inv('selftest_windows'); await inv('ui_destroy'); await wait(500); return o; });
    await step('vollbild', async () => { const w = window.__TAURI__.window.getCurrentWindow(), o = { vorher: [innerWidth, innerHeight] }; await toggleFS(); await wait(3000); o.an = await w.isFullscreen(); o.gross = [innerWidth, innerHeight]; o.bild = await shot('vollbild.png'); await toggleFS(); await wait(3000); o.aus = !(await w.isFullscreen()); return o; });
    await step('koppeln', async () => rcBase());
    await step('dauerlauf', async () => { const o = { fps: [] }, ende = Date.now() + 40000; let i = 0; while (Date.now() < ende) { i++; if (i % 8 == 0) setMode(MODES[(i / 8 | 0) % 7]); if (i % 5 == 0) loadPreset(i % 8); if (i % 7 == 0) CAM.dm = (CAM.dm + 1) % 4; if (i % 11 == 0) fire('random'); if (i % 13 == 0) { aqS = [1, .7, .5][i % 3]; sizeCv(); }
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
      const r = { bpm: +AE.bpm.toFixed(1), kicks: k, bassMin: +mn.toFixed(2), bassMax: +mx.toFixed(2) }; await audToggle(); ac.close(); if (Math.abs(r.bpm - 130) > 2) throw new Error('Tempo falsch ' + JSON.stringify(r)); return r; });
    await step('schnitt', async () => { LV.cutMs = 5000; await recStart(); const a = REC.name; for (let i = 0; i < 120 && (REC.name === a || !REC.on); i++) await wait(100); const b = REC.name; LV.cutMs = 36e5; await wait(2500); recStop(); for (let i = 0; i < 80 && REC.on; i++) await wait(100);
      if (a === b) throw new Error('keine neue Datei'); return { a, b, gestoppt: !REC.on }; });
    // Flächen: Fenster = Ausschnitt des Gesamtbildes, Bild-Ansicht des Editors zeigt das ganze Bild.
    await step('flaechen', async () => { const alt = JSON.stringify(surf), al = editM; surf = [{ t: 0, p: [[.1, .2], [.4, .2], [.4, .8], [.1, .8]] }, { t: 0, p: [[.6, .3], [.9, .35], [.9, .75], [.6, .7]], c: [.1, .1, .4, .5] }]; editM = 0; openEd(); tpOn = 1; edV = 1; draw(); await wait(1500);
      const hell = (c, x0, x1) => { const k = document.createElement('canvas'); k.width = 200; k.height = 100; const g = k.getContext('2d'); g.drawImage(c, 0, 0, 200, 100); const d = g.getImageData(x0, 40, x1 - x0, 20).data; let s = 0; for (let i = 0; i < d.length; i += 4) s += d[i] + d[i + 1] + d[i + 2]; return Math.round(s / d.length * 4 / 3); };
      const w = await new Promise(r => requestAnimationFrame(() => r({ flaeche: hell(cv, 30, 70), luecke: hell(cv, 90, 110), ausschnitt: hell(cv, 130, 170) }))), b = { links: hell(edc, 30, 70), mitte: hell(edc, 90, 110) }; await shot('flaechen.png'); closeEd(); surf = JSON.parse(alt); editM = al; saveS();
      if (w.flaeche < 20 || w.ausschnitt < 20 || w.luecke > 3 || b.mitte < 20) throw new Error('Zuordnung falsch ' + JSON.stringify({ w, b })); return { w, b }; });
    // Zum Schluss: Web-Prozess während einer Aufnahme abschießen. Weiter geht es in nachAbsturz().
    await flush(); setMode(3); setP(5, .22); setLive(1, 1); await wait(800); R.liveModus = { an: LV.live, leiste: getComputedStyle(lvp).display, interfaceWeg: getComputedStyle(ui).display === 'none' }; await recStart(); await wait(4500); R.absturzDatei = REC.name;
    localStorage['st-alt'] = JSON.stringify({ t: Date.now(), rec: REC.name, R }); await wait(500); await inv('selftest_kill_web');
  });
})();
