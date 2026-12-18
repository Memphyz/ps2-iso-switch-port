#!/bin/sh
# Run the PC version hidden and without sound: pc_run.sh <folder under build/gr-test> <seconds> [VAR=value ...]
root=$(cd "$(dirname "$0")/../../.." && pwd)
out="$root/build/gr-test/$1"; secs=$2; shift 2
mkdir -p "$out" && cd "$out" || exit 1
env GOW_WINDOW_HIDDEN=1 GOW_AUDIO=0 GOW_ICONOS=0 "$@" timeout "$secs" /c/gr-build-clang/ps2xRuntime/ps2EntryRunner.exe \
    "$(cygpath -w "$root/build/gr-pc/data/ghostrider/discs/usa/SLUS_213.06")" > run.log 2>&1
echo "rc=$? lines=$(wc -l < run.log) in $out"
