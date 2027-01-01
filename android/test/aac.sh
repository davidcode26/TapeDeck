#!/bin/sh
# test_aac.c on a phone that adb knows, without anything being installed: sh android/test/aac.sh emulator-5554 (after an android/build.sh)
set -eu
ROOT=$(cd "$(dirname "$0")/../.." && pwd); SDK=${ANDROID_HOME:-/opt/homebrew/share/android-commandlinetools}; A=$HOME/Library/Caches/tapedeck-android/arm64
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
CC=$(ls "$SDK"/ndk/*/toolchains/llvm/prebuilt/*/bin/clang | tail -1)
CODEC=$(ls -d "$HOME/Library/Caches/Espressif/ComponentManager"/*/espressif__esp_audio_codec_*/include | head -1)
python3 - "$T/t.wav" <<'P'
import wave,struct,math,random,sys
w=wave.open(sys.argv[1],'wb'); w.setnchannels(2); w.setsampwidth(2); w.setframerate(44100)
random.seed(1); b=bytearray()
for s in range(20*44100):
    t=s/44100; x=8000*math.sin(6.283*(220+40*int(t*3%7))*t)+2000*math.sin(6.283*1900*t)+random.randint(-800,800)
    b+=struct.pack('<hh',int(x),int(x*.7))
w.writeframes(bytes(b)*6); w.close()
P
afconvert -f adts -d aac -b 192000 "$T/t.wav" "$T/t.aac"
"$CC" --target=aarch64-linux-android30 -O2 -std=gnu11 -D_GNU_SOURCE -isystem "$CODEC" -isystem "$CODEC/decoder" -isystem "$CODEC/encoder" -I"$A/chip" -I"$ROOT/mac" -I"$ROOT/src" -w "$ROOT/android/test/test_aac.c" "$ROOT/android/codecs.c" -lmediandk -lm -o "$T/test_aac"
"$SDK/platform-tools/adb" -s "$1" push "$T/test_aac" "$T/t.aac" /data/local/tmp/ > /dev/null
"$SDK/platform-tools/adb" -s "$1" shell "/data/local/tmp/test_aac /data/local/tmp/t.aac; r=\$?; rm -f /data/local/tmp/test_aac /data/local/tmp/t.aac; exit \$r"
