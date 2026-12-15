#!/bin/sh
# A/B on the ship: runs each configuration <rounds> times, alternating, and
# prints each run's mean game frame rate over the windows after the opening
# (t >= 135 s; windows over 45 Hz are left out: when Kratos dies the death
# screen runs at 60), then each configuration's mean. A run's scene is not the same
# every time (where Kratos stands, what is on screen), so one run can be off
# by 50%: compare means of several rounds.
#
#   sh switch/gow2/tools/ab_ship.sh <rounds> <secs> "<KEY=VALUE ...>" "<KEY=VALUE ...>" ...
#
# "-" stands for no extra settings. AB_SCENE=title measures the title screen
# instead (t >= 10 s of a 45 s run): the same picture every run, so its rate
# barely moves between runs, a steadier bench than the ship for GS and VU1
# changes.
cd "$(dirname "$0")/../../.."
export MSYS_NO_PATHCONV=1
rounds=$1 secs=$2
shift 2
results=$(mktemp)
r=1
while [ "$r" -le "$rounds" ]; do
    for cfg in "$@"; do
        [ "$cfg" = "-" ] && args="" || args=$cfg
        app=$(py nxagent/nxagent.py app)
        case "$app" in
        *01004757C0D20000*) ;;
        *[0-9A-F][0-9A-F][0-9A-F][0-9A-F]*) echo "another title is open ($app): stopping" >&2; exit 1 ;;
        esac
        # shellcheck disable=SC2086
        if [ "${AB_SCENE:-ship}" = title ]; then
            from=10
            timeout 600 sh switch/gow2/tools/try_env.sh 45 GOW_PERF_DIAG=1 $args >/dev/null 2>&1
        else
            from=135
            timeout 600 sh switch/gow2/tools/to_ship.sh "$secs" GOW_PERF_DIAG=1 $args >/dev/null 2>&1
        fi
        fps=$(awk '/=== connection/{c=NR} {l[NR]=$0} END{for(i=c;i<=NR;i++) print l[i]}' build/gow2-live.log |
            grep -a "\[gow-perf\]" | sed -n 's/.*t=\([0-9.]*\).*guest_flip_hz=\([0-9.]*\).*/\1 \2/p' |
            awk -v from="$from" '$1 >= from && $2 < 45 {s += $2; n++} END {if (n) printf "%.2f", s / n; else print "none"}')
        echo "round $r [$cfg]: $fps"
        echo "$cfg	$fps" >>"$results"
    done
    r=$((r + 1))
done
echo "## means"
for cfg in "$@"; do
    awk -F'\t' -v c="$cfg" '$1 == c && $2 != "none" {s += $2; n++} END {printf "%.2f over %d runs  [%s]\n", n ? s / n : 0, n, c}' "$results"
done
rm -f "$results"
