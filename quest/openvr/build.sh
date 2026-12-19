#!/usr/bin/env bash
set -euo pipefail
src=$(cd "$(dirname "$0")" && pwd)
vr=$(realpath "${1:?DroidDeck tools/vr/src}")
if [[ ! -e openvr.h ]]; then
    curl -fsSL https://raw.githubusercontent.com/ValveSoftware/openvr/v1.26.7/headers/openvr.h -o openvr.h
fi
echo '7141c2a11b0342a7bb9187bc47591f004fedfec7d2b37864340d17873023fc32  openvr.h' | sha256sum -c -
python3 "$src/generate.py" > generated.inc
"${CXX:-x86_64-w64-mingw32-clang++}" -std=c++17 -O2 -static -shared -I. -I"$vr" "$src/bridge.cpp" -o openvr_api.dll -ld3d11 -ldxguid -lole32
