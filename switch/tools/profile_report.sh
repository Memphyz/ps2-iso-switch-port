#!/bin/sh
# Names the game thread's samples (switch/src/nx_profile.cpp): the functions
# where the thread was (self) and the ones on its stack (total), heaviest
# first.
#   switch/tools/profile_report.sh build/nx/ghclassic.elf profile/*.txt
set -e
elf="$1"
shift
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
cat "$@" > "$work/samples"
# Every address once, named by addr2line (one name per line, in order).
awk '{for (i = 2; i <= NF; ++i) print $i}' "$work/samples" | sort -u > "$work/addresses"
sed 's/^/0x/' "$work/addresses" | aarch64-none-elf-addr2line -f -C -e "$elf" |
    awk 'NR % 2 == 1' > "$work/names"
paste -d'\t' "$work/addresses" "$work/names" > "$work/map"
awk -F'\t' '
    FNR == NR { name[$1] = $2; next }
    {
        split($0, f, " ")
        n = f[1]; total += n
        self[name[f[2]]] += n
        delete seen
        for (i = 2; i in f; ++i) {
            fn = name[f[i]]
            if (!(fn in seen)) { seen[fn] = 1; incl[fn] += n }
        }
    }
    END {
        printf "%d samples\n\n-- self (where the thread was)\n", total
        for (fn in self) printf "%6.2f%%  %s\n", 100 * self[fn] / total, fn | "sort -rn | head -40"
        close("sort -rn | head -40")
        printf "\n-- total (on the stack)\n"
        for (fn in incl) printf "%6.2f%%  %s\n", 100 * incl[fn] / total, fn | "sort -rn | head -40"
    }' "$work/map" "$work/samples"
