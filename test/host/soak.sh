#!/bin/sh
# What matters most on this board: tasks that never step on each other, and memory that doesn't grow.
# The recorder, microphones, board speaker and workbench jobs under ThreadSanitizer; the jobs, the
# speaker, effects and karaoke under AddressSanitizer; and the converter killed forty times.
set -eu
HERE=$(cd "$(dirname "$0")" && pwd); ROOT=$(cd "$HERE/../.." && pwd); cd "$ROOT"
OUT=${TMPDIR:-/tmp}; OUT=${OUT%/}/tapedeck-soak; rm -rf "$OUT"; mkdir -p "$OUT/a/card" "$OUT/t/card"
W="-Wno-psabi -std=gnu11 -g -O1 -Wall -Wextra -Werror -DTAPEDECK_BOARD_WS43C -Itest/host/fake -Isrc -Icomponents/audioprints/include -Icomponents/streamdb/include -Icomponents/audiofiles/include -Icomponents/wma/include -Icomponents/soundkit/include -Icomponents/soundscapes/include -Icomponents/webtext/include -Icomponents/musicweb/include -Icomponents/netkit/include -Icomponents/songid/include -Icomponents/songparts/include -Icomponents/soundcategories/include -Icomponents/minimdns/include"
ASAN="-fsanitize=address,undefined -ftrivial-auto-var-init=pattern"
TSAN="-fsanitize=thread"
export ASAN_OPTIONS=max_malloc_fill_size=1073741824:malloc_fill_byte=183:detect_leaks=0 TSAN_OPTIONS=halt_on_error=0:exitcode=66
FILES="components/audiofiles/src/bigfile.c src/rec/rec_files.c components/audiofiles/src/wav_file.c components/audiofiles/src/flac_file.c components/audiofiles/src/ogg_opus_writer.c components/soundkit/src/resample.c components/audiofiles/src/pcm_conv.c components/audiofiles/src/chan_mix.c"
JOBS="-DTD_VOCALS src/lib/lyrics.c src/app/awake.c src/app/disk.c src/app/gate.c src/work/twins.c src/work/slicer.c src/work/listener.c src/work/borrowed.c src/lib/fits.c src/lib/sounds.c components/soundcategories/src/tags.c components/soundcategories/src/tags_data.c components/songparts/src/*.c src/lib/book.c src/lib/slicebook.c components/audioprints/src/print.c components/audioprints/src/slices.c components/audioprints/src/slices_same.c components/audioprints/src/tones.c components/audiofiles/src/tag_edit.c components/audiofiles/src/mp3_writer.c src/work/jobs.c src/work/render.c components/soundkit/src/denoise.c src/play/decoder.c components/wma/src/wma_dec.c components/audiofiles/src/media_read.c components/audiofiles/src/asf_file.c src/play/media_scape.c components/soundscapes/src/scape.c components/soundscapes/src/surf.c components/soundscapes/src/rain.c components/soundscapes/src/brook.c components/soundscapes/src/synth.c components/soundscapes/src/scape_cover.c components/audiofiles/src/mp3_file.c src/lib/library.c src/lib/path_names.c components/streamdb/src/flow.c src/lib/device.c components/songid/src/song_id.c src/lib/playlist.c components/soundkit/src/effects.c $FILES test/host/test_jobs.c"
[ "$(uname)" != Darwin ] || JOBS="$JOBS -framework Accelerate"          # its sums for the slices
SPK="src/audio/spk_out.c components/audiofiles/src/chan_mix.c src/audio/voice_mix.c components/soundkit/src/effects.c components/audiofiles/src/pcm_conv.c components/soundkit/src/resample.c test/host/test_spk.c"
MIC="-DSPACE_LOOK_S=4 -DRADIO_SONG_MS=2000 src/rec/recorder.c components/audiofiles/src/mp3_writer.c components/audiofiles/src/media_read.c components/audiofiles/src/asf_file.c src/play/media_scape.c components/soundscapes/src/scape.c components/soundscapes/src/surf.c components/soundscapes/src/rain.c components/soundscapes/src/brook.c components/soundscapes/src/synth.c components/soundscapes/src/scape_cover.c components/audiofiles/src/mp3_file.c src/audio/mic.c components/soundkit/src/denoise.c components/audiofiles/src/m4a_writer.c src/bt/bip_xml.c $FILES test/host/test_mic.c"
USO="src/audio/usb_audio.c src/audio/usb_client.c src/audio/usb_spk.c components/audiofiles/src/chan_mix.c test/host/test_usb_spk.c"
USB="src/audio/usb_audio.c src/audio/usb_client.c src/audio/usb_pcm.c src/audio/usb_mic.c src/dsp/in_strip.c components/soundkit/src/resample.c test/host/test_usb_mic.c"
MON="src/audio/monitor.c components/soundkit/src/drift.c components/audiofiles/src/chan_mix.c components/audiofiles/src/pcm_conv.c components/soundkit/src/resample.c test/host/test_monitor.c"
BTM="src/bt/bt_mic.c src/audio/hfp_pcm.c src/audio/usb_pcm.c components/soundkit/src/resample.c test/host/test_bt_mic.c"

