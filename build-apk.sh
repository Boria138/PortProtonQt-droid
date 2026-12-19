#!/usr/bin/env bash
set -euo pipefail

if (( $# < 2 || $# > 3 )); then
    echo 'Usage: bash build-apk.sh <DroidDeck checkout> <AArch64 AppImage> [adreno|powervr]' >&2
    exit 2
fi
variant=${3:-powervr}
case "$variant" in
    adreno|powervr) ;;
    *) printf 'Unknown APK variant: %s (expected adreno or powervr)\n' "$variant" >&2; exit 2 ;;
esac
root=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
source_repo=$(realpath -- "$1")
image=$(realpath -- "$2")
bash "$root/validate-appimage.sh" "$image"

work=$(mktemp -d)
trap 'rm -rf -- "$work"' EXIT
checkout=$work/DroidDeck
commit=$(git -C "$source_repo" rev-parse HEAD)
# Preserve the real origin so relative submodule URLs and component downloads work.
origin=$(git -C "$source_repo" remote get-url origin)
git clone --quiet --shared --no-checkout -- "$source_repo" "$checkout"
git -C "$checkout" remote set-url origin "$origin"
git -C "$checkout" checkout --quiet --detach "$commit"
git -C "$checkout" submodule update --init --recursive --jobs 4
PPQT_GPU_VARIANT="$variant" python3 "$root/apply-android-overlay.py" "$checkout"

# Build from the same pinned DroidDeck revision as the Android ring writer.
pads="$checkout/app/src/main/assets/quest-pad"
bash "$checkout/tools/bionic-runtime/dd-directcontroller/build.sh" dlls "$pads"
install -m 644 "$root/quest/launch.sh" "$pads/launch.sh"

asset=assets/portprotonqt/PortProtonQt.AppImage
asset_file=$checkout/app/src/main/$asset
install -D -m 644 -- "$image" "$asset_file"
sha256sum < "$asset_file" | cut -d ' ' -f 1 > "$asset_file.sha256"
(
    cd "$checkout"
    DROIDDECK_SKIP_RUST=1 DROIDDECK_BUILD_VARIANT=release bash tools/build_local.sh
)
apk=$checkout/app/build/outputs/apk/release/app-release.apk
unzip -p "$apk" "$asset" | sha256sum | cut -d ' ' -f 1 | cmp - "$asset_file.sha256"
unzip -p "$apk" "$asset.sha256" | cmp - "$asset_file.sha256"
mkdir -p -- "$root/dist"
output="$root/dist/PortProtonQt-android-arm64-$variant.apk"
install -m 644 -- "$apk" "$output"
printf 'APK: %s\n' "$output"
