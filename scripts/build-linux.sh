#!/usr/bin/env bash
# Builds KORD for Linux.
set -euo pipefail

SRC="$(cd "$(dirname "$0")/.." && pwd)"
BUILD="${MIXCHIVE_BUILD_DIR:-$SRC/build}"
CONFIG="${1:-Release}"

command -v cmake >/dev/null || { echo "cmake missing"; exit 1; }

# The engine (Tracktion Engine 3.2.0 with JUCE), the first time only.
if [[ ! -d "$SRC/external/tracktion_engine/modules/juce/modules" ]]; then
    git clone --depth 1 --branch v3.2.0 https://github.com/Tracktion/tracktion_engine.git "$SRC/external/tracktion_engine"
    git -C "$SRC/external/tracktion_engine" config submodule.modules/juce.url https://github.com/juce-framework/JUCE.git
    git -C "$SRC/external/tracktion_engine" submodule update --init --depth 1 modules/juce
fi

# KORD's small fixes to Tracktion Engine (applied once; skipped when already in place).
shopt -s nullglob
for patch in "$SRC"/scripts/patches/*.patch; do
    if git -C "$SRC/external/tracktion_engine" apply --check "$patch" 2>/dev/null; then
        git -C "$SRC/external/tracktion_engine" apply "$patch" && echo "Applied $(basename "$patch")"
    fi
done

GEN_ARGS=()
if command -v ninja >/dev/null; then
    GEN_ARGS=(-G Ninja)
fi

cmake -S "$SRC" -B "$BUILD" "${GEN_ARGS[@]}" -DCMAKE_BUILD_TYPE="$CONFIG" -DKORD_LOCAL_TOOLS=OFF
cmake --build "$BUILD" --target Mixchive --parallel

APP="$BUILD/Mixchive_artefacts/$CONFIG/KORD"
echo ""
echo "Built: $APP"
