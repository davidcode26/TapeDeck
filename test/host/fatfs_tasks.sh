#!/bin/sh
# Several tasks on one card at once (macOS): the patched ESP-IDF FatFs with the firmware's settings and real
# threads, on exFAT and FAT32, with and without ThreadSanitizer; then macOS checks the file system.
# fatfs_tasks.sh [SECONDS]. Works only on the disk images it creates; never on a real disk.
set -eu
SECS=${1:-20}
HERE=$(cd "$(dirname "$0")" && pwd)
ROOT=$(cd "$HERE/../.." && pwd)
OUT=$(mktemp -d "${TMPDIR:-/tmp}/tapedeck-tasks.XXXXXX")
DEV=
cleanup() { [ -z "$DEV" ] || hdiutil detach "$DEV" >/dev/null 2>&1 || hdiutil detach -force "$DEV" >/dev/null; rm -rf "$OUT"; }
trap cleanup EXIT
attach() { hdiutil attach -nomount -imagekey diskimage-class=CRawDiskImage "$1" | awk 'NR==1{print $1}'; }

python3 "$ROOT/tools/fatfs_patch/patch_fatfs.py"
FF="$ROOT/components/fatfs"
mkdir -p "$OUT/inc/freertos"
{ grep -hE '^CONFIG_(FATFS|WL)_' "$ROOT/sdkconfig.korvo1" | sed -E 's/^([A-Z0-9_]+)=y$/#define \1 1/; s/^([A-Z0-9_]+)=(.*)$/#define \1 \2/'; } > "$OUT/inc/sdkconfig.h"
grep -q "CONFIG_FATFS_FS_LOCK 32" "$OUT/inc/sdkconfig.h"
echo '#define portTICK_PERIOD_MS 1' > "$OUT/inc/freertos/FreeRTOS.h"
: > "$OUT/inc/freertos/semphr.h"
for s in thread address,undefined; do
  cc -std=gnu11 -O1 -g -fsanitize=$s -fno-sanitize=alignment -DBIGFILE_FATFS -include sys/param.h \
     -include "$OUT/inc/freertos/FreeRTOS.h" -I"$OUT/inc" -I"$FF/src" -I"$FF/diskio" -I"$ROOT/src" -I"$ROOT/components/audiofiles/include" -I"$ROOT/components/soundkit/include" -I"$ROOT/components/soundscapes/include" \
     "$FF/src/ff.c" "$FF/src/ffunicode.c" "$ROOT/components/audiofiles/src/bigfile.c" "$HERE/test_fatfs_tasks.c" -o "$OUT/t_${s%%,*}"
done
export TSAN_OPTIONS=halt_on_error=0:exitcode=66
# a stick that is gone while they are at it; each run at another moment
for s in thread address,undefined; do
  cc -std=gnu11 -O1 -g -fsanitize=$s -fno-sanitize=alignment -Wall -Wextra -include sys/param.h -include "$OUT/inc/freertos/FreeRTOS.h" -I"$OUT/inc" -I"$FF/src" -I"$FF/diskio" -I"$ROOT/src" \
     "$FF/src/ff.c" "$FF/src/ffunicode.c" "$ROOT/src/app/gate.c" "$HERE/test_gone.c" -o "$OUT/g_${s%%,*}"
  for i in 1 2 3 4 5 6 7 8 9 10 11 12 13 14 15 16 17 18 19 20; do "$OUT/g_${s%%,*}" $i || { echo "gone: $s sanitizer, run $i"; exit 1; }; done
done
echo "== a stick that is gone: OK"
T="exfat-thread exfat-address fat32-thread fat32-address"
for t in $T; do
  truncate -s 4g "$OUT/$t.img"
  DEV=$(attach "$OUT/$t.img")
  case $t in exfat*) FORMAT=ExFAT ;; *) FORMAT="MS-DOS FAT32" ;; esac
  diskutil partitionDisk "$DEV" MBR "$FORMAT" TDTEST 100% >/dev/null
  hdiutil detach "$DEV" >/dev/null; DEV=
done
# all four at once, each on its own card
for t in $T; do (rc=0; "$OUT/t_${t#*-}" "$OUT/$t.img" "$SECS" > "$OUT/$t.log" 2>&1 || rc=$?; echo $rc > "$OUT/$t.rc") & done
wait
for t in $T; do
  echo "== $t sanitizer: exit $(cat "$OUT/$t.rc")"
  cat "$OUT/$t.log"
  [ "$(cat "$OUT/$t.rc")" = 0 ]
  DEV=$(attach "$OUT/$t.img")
  case $t in exfat*) fsck_exfat -n "${DEV}s1" ;; *) fsck_msdos -n "${DEV}s1" ;; esac
  hdiutil detach "$DEV" >/dev/null; DEV=
done
echo "SEVERAL TASKS TEST PASSED"
