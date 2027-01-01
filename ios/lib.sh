#!/bin/sh
# Compiles the deck's code, LVGL and the app's own files into libdeck.a. Xcode runs this before it links the app (the project's
# first build phase), with PLATFORM_NAME set. Needs the same libraries as mac/build.sh.
set -eu
unset SDKROOT MAKEFLAGS MAKELEVEL 2>/dev/null || true
IOS=$(cd "$(dirname "$0")" && pwd)
ROOT=$(cd "$IOS/.." && pwd)
HERE=$ROOT/mac
SDK=${PLATFORM_NAME:-iphonesimulator}
CACHE=$HOME/Library/Caches/tapedeck-ios
OUT=$CACHE/$SDK
CARD=$IOS
. "$HERE/headers.sh"
[ "$SDK" = iphoneos ] && FOR=arm64-apple-ios17.0 || FOR=arm64-apple-ios17.0-simulator
if [ -d "$ROOT/models/Ear8.mlpackage" ] && [ -f "$ROOT/components/songparts/model/ear.bin" ]; then           # the model that hears what songs sound like: not in the repository
  [ "$CACHE/Ear8.mlmodelc" -nt "$ROOT/models/Ear8.mlpackage" ] || { rm -rf "$CACHE/Ear8.mlmodelc"; xcrun coremlcompiler compile "$ROOT/models/Ear8.mlpackage" "$CACHE" > /dev/null; touch "$CACHE/Ear8.mlmodelc"; }
