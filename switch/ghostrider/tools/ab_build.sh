#!/bin/sh
# A/B of two executables on the first level: "nsp" is the installed NSP's own main,
# "new" is the given NSO through Atmosphère's exefs override. Alternates them
# <rounds> times and prints each run's mean game frame rate after the opening
# (t >= 135 s), then the means. Removes
# the override at the end. AB_BASE=<other.nso> puts that executable on the
# "nsp" side instead of the installed one. Stops if another title is open:
# the run would close it.
#
#   sh switch/ghostrider/tools/ab_build.sh <rounds> <secs> <main.nso> [KEY=VALUE ...]
cd "$(dirname "$0")/../../.."
export MSYS_NO_PATHCONV=1
rounds=$1 secs=$2 nso=$3
shift 3
title=01004752C0D10000
exefs=/atmosphere/contents/$title/exefs
agent() { py nxagent/nxagent.py "$@"; }
results=$(mktemp)
r=1
while [ "$r" -le "$rounds" ]; do
    for which in nsp new; do
        app=$(agent app)
        case "$app" in
        *"$title"*) agent close >/dev/null 2>&1; sleep 3 ;;
        *[0-9A-F][0-9A-F][0-9A-F][0-9A-F]*) echo "another title is open ($app): stopping" >&2; exit 1 ;;
        esac
        if [ "$which" = new ]; then
            agent mkdir $exefs >/dev/null 2>&1
            agent put "$nso" $exefs/main >/dev/null
        elif [ -n "$AB_BASE" ]; then
            agent mkdir $exefs >/dev/null 2>&1
            agent put "$AB_BASE" $exefs/main >/dev/null
        else
            agent rm $exefs/main >/dev/null 2>&1
        fi
        if [ "${AB_SCENE:-level}" = title ]; then # the title screen
            from=10
            timeout 600 sh switch/ghostrider/tools/try_env.sh 45 GOW_PERF_DIAG=1 "$@" >/dev/null 2>&1
        else
            from=135
            timeout 600 sh switch/ghostrider/tools/try_env.sh $((from + secs)) GOW_PERF_DIAG=1 "GR_PAD_SCRIPT=${GR_PAD_SCRIPT:-24:start,30-500/4:x}" "$@" >/dev/null 2>&1
        fi
        fps=$(awk '/=== connection/{c=NR} {l[NR]=$0} END{for(i=c;i<=NR;i++) print l[i]}' build/gr-live.log |
            grep -a "\[gow-perf\]" | sed -n 's/.*t=\([0-9.]*\).*guest_flip_hz=\([0-9.]*\).*/\1 \2/p' |
            awk -v from="$from" '$1 >= from && $2 < 45 {s += $2; n++} END {if (n) printf "%.2f", s / n; else print "none"}')
        echo "round $r [$which]: $fps"
        echo "$which	$fps" >>"$results"
    done
    r=$((r + 1))
done
case "$(agent app)" in
*"$title"*) agent close >/dev/null 2>&1; sleep 3 ;;
esac
agent rm $exefs/main >/dev/null 2>&1
echo "## means"
for which in nsp new; do
    awk -F'\t' -v c="$which" '$1 == c && $2 != "none" {s += $2; n++} END {printf "%.2f over %d runs  [%s]\n", n ? s / n : 0, n, c}' "$results"
done
rm -f "$results"
