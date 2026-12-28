#!/bin/sh
# A memory card as a file, with the made-up library of FOLDER on it: sh tools/mocklib/make_card.sh FOLDER CARD.img [MEGABYTES] [fat32]
# For Espressif's emulator (esp-emu --sd CARD.img). exFAT with clusters of 32 KB unless fat32 is said. 39,000 songs need 2048 MB that way, the default, since
# each small file takes a cluster; the file takes less on the disk than it says, as long
# as the disk keeps empty stretches of a file out (APFS and ext4 do).
# Needs components/fatfs, which the first firmware build makes (or: python3 tools/fatfs_patch/patch_fatfs.py), and a C compiler.
set -eu
HERE=$(cd "$(dirname "$0")" && pwd)
ROOT=$(cd "$HERE/../.." && pwd)
[ $# -ge 2 ] || { echo "sh tools/mocklib/make_card.sh FOLDER CARD.img [MEGABYTES]" >&2; exit 2; }
FF=$ROOT/components/fatfs
[ -f "$FF/src/ff.c" ] || python3 "$ROOT/tools/fatfs_patch/patch_fatfs.py"
B=$(mktemp -d "${TMPDIR:-/tmp}/tapedeck-card.XXXXXX")
trap 'rm -rf "$B"' EXIT
mkdir -p "$B/inc/freertos"
# FatFs with the firmware's settings
grep -hE '^CONFIG_(FATFS|WL)_' "$ROOT/sdkconfig.ws43c" | sed -E 's/^([A-Z0-9_]+)=y$/#define \1 1/; s/^([A-Z0-9_]+)=(.*)$/#define \1 \2/' > "$B/inc/sdkconfig.h"
echo '#define portTICK_PERIOD_MS 1' > "$B/inc/freertos/FreeRTOS.h"
: > "$B/inc/freertos/semphr.h"
${CC:-cc} -std=gnu11 -O2 -w -include sys/param.h -include "$B/inc/freertos/FreeRTOS.h" -I"$B/inc" -I"$FF/src" -I"$FF/diskio" \
  "$FF/src/ff.c" "$FF/src/ffunicode.c" "$FF/port/linux/ffsystem.c" "$HERE/make_card.c" -lpthread -o "$B/make_card"
"$B/make_card" "$2" "${3:-2048}" "$1" ${4:-}
