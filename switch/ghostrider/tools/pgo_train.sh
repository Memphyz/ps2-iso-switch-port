#!/bin/sh
# Trains the profile for GOW_PGO=use (docs/guia/09-desempenho.md): puts the
# instrumented build (GOW_PGO=generate, default build/gr-nx-pgo) in the
# installed NSP's exefs and plays each zone named, opened straight away and
# fought by the pad script of zone_tour.sh. The counters of each run add to
# those on the card (libgcov merges them), so the profile covers them all: one
# trained on the first level alone left the bike and the bosses' code with the
# optimiser's guesses. Copies the .gcda files from sdmc:/grpgo to
# build/gr-pgo-data at the end. The instrumented build stays installed: put
# the final one over it.
#
#   sh switch/ghostrider/tools/pgo_train.sh <dump secs> <zone> [zone ...]
#
# PGO_BUILD=<build dir>. Needs the USB cable and log_listen.py running.
set -e
root=$(cd "$(dirname "$0")/../../.." && pwd)
cd "$root"
dump=$1; shift
build=${PGO_BUILD:-build/gr-nx-pgo}
title=01004752C0D10000
out=build/gr-pgo-data
agent() { MSYS_NO_PATHCONV=1 py nxagent/nxagent.py --usb "$@"; }
open=$(agent app)
case "$open" in
*"$title"*) agent close >/dev/null 2>&1; sleep 3 ;;
*nenhum*) ;;
*) echo "outro app aberto ($open): não mexo" >&2; exit 1 ;;
esac
C:/devkitPro/msys2/usr/bin/bash.exe -lc "cd '$root/$build' && /opt/devkitpro/devkitA64/bin/aarch64-none-elf-strip -g -o gow-nodebug.elf gow.elf && /opt/devkitpro/tools/bin/elf2nso gow-nodebug.elf main.nso && /opt/devkitpro/tools/bin/npdmtool '$root/switch/ghostrider/nsp/gow.json' main.npdm"
agent rm /grpgo >/dev/null 2>&1 || true
agent mkdir /atmosphere/contents/$title/exefs >/dev/null 2>&1 || true
agent put "$build/main.npdm" /atmosphere/contents/$title/exefs/main.npdm >/dev/null
agent put "$build/main.nso" /atmosphere/contents/$title/exefs/main >/dev/null
echo "GOW_PGO_DUMP_SECS=$dump" > build/gr-pgo-env.txt
for zone in "$@"; do
    TOUR_PROFILE= TOUR_ENV=build/gr-pgo-env.txt sh switch/ghostrider/tools/zone_tour.sh build/gr-pgo-tour $((dump + ${PGO_DUMP_TIME:-200})) "$zone"
    grep -aq "\[pgo\] dump done" "build/gr-pgo-tour/$zone.log" || echo "$zone: sem '[pgo] dump done' no log" >&2
done
rm -rf "$out.old"; [ -d "$out" ] && mv "$out" "$out.old"
mkdir -p "$out"
agent ls /grpgo | while IFS="$(printf '\t')" read -r kind size name; do
    name=$(printf "%s" "$name" | tr -d "\r")
    [ "$kind" = f ] && agent get "/grpgo/$name" "$out/$name" >/dev/null
done
echo "$(ls "$out" | wc -l) arquivos .gcda em $out"
