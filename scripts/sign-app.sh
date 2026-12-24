#!/bin/bash
# Signs KORD.app for this Mac (ad hoc: no Apple account needed). Runs as the last build step.
# Unsigned, macOS never shows the microphone question and KORD records silence. The requirement
# names the app instead of the exact build, so the permission survives rebuilds.
set -euo pipefail
APP="$1"
for helper in "$APP"/Contents/Helpers/*; do
    [ -e "$helper" ] && codesign --force -s - "$helper"
done
codesign --force -s - -r='designated => identifier "local.mixchive.app"' "$APP"
codesign --verify --deep --strict "$APP"
