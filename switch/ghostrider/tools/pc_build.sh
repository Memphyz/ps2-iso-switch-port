#!/bin/sh
# Build the PC version after a change in games/ghostrider (overrides, patches): pc_build.sh [stages]
cd "$(dirname "$0")/../../.." || exit 1
cp switch/ghostrider/games/ghostrider/pc-patches/*.patch build/gr-pc/engine/patches/
for f in game.toml funcmap.csv recomp.template.toml; do cp switch/ghostrider/games/ghostrider/$f build/gr-pc/games/ghostrider/; done
cd build/gr-pc || exit 1
powershell -ExecutionPolicy Bypass -File tools/pipeline/build.ps1 -Game ghostrider -Stages "${1:-sync,build}" -BuildRoot 'C:\gr-build' > data/build.log 2>&1
rc=$?
grep -n "error:\|FAILED\|ERROR" data/build.log | head -20
tail -3 data/build.log
exit $rc
