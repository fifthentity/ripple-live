# Tiefe & Traum

Alles in diesem Ordner läuft auf dem Rechner, auf dem Ripple Live läuft. Kein Bild verlässt ihn.
Geladen wird erst, wenn du einen der Regler Himmel, Nebel, Lichtwelle oder Traum benutzt.

| Datei | Was | Herkunft | Lizenz |
| --- | --- | --- | --- |
| `ki.js`, `ort.wasm` | führt die Netze aus | ONNX Runtime Web 1.31.1, © Microsoft Corporation, mit einem kleinen eigenen Arbeiter am Ende von `ki.js` | MIT, siehe `LICENSE-onnxruntime.txt` |
| `tiefe.onnx` | misst, was nah und was fern ist | Depth Anything V2 Small, © Lihe Yang u. a., als ONNX exportiert und für die Eingabe 392 × 224 angepasst | Apache 2.0, siehe `../jsQR-LICENSE.txt` (gleicher Lizenztext) |
| `stil-lesen.onnx`, `stil-malen.onnx` | lesen einen Mal-Stil und malen Bilder darin neu | Magenta „Arbitrary Image Stylization“, © Google, nach ONNX umgewandelt | Apache 2.0, siehe `../jsQR-LICENSE.txt` (gleicher Lizenztext) |
| `stile.json` | die mitgelieferten Stile als je 100 Zahlen und ein kleines Vorschaubild | Neon, Ölfilm, Tiefsee, Mondlicht und Abendrot stammen aus Ripple Live. Hokusai, Van Gogh und Kandinsky beruhen auf gemeinfreien Gemälden | gemeinfrei |
