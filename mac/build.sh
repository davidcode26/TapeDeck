#!/bin/sh
# Builds the deck as a Mac app and starts it: sh mac/build.sh        (only build: sh mac/build.sh -n)
# The deck's own code is in it unchanged, but for Bluetooth, USB and the boards. Needs the command line tools, and the
# firmware built once: LVGL and the codecs' headers come from there. SAN=address or SAN=thread builds it with that sanitizer.
set -eu
HERE=$(cd "$(dirname "$0")" && pwd)
ROOT=$(cd "$HERE/.." && pwd)
SAN=${SAN:-}
CACHE=$HOME/Library/Caches/tapedeck-mac       # not in the project: iCloud marks folders in Documents, and codesign refuses those marks
OUT=$CACHE/build${SAN:+-$SAN}
# a library as Espressif's component manager has downloaded it for the firmware. Its own copy: in the project's, iCloud loses files
lib() {
  h=$(awk -v n="  $1:" '$0 == n { f = 1 } f && /component_hash:/ { print substr($2, 1, 8); exit }' "$ROOT/dependencies.lock")
  ls -d "$HOME/Library/Caches/Espressif/ComponentManager"/*/"$(echo "$1" | sed 's#/#__#')_"*"_$h" 2>/dev/null | head -1
}
LVGL=$(lib lvgl/lvgl)
CODEC=$(lib espressif/esp_audio_codec)
[ -n "$LVGL" ] && [ -n "$CODEC" ] || { echo "Build the firmware once first (pio run -e ws43c): the libraries come with it" >&2; exit 1; }
mkdir -p "$OUT/o" "$OUT/chip"
python3 -I "$ROOT/tools/version/stamp.py"

# a header of each name the code asks for, all leading to chip.h
for h in esp_app_desc esp_check esp_codec_dev esp_crt_bundle esp_err esp_event esp_heap_caps esp_idf_version esp_log esp_netif esp_netif_sntp esp_ota_ops esp_partition \
         esp_pm esp_random esp_sleep esp_system esp_timer esp_tls esp_wifi nvs nvs_flash driver/gpio freertos/FreeRTOS freertos/task freertos/semphr freertos/queue \
         freertos/ringbuf freertos/stream_buffer freertos/event_groups freertos/idf_additions; do
  mkdir -p "$OUT/chip/$(dirname $h)"
  [ -f "$OUT/chip/$h.h" ] || printf '#pragma once\n#include "%s/chip.h"\n' "$HERE" > "$OUT/chip/$h.h"
done
# from the USB library the code takes only the shape of a descriptor
mkdir -p "$OUT/chip/usb"
printf '#pragma once\n#include <stdint.h>\ntypedef struct { uint8_t bLength, bDescriptorType; uint16_t wTotalLength; } usb_config_desc_t;\ntypedef void *usb_host_client_handle_t, *usb_device_handle_t;\ntypedef struct usb_transfer_s usb_transfer_t;\n' > "$OUT/chip/usb/usb_host.h"

printf '#pragma once\n#include "lvgl.h"\n#include "%s/chip.h"\n#include "%s/card.h"\n#define ESP_PLATFORM 1\n' "$HERE" "$HERE" > "$OUT/chip/deck.new"       # LVGL itself isn't to know of ESP_PLATFORM
cmp -s "$OUT/chip/deck.new" "$OUT/chip/deck.h" || mv "$OUT/chip/deck.new" "$OUT/chip/deck.h"
{ grep -hE '^CONFIG_(FATFS|WL)_' "$ROOT/sdkconfig.ws43c" | sed -E 's/^([A-Z0-9_]+)=y$/#define \1 1/; s/^([A-Z0-9_]+)=(.*)$/#define \1 \2/'; } > "$OUT/chip/sdkconfig.h"
python3 "$ROOT/tools/fatfs_patch/patch_fatfs.py"
cat > "$OUT/Makefile.new" <<EOF
S := $ROOT/src
LV := $LVGL
SRC := \$(filter-out %/lv_mem_psram.c \$(S)/audio/usb_client.c \$(S)/audio/usb_mic.c \$(S)/audio/usb_spk.c \$(S)/bt/bt_core.c \$(S)/bt/bt_sink.c \$(S)/bt/bt_source.c \
       \$(S)/bt/bt_mic.c \$(S)/bt/bt_avrc_play.c,\$(shell find \$(S) -name '*.c' -not -path '*/board/*'))
MAC := \$(filter-out %/icon.m,\$(wildcard $HERE/*.c $HERE/*.m))
FF := $ROOT/components/fatfs/src
LVSRC := \$(shell find \$(LV)/src -name '*.c')
F := -g -O1 -arch arm64 -mmacosx-version-min=14.0 ${SAN:+-fsanitize=$SAN}
CONF := -DLV_CONF_SKIP=1 -DLV_FONT_MONTSERRAT_14=1 -DLV_FONT_MONTSERRAT_20=1 -DLV_FONT_MONTSERRAT_28=1 -DLV_FONT_MONTSERRAT_40=1 -DLV_USE_STDLIB_MALLOC=1 -DLV_USE_SNAPSHOT=1 -DLV_USE_TJPGD=1
C := -std=gnu11 -Wall -Wextra -Wno-unused-parameter -Wno-sign-compare \$(CONF) -DTAPEDECK_BOARD_WS43C -I$OUT/chip -I$HERE -I\$(S) -isystem \$(LV) -isystem \$(FF) \
     -isystem $CODEC/include -isystem $CODEC/include/encoder -isystem $CODEC/include/decoder
O := \$(SRC:\$(S)/%.c=o/src/%.o) \$(patsubst $HERE/%,o/mac/%.o,\$(MAC)) o/ff/ff.o o/ff/ffunicode.o
LO := \$(LVSRC:\$(LV)/src/%.c=o/lv/%.o)
deck: \$(O) lvgl.a
	clang \$(F) -o \$@ \$(O) lvgl.a -framework Cocoa -framework UniformTypeIdentifiers -framework AVFoundation -framework AudioToolbox -framework CoreAudio -framework Security
# mac/devices.c stands in for these
o/src/app/app_controller.o: C += -Dui_pick_speaker=mac_pick_speaker -Dvolume_get=mac_volume_get -Dspk_out_volume=mac_spk_volume
o/src/main.o: C += -Dapp_state_init=mac_state_init
o/src/play/player.o o/src/audio/spk_out.o: C += -DTD_ON_A_MAC
o/src/ui/ui.o o/src/ui/ui_browse.o: C += -Dui_label=mac_ui_label
o/src/ui/ui_devices.o: C += -Dui_label=mac_ui_label -Dtd_post=mac_td_post -DTD_ON_A_MAC
lvgl.a: \$(LO)
	@rm -f \$@; echo LVGL; ar rcs \$@ \$(LO)
o/lv/%.o: \$(LV)/src/%.c
	@mkdir -p \$(@D); clang \$(F) -w \$(CONF) -I\$(LV) -c \$< -o \$@
o/ff/%.o: \$(FF)/%.c Makefile
	@mkdir -p \$(@D); clang \$(F) -w -std=gnu11 -include sys/param.h -I$OUT/chip -c \$< -o \$@
o/src/%.o: \$(S)/%.c Makefile
	@mkdir -p \$(@D); clang \$(F) \$(C) -include $OUT/chip/deck.h -MMD -MP -c \$< -o \$@
o/mac/%.c.o: $HERE/%.c Makefile
	@mkdir -p \$(@D); clang \$(F) \$(C) -MMD -MP -c \$< -o \$@
o/mac/%.m.o: $HERE/%.m Makefile
	@mkdir -p \$(@D); clang \$(F) \$(C) -fobjc-arc -MMD -MP -c \$< -o \$@
-include \$(O:.o=.d)
EOF
cmp -s "$OUT/Makefile.new" "$OUT/Makefile" || mv "$OUT/Makefile.new" "$OUT/Makefile"         # other options: everything of ours anew
make -s -C "$OUT" -j "$(getconf _NPROCESSORS_ONLN)" deck

APP="$OUT/Tape Deck Sim.app"
rm -rf "$APP" && mkdir -p "$APP/Contents/MacOS" "$APP/Contents/Resources"
[ -d "$CACHE/songs/Library" ] || python3 "$HERE/demo_songs.py" "$CACHE/songs/Library"
cp -cR "$CACHE/songs/Library" "$APP/Contents/Resources/"
cp "$HERE/Info.plist" "$APP/Contents/"
if [ ! -f "$OUT/icon.icns" ] || [ "$HERE/icon.m" -nt "$OUT/icon.icns" ]; then
  clang -fobjc-arc "$HERE/icon.m" -framework Cocoa -o "$OUT/icon" && "$OUT/icon" "$OUT/icon.iconset" && iconutil -c icns "$OUT/icon.iconset" -o "$OUT/icon.icns"
fi
cp "$OUT/icon.icns" "$APP/Contents/Resources/"
cp "$OUT/deck" "$APP/Contents/MacOS/Tape Deck Sim"
X="$APP/Contents/XPCServices/local.tapedeck.mac.drive.xpc"
mkdir -p "$X/Contents/MacOS"
cp "$HERE/drive/Info.plist" "$X/Contents/"
clang -g -O1 -Wall -Wextra -arch arm64 -mmacosx-version-min=14.0 "$HERE/drive/service.c" -framework DiskArbitration -framework IOKit -framework CoreFoundation -o "$X/Contents/MacOS/drive"
codesign -s - -f -o runtime "$X" 2>"$OUT/sign.log" || { cat "$OUT/sign.log" >&2; exit 1; }
if [ -z "$SAN" ]; then codesign -s - -f -o runtime --entitlements "$HERE/entitlements.plist" "$APP" 2>"$OUT/sign.log" || { cat "$OUT/sign.log" >&2; exit 1; }
else codesign -s - -f "$APP" 2>"$OUT/sign.log" || { cat "$OUT/sign.log" >&2; exit 1; }; fi       # a sanitizer needs to get out of the sandbox
echo "$APP"
[ "${1:-}" = -n ] || open "$APP"
