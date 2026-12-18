#!/bin/sh
# Opens each zone of the game on the console (GR_START), fights by itself with
# the game's own invincibility, and collects the frame rate, three screenshots,
# the profile and the VU1 programs that had no native code.
#
#   sh switch/ghostrider/tools/zone_tour.sh <out dir> <seconds per zone> <zone> [zone ...]
#
# Needs the console on the USB cable, the game installed and log_listen.py
# writing build/gr-live.log. TOUR_ENV=<file>: more lines for env.txt.
# TOUR_PROFILE="<window> ...": copies those windows (20 s each) of every thread's
# profile to <zone>-t<thread>-<window>.txt.
cd "$(dirname "$0")/../../.." || exit 1
export MSYS_NO_PATHCONV=1
agent() { py nxagent/nxagent.py --usb "$@"; }
title=01004752C0D10000
out=$1; secs=$2; shift 2
mkdir -p "$out"
host=${GOW_LOG_HOST:-$(grep -h GOW_LOG_HOST build/gr-env-play.txt | cut -d= -f2)}
for zone in "$@"; do
    agent close >/dev/null 2>&1; sleep 2
    # on the bike R1 accelerates and up leans; on foot R1 blocks
    case $zone in
    *B_*) pad="14-400/1.3:x,20-400:r1,21-400/0.9:sq,23-400/3.1:lleft,24.5-400/3.1:lright" ;;
    *) pad="14-400/1.3:x,20-400/0.7:sq,21-400/2.9:tri,22-400/6.1:o,20-26:lup,28-31:lright,32-38:lup,40-43:lleft,44-50:lup,52-54:ldown,56-62:lup,64-67:lright,68-76:lup,78-82:lleft,84-400:lup" ;;
    esac
    {
        echo "GOW_LOG_HOST=$host"; echo GOW_PERF_DIAG=1; echo GOW_NX_BUSY=1; echo GOW_AUDIO_JITTER_DIAG=1
        echo "GOW_MC0=sdmc:/switch/ghostrider/mc-test/Mcd001.ps2"; echo GR_CHEATS=1,7,9
        echo "GR_START=$zone"; echo "GR_PAD_SCRIPT=$pad"
        [ -n "$TOUR_PROFILE" ] && echo GOW_NX_PROFILE=1
        [ -n "$TOUR_ENV" ] && cat "$TOUR_ENV"
    } > "$out/env.txt"
    for w in $TOUR_PROFILE; do for t in 0 1 2 3 4 5; do agent rm /switch/ghostrider/profile/t$t-$w.txt >/dev/null 2>&1; done; done
    agent put "$out/env.txt" /switch/ghostrider/env.txt >/dev/null || { echo "$zone: sem console"; exit 1; }
    # the console's capture service is busy now and then, and launch needs it
    for try in 1 2 3 4; do agent launch --title $title >/dev/null 2>&1 && break; sleep 8; done
    began=$(date +%s)
    for at in 24 $((secs * 2 / 3)) $((secs - 4)) $secs; do
        while [ $(($(date +%s) - began)) -lt $at ]; do sleep 0.3; done
        [ $at = $secs ] || agent shot "$out/$zone-$at.jpg" >/dev/null 2>&1
    done
    state=$(agent app | head -1)
    from=$(grep -an "=== connection" build/gr-live.log | tail -1 | cut -d: -f1)
    tail -n +"$from" build/gr-live.log > "$out/$zone.log"
    if [ -n "$TOUR_PROFILE" ]; then
        for w in $TOUR_PROFILE; do for t in 0 1 2 3 4 5; do
            agent get /switch/ghostrider/profile/t$t-$w.txt "$out/$zone-t$t-$w.txt" >/dev/null 2>&1 || echo "$zone: sem perfil t$t-$w" >&2
        done; done
    fi
    echo "$zone | $(grep -a gow-perf "$out/$zone.log" | awk '{split($2,a,"=");if(a[2]>19){for(i=1;i<=NF;i++){split($i,b,"=");if(b[1]=="host_hz"){n++;s+=b[2];if(!m||b[2]<m)m=b[2]}if(b[1]=="vu_ms"&&b[2]>v)v=b[2];if(b[1]=="ee_ms"&&b[2]>e)e=b[2]}}}END{printf "fps avg %.1f min %.1f | vu max %d ee max %d",s/(n?n:1),m,v,e}') | $(grep -a "threads busy" "$out/$zone.log" | tail -1 | cut -d: -f2 | tr -d '\r') | $(case $state in *$title*) echo ok ;; *) echo "FECHOU: $state" ;; esac)"
done
agent close >/dev/null 2>&1