echo "== compiling"
cc $W $ASAN "-DTD_ROOT=\"$OUT/a/card\"" -DLABEL_AGAIN_MS=100 $JOBS -o "$OUT/a/jobs" -lm
cc $W $TSAN "-DTD_ROOT=\"$OUT/t/card\"" -DLABEL_AGAIN_MS=100 $JOBS -o "$OUT/t/jobs" -lm
cc $W $ASAN $SPK -o "$OUT/a/spk" -lm
cc $W $TSAN $SPK -o "$OUT/t/spk" -lm
cc $W $TSAN "-DTD_ROOT=\"$OUT/t/card2\"" $MIC -o "$OUT/t/mic" -lm
cc $W $TSAN $USB -o "$OUT/t/usb" -lm
cc $W $TSAN $USO -o "$OUT/t/uso" -lm
cc $W $TSAN $BTM -o "$OUT/t/btm" -lm
cc $W $TSAN $MON -o "$OUT/t/mon" -lm
cc $W $TSAN components/netkit/src/net_brain.c components/netkit/src/net_hold.c components/netkit/test/test_net.c -o "$OUT/t/net"
cc $W $TSAN -DPL_HOST src/app/awake.c src/app/power_rule.c src/app/power_log.c test/host/test_power.c -o "$OUT/t/awake"
cc $W $ASAN components/soundkit/src/effects.c components/soundkit/test/test_effects.c -o "$OUT/a/effects" -lm
cc $W $ASAN src/audio/voice_mix.c components/soundkit/src/effects.c components/audiofiles/src/pcm_conv.c components/audiofiles/src/chan_mix.c components/soundkit/src/resample.c src/lib/lyrics.c components/audiofiles/src/media_read.c components/audiofiles/src/asf_file.c src/play/media_scape.c components/soundscapes/src/scape.c components/soundscapes/src/surf.c components/soundscapes/src/rain.c components/soundscapes/src/brook.c components/soundscapes/src/synth.c components/soundscapes/src/scape_cover.c components/audiofiles/src/flac_file.c components/audiofiles/src/mp3_file.c components/audiofiles/src/bigfile.c components/audiofiles/src/wav_file.c test/host/test_karaoke.c -o "$OUT/a/karaoke" -lm
mkdir -p "$OUT/t/card2"

# together, so they also get in each other's way
echo "== running"
for x in a/jobs t/jobs a/spk t/spk t/mic t/usb t/uso t/btm t/mon t/net t/awake a/effects a/karaoke; do
  (rc=0; case $x in a/karaoke) "$OUT/$x" "$OUT" ;; *) "$OUT/$x" ;; esac > "$OUT/$x.log" 2>&1 || rc=$?; echo $rc > "$OUT/$x.rc") &
  [ -z "${SOAK_ALONE:-}" ] || wait                          # one at a time, for a computer with few cores: some of them keep time
done
wait
bad=0
for x in a/jobs t/jobs a/spk t/spk t/mic t/usb t/uso t/btm t/mon t/net t/awake a/effects a/karaoke; do
  n=$(grep -c "WARNING: ThreadSanitizer\|ERROR: \|runtime error" "$OUT/$x.log" || true)
  echo "$x: exit $(cat "$OUT/$x.rc"), $n reports"
  [ "$(cat "$OUT/$x.rc")" = 0 ] && [ "$n" = 0 ] || { bad=1; grep -E "FAIL|WARNING|ERROR|runtime error|SUMMARY" "$OUT/$x.log" | sort | uniq -c | head; }
