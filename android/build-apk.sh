#!/usr/bin/env bash
# Packages libazahar_quest.so + Qt 6 Android arm64-v8a + Khronos OpenXR loader into a signed APK.
# AZAHAR_ANDROID_FLAVOR: quest (default), or xrelite for the VIVE XR Elite (Android 10 and newer,
# built with ANDROID_PLATFORM=android-29).
# AZAHAR_VERSION: the version, as 1.5.0 (default 0.0.0). AZAHAR_UNSIGNED=1: aligned, not signed (CI;
# the release key is never there). AZAHAR_RELEASE=1: no controller models go in.
set -euo pipefail

ROOT_DIR="$(cd "$(dirname "$0")/.." && pwd)"
ANDROID_DIR="$ROOT_DIR/android"
FLAVOR="${AZAHAR_ANDROID_FLAVOR:-quest}"
case "$FLAVOR" in
    quest) MIN_SDK=32; APK_NAME=azahar-vr-quest.apk ;;
    xrelite) MIN_SDK=29; APK_NAME=azahar-vr-xr-elite.apk ;;
    *) echo "error: unknown AZAHAR_ANDROID_FLAVOR: $FLAVOR" >&2; exit 1 ;;
esac
BUILD_DIR="${AZAHAR_QUEST_BUILD_DIR:-/tmp/azahar-$FLAVOR-build}"
SDK_DIR="${ANDROID_SDK_ROOT:-$HOME/Android/Sdk}"
NDK_DIR="${ANDROID_NDK_ROOT:-$HOME/Android/android-ndk-r28c}"
QT_ANDROID="${QT_ANDROID_ROOT:-$HOME/Android/Qt/6.12.0/android_arm64_v8a}"
OPENXR_DIR="${OPENXR_ANDROID_DIR:-$HOME/Android/openxr}"
OUT_APK="${1:-$BUILD_DIR/$APK_NAME}"
VERSION="${AZAHAR_VERSION:-0.0.0}"
if [[ ! "$VERSION" =~ ^([0-9]+)\.([0-9]+)\.([0-9]+)$ ]]; then
    echo "error: AZAHAR_VERSION is not a version: $VERSION" >&2
    exit 1
fi
# 1.5.0 is 10500 (0.0.0: 1).
VERSION_CODE=$((BASH_REMATCH[1] * 10000 + BASH_REMATCH[2] * 100 + BASH_REMATCH[3]))
((VERSION_CODE > 0)) || VERSION_CODE=1

BUILD_TOOLS="${ANDROID_BUILD_TOOLS:-$SDK_DIR/build-tools/35.0.0}"
ANDROID_JAR="$SDK_DIR/platforms/android-34/android.jar"
STAGE="$BUILD_DIR/apk-stage"
KEYSTORE="${XDG_CACHE_HOME:-$HOME/.cache}/azahar-quest-debug.keystore"

for req in \
    "$BUILD_DIR/src/citra_qt/libazahar_quest.so" \
    "$OPENXR_DIR/prefab/modules/openxr_loader/libs/android.arm64-v8a/libopenxr_loader.so" \
    "$QT_ANDROID/lib/libQt6Core_arm64-v8a.so" \
    "$QT_ANDROID/plugins/platforms/libplugins_platforms_qoffscreen_arm64-v8a.so" \
    "$ANDROID_JAR" \
    "$BUILD_TOOLS/aapt2"; do
    if [[ ! -f "$req" ]]; then
        echo "error: missing required file: $req" >&2
        exit 1
    fi
done

rm -rf "$STAGE"
mkdir -p "$STAGE"/{classes,dex,assets/fonts,assets/art,assets/art/controller-models,assets/certs,assets/shaders,apk/lib/arm64-v8a}

echo "[1/5] Compiling Java activity..."
javac --release 17 -cp "$ANDROID_JAR" \
    -d "$STAGE/classes" \
    "$ANDROID_DIR/java/org/azaharvr/quest/"*.java

echo "[2/5] Converting classes & Qt Android JARs to DEX..."
"$BUILD_TOOLS/d8" --min-api "$MIN_SDK" --lib "$ANDROID_JAR" \
    --output "$STAGE/dex" \
    "$STAGE/classes/org/azaharvr/quest/"*.class \
    "$QT_ANDROID/jar/Qt6Android.jar" \
    "$QT_ANDROID/jar/Qt6AndroidNetwork.jar" \
    "$QT_ANDROID/jar/Qt6AndroidNetworkInformationBackend.jar" \
    "$QT_ANDROID/jar/Qt6AndroidMultimedia.jar"

