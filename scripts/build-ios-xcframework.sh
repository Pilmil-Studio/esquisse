#!/usr/bin/env bash
# Construit build/ios/EsquisseEngine.xcframework (moteur + rendu Metal, bibliothèques statiques) :
#   - appareil   : arm64 (OS64) ;
#   - simulateur : arm64 + x86_64 (SIMULATORARM64 + SIMULATOR64), en une bibliothèque universelle.
# macOS avec Xcode et CMake >= 3.22 uniquement. Variables : OUT_DIR, CONFIG (Release), IOS_MIN (16.0).
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
OUT_DIR="${OUT_DIR:-$ROOT/build/ios}"
CONFIG="${CONFIG:-Release}"
IOS_MIN="${IOS_MIN:-16.0}"
HEADERS="$OUT_DIR/headers"
XCFRAMEWORK="$OUT_DIR/EsquisseEngine.xcframework"

die() {
    echo "erreur : $*" >&2
    exit 1
}

[[ "$(uname -s)" == "Darwin" ]] || die "ce script demande macOS et Xcode"
for tool in cmake xcrun xcodebuild xxd; do
    command -v "$tool" >/dev/null || die "outil introuvable : $tool"
done

# build_slice <dossier> <sdk> <architectures séparées par ;>
build_slice() {
    local dir="$OUT_DIR/$1" sdk="$2" archs="$3"
    cmake -S "$ROOT/engine/render_metal" -B "$dir" -G "Unix Makefiles" \
        -DCMAKE_SYSTEM_NAME=iOS \
        -DCMAKE_OSX_SYSROOT="$sdk" \
        -DCMAKE_OSX_ARCHITECTURES="$archs" \
        -DCMAKE_OSX_DEPLOYMENT_TARGET="$IOS_MIN" \
        -DCMAKE_TRY_COMPILE_TARGET_TYPE=STATIC_LIBRARY \
        -DCMAKE_BUILD_TYPE="$CONFIG"
    cmake --build "$dir" --parallel "$(sysctl -n hw.ncpu)"
    xcrun --sdk "$sdk" libtool -static -o "$dir/libEsquisseEngine.a" \
        "$dir/libesquisse_engine.a" "$dir/libesquisse_render_metal.a"
}

build_slice device iphoneos "arm64"
build_slice simulator iphonesimulator "arm64;x86_64"

# En-têtes exposés : API C du moteur, façade C du rendu (module Swift), et le contrat C++ du rendu.
rm -rf "$HEADERS" "$XCFRAMEWORK"
mkdir -p "$HEADERS/core" "$HEADERS/brush"
cp "$ROOT/engine/include/esquisse_engine.h" "$HEADERS/"
cp "$ROOT/engine/render_metal/include/esquisse_metal.h" "$HEADERS/"
cp "$ROOT/engine/render_metal/include/MetalRenderBackend.hpp" "$HEADERS/"
cp "$ROOT/engine/src/core/RenderBackend.hpp" "$HEADERS/core/"
cp "$ROOT/engine/src/brush/BrushParams.hpp" "$HEADERS/brush/"
cat >"$HEADERS/module.modulemap" <<'MODULEMAP'
module EsquisseEngine {
    header "esquisse_engine.h"
    header "esquisse_metal.h"
    link "z"
    link "c++"
    export *
}
MODULEMAP

xcodebuild -create-xcframework \
    -library "$OUT_DIR/device/libEsquisseEngine.a" -headers "$HEADERS" \
    -library "$OUT_DIR/simulator/libEsquisseEngine.a" -headers "$HEADERS" \
    -output "$XCFRAMEWORK"

echo "Produit : $XCFRAMEWORK"
