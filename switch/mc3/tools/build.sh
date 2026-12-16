#!/usr/bin/env bash
# Midnight Club 3 Remix: the NRO, from the C that lift.py generated. Run it in
# devkitPro's bash (docs/guia/01-ambiente.md):
#
#   bash switch/mc3/tools/build.sh [ninja target...]
#
# Upstream's switch/build.sh needs Docker or an MSYS2 CLANG64 shell, rsync and
# a python3; this is its cmake line with the paths of this repository.
#   MC3_GEN, MC3_BUILD   other folders (default build/mc3/gen, build/mc3-nx)
#   JOBS                 parallel jobs (default 6: the lifted chunks are big)
set -euo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../../.." && pwd)"
UP="$ROOT/upstream/mcdub3-nx"
GEN="${MC3_GEN:-$ROOT/build/mc3/gen}"
BUILD="${MC3_BUILD:-$ROOT/build/mc3-nx}"
export DEVKITPRO="${DEVKITPRO:-/opt/devkitpro}"
EDITION="$(cat "$ROOT/build/mc3/edition" 2>/dev/null || echo usa)"

[ -f "$GEN/recomp_funcs.h" ] || { echo "erro: sem código gerado em $GEN; rode switch/mc3/tools/lift.py" >&2; exit 1; }
[ -f "$DEVKITPRO/portlibs/switch/lib/libSDL2.a" ] && [ -f "$DEVKITPRO/portlibs/switch/lib/libavcodec.a" ] \
    || { echo "erro: faltam portlibs: pacman -S switch-sdl2 switch-ffmpeg switch-mesa" >&2; exit 1; }

# Upstream's files that need a change are patched in a copy (cmake/extra.cmake
# builds the copy in their place).
PATCHED="$ROOT/build/mc3/patched"
mkdir -p "$PATCHED/new"
patched() { # <patch> <upstream file>: build/mc3/patched/<name>, touched only when it changes
    local name="${2##*/}"
    tr -d '\r' < "$UP/$2" > "$PATCHED/new/$name"
    cp "$PATCHED/new/$name" "$PATCHED/new/$name.orig"
    (cd "$PATCHED/new" && tr -d '\r' < "$ROOT/switch/mc3/patches/$1" | git apply -p1 --whitespace=nowarn -)
    ! cmp -s "$PATCHED/new/$name" "$PATCHED/new/$name.orig" || { echo "erro: $1 não entrou" >&2; exit 1; }
    cmp -s "$PATCHED/new/$name" "$PATCHED/$name" || cp "$PATCHED/new/$name" "$PATCHED/$name"
}
patched guest-lock.patch xboxrecomp/src/kernel/kernel_bridge.c
patched renderer-queue.patch xboxrecomp/src/nv2a_gl/nv2a_gl.c
patched flip-stall.patch xboxrecomp/src/kernel/nv2a_pb_exec.c

ICON="$ROOT/build/mc3/icon.jpg"
[ -f "$ICON" ] || ICON=""
cmake -S "$UP" -B "$BUILD" -G Ninja \
    -DCMAKE_TOOLCHAIN_FILE="$DEVKITPRO/cmake/Switch.cmake" -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_PROJECT_mcdub3_INCLUDE="$ROOT/switch/mc3/cmake/extra.cmake" \
    -DMC3_GAME=remix -DMC3_GEN_DIR="$GEN" -DMC3_PACKAGE_EDITION="$EDITION" \
    -DMC3_VERSION=1.1.0 -DMC3_BUILD_ID=local -DMC3_SWITCH_VERSION=1.1.0 \
    -DMC3_SWITCH_TITLE="Midnight Club 3: DUB Edition Remix" -DMC3_SWITCH_ICON="$ICON"
ninja -C "$BUILD" -j"${JOBS:-6}" "$@"
