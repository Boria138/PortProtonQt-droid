#!/usr/bin/env bash
set -euo pipefail

if (( $# > 2 )); then
    echo "Использование: bash build-appimage.sh [репозиторий PortProtonQt] [git ref]" >&2
    exit 2
fi
root=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
source_repo=${1:-$root/../PortProtonQt}
ref=${2:-HEAD}
for tool in docker git curl; do
    command -v "$tool" >/dev/null || { echo "Не найден $tool" >&2; exit 1; }
done
commit=$(git -C "$source_repo" rev-parse --verify "$ref^{commit}")
image=${ARCH_ARM_IMAGE:-ghcr.io/pkgforge-dev/archlinux:latest}
if ! docker run --rm --platform linux/arm64 "$image" sh -ec 'test "$(uname -m)" = aarch64'; then
    echo 'Не запускается ARM64-контейнер. Проверьте Docker и, на x86_64, QEMU/binfmt для arm64.' >&2
    exit 1
fi

work=$(mktemp -d)
trap 'rm -rf -- "$work"' EXIT
# Build exactly the selected commit without changing the original checkout.
git clone --quiet --shared --no-checkout -- "$source_repo" "$work/source"
git -C "$work/source" switch --quiet --create ppqt-android-build "$commit"
# makepkg clones this branch, so changes to the packaged application must be committed.
git -C "$work/source" apply --index "$root/appimage-android.patch"
source_date=$(git -C "$work/source" show -s --format=%cI "$commit")
GIT_AUTHOR_DATE=$source_date GIT_COMMITTER_DATE=$source_date \
    git -C "$work/source" -c user.name='PortProtonQt Android' -c user.email='build@portprotonqt.invalid' \
    -c commit.gpgSign=false -c core.hooksPath=/dev/null commit --quiet -m 'Apply PortProtonQt Android adaptations'
git -C "$work/source" -c pack.threads=2 -c pack.window=0 bundle create "$work/source.bundle" ppqt-android-build
setup_commit=f5b60254d641dcb369ced55a0cd2761e29ec732f
curl --fail --show-error --location --connect-timeout 10 --max-time 60 \
    "https://git.linux-gaming.ru/actions/anylinux-setup-action/raw/commit/$setup_commit/setup.sh" \
    -o "$work/setup.sh"
printf 'Сборка PortProtonQt %s (AArch64)\n' "$commit"

# Keep the commands off stdin: packaging programs may read it themselves.
install -m 644 -- "$root/build-appimage-container.sh" "$work/build-appimage-container.sh"
mkdir -- "$work/output"
docker run --rm --platform linux/arm64 \
    --privileged --device /dev/fuse \
    --mount "type=bind,source=$work,target=/input,readonly" \
    --mount "type=bind,source=$work/output,target=/output" "$image" bash /input/build-appimage-container.sh

shopt -s nullglob
images=("$work/output"/PortProtonQt-*-aarch64.AppImage)
if (( ${#images[@]} != 1 )); then
    printf 'Docker output: expected one AArch64 AppImage, found %d\n' "${#images[@]}" >&2
    exit 1
fi
bash "$root/validate-appimage.sh" "${images[0]}"
out=${APPIMAGE_OUTPUT_DIR:-$root/dist}
mkdir -p -- "$out"
install -m 755 -- "${images[0]}" "$out/"
printf 'AppImage: %s/%s\n' "$out" "${images[0]##*/}"
