// Offline cache: app files only. Videos are never cached or sent anywhere; they stay on the device.
// Die KI-Dateien (etwa 46 MB) kommen erst bei Gebrauch und bleiben dann, auch über App-Updates hinweg
const K='ripple-ki-1',C='ripple-v62',F=['./','index.html','remote.html','link.js','tauri-bridge.js','lib/qrcode.js','lib/jsQR.js','manifest-remote.webmanifest','manifest.webmanifest','icon-180.png','icon-192.png','icon-512.png'];
let bad=0;
self.addEventListener('install',e=>{e.waitUntil(caches.open(C).then(c=>c.addAll(F)));self.skipWaiting()});
self.addEventListener('activate',e=>{e.waitUntil(caches.keys().then(k=>Promise.all(k.filter(x=>x!=C&&x!=K).map(x=>caches.delete(x)))).then(()=>self.clients.claim()))});
self.addEventListener('fetch',e=>{const r=e.request;if(r.method!='GET'||new URL(r.url).origin!=location.origin)return;
 if(/\/lib\/ki\/.*\.(js|wasm|onnx)$/.test(r.url))return e.respondWith(caches.open(K).then(async c=>await c.match(r)||fetch(r).then(x=>{if(x.ok)e.waitUntil(c.put(r,x.clone()));return x})));
 // Schlechtes WLAN am Spielort darf den Start nicht aufhalten: nach 1,5 s zählt die gespeicherte Version.
 const hit=()=>caches.match(r,{ignoreSearch:true}).then(m=>m||(r.mode=='navigate'?caches.match('index.html'):undefined));
 const net=fetch(r).then(res=>{if(res.ok){const cp=res.clone();e.waitUntil(caches.open(C).then(c=>c.put(r,cp)))}return res});
 const slow=Date.now()-bad<30000;// eben erst zu langsam gewesen: gar nicht mehr warten
 e.respondWith(Promise.race([net.catch(()=>null),new Promise(k=>setTimeout(()=>{if(!slow)bad=Date.now();k(null)},slow?50:1500))]).then(res=>res||hit().then(m=>m||net)));
 e.waitUntil(net.catch(()=>{}))});
