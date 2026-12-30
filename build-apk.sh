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
# Apply the common Android shell changes, then omit PowerVR only for Adreno.
git -C "$checkout" apply --index "$root/droiddeck-android.patch"
if [[ "$variant" == adreno ]]; then
    git -C "$checkout" apply --index "$root/droiddeck-adreno.patch"
fi

# New Kotlin sources and Android resources live outside the patches.
cp -R -- "$root/assets/droiddeck/app/src/main/." "$checkout/app/src/main/"

asset=assets/portprotonqt/PortProtonQt.AppImage
asset_file=$checkout/app/src/main/$asset
install -D -m 644 -- "$image" "$asset_file"
sha256sum < "$asset_file" | cut -d ' ' -f 1 > "$asset_file.sha256"
(
    cd "$checkout"
    # Upstream still uses the GitHub slug for optional CI artifact reuse, even with a GitLab origin.
    DROIDDECK_GITHUB_REPOSITORY="${DROIDDECK_GITHUB_REPOSITORY:-Droid-Deck/DroidDeck}" \
        DROIDDECK_SKIP_RUST=1 DROIDDECK_BUILD_VARIANT=release bash tools/build_local.sh
)
apk=$checkout/app/build/outputs/apk/release/app-release.apk
unzip -p "$apk" "$asset" | sha256sum | cut -d ' ' -f 1 | cmp - "$asset_file.sha256"
unzip -p "$apk" "$asset.sha256" | cmp - "$asset_file.sha256"
mkdir -p -- "$root/dist"
output="$root/dist/PortProtonQt-android-arm64-$variant.apk"
install -m 644 -- "$apk" "$output"
printf 'APK: %s\n' "$output"
