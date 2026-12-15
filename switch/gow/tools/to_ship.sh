#!/bin/sh
# Launches God of War with the given env.txt settings and plays into the first
# gameplay (the ship, after the opening scene and video), with the console's
# controller through nxagent: New Game, Hero. Then waits <secs> more and
# prints the last [gow-perf] lines.
#
#   sh switch/gow/tools/to_ship.sh <secs> [KEY=VALUE ...]
#
# The south face button is the Switch's B (SDL3 maps by position).
set -e
cd "$(dirname "$0")/../../.."
export MSYS_NO_PATHCONV=1
secs=${1:-60}
shift || true
# Without the receiver the log goes to the SD, and old lines would pass for new.
netstat -an | grep -q ":28771 .*LISTEN" || { echo "start log_listen.py first" >&2; exit 1; }
before=$(wc -l < build/gow-live.log)
sh switch/gow/tools/try_env.sh 30 "$@" >/dev/null
py nxagent/nxagent.py press --ms 300 B >/dev/null # New Game
sleep 5
py nxagent/nxagent.py press --ms 300 B >/dev/null # Hero (normal)
# opening scene and video, about two minutes
sleep 115
sleep "$secs"
py nxagent/nxagent.py app
tail -n +$((before + 1)) build/gow-live.log | grep -a "gow-perf\]" | tail -4
