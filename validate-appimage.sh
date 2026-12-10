#!/usr/bin/env bash
set -euo pipefail

image=${1:?Укажите путь к AppImage}
[[ -f "$image" ]]
header=$(od -An -v -tx1 -N20 -- "$image" | tr -d '[:space:]')
if [[ $header != 7f454c460201????414902??????????????b700 ]]; then
    echo "Ожидался ELF64 AArch64 AppImage типа 2: $image" >&2
    exit 1
fi
