#!/bin/sh
# Our FLAC files read by the real flac, and its files, made with all kinds of options, by us: flac_both.sh TEST_FLAC DIR
set -eu
T=$1; D=$2
# the real one reads ours ...
rm -f $D/cut*.flac
for i in 0 1 2 3 4 5 6 7 8; do
  flac -d -s -f --force-raw-format --endian=little --sign=signed $D/f$i.flac -o $D/x.raw; cmp $D/x.raw $D/f$i.raw || exit 1
done
echo "flac reads all of ours, bit for bit"
# ... and we read all it can make
R="--force-raw-format --endian=little --sign=signed"
n=0
while read i r c b o; do
  flac -s -f $R --sample-rate=$r --channels=$c --bps=$b $o $D/f$i.raw -o $D/y.flac || exit 1
  $T -d $D/y.flac $D/y.raw >/dev/null && cmp $D/y.raw $D/f$i.raw || { echo "FAIL $i $o"; exit 1; }
  n=$((n+1))
done <<X
0 48000 2 16 -0
0 48000 2 16 -8
0 48000 2 16 -8ep --blocksize=1152
0 48000 2 16 --lax -l32 -b16384 -r15
1 44100 2 24 -8
1 44100 2 24 -5 -b576
2 16000 1 16 -8
3 96000 8 24 -5
4 192000 4 24 --lax -l32 -b4608
5 88200 3 16 -3
6 37800 2 16 -8
7 11111 1 24 --lax -8 -b1000
8 8000 2 24 -8 --padding=100
X
echo "we read all $n of flac's"
