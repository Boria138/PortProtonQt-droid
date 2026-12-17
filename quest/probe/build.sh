#!/usr/bin/env bash
# Build the standalone test from the patched DroidDeck sources.
set -euo pipefail
probe=$(cd "$(dirname "$0")" && pwd)
src=$(realpath "${1:?Pass the patched DroidDeck directory}")
apk=$(realpath -m "${2:-PortProtonQt-Quest-Test.apk}")
sdk=${ANDROID_HOME:?}
ndk=${ANDROID_NDK_HOME:?}
export PATH="$sdk/build-tools/35.0.0:$PATH"
jar=$sdk/platforms/android-35/android.jar
bin=$ndk/toolchains/llvm/prebuilt/linux-x86_64/bin
glue=$ndk/sources/android/native_app_glue
work=$(mktemp -d)
trap 'rm -rf -- "$work"' EXIT
cd "$work"
if [[ -n ${OPENXR_AAR:-} ]]; then
    cp "$OPENXR_AAR" xr.aar
else
    curl -fsSL https://repo.maven.apache.org/maven2/org/khronos/openxr/openxr_loader_for_android/1.1.49/openxr_loader_for_android-1.1.49.aar -o xr.aar
fi
echo '9a731db8a21bfc5c4be47c8862a508a2e4db3d7167062dc65683cedf7563f0cd  xr.aar' | sha256sum -c -
unzip -q xr.aar -d xr
mkdir -p lib/arm64-v8a classes
cp xr/jni/arm64-v8a/libopenxr_loader.so lib/arm64-v8a/
"$bin/aarch64-linux-android29-clang" -fPIC -c "$glue/android_native_app_glue.c" -o glue.o
"$bin/aarch64-linux-android29-clang++" -std=c++17 -O2 -Werror=return-type \
    -DXR_USE_PLATFORM_ANDROID -DXR_USE_GRAPHICS_API_OPENGL_ES -DXR_USE_TIMESPEC \
    -I"$glue" -I"$src/tools/vr/src" -Ixr/prefab/modules/headers/include \
    -shared -fPIC -static-libstdc++ -Wl,-z,max-page-size=16384 -Wl,--no-undefined \
    "$src/app/src/main/cpp/questxr/quest_xr.cpp" glue.o -Llib/arm64-v8a \
    -lopenxr_loader -lEGL -lGLESv3 -landroid -ljnigraphics -llog -o lib/arm64-v8a/libdroiddeckxr.so
javac -encoding UTF-8 -source 8 -target 8 -bootclasspath "$jar" -d classes "$probe/QuestXrActivity.java"
d8 --min-api 29 --lib "$jar" --output . classes/com/droiddeck/launcher/*.class
aapt2 link -I "$jar" --manifest "$probe/AndroidManifest.xml" -o base.apk
zip -q -0 base.apk classes.dex lib/arm64-v8a/*.so
zipalign -f -P 16 4 base.apk aligned.apk
if [[ -n ${PROBE_KEYSTORE:-} ]]; then cp "$PROBE_KEYSTORE" probe.jks; else keytool -genkeypair -keystore probe.jks -storepass android -alias probe -keypass android -keyalg RSA -validity 3650 -dname 'CN=PortProtonQt Debug' ; fi
apksigner sign --ks probe.jks --ks-pass pass:android --v4-signing-enabled false --out "$apk" aligned.apk
apksigner verify --verbose "$apk"
