# run.sh <exe> <reps> : warm total ms + mismatches per corpus, regions on
export GOW_VU1N_X64=0 GOW_VU1_FAST=1 GOW_VU1N_REGIONS=${RG:-1}
for t in seq-RHOD10 seq-RHOD40 seq-PAL30 tasks-rhodes; do
 ./$1.exe ../../vu1cap2/$t.bin $2 2>/dev/null | awk -v t=$t -F'warm_median_us=' '/warm/{s+=$2}/records=/{e=$0}END{printf "%-13s %8.2f ms  %s\n",t,s/1000,e}'
done
