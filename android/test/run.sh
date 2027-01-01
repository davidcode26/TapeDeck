#!/bin/sh
# The reader of QR codes against those that LVGL makes, and how many songs are listened to at once, and the speaker with an output that
# fetches as over Bluetooth, and the microphone: sh android/test/run.sh. Needs tools/libs/fetch.py run once, and for the last one the NDK's headers
set -eu
HERE=$(cd "$(dirname "$0")" && pwd)
ROOT=$(cd "$HERE/../.." && pwd)
LV=${LVGL:-$(python3 "$ROOT/tools/libs/fetch.py" | tail -1)}
T=$(mktemp -d)
trap 'rm -rf "$T"' EXIT
cc -std=gnu11 -O2 -g -fsanitize=address,undefined -Wall -Wextra -DLV_CONF_SKIP=1 -DLV_USE_QRCODE=1 -I"$LV/src/libs/qrcode" -I"$LV" -o "$T/qr" "$HERE/test_qr.c" "$HERE/../qr.c" "$LV/src/libs/qrcode/qrcodegen.c" -lm
"$T/qr"
cc -std=gnu11 -O1 -g -fsanitize=address,undefined -Wall -Wextra -Werror -o "$T/at_once" "$HERE/test_at_once.c" -lm
"$T/at_once"
NDK=$(ls -d "${ANDROID_HOME:-/opt/homebrew/share/android-commandlinetools}"/ndk/* 2>/dev/null | tail -1)
H=$(find "${NDK:-/nowhere}/toolchains" -name AAudio.h 2>/dev/null | head -1)
[ -n "$H" ] || { echo "sound: not tested, no NDK here"; exit 0; }
mkdir -p "$T/aaudio"
cp "$(dirname "$(dirname "$H")")/jni.h" "$T/"
sed -E 's/__INTRODUCED_IN\([^)]*\)//g; /sys\/cdefs.h/d' "$H" > "$T/aaudio/AAudio.h"
cc -std=gnu11 -O1 -g -w -DTD_PLAIN_FILES -DTD_ON_A_MAC "-DSOUND_C=\"$HERE/../sound.c\"" -I"$T" -I"$ROOT/mac" -I"$ROOT/src" -o "$T/sound" "$HERE/test_sound.c" -lm
"$T/sound"
