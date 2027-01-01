#!/bin/sh
# Builds the deck as a Mac app and starts it: sh mac/build.sh        (only build: sh mac/build.sh -n)
# The deck's own code is in it unchanged, but for Bluetooth, USB and the boards. Needs the command line tools, and the
# libraries that tools/libs/fetch.py gets: LVGL, the codecs' headers, Opus and Vorbis. SAN=address or SAN=thread builds it with that sanitizer.
# sh mac/build.sh store: as for the App Store, with only the library, and internet radio in it as on the boards (TD_RADIO_FIND): no deck, recording or music servers, no looking for lyrics or covers, and nobody but the group plays (TD_STORE).
# It takes the full one's place in /Applications, with the same library; sh mac/build.sh brings that back.
# BUNDLE_ID=com.you.tapedeck sh mac/build.sh store: the same under the name it has at Apple. It has a library and settings of its own then, goes to
# /Applications as "Tape Deck Store", and stands beside the full one.
set -eu
STORE=; [ "${1:-}" != store ] || { STORE=1; shift; }
HERE=$(cd "$(dirname "$0")" && pwd)
ROOT=$(cd "$HERE/.." && pwd)
SAN=${SAN:-}
CACHE=$HOME/Library/Caches/tapedeck-mac       # not in the project: iCloud marks folders in Documents, and codesign refuses those marks
OUT=$CACHE/build${SAN:+-$SAN}${STORE:+-store}
CARD=$HERE
ID=${BUNDLE_ID:-$(plutil -extract CFBundleIdentifier raw "$HERE/Info.plist")}
. "$HERE/headers.sh"
# the Live Activity needs the SDK of macOS 27.3; without it the app is built without that
SDK=$(xcrun --sdk macosx --show-sdk-path) NEARBY=
[ "$(printf '27.3\n%s\n' "$(xcrun --sdk macosx --show-sdk-version)" | sort -V | head -1)" != 27.3 ] || NEARBY=1
CLAP=
if [ -d "$ROOT/models/Ear8.mlpackage" ] && [ -f "$ROOT/components/songparts/model/ear.bin" ]; then           # the model that hears what songs sound like: not in the repository
  CLAP=1
  [ "$OUT/Ear8.mlmodelc" -nt "$ROOT/models/Ear8.mlpackage" ] || { rm -rf "$OUT/Ear8.mlmodelc"; xcrun coremlcompiler compile "$ROOT/models/Ear8.mlpackage" "$OUT" > /dev/null; touch "$OUT/Ear8.mlmodelc"; }
