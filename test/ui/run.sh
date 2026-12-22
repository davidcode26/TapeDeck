#!/bin/sh
# Runs the deck's real screen code on this computer: taps and swipes with a pretended finger, checks what happens, and
# leaves a picture of each screen to look at. macOS and Linux; needs a C compiler and python3.
# LVGL comes from the firmware's build (managed_components), or from the folder in $LVGL.
set -eu
HERE=$(cd "$(dirname "$0")" && pwd)
ROOT=$(cd "$HERE/../.." && pwd)
OUT=${TMPDIR:-/tmp}
OUT=${OUT%/}/tapedeck-ui-test
LVGL=${LVGL:-$ROOT/managed_components/lvgl__lvgl}
CC=${CC:-cc}
[ -f "$LVGL/lvgl.h" ] || { echo "LVGL isn't at $LVGL. Build the firmware once, or set LVGL to its folder." >&2; exit 1; }

# as in sdkconfig, but with the computer's own memory functions
CONF="-DLV_CONF_SKIP=1 -DLV_FONT_MONTSERRAT_14=1 -DLV_FONT_MONTSERRAT_20=1 -DLV_FONT_MONTSERRAT_28=1 -DLV_FONT_MONTSERRAT_40=1 -DLV_USE_STDLIB_MALLOC=1 -DLV_USE_SNAPSHOT=1 -DLV_USE_TJPGD=1"

# LVGL takes a minute, so it is kept until it or its options change
KEY=$( { "$CC" --version; echo "$LVGL $CONF"; cat "$LVGL/lv_version.h"; } | cksum | cut -d' ' -f1)
LIB=$OUT/lvgl-$KEY.a
if [ ! -f "$LIB" ]; then
  echo "== LVGL, once"
  rm -rf "$OUT/lvgl" && mkdir -p "$OUT/lvgl"
  export CC CONF LVGL OUT
  (cd "$LVGL/src" && find . -name '*.c' | cut -c3-) | xargs -P "$(getconf _NPROCESSORS_ONLN)" -I{} \
    sh -c '$CC -O1 -w $CONF -I"$LVGL" -c "$LVGL/src/$1" -o "$OUT/lvgl/$(echo "$1" | tr / _).o"' - {}
  rm -f "$LIB.tmp"
  ar rcs "$LIB.tmp" "$OUT"/lvgl/*.o
  mv "$LIB.tmp" "$LIB"
fi

rm -rf "$OUT/pictures" && mkdir -p "$OUT/pictures"
bad=0
for t in case words; do
  echo "== $t"
  # shellcheck disable=SC2086
  "$CC" -std=gnu11 -g -O1 -fsanitize=address,undefined -fno-sanitize-recover=undefined -Wall -Wextra -Werror $CONF -DTAPEDECK_BOARD_WS43C \
     -I"$ROOT/test/host/fake" -I"$ROOT/src" -isystem "$LVGL" "$HERE/test_$t.c" "$HERE/stubs.c" \
     "$ROOT"/src/ui/ui_cassette.c "$ROOT"/src/ui/ui_lyrics.c "$ROOT"/src/ui/ui_next.c "$ROOT"/src/ui/ui_parts.c "$ROOT"/src/ui/ui_stripes.c "$ROOT"/src/ui/ui_text.c "$ROOT"/src/ui/fonts/*.c \
     "$ROOT/src/lib/artwork.c" "$ROOT/src/lib/stripes.c" "$ROOT/src/lib/lyrics.c" "$LIB" -lm -o "$OUT/test_$t"
  (cd "$OUT/pictures" && COVERS="$HERE/covers" "$OUT/test_$t") || bad=1
done

python3 -I - "$OUT/pictures" <<'EOF'
import glob, os, struct, sys, zlib
for f in glob.glob(sys.argv[1] + "/*.ppm"):
    with open(f, "rb") as i:
        w, h = map(int, i.readline().split()[1:3]); d = i.read()
    rows = b"".join(b"\0" + d[y * w * 3:(y + 1) * w * 3] for y in range(h))
    part = lambda k, b: struct.pack(">I", len(b)) + k + b + struct.pack(">I", zlib.crc32(k + b))
    with open(f[:-3] + "png", "wb") as o:
        o.write(b"\x89PNG\r\n\x1a\n" + part(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0)) + part(b"IDAT", zlib.compress(rows)) + part(b"IEND", b""))
    os.remove(f)
EOF
echo "Pictures: $OUT/pictures"
exit $bad
