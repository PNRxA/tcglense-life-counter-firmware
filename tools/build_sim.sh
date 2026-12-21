#!/usr/bin/env bash
# Build tools/sim (lifesim) on the host from the same lib/tcgd_core the
# firmware uses. Needs a C++17 compiler and PlatformIO (only to fetch the
# pinned ArduinoJson into .pio/libdeps/native). Output: .pio/sim/lifesim
set -euo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$ROOT"
AJ=.pio/libdeps/native/ArduinoJson/src
if [[ ! -f "$AJ/ArduinoJson.h" ]]; then
  pio pkg install -e native >/dev/null
fi
OUT=.pio/sim
mkdir -p "$OUT"
CXX="${CXX:-c++}"
CC="${CC:-cc}"
"$CC" -O2 -c lib/qrcodegen/src/qrcodegen.c -Ilib/qrcodegen/src -o "$OUT/qrcodegen.o"
"$CXX" -std=gnu++17 -O2 -Wall -Wextra -pthread -DTCGD_FIRMWARE_VERSION='"0.1.0-sim"' \
  -Ilib/tcgd_core/src -Ilib/qrcodegen/src -I"$AJ" -Itools/sim \
  lib/tcgd_core/src/*.cpp tools/sim/*.cpp "$OUT/qrcodegen.o" -o "$OUT/lifesim"
echo "$OUT/lifesim"
