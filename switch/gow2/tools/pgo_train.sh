#!/bin/sh
# Trains the profile for GOW_PGO=use (docs/guia/09-desempenho.md): puts the
# instrumented build (GOW_PGO=generate, default build/gow2-nx-pgo) in the
# installed NSP's exefs, plays the first fight and tours heavy areas, waits for the
# counters to be written (GOW_PGO_DUMP_SECS after start) and copies the .gcda
# files from sdmc:/gow2pgo to build/gow2-pgo-data. Then removes the override.
#
#   sh switch/gow2/tools/pgo_train.sh [dump secs] [build dir]
set -e
root=$(cd "$(dirname "$0")/../../.." && pwd)
cd "$root"
dump=${1:-540}
build=${2:-build/gow2-nx-pgo}
title=01004757C0D20000
out=build/gow2-pgo-data
agent() { MSYS_NO_PATHCONV=1 py nxagent/nxagent.py "$@"; }
open=$(agent app)
case "$open" in
*"$title"*) agent close >/dev/null 2>&1; sleep 3 ;;
*nenhum*) ;;
*) echo "outro app aberto ($open): não mexo" >&2; exit 1 ;;
esac
C:/devkitPro/msys2/usr/bin/bash.exe -lc "cd '$root/$build' && /opt/devkitpro/tools/bin/elf2nso gow.elf main.nso"
agent rm /gow2pgo >/dev/null 2>&1 || true
agent mkdir /atmosphere/contents/$title/exefs >/dev/null 2>&1 || true
agent put "$build/main.nso" /atmosphere/contents/$title/exefs/main >/dev/null
# The first fight for a minute, then the heavier areas by the game's own level
# warp, through BOG05, which leaves the level heap mostly free. An empty test
# card keeps the menu on New Game and the user's save out of it.
plan="RHOD30@5;BOG05@10;RHOD10@60;BOG05@4;RHOD40@30;BOG05@4;RHOD55@25;BOG05@4;PAL30@25;BOG05@4;ATLAS230@25;BOG05@4;SPIR40@25;BOG05@600"
before=$(wc -l < build/gow2-live.log)
sh switch/gow2/tools/try_env.sh $dump GOW_PGO_DUMP_SECS=$dump GOW_PERF_DIAG=1 GOW_WARP_DELAY=60 "GOW_WARP=$plan" \
    "GOW2_PAD_SCRIPT=15:start,20-230/3:x" GOW_MC0=sdmc:/switch/gow2/mc-test/Mcd001.ps2 || true
i=0
until tail -n +"$before" build/gow2-live.log | grep -q "\[pgo\] dump done"; do
    i=$((i + 1)); [ $i -gt 60 ] && { echo "sem '[pgo] dump done' no log" >&2; break; }
    sleep 5
done
agent close >/dev/null 2>&1 || true
sleep 3
agent rm /atmosphere/contents/$title/exefs/main >/dev/null
rm -rf "$out"; mkdir -p "$out"
agent ls /gow2pgo | while IFS="$(printf '\t')" read -r kind size name; do
    name=$(printf "%s" "$name" | tr -d "\r")
    [ "$kind" = f ] && agent get "/gow2pgo/$name" "$out/$name" >/dev/null
done
echo "$(ls "$out" | wc -l) arquivos .gcda em $out"
