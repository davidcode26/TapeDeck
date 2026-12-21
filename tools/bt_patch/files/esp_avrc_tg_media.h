/*
 * Tape Deck patch to ESP-IDF Bluedroid: AVRCP Target media information.
 *
 * Stock Bluedroid rejects GetElementAttributes / GetPlayStatus as a Target and
 * has no cover-art (BIP) responder. With this patch a source (player) answers
 * them from what the application sets here, and serves cover art over
 * OBEX/L2CAP as AVRCP 1.6 describes (GetImageProperties, GetImage,
 * GetLinkedThumbnail), so speakers and car kits show title, artist, album,
 * times and the album cover just as they do for a phone.
 *
 * SPDX-License-Identifier: Apache-2.0
 */
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "esp_err.h"
#include "esp_avrc_api.h"

#ifdef __cplusplus
extern "C" {
#endif

#define ESP_AVRC_TG_MEDIA_PATCH 1

typedef struct {
    const char *title, *artist, *album, *genre;   /* UTF-8; NULL or "" = not reported */
    uint32_t    track_no, track_total;            /* 0 = unknown */
    uint32_t    duration_ms;
} esp_avrc_tg_media_info_t;

/* Call before esp_avrc_tg_init() so the SDP record advertises cover art (AVRCP 1.6,
 * BIP over OBEX on an L2CAP PSM). */
void      esp_avrc_tg_cover_art_enable(bool enable);

/* What GetElementAttributes answers. Copies everything. */
esp_err_t esp_avrc_tg_set_media_info(const esp_avrc_tg_media_info_t *info);

/* What GetPlayStatus answers. */
esp_err_t esp_avrc_tg_set_play_status(esp_avrc_playback_stat_t status, uint32_t pos_ms, uint32_t len_ms);

/* Cover art for the current track. handle: 7 digits, changes when the image changes
 * (NULL clears the art: attribute 8 is then left out). thumb: a JPEG, ideally the
 * 200x200 BIP thumbnail; may be the same as img. Copies the data. */
esp_err_t esp_avrc_tg_set_cover_art(const char *handle,
                                    const uint8_t *img, size_t img_len, uint16_t w, uint16_t h,
                                    const uint8_t *thumb, size_t thumb_len);

#ifdef __cplusplus
}
#endif
