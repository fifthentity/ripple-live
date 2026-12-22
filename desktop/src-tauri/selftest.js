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
  addEventListener('load', async () => {
    await wait(2500);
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
    R.fertig = true; await flush();
    // Zum Schluss: Fenster während einer laufenden Aufnahme schließen – die Datei muss trotzdem heil sein.
    await recStart(); await wait(4500); R.schliessenDatei = REC.name; await flush(); await inv('selftest_close_main');
  });
})();
