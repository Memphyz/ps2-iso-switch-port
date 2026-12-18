#!/bin/sh
# One test round of the installed Ghost Rider NSP: close it if it is the one
# open (never another app), put the new build in its exefs (Atmosphère's
# override), open it and wait. The log arrives over TCP when env.txt names
# this PC (GOW_LOG_HOST, switch/ghostrider/tools/log_listen.py running).
#
#   sh switch/ghostrider/tools/redeploy.sh [seconds to wait]
set -e
root=$(cd "$(dirname "$0")/../../.." && pwd)
cd "$root"
export MSYS_NO_PATHCONV=1
agent="py nxagent/nxagent.py"
title=01004752C0D10000
open=$($agent app)
case "$open" in
*"$title"*) $agent close >/dev/null 2>&1; sleep 3 ;;
*nenhum*) ;;
*) echo "outro app aberto ($open): não mexo" >&2; exit 1 ;;
esac
C:/devkitPro/msys2/usr/bin/bash.exe -lc "cd '$root/build/gr-nx' && /opt/devkitpro/devkitA64/bin/aarch64-none-elf-strip -g -o gow-nodebug.elf gow.elf && /opt/devkitpro/tools/bin/elf2nso gow-nodebug.elf main.nso"
$agent put build/gr-nx/main.nso /atmosphere/contents/$title/exefs/main >/dev/null
$agent launch --title $title >/dev/null
sleep "${1:-30}"
$agent app
