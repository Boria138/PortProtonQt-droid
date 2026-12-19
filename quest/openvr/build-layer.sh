#!/usr/bin/env bash
set -eu
src=$(cd "$(dirname "$0")" && pwd)
vr=$(realpath "${1:?DroidDeck tools/vr/src}")
inc=$(realpath "${2:?Vulkan-Headers include directory}")
"${ZIG:-zig}" c++ -target aarch64-linux-gnu.2.31 -std=c++17 -O2 -shared -fPIC -fvisibility=hidden \
    -I"$inc" -I"$vr" "$src/quest_layer.cpp" -o libppqtxr.so
