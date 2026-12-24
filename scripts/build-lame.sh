#!/bin/zsh
# Builds the LAME MP3 encoder (LGPL) for Mixchive's MP3 bounces.
# The resulting `lame` program is copied into Mixchive.app/Contents/Helpers by the main build.
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
SRC="$HOME/Developer/Mixchive-build/lame-src"
OUT="$ROOT/external/lame/bin/lame"

if [[ -x "$OUT" ]]; then
  echo "LAME already built: $OUT"
  exit 0
fi

mkdir -p "$SRC"
cd "$SRC"
if [[ ! -d lame-3.100 ]]; then
  curl -fsSL -o lame-3.100.tar.gz "https://downloads.sourceforge.net/project/lame/lame/3.100/lame-3.100.tar.gz"
  # Published SHA-256 of lame-3.100.tar.gz
  echo "ddfe36cab873794038ae2c1210557ad34857a4b6bdc515785d1da9e175b1da1e  lame-3.100.tar.gz" | shasum -a 256 -c -
  tar xzf lame-3.100.tar.gz
fi

cd lame-3.100
# lame-3.100 exports a symbol that no longer exists; drop it so the macOS link works.
sed -i '' '/lame_init_old/d' include/libmp3lame.sym
./configure --disable-shared --enable-static --disable-frontend=no --disable-gtktest --disable-decoder >/dev/null
make -j8 >/dev/null
mkdir -p "$(dirname "$OUT")"
cp frontend/lame "$OUT"
echo "Built $OUT"
