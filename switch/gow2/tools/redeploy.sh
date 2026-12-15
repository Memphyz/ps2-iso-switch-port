#!/bin/sh
# One test round of the installed God of War NSP: close it if it is the one
# open (never another app), put the new build in its exefs (Atmosphère's
# override), open it and wait. The log arrives over TCP when env.txt names
# this PC (GOW_LOG_HOST, switch/gow2/tools/log_listen.py running).
#
#   sh switch/gow2/tools/redeploy.sh [seconds to wait]
set -e
root=$(cd "$(dirname "$0")/../../.." && pwd)
cd "$root"
export MSYS_NO_PATHCONV=1
agent="py nxagent/nxagent.py"
title=01004757C0D20000
open=$($agent app)
case "$open" in
*"$title"*) $agent close >/dev/null 2>&1; sleep 3 ;;
*nenhum*) ;;
*) echo "outro app aberto ($open): não mexo" >&2; exit 1 ;;
esac
C:/devkitPro/msys2/usr/bin/bash.exe -lc "cd '$root/build/gow2-nx' && /opt/devkitpro/tools/bin/elf2nso gow.elf main.nso"
$agent put build/gow2-nx/main.nso /atmosphere/contents/$title/exefs/main >/dev/null
$agent launch --title $title >/dev/null
sleep "${1:-30}"
$agent app
