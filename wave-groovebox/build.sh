#!/usr/bin/env bash
# Baut Engine-Tests (PC) und den Browser-Emulator (WebAssembly).
# Benötigt: clang/clang++ (>= 15) mit wasm32-Target, wasm-ld, g++, python3.
set -euo pipefail
cd "$(dirname "$0")"
mkdir -p build emulator/dist

echo "== Engine: C++98-Prüfung (Kompatibilität mit GCC 4.4 aus dem bada SDK)"
g++ -std=c++98 -pedantic -Wall -Wextra -fsyntax-only engine/wg_engine.cpp engine/wg_api.cpp

echo "== Engine: ARMv7/Cortex-A8 (freestanding, nur kompilieren)"
clang++ --target=armv7a-none-eabihf -mcpu=cortex-a8 -mfpu=neon -ffreestanding \
  -fno-exceptions -fno-rtti -std=c++98 -O2 -Wall -c engine/wg_engine.cpp -o build/wg_engine_arm.o

echo "== Host-Test"
g++ -O2 -Wall -o build/wg_host_test host/wg_host_test.cpp engine/wg_engine.cpp
./build/wg_host_test build

echo "== WebAssembly"
clang++ --target=wasm32 -O2 -std=c++98 -ffreestanding -nostdlib -fno-exceptions -fno-rtti \
  -fvisibility=hidden -mbulk-memory -mnontrapping-fptoint \
  -Wl,--no-entry -Wl,--export-dynamic -Wl,--strip-all \
  -o build/wg_engine.wasm engine/wg_engine.cpp engine/wg_api.cpp
ls -l build/wg_engine.wasm

echo "== Emulator zusammenbauen (eine einzige HTML-Datei)"
python3 - <<'EOF'
import base64
src = open('emulator/index.src.html', encoding='utf-8').read()
b64 = base64.b64encode(open('build/wg_engine.wasm', 'rb').read()).decode()
assert '__WG_WASM_BASE64__' in src
open('emulator/dist/index.html', 'w', encoding='utf-8').write(src.replace('__WG_WASM_BASE64__', b64))
print('emulator/dist/index.html', len(b64), 'Bytes WASM (base64)')
EOF