fi
SWIFTLIB=$(dirname "$(dirname "$(xcrun -f swiftc)")")/lib/swift/macosx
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
MAC := \$(filter-out %/icon.m,\$(wildcard $HERE/*.c $HERE/*.m))
FF := $ROOT/components/fatfs/src
LVSRC := \$(shell find \$(LV)/src -name '*.c')
F := -g -O1 -arch arm64 -mmacosx-version-min=14.0 ${SAN:+-fsanitize=$SAN}
CONF := -DLV_CONF_SKIP=1 -DLV_FONT_MONTSERRAT_14=1 -DLV_FONT_MONTSERRAT_20=1 -DLV_FONT_MONTSERRAT_28=1 -DLV_FONT_MONTSERRAT_40=1 -DLV_USE_STDLIB_MALLOC=1 -DLV_USE_SNAPSHOT=1 -DLV_USE_QRCODE=1 -DLV_USE_TJPGD=1 -DLV_DEF_REFR_PERIOD=10  # at each turn of LVGL's task: mac_frame()
C := -std=gnu11 -Wall -Wextra -Wno-unused-parameter -Wno-sign-compare -DAUDIOPRINTS_ACCELERATE \$(CONF) ${STORE:+-DTD_STORE -DTD_RADIO_FIND} -DTAPEDECK_BOARD_WS43C -DTD_VOCALS -DTD_HEARING -DTD_NET='"This Mac"' -I$OUT/chip ${NEARBY:+-DTD_NEARBY} -I$HERE -I\$(S) -I\$(P)/audioprints/include -I\$(P)/streamdb/include -I\$(P)/audiofiles/include -I\$(P)/wma/include -I\$(P)/soundkit/include -I\$(P)/soundscapes/include -I\$(P)/webtext/include -I\$(P)/musicweb/include -I\$(P)/netkit/include -I\$(P)/songid/include -I\$(P)/songparts/include -I\$(P)/soundcategories/include -I\$(P)/minimdns/include -isystem \$(LV) -isystem \$(FF) \
     -isystem $CODEC/include -isystem $CODEC/include/encoder -isystem $CODEC/include/decoder -isystem $OPUS/include -isystem $VORBIS/include -isystem $OGG/include
O := \$(SRC:\$(S)/%.c=o/src/%.o) \$(PSRC:\$(P)/%.c=o/p/%.o) o/p/songparts/apple/coreml.o \$(patsubst $HERE/%,o/mac/%.o,\$(MAC)) o/ios/backup.o ${NEARBY:+o/ios/nearby.o o/ios/voice.o o/ios/activity.o}
LO := \$(LVSRC:\$(LV)/src/%.c=o/lv/%.o)
# Opus, as its own project builds it for a computer without the parts written for one processor
include \$(OP)/opus_sources.mk \$(OP)/celt_sources.mk \$(OP)/silk_sources.mk
OO := \$(patsubst %.c,o/op/%.o,\$(OPUS_SOURCES) \$(OPUS_SOURCES_FLOAT) \$(CELT_SOURCES) \$(SILK_SOURCES) \$(SILK_SOURCES_FLOAT))
VO := \$(patsubst \$(VB)/lib/%.c,o/vb/%.o,\$(wildcard \$(VB)/lib/*.c)) o/vb/ogg/bitwise.o
deck: \$(O) lvgl.a opus.a vorbis.a
	clang \$(F) -o \$@ \$(O) lvgl.a opus.a vorbis.a -framework Accelerate -framework Cocoa -framework CoreServices -framework UniformTypeIdentifiers -framework AVFoundation -framework Vision -framework CoreML -framework CoreBluetooth -framework Network -framework AudioToolbox -framework CoreAudio -framework MediaPlayer -framework QuartzCore -framework ImageIO -framework Security -framework IOKit -framework SystemConfiguration ${NEARBY:+-weak_framework ActivityKit -weak_framework AppIntents -weak_framework MediaIntents -weak_framework CoreSpotlight -Xlinker -dependency_info -Xlinker o/deck.dat -L$SDK/usr/lib/swift -L$SWIFTLIB -Wl,-rpath,/usr/lib/swift}
# they go through every song
o/p/audioprints/src/%.o o/p/songparts/src/%.o o/p/soundcategories/src/%.o o/src/play/decoder.o o/src/work/render.o: C += -O3
# mac/devices.c stands in for these
o/src/app/app_controller.o: C += -Dui_pick_speaker=mac_pick_speaker -Dvolume_get=mac_volume_get -Dspk_out_volume=mac_spk_volume
o/src/main.o: C += -Dapp_state_init=mac_state_init
o/src/ui/ui_settings.o: C += -DTD_ABOUT=mac_project_page -DTD_GUIDE=mac_guide_page -DTD_BACKUP=backup_songs -DTD_BACKUP_SET=backup_songs_set
o/src/play/player.o o/src/audio/spk_out.o: C += -DTD_ON_A_MAC
o/src/server/server.o: C += -DLEAD_LOW=20 -DLEAD_OK=40
o/src/ui/ui.o o/src/ui/ui_speakers.o: C += -Dui_label=mac_ui_label
o/src/ui/ui.o: C += -DSCREEN_OFF_MS=UINT32_MAX
o/src/ui/ui_devices.o: C += -Dui_label=mac_ui_label -Dtd_post=mac_td_post -DTD_ON_A_MAC
lvgl.a: \$(LO)
	@rm -f \$@; echo LVGL; ar rcs \$@ \$(LO)
opus.a: \$(OO)
	@rm -f \$@; ar rcs \$@ \$(OO)
vorbis.a: \$(VO)
	@rm -f \$@; ar rcs \$@ \$(VO)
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
o/ios/nearby.o: $ROOT/ios/nearby.m Makefile
	@mkdir -p \$(@D); clang \$(F) \$(C) -fobjc-arc -MMD -MP -c \$< -o \$@
o/ios/backup.o: $ROOT/ios/backup.m Makefile
	@mkdir -p \$(@D); clang \$(F) \$(C) -fobjc-arc -MMD -MP -c \$< -o \$@
o/ios/voice.o: $ROOT/ios/voice.m Makefile
	@mkdir -p \$(@D); clang \$(F) \$(C) -fobjc-arc -MMD -MP -c \$< -o \$@
# with what Siri can ask (ios/Voice.swift): its constants are written out for the tool that tells the system about them, below
o/ios/activity.o: $ROOT/ios/nearby/Nearby.swift $ROOT/ios/Voice.swift $ROOT/ios/voice.h Makefile
	@mkdir -p \$(@D); xcrun --sdk macosx swiftc -g -O -wmo -swift-version 5 -target arm64-apple-macosx14.0 -parse-as-library ${STORE:+-D TD_STORE }-module-name TapeDeck -import-objc-header $ROOT/ios/voice.h \\
	  -emit-const-values-path o/ios/TapeDeck.swiftconstvalues -Xfrontend -const-gather-protocols-file -Xfrontend $HERE/intents.json -c $ROOT/ios/nearby/Nearby.swift $ROOT/ios/Voice.swift -o \$@
o/ios/widget: $ROOT/ios/nearby/Nearby.swift Makefile
	@mkdir -p \$(@D); xcrun --sdk macosx swiftc -O -swift-version 5 -target arm64-apple-macosx27.3 -parse-as-library -application-extension -module-name Nearby -D NEARBY_WIDGET \$< -Xlinker -e -Xlinker _NSExtensionMain -o \$@
o/mac/%.c.o: $HERE/%.c Makefile
	@mkdir -p \$(@D); clang \$(F) \$(C) -MMD -MP -c \$< -o \$@
o/p/songparts/apple/coreml.o: \$(P)/songparts/apple/coreml.m Makefile
	@mkdir -p \$(@D); clang \$(F) \$(C) -fobjc-arc -MMD -MP -c \$< -o \$@
o/mac/%.m.o: $HERE/%.m Makefile
	@mkdir -p \$(@D); clang \$(F) \$(C) -fobjc-arc -MMD -MP -c \$< -o \$@
-include \$(O:.o=.d)
EOF
cmp -s "$OUT/Makefile.new" "$OUT/Makefile" || mv "$OUT/Makefile.new" "$OUT/Makefile"         # other options: everything of ours anew
make -s -C "$OUT" -j "$(getconf _NPROCESSORS_ONLN)" deck ${NEARBY:+o/ios/widget}

# Signed as a developer of this Mac where there is one: Siri and Shortcuts only talk to an app whose signature names a team
# ("Unable to get teamId" in linkd's log, for one signed by nobody). TD_SIGN= another identity, or - for nobody's
SIGN=${TD_SIGN:-$(security find-identity -v -p codesigning 2>/dev/null | awk '/Apple Development/ { print $2; exit }')}
[ -n "$SIGN" ] || SIGN=-
FINAL="$OUT/Tape Deck.app"
# macOS refuses the microphone to an app whose files were replaced while it runs, without a word
# Where it is used from: Siri and Shortcuts can't reach an app in a cache folder ("sandbox_extension_issue_file failed" in linkd's log),
# so one that is signed by a developer and gets opened is copied to /Applications and opened there
USED=/Applications/Tape\ Deck.app
[ -z "${BUNDLE_ID:-}" ] || USED=/Applications/Tape\ Deck\ Store.app
if pgrep -qf "^($FINAL|$USED)/Contents/MacOS/"; then echo "Tape Deck is open, so it wasn't replaced. Quit it and run this again." >&2; exit 3; fi
# It is put together and signed beside its place, and moved there whole: macOS starts an app that Siri can ask as soon as it sees
# it, and started a half-made one, unsigned and so outside its sandbox
APP="$OUT/stage/Tape Deck.app"
rm -rf "$OUT/stage" && mkdir -p "$APP/Contents/MacOS" "$APP/Contents/Resources"
[ -d "$CACHE/songs/Library" ] || python3 "$HERE/demo_songs.py" "$CACHE/songs/Library"
cp -cR "$CACHE/songs/Library" "$APP/Contents/Resources/"
cp -R "$ROOT/docs/soundscapes" "$APP/Contents/Resources/Library/Soundscapes"
cp "$HERE/Info.plist" "$APP/Contents/"
plutil -replace CFBundleIdentifier -string "$ID" "$APP/Contents/Info.plist"
if [ -n "${STORE:-}" ]; then            # the store's app doesn't record and knows no music servers
  plutil -replace NSMicrophoneUsageDescription -string "To hear which song of your library is on in the room, after you tap the ear. Nothing is recorded." "$APP/Contents/Info.plist"
  plutil -replace NSLocalNetworkUsageDescription -string "To find the other devices of your Tape Deck group, and to share with them what is known about your songs." "$APP/Contents/Info.plist"
fi
[ -z "${SAN:-}" ] || plutil -remove CFBundleURLTypes "$APP/Contents/Info.plist"      # its links open the real one
if [ ! -f "$OUT/icon.icns" ] || [ "$HERE/icon.m" -nt "$OUT/icon.icns" ]; then
  clang -fobjc-arc "$HERE/icon.m" -framework Cocoa -o "$OUT/icon" && "$OUT/icon" "$OUT/icon.iconset" && iconutil -c icns "$OUT/icon.iconset" -o "$OUT/icon.icns"
fi
cp "$OUT/icon.icns" "$HERE/PrivacyInfo.xcprivacy" "$APP/Contents/Resources/"
[ -z "$CLAP" ] || cp -cR "$OUT/Ear8.mlmodelc" "$ROOT/components/songparts/model/ear.bin" "$APP/Contents/Resources/"
cp "$OUT/deck" "$APP/Contents/MacOS/Tape Deck"
if [ -n "$NEARBY" ]; then                      # what Siri and Shortcuts can ask of it: Xcode's tool reads it from the compiler's notes, as it does in an Xcode build
  TC=$(dirname "$(dirname "$(dirname "$(xcrun -f swiftc)")")")
  printf '%s\n' "$ROOT/ios/nearby/Nearby.swift" "$ROOT/ios/Voice.swift" > "$OUT/o/ios/swift.list"
  printf '%s\n' "$OUT/o/ios/TapeDeck.swiftconstvalues" > "$OUT/o/ios/const.list"
  : > "$OUT/o/ios/none.list"
  "$TC/usr/bin/appintentsmetadataprocessor" --toolchain-dir "$TC" --module-name TapeDeck --sdk-root "$SDK" --xcode-version "$(xcodebuild -version | awk '/Build version/ { print $3 }')" \
    --platform-family macOS --deployment-target 14.0 --bundle-identifier "$ID" --output "$APP/Contents/Resources" \
    --target-triple arm64-apple-macosx14.0 --binary-file "$OUT/deck" --dependency-file "$OUT/o/deck.dat" --stringsdata-file "$OUT/o/ios/shortcuts.stringsdata" \
    --source-file-list "$OUT/o/ios/swift.list" --metadata-file-list "$OUT/o/ios/none.list" --static-metadata-file-list "$OUT/o/ios/none.list" --swift-const-vals-list "$OUT/o/ios/const.list" \
    --compile-time-extraction --deployment-aware-processing --no-app-shortcuts-localization > "$OUT/intents.log" 2>&1 || { grep -a "error" "$OUT/intents.log" >&2; exit 1; }
fi
if [ -n "$NEARBY" ]; then                      # what draws the Live Activity; macOS keeps an older one of the same version
  X="$APP/Contents/PlugIns/Nearby.appex" V=$(date +%Y%m%d%H%M%S)
  mkdir -p "$X/Contents/MacOS"
  cp "$HERE/nearby/Info.plist" "$X/Contents/"
  cp "$OUT/o/ios/widget" "$X/Contents/MacOS/Nearby"
  plutil -replace CFBundleIdentifier -string "$ID.nearby" "$X/Contents/Info.plist"
  plutil -replace CFBundleVersion -string "$V" "$X/Contents/Info.plist"
  plutil -replace CFBundleVersion -string "$V" "$APP/Contents/Info.plist"
  codesign -s "$SIGN" -f -o runtime --entitlements "$HERE/nearby/entitlements.plist" "$X" 2>"$OUT/sign.log" || { cat "$OUT/sign.log" >&2; exit 1; }
fi
if [ -z "$SAN" ]; then codesign -s "$SIGN" -f -o runtime --entitlements "$HERE/entitlements.plist" "$APP" 2>"$OUT/sign.log" || { cat "$OUT/sign.log" >&2; exit 1; }
else codesign -s - -f "$APP" 2>"$OUT/sign.log" || { cat "$OUT/sign.log" >&2; exit 1; }; fi       # a sanitizer needs to get out of the sandbox
if pgrep -qf "^($FINAL|$USED)/Contents/MacOS/"; then echo "Tape Deck was opened meanwhile, so it wasn't replaced. Quit it and run this again." >&2; exit 3; fi
rm -rf "$FINAL" && mv "$APP" "$FINAL" && rmdir "$OUT/stage"
APP=$FINAL
echo "$APP"
[ "${1:-}" != -n ] || exit 0
LSR=/System/Library/Frameworks/CoreServices.framework/Frameworks/LaunchServices.framework/Support/lsregister
if [ "$SIGN" != - ] && [ -z "$SAN" ] && [ -w /Applications ] &&
   { [ ! -e "$USED" ] || [ "$(plutil -extract CFBundleIdentifier raw "$USED/Contents/Info.plist" 2>/dev/null)" = "$ID" ]; }; then
  rm -rf "$USED" && cp -cR "$APP" "$USED"
  "$LSR" -u "$APP" > /dev/null 2>&1 || true          # only the one in /Applications is the app, to the system
  APP=$USED
  echo "$APP"
fi
# macOS finds the extension of an app that was just replaced late, or not at all
[ -z "$NEARBY" ] || "$LSR" -f -R "$APP" || true
# and it keeps the old extension running, which goes on drawing the Live Activity the old way: this app's own, so that the new one is started
[ -z "$NEARBY" ] || pkill -f "^$APP/Contents/PlugIns/Nearby.appex/Contents/MacOS/Nearby" || true
open "$APP"