fi
cat > "$OUT/Makefile.new" <<EOF
S := $ROOT/src
P := $ROOT/components
PSRC := \$(wildcard \$(P)/audioprints/src/*.c \$(P)/streamdb/src/*.c \$(P)/audiofiles/src/*.c \$(P)/wma/src/*.c \$(P)/soundkit/src/*.c \$(P)/soundscapes/src/*.c \$(P)/webtext/src/*.c \$(P)/musicweb/src/*.c \$(P)/netkit/src/*.c \$(P)/songid/src/*.c \$(P)/songparts/src/*.c \$(P)/soundcategories/src/*.c \$(P)/minimdns/src/*.c)
LV := $LVGL
OP := $OPUS
VB := $VORBIS
OG := $OGG
SRC := \$(filter-out %/lv_mem_psram.c \$(S)/audio/usb_client.c \$(S)/audio/usb_mic.c \$(S)/audio/usb_spk.c \$(S)/bt/bt_core.c \$(S)/bt/bt_sink.c \$(S)/bt/bt_source.c \
       \$(S)/bt/bt_mic.c \$(S)/bt/bt_avrc_play.c,\$(shell find \$(S) -name '*.c' -not -path '*/board/*'))
MAC := chip.c board.c sound.c codecs.c net.c bonjour.c no_bluetooth.c scan.m near.m zone.m zone.c remote.m vocals.m hearing.m
IOS := \$(notdir \$(wildcard $IOS/*.c $IOS/*.m))
LVSRC := \$(shell find \$(LV)/src -name '*.c')
F := -g -O2 -target $FOR -isysroot $(xcrun --sdk "$SDK" --show-sdk-path)
CONF := -DLV_CONF_SKIP=1 -DLV_FONT_MONTSERRAT_14=1 -DLV_FONT_MONTSERRAT_20=1 -DLV_FONT_MONTSERRAT_28=1 -DLV_FONT_MONTSERRAT_40=1 -DLV_USE_STDLIB_MALLOC=1 -DLV_USE_SNAPSHOT=1 -DLV_USE_QRCODE=1 -DLV_USE_TJPGD=1 \
        -DLV_DEF_REFR_PERIOD=10  # at each turn of LVGL's task: mac_frame()
APP := ${TD_STORE:+-DTD_STORE -DTD_RADIO_FIND }${TD_TAPS:+-DTD_TAPS }-DTD_ANY_WIDTH -DTD_PLAIN_FILES -DBIGFILE_PLAIN -DMAC_NAME='"the iPhone"' -DTD_VOCALS -DTD_HEARING -DAPP_KIND='"iPhone"' -DTD_NET='"This iPhone"' \
       -DTD_SAVE_DIR='TD_LIB_DIR "/Recordings"' -DTD_COPY_DIR='TD_LIB_DIR "/From Servers"' \
       -DSPK_LEAD_US=400000 -DSPK_QUEUE_MS=500 -DSPK_SWAP_MS=220 -DSCREEN_OFF_MS=UINT32_MAX
C := -std=gnu11 -Wall -Wextra -Wno-unused-parameter -Wno-sign-compare -DAUDIOPRINTS_ACCELERATE \$(CONF) \$(APP) -DTAPEDECK_BOARD_WS43C -I$OUT/chip -I$HERE -I\$(S) -I\$(P)/audioprints/include -I\$(P)/streamdb/include -I\$(P)/audiofiles/include -I\$(P)/wma/include -I\$(P)/soundkit/include -I\$(P)/soundscapes/include -I\$(P)/webtext/include -I\$(P)/musicweb/include -I\$(P)/netkit/include -I\$(P)/songid/include -I\$(P)/songparts/include -I\$(P)/soundcategories/include -I\$(P)/minimdns/include -isystem \$(LV) \
     -isystem $CODEC/include -isystem $CODEC/include/encoder -isystem $CODEC/include/decoder -isystem $OPUS/include -isystem $VORBIS/include -isystem $OGG/include
O := \$(SRC:\$(S)/%.c=o/src/%.o) \$(PSRC:\$(P)/%.c=o/p/%.o) o/p/songparts/apple/coreml.o \$(MAC:%=o/mac/%.o) \$(IOS:%=o/ios/%.o)
LO := \$(LVSRC:\$(LV)/src/%.c=o/lv/%.o)
# Opus, as its own project builds it for a computer without the parts written for one processor
include \$(OP)/opus_sources.mk \$(OP)/celt_sources.mk \$(OP)/silk_sources.mk
OO := \$(patsubst %.c,o/op/%.o,\$(OPUS_SOURCES) \$(OPUS_SOURCES_FLOAT) \$(CELT_SOURCES) \$(SILK_SOURCES) \$(SILK_SOURCES_FLOAT))
VO := \$(patsubst \$(VB)/lib/%.c,o/vb/%.o,\$(wildcard \$(VB)/lib/*.c)) o/vb/ogg/bitwise.o
libdeck.a: \$(O) \$(LO) \$(OO) \$(VO)
	@rm -f \$@; libtool -static -no_warning_for_no_symbols -o \$@ \$(O) \$(LO) \$(OO) \$(VO)
# they go through every song
o/p/audioprints/src/%.o o/p/songparts/src/%.o o/p/soundcategories/src/%.o o/src/play/decoder.o o/src/work/render.o: C += -O3
# ios/devices.m stands in for these, as mac/devices.c does in the Mac app
o/src/app/app_controller.o: C += -Dui_pick_speaker=mac_pick_speaker -Dvolume_get=mac_volume_get -Dspk_out_volume=mac_spk_volume
o/src/main.o: C += -Dapp_state_init=mac_state_init
o/src/ui/ui_settings.o: C += -DTD_ABOUT=mac_project_page -DTD_GUIDE=mac_guide_page -DTD_IMPORT=ios_import_pick -DTD_IMPORTING=ios_importing -DTD_BACKUP=backup_songs -DTD_BACKUP_SET=backup_songs_set
o/src/play/player.o o/src/audio/spk_out.o: C += -DTD_ON_A_MAC
o/src/ui/ui_next.o: C += -DTD_SEND=ios_send
o/src/ui/ui_find.o: C += -DTD_ON_A_PHONE
o/src/server/server.o: C += -DLEAD_LOW=20 -DLEAD_OK=40
o/src/ui/ui.o o/src/ui/ui_speakers.o: C += -Dui_label=mac_ui_label
o/src/ui/ui_devices.o: C += -Dui_label=mac_ui_label -Dtd_post=mac_td_post -DTD_ON_A_MAC
o/op/%.o: \$(OP)/%.c Makefile
	@mkdir -p \$(@D); clang \$(F) -O2 -w -DOPUS_BUILD -DVAR_ARRAYS -DHAVE_LRINT -DHAVE_LRINTF -DHAVE_STDINT_H -DFLOAT_APPROX -DENABLE_HARDENING -I\$(OP)/include -I\$(OP)/celt -I\$(OP)/silk -I\$(OP)/silk/float -I\$(OP) -c \$< -o \$@
o/vb/ogg/%.o: \$(OG)/src/%.c Makefile
	@mkdir -p \$(@D); clang \$(F) -O2 -w -I\$(OG)/include -c \$< -o \$@
o/vb/%.o: \$(VB)/lib/%.c Makefile
	@mkdir -p \$(@D); clang \$(F) -O2 -w -DHAVE_ALLOCA_H -I\$(VB)/include -I\$(VB)/lib -I\$(OG)/include -c \$< -o \$@
o/lv/%.o: \$(LV)/src/%.c Makefile
	@mkdir -p \$(@D); clang \$(F) -w \$(CONF) -I\$(LV) -c \$< -o \$@
o/p/%.o: \$(P)/%.c Makefile
	@mkdir -p \$(@D); clang \$(F) \$(C) -include $OUT/chip/deck.h -MMD -MP -c \$< -o \$@
o/src/%.o: \$(S)/%.c Makefile
	@mkdir -p \$(@D); clang \$(F) \$(C) -include $OUT/chip/deck.h -MMD -MP -c \$< -o \$@
o/mac/%.c.o: $HERE/%.c Makefile
	@mkdir -p \$(@D); clang \$(F) \$(C) -MMD -MP -c \$< -o \$@
o/p/songparts/apple/coreml.o: \$(P)/songparts/apple/coreml.m Makefile
	@mkdir -p \$(@D); clang \$(F) \$(C) -fobjc-arc -MMD -MP -c \$< -o \$@
o/mac/%.m.o: $HERE/%.m Makefile
	@mkdir -p \$(@D); clang \$(F) \$(C) -fobjc-arc -MMD -MP -c \$< -o \$@
o/ios/%.c.o: $IOS/%.c Makefile
	@mkdir -p \$(@D); clang \$(F) \$(C) -I$IOS -MMD -MP -c \$< -o \$@
o/ios/%.m.o: $IOS/%.m Makefile
	@mkdir -p \$(@D); clang \$(F) \$(C) -I$IOS -fobjc-arc -MMD -MP -c \$< -o \$@
-include \$(O:.o=.d)
EOF
cmp -s "$OUT/Makefile.new" "$OUT/Makefile" || mv "$OUT/Makefile.new" "$OUT/Makefile"
make -s -k -C "$OUT" -j "$(getconf _NPROCESSORS_ONLN)" libdeck.a
SONGS="$CACHE/Demo Songs"
MADE=$HOME/Library/Caches/tapedeck-mac/songs/Library
[ -d "$MADE" ] || python3 "$HERE/demo_songs.py" "$MADE"
[ -d "$SONGS" ] || cp -cR "$MADE" "$SONGS"
