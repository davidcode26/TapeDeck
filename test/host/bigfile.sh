#!/bin/sh
# Recordings over 4 GB (macOS): the firmware's writer, repair and player on the patched ESP-IDF FatFs.
# bigfile.sh exfat | bigfile.sh fat32. Needs 5 GB of free disk space for each, given back at the end.
# Works only on the disk image it creates; never on a real disk.
set -eu
KIND=${1:-exfat}
HERE=$(cd "$(dirname "$0")" && pwd)
ROOT=$(cd "$HERE/../.." && pwd)
OUT=$(mktemp -d "${TMPDIR:-/tmp}/tapedeck-big.XXXXXX")
DEV=
cleanup() { [ -z "$DEV" ] || hdiutil detach "$DEV" >/dev/null 2>&1 || hdiutil detach -force "$DEV" >/dev/null; rm -rf "$OUT"; }
trap cleanup EXIT
attach() { hdiutil attach -nomount -imagekey diskimage-class=CRawDiskImage "$OUT/card.img" | awk 'NR==1{print $1}'; }
case $KIND in exfat) FORMAT=ExFAT ;; fat32) FORMAT="MS-DOS FAT32" ;; *) echo "exfat or fat32?"; exit 2 ;; esac

python3 "$ROOT/tools/fatfs_patch/patch_fatfs.py"
FF="$ROOT/components/fatfs"
truncate -s 16g "$OUT/card.img"
DEV=$(attach)
diskutil partitionDisk "$DEV" MBR "$FORMAT" TDTEST 100% >/dev/null
hdiutil detach "$DEV" >/dev/null; DEV=

mkdir -p "$OUT/inc/freertos"
{ grep -hE '^CONFIG_(FATFS|WL)_' "$ROOT/sdkconfig.korvo1" | sed -E 's/^([A-Z0-9_]+)=y$/#define \1 1/; s/^([A-Z0-9_]+)=(.*)$/#define \1 \2/'; } > "$OUT/inc/sdkconfig.h"
echo '#define portTICK_PERIOD_MS 1' > "$OUT/inc/freertos/FreeRTOS.h"
: > "$OUT/inc/freertos/semphr.h"
cc -std=gnu11 -O2 -g -DBIGFILE_FATFS -include sys/param.h \
   -include "$OUT/inc/freertos/FreeRTOS.h" -I"$OUT/inc" -I"$FF/src" -I"$FF/diskio" -I"$ROOT/src" -I"$ROOT/components/audiofiles/include" -I"$ROOT/components/wma/include" -I"$ROOT/components/soundkit/include" -I"$ROOT/components/soundscapes/include" \
   "$FF/src/ff.c" "$FF/src/ffunicode.c" "$FF/port/linux/ffsystem.c" "$ROOT/components/audiofiles/src/bigfile.c" \
   "$ROOT/components/audiofiles/src/ogg_opus_writer.c" "$ROOT/components/audiofiles/src/media_read.c" "$ROOT/components/audiofiles/src/asf_file.c" "$ROOT/components/soundscapes/src/scape.c" "$ROOT/components/soundscapes/src/surf.c" "$ROOT/components/soundscapes/src/rain.c" "$ROOT/components/soundscapes/src/brook.c" "$ROOT/components/soundscapes/src/synth.c" "$ROOT/components/soundscapes/src/scape_cover.c" "$ROOT/components/audiofiles/src/flac_file.c" "$ROOT/components/audiofiles/src/mp3_file.c" "$ROOT/components/audiofiles/src/wav_file.c" "$ROOT/components/audiofiles/src/pcm_conv.c" "$ROOT/components/audiofiles/src/chan_mix.c" \
   "$HERE/test_bigfile.c" -o "$OUT/test_bigfile"
time "$OUT/test_bigfile" "$OUT/card.img"
DEV=$(attach)
if [ "$KIND" = exfat ]; then fsck_exfat -n "${DEV}s1"; else fsck_msdos -n "${DEV}s1"; fi
echo "BIG FILE TEST PASSED ($KIND)"
