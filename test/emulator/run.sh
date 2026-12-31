#!/bin/sh
# The libraries on an emulated ESP32-S31: sh test/emulator/run.sh [FOLDER for what it makes]. Needs ESP-IDF 6.1 (idf.py on the path,
# as after its export.sh) and Espressif's emulator, esp-emu, on the path or named in ESP_EMU
# (https://github.com/espressif/esp-emulator/releases).
set -eu
HERE=$(cd "$(dirname "$0")" && pwd)
OUT=${1:-${TMPDIR:-/tmp}/tapedeck-emulator}
mkdir -p "$OUT"
idf.py -C "$HERE" -B "$OUT/build" -D SDKCONFIG="$OUT/sdkconfig" set-target esp32s31 build
(cd "$OUT/build" && python -m esptool --chip esp32s31 merge_bin -o "$OUT/flash.bin" @flash_args)
echo "== in the emulator"
# it stops by itself at the words of the end, at a panic, or when the time is up
"${ESP_EMU:-esp-emu}" --chip esp32s31 --firmware "$OUT/flash.bin" --elf "$OUT/build/tapedeck_emulator.elf" --psram-size 16M --exit-on "EMULATOR TESTS OK" \
    --timeout 300s --log-file "$OUT/emulator.txt" < /dev/null > "$OUT/log.txt" 2>&1 || true
grep -a -E ": ok$|dB|like|sbc:|memory:|adding up|EMULATOR TESTS" "$OUT/log.txt" || true
grep -a -q "EMULATOR TESTS OK" "$OUT/log.txt" || { echo "the tests didn't finish. The end of what the chip said:" >&2; tail -40 "$OUT/log.txt" >&2; tail -15 "$OUT/emulator.txt" >&2 || true; exit 1; }
