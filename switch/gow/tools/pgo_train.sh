#!/bin/sh
# Trains the profile for GOW_PGO=use (docs/guia/09-desempenho.md): puts the
# instrumented build (GOW_PGO=generate, default build/gow-nx-pgo) in the
# installed NSP's exefs, plays into the ship with to_ship.sh, waits for the
# counters to be written (GOW_PGO_DUMP_SECS after start) and copies the .gcda
# files from sdmc:/gowpgo to build/gow-pgo-data. Then removes the override.
#
#   sh switch/gow/tools/pgo_train.sh [dump secs] [build dir]
set -e
root=$(cd "$(dirname "$0")/../../.." && pwd)
cd "$root"
dump=${1:-300}
build=${2:-build/gow-nx-pgo}
title=01004757C0D10000
out=build/gow-pgo-data
agent() { MSYS_NO_PATHCONV=1 py nxagent/nxagent.py "$@"; }
open=$(agent app)
case "$open" in
*"$title"*) agent close >/dev/null 2>&1; sleep 3 ;;
*nenhum*) ;;
*) echo "outro app aberto ($open): não mexo" >&2; exit 1 ;;
esac
C:/devkitPro/msys2/usr/bin/bash.exe -lc "cd '$root/$build' && /opt/devkitpro/tools/bin/elf2nso gow.elf main.nso"
agent rm /gowpgo >/dev/null 2>&1 || true
agent mkdir /atmosphere/contents/$title/exefs >/dev/null 2>&1 || true
agent put "$build/main.nso" /atmosphere/contents/$title/exefs/main >/dev/null
# to_ship.sh waits ~150 s into the ship plus its argument.
before=$(wc -l < build/gow-live.log)
sh switch/gow/tools/to_ship.sh $((dump - 120)) GOW_PGO_DUMP_SECS=$dump || true
i=0
until tail -n +"$before" build/gow-live.log | grep -q "\[pgo\] dump done"; do
    i=$((i + 1)); [ $i -gt 60 ] && { echo "sem '[pgo] dump done' no log" >&2; break; }
    sleep 5
done
agent close >/dev/null 2>&1 || true
sleep 3
agent rm /atmosphere/contents/$title/exefs/main >/dev/null
rm -rf "$out"; mkdir -p "$out"
agent ls /gowpgo | while IFS="$(printf '\t')" read -r kind size name; do
    name=$(printf "%s" "$name" | tr -d "\r")
    [ "$kind" = f ] && agent get "/gowpgo/$name" "$out/$name" >/dev/null
done
echo "$(ls "$out" | wc -l) arquivos .gcda em $out"