echo "[3/5] Staging assets & native libraries (arm64-v8a)..."
cp "$ROOT_DIR/dist/pcvr/art/NotoSans-Regular.ttf" "$STAGE/assets/fonts/"
cp "$ROOT_DIR/dist/pcvr/art/NotoSans-Bold.ttf" "$STAGE/assets/fonts/"
cp "$ROOT_DIR/dist/pcvr/art/NotoSans-Regular.ttf" "$STAGE/assets/art/"
cp "$ROOT_DIR/dist/pcvr/art/NotoSans-Bold.ttf" "$STAGE/assets/art/"
if [[ -f "$ROOT_DIR/steam-frame/art/logo.png" ]]; then
    cp "$ROOT_DIR/steam-frame/art/logo.png" "$STAGE/assets/art/"
fi
MODELS_CACHE="${AZAHAR_QUEST_MODELS_DIR:-${XDG_CACHE_HOME:-$HOME/.cache}/azahar-quest-models}"
if [[ -z "${AZAHAR_RELEASE:-}" && -d "$MODELS_CACHE" ]]; then
    for mf in "$MODELS_CACHE"/*.model; do
        [[ -f "$mf" ]] && cp "$mf" "$STAGE/assets/art/controller-models/"
    done
fi
cp "$ROOT_DIR/dist/pcvr/certs/cacert.pem" "$STAGE/assets/certs/"
if [[ -d "$ROOT_DIR/steam-frame/shaders" ]]; then
    for sf in "$ROOT_DIR/steam-frame/shaders/"*.slang "$ROOT_DIR/steam-frame/shaders/"*.slangp; do
        [[ -f "$sf" ]] && cp "$sf" "$STAGE/assets/shaders/"
    done
fi
mkdir -p "$STAGE/assets/licenses"
cp "$ROOT_DIR/LICENSE.txt" "$ROOT_DIR/THIRD_PARTY_NOTICES.md" "$STAGE/assets/licenses/"
cp "$ROOT_DIR"/steam-frame/portable/licenses/*.txt "$STAGE/assets/licenses/"
cp "$ROOT_DIR/third_party/openxr/LICENSE" "$STAGE/assets/licenses/OpenXR-LICENSE.txt"
for ofl in "$ROOT_DIR"/dist/pcvr/art/NotoSans-*.txt; do
    if [[ -f "$ofl" ]]; then cp "$ofl" "$STAGE/assets/licenses/"; fi
done

LIB_DST="$STAGE/apk/lib/arm64-v8a"
cp "$BUILD_DIR/src/citra_qt/libazahar_quest.so" "$LIB_DST/"
cp "$OPENXR_DIR/prefab/modules/openxr_loader/libs/android.arm64-v8a/libopenxr_loader.so" "$LIB_DST/"
cp "$NDK_DIR/toolchains/llvm/prebuilt/linux-x86_64/sysroot/usr/lib/aarch64-linux-android/libc++_shared.so" "$LIB_DST/"

for qtlib in \
    libQt6Core_arm64-v8a.so \
    libQt6Gui_arm64-v8a.so \
    libQt6Widgets_arm64-v8a.so \
    libQt6Network_arm64-v8a.so \
    libQt6Svg_arm64-v8a.so \
    libQt6Concurrent_arm64-v8a.so \
    libQt6Multimedia_arm64-v8a.so; do
    cp "$QT_ANDROID/lib/$qtlib" "$LIB_DST/"
done

for qtplug in \
    plugins/platforms/libplugins_platforms_qoffscreen_arm64-v8a.so \
    plugins/imageformats/libplugins_imageformats_qjpeg_arm64-v8a.so \
    plugins/imageformats/libplugins_imageformats_qsvg_arm64-v8a.so \
    plugins/imageformats/libplugins_imageformats_qgif_arm64-v8a.so \
    plugins/imageformats/libplugins_imageformats_qico_arm64-v8a.so \
    plugins/iconengines/libplugins_iconengines_qsvgicon_arm64-v8a.so; do
    if [[ -f "$QT_ANDROID/$qtplug" ]]; then
        cp "$QT_ANDROID/$qtplug" "$LIB_DST/"
    fi
done

# 7-Zip, built for Android, for mods and texture packs, named as a library: Android lets an app start
# programs from its library folder alone.
ANDROID_NDK_ROOT="$NDK_DIR" "$ANDROID_DIR/build-7zip.sh" "$LIB_DST/lib7zz.so" "$STAGE/assets/licenses"

# Strip libazahar_quest.so in the APK to keep APK size small (unstripped copy stays in build dir for symbols).
"$NDK_DIR/toolchains/llvm/prebuilt/linux-x86_64/bin/llvm-strip" --strip-unneeded "$LIB_DST/libazahar_quest.so"

# The XR Elite's manifest: Android 10, the Khronos immersive category, HTC's controllers.
MANIFEST="$STAGE/AndroidManifest.xml"
cp "$ANDROID_DIR/AndroidManifest.xml" "$MANIFEST"
if [[ "$FLAVOR" == xrelite ]]; then
    sed -i \
        -e 's/android:minSdkVersion="32"/android:minSdkVersion="29"/' \
        -e '/android.hardware.vr.headtracking/s/android:required="true"/android:required="false"/' \
        -e 's#^\( *\)<category android:name="com.oculus.intent.category.VR" />#\1<category android:name="org.khronos.openxr.intent.category.IMMERSIVE_HMD" />#' \
        -e '/com.oculus.supportedDevices/d' \
        -e 's#^\( *\)<meta-data android:name="com.oculus.vr.focusaware".*#\1<meta-data android:name="com.htc.vr.content.NumDoFHmd" android:value="6DoF" />\n\1<meta-data android:name="com.htc.vr.content.NumDoFController" android:value="6DoF" />\n\1<meta-data android:name="com.htc.vr.content.NumController" android:value="2" />\n\1<meta-data android:name="org.azaharvr.NO_PAGES_IN_VR" android:value="true" />#' \
        -e 's/Meta Quest Horizon OS metadata/VIVE metadata/' \
        -e '/com.oculus.feature.PASSTHROUGH/d' \
        "$MANIFEST"
    if grep -q 'com\.oculus\|minSdkVersion="32"' "$MANIFEST" ||
            ! grep -q 'org.azaharvr.NO_PAGES_IN_VR' "$MANIFEST"; then
        echo "error: the XR Elite manifest was not made right" >&2
        exit 1
    fi
fi

# AZAHAR_NO_POINTER_TAGGING=1 (XR Elite test build A): no heap pointer tagging, as other JIT emulators.
if [[ -n "${AZAHAR_NO_POINTER_TAGGING:-}" ]]; then
    sed -i 's#^\( *\)<application$#\1<application android:allowNativeHeapPointerTagging="false"#' "$MANIFEST"
    grep -q 'allowNativeHeapPointerTagging="false"' "$MANIFEST" ||
        { echo "error: pointer tagging opt-out not added" >&2; exit 1; }
fi

echo "[4/5] Linking APK resources & packaging..."
"$BUILD_TOOLS/aapt2" link \
    -o "$STAGE/unaligned.apk" \
    -I "$ANDROID_JAR" \
    --manifest "$MANIFEST" \
    -A "$STAGE/assets" \
    --min-sdk-version "$MIN_SDK" \
    --target-sdk-version 34 \
    --version-code "$VERSION_CODE" \
    --version-name "$VERSION" \
    --replace-version

cp "$STAGE/dex/classes.dex" "$STAGE/apk/"
(cd "$STAGE/apk" && zip -q -r -u "$STAGE/unaligned.apk" classes.dex lib)

"$BUILD_TOOLS/zipalign" -f -p 4 "$STAGE/unaligned.apk" "$STAGE/aligned.apk"

if [[ -n "${AZAHAR_UNSIGNED:-}" ]]; then
    cp "$STAGE/aligned.apk" "$OUT_APK"
    ls -lh "$OUT_APK"
    echo "Done (not signed): $OUT_APK"
    exit 0
fi

echo "[5/5] Signing APK..."
if [[ ! -f "$KEYSTORE" ]]; then
    mkdir -p "$(dirname "$KEYSTORE")"
    keytool -genkeypair -v -keystore "$KEYSTORE" -storepass android -keypass android \
        -alias azahar-debug -keyalg RSA -keysize 2048 -validity 10000 \
        -dname "CN=AzaharVR Debug,O=AzaharVR,C=CA" >/dev/null 2>&1
fi

"$BUILD_TOOLS/apksigner" sign \
    --ks "$KEYSTORE" \
    --ks-key-alias azahar-debug \
    --ks-pass pass:android \
    --key-pass pass:android \
    --out "$OUT_APK" \
    "$STAGE/aligned.apk"

ls -lh "$OUT_APK"
echo "Done: $OUT_APK"
