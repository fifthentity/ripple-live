Third-party libraries, bundled so that nothing is loaded from other servers:

- `qrcode.js` — QR Code Generator for JavaScript 2.0.4, (c) Kazuhiko Arase, MIT license (see file header).
- `jsQR.js` — jsQR 1.4.0, (c) Cosmo Wolfe, Apache License 2.0 (see `jsQR-LICENSE.txt`). Loaded only when the Mac scans a QR code with its camera and the browser has no built-in BarcodeDetector.
- `ki/` — depth estimation and style painting for clips, runs entirely on this machine. Loaded only when used. Origins and licenses: `ki/README.md`.

Data computed into `index.html`:

- Brain lines (mode Encephalon): derived from the ICBM 152 nonlinear symmetric template 2009a. Copyright (C) 1993–2004 Louis Collins, McConnell Brain Imaging Centre, Montreal Neurological Institute, McGill University. Permission to use, copy, modify, and distribute this software and its documentation for any purpose and without fee is hereby granted, provided that the above copyright notice appear in all copies. The authors and McGill University make no representations about the suitability of this software for any purpose. It is provided "as is" without express or implied warranty. https://www.mcgill.ca/bic/icbm152-152-nonlinear-atlases-version-2009
- DNA: base geometry after Olson et al. 2001 (standard reference frame) and Arnott & Hukins (B-DNA fibre model).
