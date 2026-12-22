// Offline cache: app files only. Videos are never cached or sent anywhere; they stay on the device.
<<<<<<< HEAD
const C='ripple-v44',F=['./','index.html','remote.html','link.js','tauri-bridge.js','lib/qrcode.js','lib/jsQR.js','manifest-remote.webmanifest','manifest.webmanifest','icon-180.png','icon-192.png','icon-512.png'];
=======
const C='ripple-v45',F=['./','index.html','remote.html','link.js','lib/qrcode.js','lib/jsQR.js','manifest-remote.webmanifest','manifest.webmanifest','icon-180.png','icon-192.png','icon-512.png'];
>>>>>>> main
self.addEventListener('install',e=>{e.waitUntil(caches.open(C).then(c=>c.addAll(F)));self.skipWaiting()});
self.addEventListener('activate',e=>{e.waitUntil(caches.keys().then(k=>Promise.all(k.filter(x=>x!=C).map(x=>caches.delete(x)))).then(()=>self.clients.claim()))});
self.addEventListener('fetch',e=>{const r=e.request;if(r.method!='GET'||new URL(r.url).origin!=location.origin)return;
 e.respondWith(fetch(r).then(res=>{if(res.ok){const cp=res.clone();caches.open(C).then(c=>c.put(r,cp))}return res}).catch(()=>caches.match(r,{ignoreSearch:true}).then(m=>m||caches.match('index.html'))))});