done
[ $bad = 0 ] || exit 1

echo "== memory: the same jobs over and over, then lost blocks after a whole test run"
mkdir -p "$OUT/p/card"
# lost blocks: macOS has a program that looks for them in a plain build; elsewhere the compiler's own check is built in
LEAK=; command -v leaks > /dev/null || LEAK=-fsanitize=leak
cc $W "-DTD_ROOT=\"$OUT/p/card\"" $JOBS -o "$OUT/p/jobs" -lm & cc $W $LEAK $SPK -o "$OUT/p/spk" -lm &
cc $W $LEAK "-DTD_ROOT=\"$OUT/p/card2\"" $MIC -o "$OUT/p/mic" -lm & cc $W $LEAK $USB -o "$OUT/p/usb" -lm & cc $W $LEAK $BTM -o "$OUT/p/btm" -lm & cc $W $LEAK $USO -o "$OUT/p/uso" -lm & cc $W $LEAK $MON -o "$OUT/p/mon" -lm & wait
mkdir -p "$OUT/p/card2"
"$OUT/p/jobs" grow 2>/dev/null | tail -1 | tee "$OUT/p/grow.log"; grep -q "^180 jobs" "$OUT/p/grow.log"
if [ -z "$LEAK" ]; then
  for x in spk mic usb uso btm mon; do leaks -q -atExit -- "$OUT/p/$x" > "$OUT/p/$x.leaks" 2>&1 & done; wait
  for x in spk mic usb uso btm mon; do grep -E "leaks for" "$OUT/p/$x.leaks" | sed "s/^Process [0-9]*/$x/"; grep -q " 0 leaks for" "$OUT/p/$x.leaks" || bad=1; done
else
  for x in spk mic usb uso btm mon; do
    if LSAN_OPTIONS=exitcode=67 "$OUT/p/$x" > "$OUT/p/$x.leaks" 2>&1; then echo "$x: 0 leaks"; else bad=1; echo "$x: failed, or lost blocks"; grep -E "FAIL|SUMMARY|leak of|    #[0-4] " "$OUT/p/$x.leaks" | head -30; fi
  done
fi
[ $bad = 0 ] || exit 1

echo "== the converter, killed forty times"
rm -rf "$OUT/a/card"; "$OUT/a/jobs" make 24 > /dev/null 2>&1
i=0
while [ $i -lt 40 ]; do
  "$OUT/a/jobs" crash $(( (i * 37) % 120 + 5 )) > "$OUT/crash.log" 2>&1 || { cat "$OUT/crash.log"; exit 1; }
  i=$((i + 1))
done
"$OUT/a/jobs" finish > "$OUT/finish.log" 2>&1 || { tail -20 "$OUT/finish.log"; exit 1; }
tail -1 "$OUT/finish.log"

echo "== deleting a tape of 200 songs, killed twenty times"
rm -rf "$OUT/a/card"; "$OUT/a/jobs" doom 200 > /dev/null 2>&1
i=0
while [ $i -lt 20 ]; do "$OUT/a/jobs" crash $(( (i * 7) % 25 + 1 )) > "$OUT/crash.log" 2>&1 || { cat "$OUT/crash.log"; exit 1; }; i=$((i + 1)); done
"$OUT/a/jobs" doomed > "$OUT/finish.log" 2>&1 || { tail -20 "$OUT/finish.log"; exit 1; }
tail -1 "$OUT/finish.log"
echo "== the same, killed when its old list was gone and the new one didn't have its name yet"
rm -rf "$OUT/a/card"; "$OUT/a/jobs" doom 200 > /dev/null 2>&1
mv "$OUT/a/card/.jobs/tape1.m3u8" "$OUT/a/card/.jobs/tape1.m3u8.tmp"
"$OUT/a/jobs" doomed > "$OUT/finish.log" 2>&1 || { tail -20 "$OUT/finish.log"; exit 1; }
tail -1 "$OUT/finish.log"
echo "SOAK PASSED"
