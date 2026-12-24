#!/bin/zsh
# Builds KORD for this Mac. The build goes to its own folder in your home folder, so the source can
# live on an external drive.
set -euo pipefail

SRC="$(cd "$(dirname "$0")/.." && pwd)"
BUILD="${MIXCHIVE_BUILD_DIR:-$HOME/Developer/Mixchive-build}"
CONFIG="${1:-Release}"

export PATH="$HOME/Library/Python/3.9/bin:$PATH"   # cmake + ninja from pip
command -v cmake >/dev/null || { echo "cmake missing: run  pip3 install --user cmake ninja"; exit 1; }

# The engine (Tracktion Engine 3.2.0 with JUCE), the first time only.
if [[ ! -d "$SRC/external/tracktion_engine/modules/juce/modules" ]]; then
    git clone --depth 1 --branch v3.2.0 https://github.com/Tracktion/tracktion_engine.git "$SRC/external/tracktion_engine"
    git -C "$SRC/external/tracktion_engine" config submodule.modules/juce.url https://github.com/juce-framework/JUCE.git
    git -C "$SRC/external/tracktion_engine" submodule update --init --depth 1 modules/juce
fi

# KORD's small fixes to Tracktion Engine (applied once; skipped when already in place).
for patch in "$SRC"/scripts/patches/*.patch(N); do
    if git -C "$SRC/external/tracktion_engine" apply --check "$patch" 2>/dev/null; then
        git -C "$SRC/external/tracktion_engine" apply "$patch" && echo "Applied $(basename "$patch")"
    fi
done

cmake -S "$SRC" -B "$BUILD" -G Ninja -DCMAKE_BUILD_TYPE="$CONFIG"
cmake --build "$BUILD" --target Mixchive

APP="$BUILD/Mixchive_artefacts/$CONFIG/KORD.app"
echo ""
echo "Built: $APP"
