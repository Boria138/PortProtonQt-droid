#!/usr/bin/env bash
set -euo pipefail

if (( $# != 1 )); then
    echo 'Использование: bash open-on-android.sh /путь/к/PortProtonQt-android-arm64-adreno.apk' >&2
    exit 2
fi
apk=$(realpath -- "$1")
[[ -f "$apk" && $apk == *.apk ]] || { echo 'Укажите существующий APK' >&2; exit 1; }
command -v adb >/dev/null || { echo 'Не найден adb' >&2; exit 1; }
adb install -r "$apk"
adb shell am start -W -n ru.linux_gaming.portprotonqt/com.droiddeck.launcher.FrontEndActivity
