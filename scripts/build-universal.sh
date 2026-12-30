#!/bin/zsh
# Builds KORD as a universal app (Apple Silicon + Intel) for other people's Macs.
# It has its own build folder, so everyday builds (scripts/build.sh, this Mac only) stay fast.
set -euo pipefail

SRC="$(cd "$(dirname "$0")/.." && pwd)"
BUILD="${KORD_UNIVERSAL_BUILD_DIR:-$HOME/Developer/KORD-universal-build}"

export PATH="$HOME/Library/Python/3.9/bin:$PATH"   # cmake + ninja from pip
command -v cmake >/dev/null || { echo "cmake missing: run  pip3 install --user cmake ninja"; exit 1; }

# The engine (Tracktion Engine 3.2.0 with JUCE), the first time only.
if [[ ! -d "$SRC/external/tracktion_engine/modules/juce/modules" ]]; then
    git clone --depth 1 --branch v3.2.0 https://github.com/Tracktion/tracktion_engine.git "$SRC/external/tracktion_engine"
    git -C "$SRC/external/tracktion_engine" config submodule.modules/juce.url https://github.com/juce-framework/JUCE.git
    git -C "$SRC/external/tracktion_engine" submodule update --init --depth 1 modules/juce
fi

for patch in "$SRC"/scripts/patches/*.patch(N); do
    if git -C "$SRC/external/tracktion_engine" apply --check "$patch" 2>/dev/null; then
        git -C "$SRC/external/tracktion_engine" apply "$patch" && echo "Applied $(basename "$patch")"
    fi
done

cmake -S "$SRC" -B "$BUILD" -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_OSX_ARCHITECTURES="arm64;x86_64" -DKORD_LOCAL_TOOLS=OFF -DBUILD_TESTING=OFF
cmake --build "$BUILD" --target Mixchive

APP="$BUILD/Mixchive_artefacts/Release/KORD.app"
echo ""
lipo -info "$APP/Contents/MacOS/KORD"
lipo -info "$APP/Contents/Helpers/MixchiveScanner.app/Contents/MacOS/MixchiveScanner" 2>/dev/null || true
echo "Built: $APP"
