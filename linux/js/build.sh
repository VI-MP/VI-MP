#!/bin/sh
set -eu
V8=${1:?usage: build.sh <v8 checkout with out/linux-x64> <output folder>}
OUT=${2:?usage: build.sh <v8 checkout with out/linux-x64> <output folder>}
HERE=$(cd "$(dirname "$0")" && pwd)
REPO=$(cd "$HERE/../.." && pwd)
LIBS=$V8/out/linux-x64
GEN=$(mktemp -d)
trap 'rm -rf "$GEN"' EXIT
embed() {
    printf '#pragma once\nstatic const char %s[] = R"VIMPLUA(' "$3" > "$GEN/$2.h"
    cat "$1" >> "$GEN/$2.h"
    printf ')VIMPLUA";\n' >> "$GEN/$2.h"
}
embed "$REPO/server/src/js_api.js" js_api_js kJsApi
embed "$REPO/client/js_client.js" js_client_js kJsClient
mkdir -p "$OUT"
g++ -std=c++20 -O2 -fPIC -shared -fvisibility=hidden -DVIMP_JS \
    -DV8_COMPRESS_POINTERS -DV8_31BIT_SMIS_ON_64BIT_ARCH -DV8_ENABLE_SANDBOX \
    -I"$V8/include" -I"$REPO/client" -I"$GEN" -I"$HERE" \
    "$REPO/client/js.cpp" "$HERE/js_export.cpp" \
    -L"$LIBS" -lv8 -lv8_libplatform -lv8_libbase -Wl,-rpath,'$ORIGIN' -Wl,-z,defs \
    -o "$OUT/libvimp_js.so"
for f in libv8.so libv8_libbase.so libv8_libplatform.so libchrome_zlib.so libicuuc.so \
    libthird_party_icu_icui18n.so libthird_party_abseil-cpp_absl.so icudtl.dat; do
    cp "$LIBS/$f" "$OUT/"
done
