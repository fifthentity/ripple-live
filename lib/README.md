Third-party libraries, bundled so that nothing is loaded from other servers:

- `qrcode.js` — QR Code Generator for JavaScript 2.0.4, (c) Kazuhiko Arase, MIT license (see file header).
- `jsQR.js` — jsQR 1.4.0, (c) Cosmo Wolfe, Apache License 2.0 (see `jsQR-LICENSE.txt`). Loaded only when the Mac scans a QR code with its camera and the browser has no built-in BarcodeDetector.
- `ki/` — depth estimation and style painting for clips, runs entirely on this machine. Loaded only when used. Origins and licenses: `ki/README.md`.
