#!/bin/sh
# Opens the installed Ghost Rider with the given settings in env.txt (one
# KEY=VALUE per argument, besides GOW_LOG_HOST) and reports, after the wait,
# whether it is still open and the new [gow-perf] lines.
#
#   sh switch/ghostrider/tools/try_env.sh <seconds> [KEY=VALUE ...]
set -e
root=$(cd "$(dirname "$0")/../../.." && pwd)
cd "$root"
export MSYS_NO_PATHCONV=1
agent="py nxagent/nxagent.py"
title=01004752C0D10000
wait=$1
shift
host=${GOW_LOG_HOST:-$(ipconfig 2>/dev/null | grep -a "IPv4" | head -1 | sed 's/.*: //' | tr -d '\r')}
env=build/gr-env.txt
echo "GOW_LOG_HOST=$host" > "$env"
for setting in "$@"; do echo "$setting" >> "$env"; done
open=$($agent app)
case "$open" in
*"$title"*) $agent close >/dev/null 2>&1; sleep 3 ;;
*nenhum*) ;;
*) echo "outro app aberto ($open): não mexo" >&2; exit 1 ;;
esac
$agent put "$env" /switch/ghostrider/env.txt >/dev/null
rm -f "$env"
before=$(grep -c "=== connection" build/gr-live.log 2>/dev/null || echo 0)
$agent launch --title $title >/dev/null
sleep "$wait"
echo "app: $($agent app)"
awk -v n="$before" '/=== connection/{c++} c>n' build/gr-live.log | grep -E "\[gow-perf\]|\[gow-speed\]" | tail -4 | cut -c1-260
