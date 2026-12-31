# What the builds of the Mac app and of the iPhone app begin with, read in by both. They set HERE (mac/), ROOT, OUT and CARD, the
# folder whose card.h the deck's code is to use. From here they have LVGL, CODEC, OPUS, VORBIS, OGG and the headers in $OUT/chip.
# a library as Espressif's component manager has downloaded it for the firmware. Its own copy: in the project's, iCloud loses files
lib() {
  h=$(awk -v n="  $1:" '$0 == n { f = 1 } f && /component_hash:/ { print substr($2, 1, 8); exit }' "$ROOT/dependencies.lock")
  ls -d "$HOME/Library/Caches/Espressif/ComponentManager"/*/"$(echo "$1" | sed 's#/#__#')_"*"_$h" 2>/dev/null | head -1
}
LVGL=${LVGL:-$(lib lvgl/lvgl)}
CODEC=$(lib espressif/esp_audio_codec)
XIPH=$HOME/Library/Caches/Espressif/ComponentManager/tapedeck
OPUS=$XIPH/opus-1.6.1 VORBIS=$XIPH/vorbis-1.3.7 OGG=$XIPH/ogg-1.3.5
[ -n "$LVGL" ] && [ -n "$CODEC" ] && [ -d "$OPUS" ] && [ -d "$VORBIS" ] && [ -d "$OGG" ] || { echo "Libraries are missing: python3 tools/libs/fetch.py gets them" >&2; exit 1; }
mkdir -p "$OUT/o" "$OUT/chip"
python3 -I "$ROOT/tools/version/stamp.py"

# a header of each name the code asks for, all leading to chip.h
for h in esp_app_desc esp_check esp_codec_dev esp_crt_bundle esp_err esp_event esp_heap_caps esp_idf_version esp_log esp_netif esp_netif_sntp esp_ota_ops esp_partition \
         esp_pm esp_random esp_sleep esp_system esp_timer esp_tls esp_wifi nvs nvs_flash driver/gpio freertos/FreeRTOS freertos/task freertos/semphr freertos/queue \
         freertos/ringbuf freertos/stream_buffer freertos/event_groups freertos/idf_additions soc/soc_caps; do
  mkdir -p "$OUT/chip/$(dirname $h)"
  [ -f "$OUT/chip/$h.h" ] || printf '#pragma once\n#include "%s/chip.h"\n' "$HERE" > "$OUT/chip/$h.h"
done
# from the USB library the code takes only the shape of a descriptor
mkdir -p "$OUT/chip/usb"
printf '#pragma once\n#include <stdint.h>\ntypedef struct { uint8_t bLength, bDescriptorType; uint16_t wTotalLength; } usb_config_desc_t;\ntypedef void *usb_host_client_handle_t, *usb_device_handle_t;\ntypedef struct usb_transfer_s usb_transfer_t;\n' > "$OUT/chip/usb/usb_host.h"

printf '#pragma once\n#include "lvgl.h"\n#include "%s/chip.h"\n#include "%s/card.h"\n#define ESP_PLATFORM 1\n' "$HERE" "$CARD" > "$OUT/chip/deck.new"       # LVGL itself isn't to know of ESP_PLATFORM
cmp -s "$OUT/chip/deck.new" "$OUT/chip/deck.h" || mv "$OUT/chip/deck.new" "$OUT/chip/deck.h"
{ grep -hE '^CONFIG_(FATFS|WL)_' "$ROOT/sdkconfig.ws43c" | sed -E 's/^([A-Z0-9_]+)=y$/#define \1 1/; s/^([A-Z0-9_]+)=(.*)$/#define \1 \2/'; } > "$OUT/chip/sdkconfig.h"
python3 "$ROOT/tools/fatfs_patch/patch_fatfs.py"
# the licenses of others that the app has to show: what NOTICE says of the parts that are in it, for ui/ui_about.c. And the LGPL and the Apache License themselves, which NOTICE only names
{ sed -e '/^ONLY IN THE FIRMWARE/,$d' "$ROOT/NOTICE"; echo; cat "$ROOT/components/wma/COPYING.LGPLv2.1"; echo; cat "$ROOT/LICENSE"; } | sed -e 's/\\/\\\\/g' -e 's/"/\\"/g' -e 's/.*/"&\\n"/' > "$OUT/chip/td_notice.new"
cmp -s "$OUT/chip/td_notice.new" "$OUT/chip/td_notice.h" || mv "$OUT/chip/td_notice.new" "$OUT/chip/td_notice.h"
