#!/bin/sh
# Espressif's own example of a Bluetooth loudspeaker (a2dp_sink_stream_aac), for the ESP32-S31: to see whether an iPad's link breaks with it
# as it does with Tape Deck. Its code is used as it is; nothing of Tape Deck's is in it.
#   sh tools/bt_sink_demo/demo.sh build [fixed]     fixed: with Espressif's repaired library (a30c9a9) in place of ESP-IDF 6.1.1's
#   PORT=/dev/cu.usbmodem101 sh tools/bt_sink_demo/demo.sh save | flash [fixed] | log [seconds] | restore
# save first: the demo takes the place of Tape Deck on the board and may clear its settings. restore brings back all of it. What save keeps
# has the Wi-Fi password in it: it stays in the cache folder of this computer, and restore takes it away.
set -eu
HERE=$(cd "$(dirname "$0")" && pwd); ROOT=$(cd "$HERE/../.." && pwd)
OUT=$HOME/Library/Caches/tapedeck-btdemo; mkdir -p "$OUT"
PIO=$HOME/.platformio
export IDF_PATH="$PIO/packages/framework-espidf" IDF_PYTHON_ENV_PATH="$PIO/penv/.espidf-6.1.1" IDF_COMPONENT_MANAGER=0
WHICH=stock; [ "${2:-}" != fixed ] || WHICH=fixed
B=$OUT/build-$WHICH
tool() { "$PIO/penv/bin/python" -m esptool --chip esp32s31 --port "${PORT:?which port}" --baud 921600 "$@"; }
case "${1:-}" in
build)
  export PYTHONPATH="$(ls -d "$PIO"/penv/lib/python3*/site-packages | head -1):$PIO/packages/tool-esptoolpy"
  export PATH="$IDF_PYTHON_ENV_PATH/bin:$PIO/packages/toolchain-riscv32-esp/bin:$PIO/packages/tool-cmake/bin:$PIO/packages/tool-ninja:$PATH"
  EX=$IDF_PATH/examples/bluetooth/bluedroid/classic_bt; C=$OUT/common; A=$C/a2dp_utils
  [ -d "$OUT/demo" ] || { cp -R "$EX/a2dp_sink_stream_aac" "$OUT/demo"; cp -R "$EX/common" "$C"; mkdir "$OUT/extra"; ln -s "$ROOT/managed_components/espressif__esp_audio_codec" "$OUT/extra/"
    # idf.py's component manager would add this by itself
    sed -i '' 's/a2dp_sink_int_codec_utils$/a2dp_sink_int_codec_utils espressif__esp_audio_codec/' "$OUT/demo/main/CMakeLists.txt"; }
  X="$OUT/extra;$C/bt_app_core_utils;$C/bredr_app_common_utils;$A/a2dp_sink_common_utils;$A/a2dp_sink_int_codec_utils;$A/a2dp_sink_ext_codec_utils"
  if [ $WHICH = fixed ]; then
    [ -d "$OUT/fixed/bt" ] || { mkdir -p "$OUT/fixed"; cp -cR "$IDF_PATH/components/bt" "$OUT/fixed/bt"; }
    cp "$ROOT/tools/bt_patch/files/libbredr_app.a" "$OUT/fixed/bt/controller/lib_esp32s31/esp32s31-bt-lib/libbredr_app.a"
    X="$OUT/fixed/bt;$X"
  fi
  cmake -G Ninja -S "$OUT/demo" -B "$B" -DIDF_TARGET=esp32s31 -DSDKCONFIG="$B.sdkconfig" -DEXTRA_COMPONENT_DIRS="$X" -DPYTHON="$IDF_PYTHON_ENV_PATH/bin/python" -DPYTHON_DEPS_CHECKED=1 > "$B.log" 2>&1 &&
    ninja -C "$B" >> "$B.log" 2>&1 || { grep -E "rror" "$B.log" | head; echo "It didn't build: $B.log"; exit 1; }
  echo "built, with the Bluetooth library $(strings -a "$B/a2dp_sink_stream_aac.elf" | grep -oE "^(57b4495|a30c9a9)")";;
save)    (umask 077; tool read-flash 0 ALL "$OUT/board.bin"); ls -l "$OUT/board.bin";;
flash)   [ -s "$OUT/board.bin" ] || { echo "save first"; exit 1; }; cd "$B" && tool write-flash @flash_args;;
restore) tool write-flash 0 "$OUT/board.bin" && rm "$OUT/board.bin";;
log)     "$PIO/penv/bin/python" - "${PORT:?which port}" "${2:-180}" <<'P'
import serial, sys, time
p, end = serial.Serial(sys.argv[1], 115200, timeout=1), time.time() + float(sys.argv[2])
while time.time() < end:
    l = p.readline().decode(errors="replace").rstrip()
    if l: print(time.strftime("%H:%M:%S"), l, flush=True)
P
;;
*) sed -n 2,8p "$0"; exit 1;;
esac
