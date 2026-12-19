#!/usr/bin/env bash
# Pass the output directory from dd-directcontroller/build.sh dlls.
set -euo pipefail
tmp=$(mktemp -d)
trap 'rm -rf -- "$tmp"' EXIT
cp -r "$1/arm64x" "$1/i386" "$tmp/"
cp "$(dirname "$0")/launch.sh" "$tmp/"
WINEPREFIX="$tmp/test prefix"
WINEDIR="$tmp/wine"
PATH_TO_GAME="$tmp/Unity game"
mkdir -p "$PATH_TO_GAME"
touch "$PATH_TO_GAME/UnityPlayer.dll"
FAKE_EVDEV_MEMFD_PATHS='0=/dev/input/test'
var_winedlloverride_update() { export WINEDLLOVERRIDES="$1${WINEDLLOVERRIDES:+;$WINEDLLOVERRIDES}"; }
for pair in arm64x:system32:aarch64 i386:syswow64:i386; do
    arch=${pair%%:*}
    rest=${pair#*:}
    target="$WINEPREFIX/drive_c/windows/${rest%%:*}"
    src="$WINEDIR/lib/wine/${rest#*:}-windows"
    mkdir -p "$target" "$src"
    for dll in "$tmp/$arch"/*.dll; do
        name=${dll##*/}
        echo "original $name" > "$src/$name"
        ln -s "$src/$name" "$target/$name"
    done
done
rm "$target/xinput1_2.dll"
echo custom > "$target/xinput1_2.dll"
WINEDLLOVERRIDES='dxgi=n,b'
source "$tmp/launch.sh"
[[ $WINEDLLOVERRIDES == windows.gaming.input=d*xinput1_4*dxgi=n,b ]]
before=$WINEDLLOVERRIDES
source "$tmp/launch.sh"
[[ $before == "$WINEDLLOVERRIDES" ]]
cmp "$tmp/arm64x/xinput1_4.dll" "$WINEPREFIX/drive_c/windows/system32/xinput1_4.dll"
cmp "$tmp/i386/xinput1_3.dll" "$target/xinput1_3.dll"
grep -qx custom "$target/xinput1_2.dll"
grep -qx 'original xinput1_4.dll' "$src/xinput1_4.dll"
cmp "$src/xinput1_4.dll" "$target/dd-directcontroller-wine-xinput.dll"
touch "$PATH_TO_GAME/.ppqt-wine-pad"
WINEDLLOVERRIDES=''
source "$tmp/launch.sh"
[[ -z $WINEDLLOVERRIDES ]]
cmp "$target/xinput1_3.dll" "$src/xinput1_3.dll"
grep -qx custom "$target/xinput1_2.dll"
rm "$PATH_TO_GAME/.ppqt-wine-pad" "$PATH_TO_GAME/UnityPlayer.dll"
source "$tmp/launch.sh"
[[ $WINEDLLOVERRIDES != *windows.gaming.input* ]]
unset FAKE_EVDEV_MEMFD_PATHS
source "$tmp/launch.sh"
cmp "$target/xinput1_3.dll" "$src/xinput1_3.dll"
echo "Quest controller setup tests passed"
