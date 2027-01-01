#!/bin/sh
# Builds Tape Deck for Android: sh android/build.sh. It makes an APK for phones and tablets with 64-bit ARM and Android 11 or newer.
# sh android/build.sh install: also puts it on the phone that is plugged in (USB debugging on), or in the emulator that runs, and opens it;
# with several of them, SERIAL=... says which (adb devices). What is on it already stays.
# Needs Android's command line tools, with platforms;android-36, build-tools;36.1.0 and an NDK from 28 on ($ANDROID_HOME), a JDK from 17 on
# ($JAVA_HOME), and tools/libs/fetch.py run once. AGAIN=1: for measuring, see test/again.c, NIGHT=1: listens to all songs of the phone over and over and keeps nothing; give either a CACHE of its own. No Gradle: nothing is downloaded here.
set -eu
AND=$(cd "$(dirname "$0")" && pwd)
ROOT=$(cd "$AND/.." && pwd)
HERE=$ROOT/mac
stop() { echo "$1" >&2; exit 1; }
for d in "${ANDROID_HOME:-}" "$HOME/Library/Android/sdk" "$HOME/Android/Sdk" /opt/homebrew/share/android-commandlinetools; do [ -n "$d" ] && [ -d "$d/build-tools" ] && { ANDROID_HOME=$d; break; }; done
[ -d "${ANDROID_HOME:-}/build-tools" ] || stop "Android's tools aren't there. Set ANDROID_HOME to their folder"
[ -n "${JAVA_HOME:-}" ] || for d in /opt/homebrew/opt/openjdk*/libexec/openjdk.jdk/Contents/Home; do [ -d "$d" ] && JAVA_HOME=$d; done
[ -x "${JAVA_HOME:-}/bin/javac" ] || stop "No Java compiler. Set JAVA_HOME to a JDK's folder"
export ANDROID_HOME JAVA_HOME
TOOLS=$ANDROID_HOME/build-tools/36.1.0 JAR=$ANDROID_HOME/platforms/android-36/android.jar
NDK=$(ls -d "$ANDROID_HOME"/ndk/2[89].* "$ANDROID_HOME"/ndk/[3-9]?.* 2>/dev/null | tail -1)
CLANG=$(ls "$NDK"/toolchains/llvm/prebuilt/*/bin/clang 2>/dev/null | head -1)
[ -x "$TOOLS/aapt2" ] && [ -f "$JAR" ] && [ -n "$CLANG" ] || stop "Missing in $ANDROID_HOME: build-tools;36.1.0, platforms;android-36 or an NDK from 28 on"
CACHE=${CACHE:-$HOME/Library/Caches/tapedeck-android}
OUT=$CACHE/arm64
CARD=$ROOT/ios                                          # its card.h: both phones' files are ordinary ones
. "$HERE/headers.sh"
# libogg's own configure writes this
mkdir -p "$OUT/chip/ogg"
printf '#pragma once\n#include <stdint.h>\ntypedef int16_t ogg_int16_t;\ntypedef uint16_t ogg_uint16_t;\ntypedef int32_t ogg_int32_t;\ntypedef uint32_t ogg_uint32_t;\ntypedef int64_t ogg_int64_t;\ntypedef uint64_t ogg_uint64_t;\n' > "$OUT/chip/ogg/config_types.new"
cmp -s "$OUT/chip/ogg/config_types.new" "$OUT/chip/ogg/config_types.h" || mv "$OUT/chip/ogg/config_types.new" "$OUT/chip/ogg/config_types.h"

# the model that hears what songs sound like: not in the repository. Without it the app is built without the listening
HEARS= EAR=$ROOT/components/songparts/model/ear.bin MODEL=$ROOT/models/Ear8.mlpackage
if [ -d "$MODEL" ] && [ -f "$EAR" ]; then
  HEARS=1
  [ "$CACHE/ear8.net" -nt "$MODEL" ] || python3 "$ROOT/components/songparts/tools/make_net.py" "$MODEL" "$CACHE/ear8.net"
fi

cat > "$OUT/Makefile.new" <<EOF
S := $ROOT/src
P := $ROOT/components
PARTS := audioprints streamdb audiofiles wma soundkit soundscapes webtext musicweb netkit songid songparts soundcategories minimdns
PSRC := \$(foreach p,\$(PARTS),\$(wildcard \$(P)/\$(p)/src/*.c))
LV := $LVGL
OP := $OPUS
VB := $VORBIS
OG := $OGG
SRC := \$(filter-out %/lv_mem_psram.c \$(S)/audio/usb_client.c \$(S)/audio/usb_mic.c \$(S)/audio/usb_spk.c \$(S)/bt/bt_core.c \$(S)/bt/bt_sink.c \$(S)/bt/bt_source.c \
       \$(S)/bt/bt_mic.c \$(S)/bt/bt_avrc_play.c,\$(shell find \$(S) -name '*.c' -not -path '*/board/*'))
MAC := chip.c board.c codecs.c net.c zone.c no_bluetooth.c
AND := \$(notdir \$(wildcard $AND/*.c))
LVSRC := \$(shell find \$(LV)/src -name '*.c')
CC := $CLANG --target=aarch64-linux-android30 -g -O2 -fPIC
CONF := -DLV_CONF_SKIP=1 -DLV_FONT_MONTSERRAT_14=1 -DLV_FONT_MONTSERRAT_20=1 -DLV_FONT_MONTSERRAT_28=1 -DLV_FONT_MONTSERRAT_40=1 -DLV_USE_STDLIB_MALLOC=1 -DLV_USE_SNAPSHOT=1 -DLV_USE_QRCODE=1 -DLV_USE_TJPGD=1 \
        -DLV_DEF_REFR_PERIOD=10  # at each turn of LVGL's task: mac_frame()
# TD_STORE: the library alone, without the deck's screen, recording and music servers, as the iPhone's app for the App Store
APP := ${HEARS:+-DTD_HEARING }${AGAIN:+-DTD_HEAR_AGAIN -DSONGPARTS_WAYS }${NIGHT:+-DTD_HEAR_ALL }-DTD_STORE -DTD_RADIO_FIND -DSPK_LEAD_US=400000 -DSPK_QUEUE_MS=500 -DSPK_SWAP_MS=220 -DTD_ANY_WIDTH -DTD_PLAIN_FILES -DBIGFILE_PLAIN -DGROUP_FIND -DMAC_NAME='"the phone"' -DAPP_KIND='"Android"' -DTD_NET='"This phone"' \
       -DTD_SAVE_DIR='TD_LIB_DIR "/Recordings"' -DTD_COPY_DIR='TD_LIB_DIR "/From Servers"' -DSCREEN_OFF_MS=UINT32_MAX
C := -std=gnu11 -Wall -Wextra -Wno-unused-parameter -Wno-sign-compare \$(CONF) \$(APP) -DTAPEDECK_BOARD_WS43C -I$OUT/chip -I$HERE -I\$(S) \$(PARTS:%=-I\$(P)/%/include) -isystem \$(LV) \
     -isystem $CODEC/include -isystem $CODEC/include/encoder -isystem $CODEC/include/decoder -isystem \$(OP)/include -isystem \$(VB)/include -isystem \$(OG)/include
O := \$(SRC:\$(S)/%.c=o/src/%.o) \$(PSRC:\$(P)/%.c=o/p/%.o) \$(MAC:%=o/mac/%.o) \$(AND:%=o/and/%.o)
LO := \$(LVSRC:\$(LV)/src/%.c=o/lv/%.o)
# Opus, as its own project builds it for a computer without the parts written for one processor
include \$(OP)/opus_sources.mk \$(OP)/celt_sources.mk \$(OP)/silk_sources.mk
OO := \$(patsubst %.c,o/op/%.o,\$(OPUS_SOURCES) \$(OPUS_SOURCES_FLOAT) \$(CELT_SOURCES) \$(SILK_SOURCES) \$(SILK_SOURCES_FLOAT))
VO := \$(patsubst \$(VB)/lib/%.c,o/vb/%.o,\$(wildcard \$(VB)/lib/*.c)) o/vb/ogg/bitwise.o
libtapedeck.so: \$(O) \$(LO) \$(OO) \$(VO)
	@echo \$^ > o/all; \$(CC) -shared -Wl,--no-undefined -Wl,--gc-sections -o \$@ @o/all -llog -landroid -ljnigraphics -laaudio -lmediandk -lm
# they go through every song
o/p/audioprints/src/%.o o/p/songparts/src/%.o o/p/soundcategories/src/%.o: C += -O3
o/src/main.o: C += -Dapp_state_init=mac_state_init
o/src/app/app_controller.o: C += -Dvolume_get=mac_volume_get -Dspk_out_volume=mac_spk_volume
o/src/play/player.o o/src/audio/spk_out.o: C += -DTD_ON_A_MAC
o/src/ui/ui_find.o: C += -DTD_ON_A_PHONE
o/src/ui/ui_settings.o: C += -DTD_ABOUT=mac_project_page -DTD_GUIDE=mac_guide_page -DTD_IMPORT=and_import_folder -DTD_IMPORT_FILES=and_import_files -DTD_IMPORTING=and_importing -DTD_MUSIC=and_has_music -DTD_MUSIC_SET=and_music_ask
o/op/%.o: \$(OP)/%.c Makefile
	@mkdir -p \$(@D); \$(CC) -w -DOPUS_BUILD -DVAR_ARRAYS -DHAVE_LRINT -DHAVE_LRINTF -DHAVE_STDINT_H -DFLOAT_APPROX -DENABLE_HARDENING -I\$(OP)/include -I\$(OP)/celt -I\$(OP)/silk -I\$(OP)/silk/float -I\$(OP) -c \$< -o \$@
o/vb/ogg/%.o: \$(OG)/src/%.c Makefile
	@mkdir -p \$(@D); \$(CC) -w -I$OUT/chip -I\$(OG)/include -c \$< -o \$@
o/vb/%.o: \$(VB)/lib/%.c Makefile
	@mkdir -p \$(@D); \$(CC) -w -DHAVE_ALLOCA_H -I$OUT/chip -I\$(VB)/include -I\$(VB)/lib -I\$(OG)/include -c \$< -o \$@
o/lv/%.o: \$(LV)/src/%.c Makefile
	@mkdir -p \$(@D); \$(CC) -w \$(CONF) -I\$(LV) -c \$< -o \$@
o/p/%.o: \$(P)/%.c Makefile
	@mkdir -p \$(@D); \$(CC) \$(C) -include $OUT/chip/deck.h -MMD -MP -c \$< -o \$@
o/src/%.o: \$(S)/%.c Makefile
	@mkdir -p \$(@D); \$(CC) \$(C) -include $OUT/chip/deck.h -MMD -MP -c \$< -o \$@
o/mac/%.c.o: $HERE/%.c Makefile
	@mkdir -p \$(@D); \$(CC) \$(C) -MMD -MP -c \$< -o \$@
o/and/%.c.o: $AND/%.c Makefile
	@mkdir -p \$(@D); \$(CC) \$(C) -I$AND -MMD -MP -c \$< -o \$@
-include \$(O:.o=.d)
EOF
cmp -s "$OUT/Makefile.new" "$OUT/Makefile" || mv "$OUT/Makefile.new" "$OUT/Makefile"
echo "Building it"
make -s -k -C "$OUT" -j "$(getconf _NPROCESSORS_ONLN)" libtapedeck.so

# what else is in the package
A=$OUT/apk
rm -rf "$A" && mkdir -p "$A/lib/arm64-v8a" "$A/classes" "$A/assets"
"${CLANG%clang}llvm-strip" -o "$A/lib/arm64-v8a/libtapedeck.so" "$OUT/libtapedeck.so"
"$JAVA_HOME/bin/javac" -nowarn -Xlint:-options,-deprecation -source 8 -target 8 -bootclasspath "$JAR" -classpath "$TOOLS/core-lambda-stubs.jar" -d "$A/classes" "$AND"/java/tapedeck/*.java
"$TOOLS/d8" --release --min-api 30 --lib "$JAR" --output "$A" "$A"/classes/tapedeck/*.class
SONGS=$CACHE/songs
[ -d "$SONGS" ] || python3 "$HERE/demo_songs.py" "$SONGS"
cp -R "$SONGS" "$A/assets/Demo Songs"
cp -R "$ROOT/docs/soundscapes" "$A/assets/Soundscapes"
[ -z "$HEARS" ] || cp "$CACHE/ear8.net" "$EAR" "$A/assets/"
"$TOOLS/aapt2" compile --dir "$AND/res" -o "$A/res.zip"
VERSION=$(sed -nE 's/^#define TD_VERSION +"([^"]*)".*/\1/p' "$ROOT/src/app/version_stamp.h" 2>/dev/null | head -1)
# more than before for each build of a later minute
CODE=$(( ($(date +%s) - 1750000000) / 60 ))
"$TOOLS/aapt2" link -o "$A/raw.apk" -I "$JAR" --manifest "$AND/AndroidManifest.xml" --rename-manifest-package "${APP_ID:-local.tapedeck.android}" --min-sdk-version 30 --target-sdk-version 36 \
  --version-code "$CODE" --version-name "${VERSION:-1.0}" -A "$A/assets" -0 flac -0 net -0 bin --debug-mode "$A/res.zip"
(cd "$A" && zip -q -0 -r raw.apk lib && zip -q raw.apk classes.dex)
"$TOOLS/zipalign" -f -P 16 4 "$A/raw.apk" "$A/aligned.apk"
# signed with a key of this computer's, for one's own phones. A phone only takes a newer version that has the same key
KEY=${KEY:-$CACHE/own.keystore}
[ -f "$KEY" ] || "$JAVA_HOME/bin/keytool" -genkeypair -keystore "$KEY" -storepass android -keypass android -alias own -keyalg RSA -keysize 2048 -validity 20000 -dname "CN=Tape Deck" 2>/dev/null
"$TOOLS/apksigner" sign --ks "$KEY" --ks-pass "${KEY_PASS:-pass:android}" --out "$CACHE/Tape Deck.apk" "$A/aligned.apk"
echo "It is $CACHE/Tape Deck.apk"
[ "${1:-}" = install ] || exit 0
ADB=$ANDROID_HOME/platform-tools/adb
[ -n "${SERIAL:-}" ] || SERIAL=$("$ADB" devices | awk 'NR > 1 && $2 == "device" { print $1 }')
[ "$(echo "$SERIAL" | wc -w)" -eq 1 ] || stop "Not one phone is connected but none or several. Plug it in, turn on USB debugging and allow this computer; or say SERIAL=..."
"$ADB" -s "$SERIAL" install -r "$CACHE/Tape Deck.apk" > "$CACHE/install.log" 2>&1 || { tail -5 "$CACHE/install.log" >&2; exit 1; }
"$ADB" -s "$SERIAL" shell am start -n "${APP_ID:-local.tapedeck.android}/tapedeck.Deck" > /dev/null
echo "Tape Deck is on it"
