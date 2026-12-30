#!/bin/sh
# test/perf in Espressif's emulator for the ESP32-S31: sh test/perf/emu.sh [SONGS] [FOLDER]
# Needs esp-emu (https://github.com/espressif/esp-emulator: in the PATH, or its place in ESP_EMU), PlatformIO, Python 3 and a C compiler.
# Makes the library and a card image of it (once), builds the firmware that runs the questions instead of the deck (env:perf), and runs it.
# The emulator isn't exact about time, and its memory is laid out like its own idea of the chip: see README.md.
set -eu
HERE=$(cd "$(dirname "$0")" && pwd)
ROOT=$(cd "$HERE/../.." && pwd)
SONGS=${1:-39000}
OUT=${2:-${TMPDIR:-/tmp}/tapedeck-perf-$SONGS}
EMU=${ESP_EMU:-esp-emu}
PIO=${PIO:-$HOME/.platformio/penv/bin/pio}
ENV=perf
END="PERF DONE"; [ -z "${SCAN:-}" ] || END="SCAN DONE"          # SCAN=1: also the look whether the card changed, which takes long
command -v "$EMU" >/dev/null || { echo "esp-emu isn't here: put it in the PATH, or its place in ESP_EMU" >&2; exit 2; }
[ -f "$OUT/sdcard/TapeDeck/Tables/fits.grid" ] || { rm -rf "${OUT:?}/Music" "${OUT:?}/sdcard" "${OUT:?}/card.img"; sh "$ROOT/tools/mocklib/make.sh" "$OUT" "$SONGS"; }
[ -f "$OUT/card.img" ] || sh "$ROOT/tools/mocklib/make_card.sh" "$OUT" "$OUT/card.img" "${CARD_MB:-2048}" ${CARD_FS:-}
# SCAN=only: no questions, only the look whether the card changed and what goes with it
[ "${SCAN:-}" != only ] || export PLATFORMIO_BUILD_FLAGS="${PLATFORMIO_BUILD_FLAGS:-} -DPERF_ONLY_SCAN=1"
# ONLY=sounds: only the questions with that word in their names, for trying something out
[ -z "${ONLY:-}" ] || export PLATFORMIO_BUILD_FLAGS="${PLATFORMIO_BUILD_FLAGS:-} -DPERF_ONLY=$ONLY"
# LOCKS=1: a firmware that notes who takes the locks, and a list of them at the end. It is slower, so its other numbers don't count
[ -z "${LOCKS:-}" ] || { W=; for f in xPortEnterCriticalTimeout xQueueSemaphoreTake xQueueTakeMutexRecursive pthread_mutex_lock _lock_acquire_recursive _lock_acquire; do W="$W -Wl,--wrap=$f"; done
  export PLATFORMIO_BUILD_FLAGS="${PLATFORMIO_BUILD_FLAGS:-} -DPERF_LOCKS=1$W"; }
(cd "$ROOT" && "$PIO" run -e "$ENV") > "$OUT/build.log" 2>&1 || { tail -20 "$OUT/build.log" >&2; exit 1; }
FW=$ROOT/.pio/build/$ENV
# the card as the test found it, every time: the firmware writes to it
cp -c "$OUT/card.img" "$OUT/card.run.img" 2>/dev/null || cp --sparse=always "$OUT/card.img" "$OUT/card.run.img" 2>/dev/null || cp "$OUT/card.img" "$OUT/card.run.img"
# TRACE=1: which task ran when and which functions the time went to, in trace.json (https://ui.perfetto.dev, or the emulator's tools/trace-view.py)
MORE=; [ -z "${TRACE:-}" ] || MORE="--trace $OUT/trace.json"
"$EMU" $MORE --chip esp32s31 --firmware "$FW/firmware.factory.bin" --elf "$FW/firmware.elf" --psram-size "${PSRAM:-16M}" --sd "$OUT/card.run.img" \
  --exit-on "$END" --timeout "${TIMEOUT:-3600s}" --log-file "$OUT/emu.log" < /dev/null > "$OUT/emu.txt" 2>&1 || { tail -30 "$OUT/emu.txt" >&2; echo "the emulator stopped before the end" >&2; exit 1; }
rm -f "$OUT/card.run.img"
if [ -n "${LOCKS:-}" ]; then
  A2L=$(ls "$HOME"/.platformio/packages/toolchain-riscv32-esp*/bin/riscv32-esp-elf-addr2line 2>/dev/null | head -1)
  echo "Who takes the locks (C: a critical section, Q and R: a FreeRTOS mutex, P: a pthread mutex, L and A: the C library's): how often, and from where"
  grep -a '^LOCK ' "$OUT/emu.txt" | sort -k4 -n -r | while read -r _ kind pc n; do
    printf '%9s %s %s\n' "$n" "$kind" "$([ -n "$A2L" ] && "$A2L" -f -s -e "$FW/firmware.elf" "0x$pc" | tr '\n' ' ' || echo "$pc")"
  done
fi
sed -n '/^Tape Deck.s search/,$p' "$OUT/emu.txt" | grep -v '^[IWE] (' 
grep -q "^PERF OK" "$OUT/emu.txt"
