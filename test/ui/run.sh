#!/bin/sh
# Runs the deck's real screen code on this computer: taps and swipes with a pretended finger, checks what happens, and
# leaves a picture of each screen to look at. macOS and Linux; needs a C compiler and python3.
# WIDE=904: with the longer screen of a phone. STORE=1: the apps for the App Store, which have only the library (TD_STORE).
# LVGL comes from the firmware's build (managed_components), or from the folder in $LVGL.
set -eu
HERE=$(cd "$(dirname "$0")" && pwd)
ROOT=$(cd "$HERE/../.." && pwd)
OUT=${TMPDIR:-/tmp}
OUT=${OUT%/}/tapedeck-ui-test${WIDE:+-$WIDE}${STORE:+-store}
LVGL=${LVGL:-$ROOT/managed_components/lvgl__lvgl}
CC=${CC:-cc}
[ -f "$LVGL/lvgl.h" ] || { echo "LVGL isn't at $LVGL. Build the firmware once, or: export LVGL=\$(python3 tools/libs/fetch.py)" >&2; exit 1; }

# as in sdkconfig, but with the computer's own memory functions
CONF="-DLV_CONF_SKIP=1 -DLV_FONT_MONTSERRAT_14=1 -DLV_FONT_MONTSERRAT_20=1 -DLV_FONT_MONTSERRAT_28=1 -DLV_FONT_MONTSERRAT_40=1 -DLV_USE_STDLIB_MALLOC=1 -DLV_USE_SNAPSHOT=1 -DLV_USE_TJPGD=1 -DLV_USE_QRCODE=1"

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

rm -rf "$OUT/pictures" "$OUT/run" "$OUT/o" && mkdir -p "$OUT/pictures" "$OUT/run" "$OUT/o"
{ sed -e '/^ONLY IN THE FIRMWARE/,$d' "$ROOT/NOTICE"; echo; cat "$ROOT/components/wma/COPYING.LGPLv2.1"; echo; cat "$ROOT/LICENSE"; } | sed -e 's/\\/\\\\/g' -e 's/"/\\"/g' -e 's/.*/"&\\n"/' > "$OUT/o/td_notice.h"      # as mac/headers.sh does
cat > "$OUT/cc" <<EOF
#!/bin/sh
exec "$CC" -std=gnu11 -g -O1 -fsanitize=address,undefined -fno-sanitize-recover=undefined -Wall -Wextra -Werror $CONF -DTAPEDECK_BOARD_WS43C ${STORE:+-DTD_STORE} ${WIDE:+-DTD_ANY_WIDTH=$WIDE -DTD_VOCALS} -DTD_ROOT='"card"' \\
  -I"$ROOT/test/host/fake" -I"$ROOT/src" -I"$ROOT/components/audioprints/include" -I"$ROOT/components/streamdb/include" -I"$ROOT/components/audiofiles/include" -I"$ROOT/components/wma/include" -I"$ROOT/components/soundkit/include" -I"$ROOT/components/soundscapes/include" -I"$ROOT/components/webtext/include" -I"$ROOT/components/musicweb/include" -I"$ROOT/components/netkit/include" -I"$ROOT/components/songid/include" -I"$ROOT/components/songparts/include" -I"$ROOT/components/soundcategories/include" -I"$ROOT/components/minimdns/include" -I"$OUT/o" -isystem "$LVGL" "\$@"
EOF
chmod +x "$OUT/cc"

