#!/bin/sh
# Rewrite a patch of pc-patches/ from the edited PC runtime (build/gr-pc/engine/runtime):
#   pc_patch.sh <name> <folder with the files before the edit, under build/gr-pc/data>
# The folder holds the files with their path inside the runtime. The text above the first "diff --git" is kept.
out="$(cd "$(dirname "$0")/.." && pwd)/games/ghostrider/pc-patches/$1.patch"
cd "$(dirname "$0")/../../../build/gr-pc/engine/runtime" || exit 1
before=../../data/$2
new=$(mktemp)
{
    [ -f "$out" ] && sed '/^diff --git/,$d' "$out"
    (cd "$before" && find . -type f | sed 's|^\./||' | sort) | while read -r f; do
        cmp -s "$before/$f" "$f" && continue
        echo "diff --git a/$f b/$f"
        diff -u --label "a/$f" --label "b/$f" "$before/$f" "$f"
    done
} | sed 's/\r$//' > "$new"
cp "$new" "$out" && rm "$new"
grep -c '^@@' "$out"
