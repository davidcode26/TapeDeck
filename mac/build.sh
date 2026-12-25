#!/bin/sh
# Builds the deck as a Mac app and starts it: sh mac/build.sh        (only build: sh mac/build.sh -n)
# The deck's own code is in it unchanged, but for Bluetooth, USB and the boards. Needs the command line tools, and the
# firmware built once or tools/libs/fetch.py run: LVGL and the codecs' headers come from there. SAN=address or SAN=thread builds it with that sanitizer.
# sh mac/build.sh store: as for the App Store, without recording the radio, looking for lyrics on the internet, keeping a server's songs, and letting others than the group play (TD_STORE).
set -eu
STORE=; [ "${1:-}" != store ] || { STORE=1; shift; }
HERE=$(cd "$(dirname "$0")" && pwd)
ROOT=$(cd "$HERE/.." && pwd)
SAN=${SAN:-}
CACHE=$HOME/Library/Caches/tapedeck-mac       # not in the project: iCloud marks folders in Documents, and codesign refuses those marks
OUT=$CACHE/build${SAN:+-$SAN}${STORE:+-store}
CARD=$HERE
. "$HERE/headers.sh"
# the Live Activity needs the SDK of macOS 27.3; without it the app is built without that
SDK=$(xcrun --sdk macosx --show-sdk-path) NEARBY=
[ "$(printf '27.3\n%s\n' "$(xcrun --sdk macosx --show-sdk-version)" | sort -V | head -1)" != 27.3 ] || NEARBY=1
SWIFTLIB=$(dirname "$(dirname "$(xcrun -f swiftc)")")/lib/swift/macosx
cat > "$OUT/Makefile.new" <<EOF
S := $ROOT/src
P := $ROOT/components
PSRC := \$(wildcard \$(P)/audioprints/src/*.c \$(P)/streamdb/src/*.c \$(P)/audiofiles/src/*.c \$(P)/soundkit/src/*.c \$(P)/webtext/src/*.c \$(P)/musicweb/src/*.c \$(P)/netkit/src/*.c \$(P)/songid/src/*.c \$(P)/minimdns/src/*.c)
LV := $LVGL
SRC := \$(filter-out %/lv_mem_psram.c \$(S)/audio/usb_client.c \$(S)/audio/usb_mic.c \$(S)/audio/usb_spk.c \$(S)/bt/bt_core.c \$(S)/bt/bt_sink.c \$(S)/bt/bt_source.c \
       \$(S)/bt/bt_mic.c \$(S)/bt/bt_avrc_play.c,\$(shell find \$(S) -name '*.c' -not -path '*/board/*'))
MAC := \$(filter-out %/icon.m,\$(wildcard $HERE/*.c $HERE/*.m))
FF := $ROOT/components/fatfs/src
LVSRC := \$(shell find \$(LV)/src -name '*.c')
F := -g -O1 -arch arm64 -mmacosx-version-min=14.0 ${SAN:+-fsanitize=$SAN}
CONF := -DLV_CONF_SKIP=1 -DLV_FONT_MONTSERRAT_14=1 -DLV_FONT_MONTSERRAT_20=1 -DLV_FONT_MONTSERRAT_28=1 -DLV_FONT_MONTSERRAT_40=1 -DLV_USE_STDLIB_MALLOC=1 -DLV_USE_SNAPSHOT=1 -DLV_USE_QRCODE=1 -DLV_USE_TJPGD=1
C := -std=gnu11 -Wall -Wextra -Wno-unused-parameter -Wno-sign-compare \$(CONF) ${STORE:+-DTD_STORE} -DTAPEDECK_BOARD_WS43C -DTD_NET='"This Mac"' -I$OUT/chip ${NEARBY:+-DTD_NEARBY} -I$HERE -I\$(S) -I\$(P)/audioprints/include -I\$(P)/streamdb/include -I\$(P)/audiofiles/include -I\$(P)/soundkit/include -I\$(P)/webtext/include -I\$(P)/musicweb/include -I\$(P)/netkit/include -I\$(P)/songid/include -I\$(P)/minimdns/include -isystem \$(LV) -isystem \$(FF) \
     -isystem $CODEC/include -isystem $CODEC/include/encoder -isystem $CODEC/include/decoder
O := \$(SRC:\$(S)/%.c=o/src/%.o) \$(PSRC:\$(P)/%.c=o/p/%.o) \$(patsubst $HERE/%,o/mac/%.o,\$(MAC)) ${NEARBY:+o/ios/nearby.o o/ios/activity.o}
LO := \$(LVSRC:\$(LV)/src/%.c=o/lv/%.o)
deck: \$(O) lvgl.a
	clang \$(F) -o \$@ \$(O) lvgl.a -framework Cocoa -framework CoreServices -framework UniformTypeIdentifiers -framework AVFoundation -framework CoreBluetooth -framework AudioToolbox -framework CoreAudio -framework MediaPlayer -framework QuartzCore -framework ImageIO -framework Security -framework IOKit ${NEARBY:+-weak_framework ActivityKit -L$SDK/usr/lib/swift -L$SWIFTLIB -Wl,-rpath,/usr/lib/swift}
# mac/devices.c stands in for these
o/src/app/app_controller.o: C += -Dui_pick_speaker=mac_pick_speaker -Dvolume_get=mac_volume_get -Dspk_out_volume=mac_spk_volume
o/src/main.o: C += -Dapp_state_init=mac_state_init
o/src/ui/ui_settings.o: C += -DTD_ABOUT=mac_project_page
o/src/play/player.o o/src/audio/spk_out.o: C += -DTD_ON_A_MAC
o/src/server/server.o: C += -DLEAD_LOW=20 -DLEAD_OK=40
o/src/ui/ui.o o/src/ui/ui_browse.o: C += -Dui_label=mac_ui_label
o/src/ui/ui.o: C += -DSCREEN_OFF_MS=UINT32_MAX
o/src/ui/ui_devices.o: C += -Dui_label=mac_ui_label -Dtd_post=mac_td_post -DTD_ON_A_MAC
lvgl.a: \$(LO)
	@rm -f \$@; echo LVGL; ar rcs \$@ \$(LO)
o/lv/%.o: \$(LV)/src/%.c Makefile
	@mkdir -p \$(@D); clang \$(F) -w \$(CONF) -I\$(LV) -c \$< -o \$@
o/p/%.o: \$(P)/%.c Makefile
	@mkdir -p \$(@D); clang \$(F) \$(C) -include $OUT/chip/deck.h -MMD -MP -c \$< -o \$@
o/src/%.o: \$(S)/%.c Makefile
	@mkdir -p \$(@D); clang \$(F) \$(C) -include $OUT/chip/deck.h -MMD -MP -c \$< -o \$@
o/ios/nearby.o: $ROOT/ios/nearby.m Makefile
	@mkdir -p \$(@D); clang \$(F) \$(C) -fobjc-arc -MMD -MP -c \$< -o \$@
o/ios/activity.o: $ROOT/ios/nearby/Nearby.swift Makefile
	@mkdir -p \$(@D); xcrun --sdk macosx swiftc -g -O -swift-version 5 -target arm64-apple-macosx14.0 -parse-as-library -module-name TapeDeck -c \$< -o \$@
o/ios/widget: $ROOT/ios/nearby/Nearby.swift Makefile
	@mkdir -p \$(@D); xcrun --sdk macosx swiftc -O -swift-version 5 -target arm64-apple-macosx27.3 -parse-as-library -application-extension -module-name Nearby -D NEARBY_WIDGET \$< -Xlinker -e -Xlinker _NSExtensionMain -o \$@
o/mac/%.c.o: $HERE/%.c Makefile
	@mkdir -p \$(@D); clang \$(F) \$(C) -MMD -MP -c \$< -o \$@
o/mac/%.m.o: $HERE/%.m Makefile
	@mkdir -p \$(@D); clang \$(F) \$(C) -fobjc-arc -MMD -MP -c \$< -o \$@
-include \$(O:.o=.d)
EOF
cmp -s "$OUT/Makefile.new" "$OUT/Makefile" || mv "$OUT/Makefile.new" "$OUT/Makefile"         # other options: everything of ours anew
make -s -C "$OUT" -j "$(getconf _NPROCESSORS_ONLN)" deck ${NEARBY:+o/ios/widget}

APP="$OUT/Tape Deck.app"
# macOS refuses the microphone to an app whose files were replaced while it runs, without a word
if pgrep -qf "^$APP/Contents/MacOS/"; then echo "Tape Deck is open, so it wasn't replaced. Quit it and run this again." >&2; exit 3; fi
rm -rf "$APP" && mkdir -p "$APP/Contents/MacOS" "$APP/Contents/Resources"
[ -d "$CACHE/songs/Library" ] || python3 "$HERE/demo_songs.py" "$CACHE/songs/Library"
cp -cR "$CACHE/songs/Library" "$APP/Contents/Resources/"
cp "$HERE/Info.plist" "$APP/Contents/"
[ -z "${SAN:-}" ] || plutil -remove CFBundleURLTypes "$APP/Contents/Info.plist"      # its links open the real one
if [ ! -f "$OUT/icon.icns" ] || [ "$HERE/icon.m" -nt "$OUT/icon.icns" ]; then
  clang -fobjc-arc "$HERE/icon.m" -framework Cocoa -o "$OUT/icon" && "$OUT/icon" "$OUT/icon.iconset" && iconutil -c icns "$OUT/icon.iconset" -o "$OUT/icon.icns"
fi
cp "$OUT/icon.icns" "$HERE/PrivacyInfo.xcprivacy" "$APP/Contents/Resources/"
cp "$OUT/deck" "$APP/Contents/MacOS/Tape Deck"
if [ -n "$NEARBY" ]; then                      # what draws the Live Activity; macOS keeps an older one of the same version
  X="$APP/Contents/PlugIns/Nearby.appex" V=$(date +%Y%m%d%H%M%S)
  mkdir -p "$X/Contents/MacOS"
  cp "$HERE/nearby/Info.plist" "$X/Contents/"
  cp "$OUT/o/ios/widget" "$X/Contents/MacOS/Nearby"
  plutil -replace CFBundleVersion -string "$V" "$X/Contents/Info.plist"
  plutil -replace CFBundleVersion -string "$V" "$APP/Contents/Info.plist"
  codesign -s - -f -o runtime --entitlements "$HERE/nearby/entitlements.plist" "$X" 2>"$OUT/sign.log" || { cat "$OUT/sign.log" >&2; exit 1; }
fi
if [ -z "$SAN" ]; then codesign -s - -f -o runtime --entitlements "$HERE/entitlements.plist" "$APP" 2>"$OUT/sign.log" || { cat "$OUT/sign.log" >&2; exit 1; }
else codesign -s - -f "$APP" 2>"$OUT/sign.log" || { cat "$OUT/sign.log" >&2; exit 1; }; fi       # a sanitizer needs to get out of the sandbox
echo "$APP"
[ "${1:-}" != -n ] || exit 0
# macOS finds the extension of an app that was just replaced late, or not at all
[ -z "$NEARBY" ] || /System/Library/Frameworks/CoreServices.framework/Frameworks/LaunchServices.framework/Support/lsregister -f -R "$APP" || true
open "$APP"
