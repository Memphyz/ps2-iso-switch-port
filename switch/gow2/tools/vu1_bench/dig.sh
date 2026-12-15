# dig.sh <exe> : digests per record for all corpora into <exe>.dig
export GOW_VU1N_X64=0 GOW_VU1_FAST=1 GOW_VU1N_REGIONS=1
for t in seq-RHOD10 seq-RHOD40 seq-PAL30 seq-RHOD55 tasks-rhodes tasks-consecutive; do ./$1.exe ../../vu1cap2/$t.bin 1 2>/dev/null | grep -o "record=[0-9]* .*digest=[0-9a-f]*" | sed "s/first_us=[0-9.]* //;s/^/$t /"; done > $1.dig
wc -l $1.dig
