#!/bin/sh
# exFAT test (macOS): the patched ESP-IDF FatFs against exFAT "SDXC cards" of 64 GB and 2 TB (sparse
# images, a few MB on disk). Works only on the disk image it creates; never on a real disk.
set -eu
HERE=$(cd "$(dirname "$0")" && pwd)
ROOT=$(cd "$HERE/../.." && pwd)
OUT=$(mktemp -d "${TMPDIR:-/tmp}/tapedeck-exfat.XXXXXX")
DEV=
cleanup() { [ -z "$DEV" ] || hdiutil detach "$DEV" >/dev/null 2>&1 || hdiutil detach -force "$DEV" >/dev/null; rm -rf "$OUT"; }
trap cleanup EXIT
attach() { hdiutil attach -imagekey diskimage-class=CRawDiskImage "$@" "$OUT/card.img" | awk 'NR==1{print $1}'; }

python3 "$ROOT/tools/fatfs_patch/patch_fatfs.py"
FF="$ROOT/components/fatfs"

echo "== build FatFs with the firmware's settings"
mkdir -p "$OUT/inc/freertos"
{ grep -hE '^CONFIG_(FATFS|WL)_' "$ROOT/sdkconfig.korvo1" | sed -E 's/^([A-Z0-9_]+)=y$/#define \1 1/; s/^([A-Z0-9_]+)=(.*)$/#define \1 \2/'; } > "$OUT/inc/sdkconfig.h"
echo '#define portTICK_PERIOD_MS 1' > "$OUT/inc/freertos/FreeRTOS.h"
: > "$OUT/inc/freertos/semphr.h"
cc -std=gnu11 -O1 -g -fsanitize=address,undefined -fno-sanitize=alignment -include sys/param.h \
   -include "$OUT/inc/freertos/FreeRTOS.h" -I"$OUT/inc" -I"$FF/src" -I"$FF/diskio" \
   "$FF/src/ff.c" "$FF/src/ffunicode.c" "$FF/port/linux/ffsystem.c" "$HERE/test_exfat.c" -o "$OUT/test_exfat"
card() {                       # GB as sold, bytes
echo "== macOS formats a $1 GB card: MBR + exFAT"
rm -f "$OUT/card.img"
truncate -s "$2" "$OUT/card.img"
DEV=$(attach -nomount)
diskutil partitionDisk "$DEV" MBR ExFAT TDTEST 100% >/dev/null
VOL=$(diskutil info "${DEV}s1" | sed -n 's/^ *Mount Point: *//p')
mkdir -p "$VOL/TapeDeck/Library/Björk"
printf 'hello from mac' > "$VOL/TapeDeck/Library/Björk/Jóga – 音楽.txt"
hdiutil detach "$DEV" >/dev/null; DEV=

"$OUT/test_exfat" "$OUT/card.img"

echo "== macOS checks the file system and reads the file back"
DEV=$(attach -nomount)
fsck_exfat -n "${DEV}s1"
hdiutil detach "$DEV" >/dev/null
DEV=$(attach -readonly)
VOL=$(diskutil info "${DEV}s1" | sed -n 's/^ *Mount Point: *//p')
python3 -I - "$VOL/TapeDeck/Library/Björk/01 Été.m4a" <<'PY'
import sys
got = open(sys.argv[1], "rb").read()
want = bytearray(b"".join(bytes((1 + i * 7 + b * 13) & 255 for i in range(256)) * 256 for b in range(100)))
want[100:107] = b"PATCHED"
assert got == want, "content differs"
print("identical:", len(got), "bytes")
PY
hdiutil detach "$DEV" >/dev/null; DEV=
}

card 64 64000000000
card 2000 2000398934016         # its last sectors need all 32 bits
echo "EXFAT TEST PASSED"