echo "== the deck's code"
export OUT
(cd "$ROOT/src" && ls ../components/songparts/src/record.c ../components/soundcategories/src/tags.c ../components/soundcategories/src/tags_data.c ../components/soundcategories/src/says.c ../components/soundcategories/src/clusters.c ../components/audioprints/src/print.c ../components/audioprints/src/slices.c ../components/audioprints/src/slices_same.c ../components/streamdb/src/flow.c ../components/audiofiles/src/bigfile.c ui/*.c ui/fonts/*.c lib/*.c ../components/soundkit/src/effects.c ../components/audiofiles/src/pcm_conv.c ../components/audiofiles/src/chan_mix.c ../components/netkit/src/net_hold.c ../components/netkit/src/net_brain.c play/play_queue.c ../components/audiofiles/src/media_read.c ../components/audiofiles/src/asf_file.c play/media_scape.c ../components/soundscapes/src/scape.c ../components/soundscapes/src/surf.c ../components/soundscapes/src/rain.c ../components/soundscapes/src/brook.c ../components/soundscapes/src/synth.c ../components/soundscapes/src/scape_cover.c ../components/audiofiles/src/mp3_file.c \
   app/zones.c app/disk.c app/gate.c ../components/musicweb/src/stations.c ../components/musicweb/src/air.c ../components/musicweb/src/hls.c ../components/musicweb/src/lyrics_find.c ../components/musicweb/src/art_find.c ../components/songid/src/song_id.c ../components/webtext/src/webtext.c rec/rec_files.c ../components/audiofiles/src/wav_file.c ../components/audiofiles/src/flac_file.c ../components/audiofiles/src/ogg_opus_writer.c | grep -v "lv_mem_psram\|art_find\|extras\|jpeg_write" \
   | xargs -P "$(getconf _NPROCESSORS_ONLN)" -I{} sh -c '"$OUT/cc" -c "$1" -o "$OUT/o/$(basename "$1" .c).o"' - {})

run() # test_$1.c, $2.c for what is called and not needed, and the objects
{
  t=$1 stubs=$2; shift 2
  "$OUT/cc" "$HERE/test_$t.c" ${stubs:+"$HERE/$stubs.c"} "$@" "$LIB" -lm -o "$OUT/run/test_$t" || return 1
  mkdir -p "$OUT/run/$t" && cd "$OUT/run/$t" && COVERS="$HERE/covers" "$OUT/run/test_$t"
}
set --
for f in ui_cassette ui_details ui_glide ui_lyrics ui_next ui_parts ui_stripes ui_text ui_marker_15 ui_marker_17 ui_marker_22 ui_marker_28 ui_marker_40 artwork stripes lyrics; do set -- "$@" "$OUT/o/$f.o"; done
TESTS="case words"; PAGES="deck song find history settings radio workbench"
[ -z "${STORE:-}" ] || { TESTS=; PAGES=store; }
for t in $TESTS; do (rc=0; run "$t" stubs "$@" > "$OUT/run/$t.log" 2>&1 || rc=$?; echo $rc > "$OUT/run/$t.rc") & done
GLIDE=glide; [ -z "${STORE:-}" ] || GLIDE=
[ -z "$GLIDE" ] || (rc=0; run glide "" "$OUT/o/ui_glide.o" > "$OUT/run/glide.log" 2>&1 || rc=$?; echo $rc > "$OUT/run/glide.rc") &
TURN=turn; [ -z "${STORE:-}${WIDE:-}" ] || TURN=                            # the boards' upright screen
[ -z "$TURN" ] || (rc=0; run turn "" -I"$HERE/fake" "$ROOT/src/board/turn.c" > "$OUT/run/turn.log" 2>&1 || rc=$?; echo $rc > "$OUT/run/turn.rc") &
for t in $PAGES; do (rc=0; run "$t" stubs_pages "$OUT"/o/*.o > "$OUT/run/$t.log" 2>&1 || rc=$?; echo $rc > "$OUT/run/$t.rc") & done
AIR=air                                                                  # the radio on the search screen: the boards and the apps for the App Store. phone: where the sound goes and is recorded from: only the boards
[ -n "${STORE:-}" ] || AIR="air phone outs"
if :; then
  mkdir -p "$OUT/o_air" "$OUT/o_phone" "$OUT/o_outs"
  for t in $AIR; do
    [ $t = air ] && WITH=-DTD_RADIO_FIND || WITH="-DTD_OUTS -DTD_NO_EAR -DTD_NO_PRINTS"
    [ $t != outs ] || WITH="$WITH -UTAPEDECK_BOARD_WS43C -DTAPEDECK_BOARD_COREBOARD1 -DTD_AMP_MA12070P"       # with an amplifier for external speakers
    (rc=0; { for f in ui ui_find; do "$OUT/cc" $WITH -c "$ROOT/src/ui/$f.c" -o "$OUT/o_$t/$f.o"; done && run $t stubs_pages $WITH "$OUT/o_$t"/*.o $(ls "$OUT"/o/*.o | grep -Ev '/(ui|ui_find)[.]o$'); } > "$OUT/run/$t.log" 2>&1 || rc=$?; echo $rc > "$OUT/run/$t.rc") &
  done
fi
BOARD=                                                                   # the search screen as on a board: its task never waits for the card
if [ "$(uname)" = Darwin ] && [ -z "${STORE:-}${WIDE:-}" ]; then
  BOARD=board
  mkdir -p "$OUT/o_board"
  (rc=0; { for f in lib/library lib/lines lib/filters ui/ui_find ui/ui; do W=-Dfopen=watched_open; [ $f != lib/library ] || W=-DLIB_WATCH; "$OUT/cc" -DLINES_TASK $W -include "$HERE/watched.h" -c "$ROOT/src/$f.c" -o "$OUT/o_board/$(basename $f).o"; done &&
     run board stubs_pages "$OUT/o_board"/*.o $(ls "$OUT"/o/*.o | grep -Ev '/(library|lines|filters|ui_find|ui)[.]o$'); } > "$OUT/run/board.log" 2>&1 || rc=$?; echo $rc > "$OUT/run/board.rc") &
fi
if [ "$(uname)" = Darwin ] && [ -z "${STORE:-}" ]; then                  # it makes a JPEG with what the machine has for it (lib/jpeg_write)
  (rc=0; { "$OUT/cc" "$HERE/test_extras.c" "$ROOT/src/net/share.c" "$ROOT/components/netkit/src/seal.c" "$ROOT/src/lib/extras.c" "$ROOT/src/lib/jpeg_write.c" "$OUT/o/artwork.o" "$OUT/o/stripes.o" "$OUT/o/cover.o" "$OUT/o/lyrics.o" "$OUT/o/lyrics_find.o" "$OUT/o/webtext.o" "$OUT/o/library.o" "$OUT/o/path_names.o" "$OUT/o/flow.o" "$OUT/o/device.o" "$OUT/o/song_id.o" "$OUT/o/bigfile.o" "$OUT/o/rec_files.o" "$OUT/o/flac_file.o" "$OUT/o/wav_file.o" "$OUT/o/media_read.o" "$OUT/o/asf_file.o" "$OUT/o/mp3_file.o" "$OUT/o/scape.o" "$OUT/o/surf.o" "$OUT/o/rain.o" "$OUT/o/brook.o" "$OUT/o/synth.o" "$OUT/o/scape_cover.o" "$OUT/o/pcm_conv.o" "$OUT/o/chan_mix.o" "$OUT/o/stations.o" "$OUT/o/air.o" "$OUT/o/hls.o" "$LIB" -framework ImageIO -framework CoreGraphics -framework CoreFoundation -lm -o "$OUT/run/test_extras" &&
     mkdir -p "$OUT/run/extras" && "$OUT/run/test_extras" "$OUT/run/extras" "$HERE/covers"; } > "$OUT/run/extras.log" 2>&1 || rc=$?; echo $rc > "$OUT/run/extras.rc") &
  LAST=extras
fi
wait
bad=0
for t in $TESTS $GLIDE $TURN $PAGES $AIR $BOARD ${LAST:-}; do
  grep -v "songs (.* read, " "$OUT/run/$t.log" || true
  [ ! -f "$OUT/run/$t/fail.ppm" ] || mv "$OUT/run/$t/fail.ppm" "$OUT/pictures/fail_$t.ppm"
  [ "$(cat "$OUT/run/$t.rc")" = 0 ] || { grep -q "^$t: FAILED" "$OUT/run/$t.log" || echo "$t: FAILED, stopped early"; bad=1; }
  for f in "$OUT/run/$t"/*.ppm; do [ ! -f "$f" ] || mv "$f" "$OUT/pictures/"; done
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
