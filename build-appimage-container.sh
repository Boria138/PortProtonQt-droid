#!/usr/bin/env bash
set -euo pipefail

sh /input/setup.sh
git clone --branch ppqt-android-build /input/source.bundle /tmp/PortProtonQt
cd /tmp/PortProtonQt/build-aux/AppImage
sh ./get-dependencies.sh --local --branch ppqt-android-build --repo file:///tmp/PortProtonQt
sh ./portprotonqt-appimage.sh || {
    status=$?
    printf 'PortProtonQt AppImage packaging exited with status %d\n' "$status" >&2
    exit "$status"
}

shopt -s nullglob
images=(dist/PortProtonQt-*-aarch64.AppImage)
if (( ${#images[@]} != 1 )); then
    printf 'Expected exactly one AArch64 AppImage in %s/dist; found %d\n' "$PWD" "${#images[@]}" >&2
    exit 1
fi
image="$PWD/${images[0]}"
verify_dir=$(mktemp -d)
trap 'rm -rf -- "$verify_dir"' EXIT
(
    cd "$verify_dir"
    printf 'Verifying extraction of %s\n' "${image##*/}"
    "$image" --appimage-extract >extract.log 2>&1 || {
        status=$?
        printf 'AppImage --appimage-extract exited with status %d\n' "$status" >&2
        tail -n 40 extract.log >&2
        exit "$status"
    }
    missing=0
    if [[ ! -x squashfs-root/AppRun ]]; then
        echo 'Extracted AppImage is missing an executable squashfs-root/AppRun' >&2
        missing=1
    fi
    if [[ ! -f squashfs-root/share/portproton/scripts/functions_helper ]]; then
        echo 'Extracted AppImage is missing squashfs-root/share/portproton/scripts/functions_helper' >&2
        missing=1
    fi
    if (( missing )); then
        tail -n 40 extract.log >&2
        exit 1
    fi
    hardlink=$(find -H squashfs-root -type f -links +1 -print -quit)
    if [[ -n $hardlink ]]; then
        printf 'AppImage contains a hardlink that Android PRoot may fail to extract: %s\n' "$hardlink" >&2
        exit 1
    fi
)
install -m 755 -- "$image" /output/
printf 'Exported %s to /output\n' "${images[0]##*/}"
