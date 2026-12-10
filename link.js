// Ripple Link: direct WebRTC data connection between Mac (host) and iPad (remote) on the local network.
// No server is involved: the two devices swap a short pairing code (QR code or copy & paste),
// then all traffic flows device to device. No STUN/TURN servers are used, so nothing leaves the network.
const RL={
 RTC:{iceServers:[]},
 gather(pc){return new Promise(r=>{if(pc.iceGatheringState=='complete')return r();const t=setTimeout(r,3000);
  pc.addEventListener('icegatheringstatechange',()=>{if(pc.iceGatheringState=='complete'){clearTimeout(t);r()}})})},
 b64(u){return btoa(String.fromCharCode(...u)).replace(/\+/g,'-').replace(/\//g,'_').replace(/=+$/,'')},
 unb64(s){s=s.replace(/-/g,'+').replace(/_/g,'/');return Uint8Array.from(atob(s+'==='.slice((s.length+3)%4)),c=>c.charCodeAt(0))},
 // Compact code: type|ufrag|pwd|fingerprint|setup|candidates
 pack(type,sdp){const g=k=>((sdp.match(new RegExp('a='+k+':(.*)'))||[])[1]||'').trim();
  const fp=(g('fingerprint').split(' ')[1]||'').split(':').map(h=>parseInt(h,16));
  const su={actpass:'x',active:'a',passive:'p'}[g('setup')]||'x',seen=new Set(),cs=[];
  for(const m of sdp.matchAll(/a=candidate:\S+ \d+ udp \d+ (\S+) (\d+) typ (host|srflx|prflx)/gi)){const k=m[1]+'~'+m[2];if(seen.has(k))continue;seen.add(k);cs.push(k+'~'+m[3][0])}
  return [type=='offer'?'o':'a',g('ice-ufrag'),g('ice-pwd'),RL.b64(fp),su,cs.join(',')].join('|')},
 unpack(code){const p=code.trim().split('|');if(p.length<6||!/^[oa]$/.test(p[0]))throw new Error('Ungültiger Code');
  const[t,uf,pw,fb,su,cs]=p,fp=[...RL.unb64(fb)].map(x=>x.toString(16).padStart(2,'0').toUpperCase()).join(':');
  const L=['v=0','o=- '+Date.now()+' 2 IN IP4 127.0.0.1','s=-','t=0 0','a=group:BUNDLE 0','a=msid-semantic: WMS',
   'm=application 9 UDP/DTLS/SCTP webrtc-datachannel','c=IN IP4 0.0.0.0','a=ice-ufrag:'+uf,'a=ice-pwd:'+pw,'a=ice-options:trickle',
   'a=fingerprint:sha-256 '+fp,'a=setup:'+({x:'actpass',a:'active',p:'passive'}[su]||'actpass'),'a=mid:0','a=sctp-port:5000','a=max-message-size:262144'];
  (cs?cs.split(','):[]).forEach((c,i)=>{const[ad,po,ty]=c.split('~');const typ={h:'host',s:'srflx',p:'prflx'}[ty]||'host';
   L.push('a=candidate:'+(i+1)+' 1 udp '+(2122260223-i*256)+' '+ad+' '+po+' typ '+typ+(typ=='host'?'':' raddr 0.0.0.0 rport 0'))});
  return{type:t=='o'?'offer':'answer',sdp:L.join('\r\n')+'\r\n'}},
 qrSvg(text,l){const q=qrcode(0,l||'M');q.addData(text);q.make();return q.createSvgTag({cellSize:4,margin:3,scalable:true})},
 extract(s){s=(s||'').trim();const m=s.match(/[#&?]c=([^&\s]+)/);if(m)s=decodeURIComponent(m[1]);const k=s.match(/[oa]\|[^\s]+/);return k?k[0]:s}
};
