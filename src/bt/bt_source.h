#pragma once
/*
 * PLAY side: A2DP source. Scans for speakers / headphones / car kits (Class of
 * Device "rendering"), connects, negotiates the best codec the speaker takes
 * (AAC-LC 44.1 kHz first, then SBC), and carries encoded frames from player.c.
 *
 * The last speaker is remembered in NVS and reconnected when PLAY mode opens.
 * AVRCP (metadata + cover art to the speaker, its buttons back to us) lives in
 * bt_avrc_play.c and is brought up and down with this module.
 */
#include "app/app_events.h"
#include "esp_err.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct {
    td_codec_t codec;          /* TD_CODEC_AAC or TD_CODEC_SBC */
    uint32_t   sample_rate;
    uint8_t    channels;
    uint16_t   mtu;            /* L2CAP payload; a packet must fit mtu - BT_SRC_OVERHEAD */
    /* SBC (from the negotiated configuration) */
    uint8_t    sbc_ch_mode;    /* esp_sbc_ch_mode_t */
    uint8_t    sbc_alloc;      /* esp_sbc_allocation_method_t */
    uint8_t    sbc_blocks, sbc_subbands, sbc_bitpool;
    /* AAC */
    uint32_t   aac_max_bps;    /* 0 = speaker set no limit */
    bool       aac_vbr;
} bt_src_link_t;

#define BT_SRC_OVERHEAD 20     /* RTP + media payload header + LATM, conservatively */

esp_err_t bt_source_enable(void);
void      bt_source_disable(void);
esp_err_t bt_source_scan(uint8_t seconds);          /* emits TD_EVT_SPEAKER_FOUND, then SCAN_DONE */
void      bt_source_scan_stop(void);                /* SCAN_DONE follows */
bool      bt_source_connecting(void);
/* picked: the user chose it just now, so it may pair. Else only if it still has its key. */
esp_err_t bt_source_connect(const uint8_t bda[6], bool picked);
void      bt_source_forget(const uint8_t bda[6]);   /* as the remembered one, and hangs up */
void      bt_source_disconnect(void);
bool      bt_source_connected(void);
const char *bt_source_peer_name(void);
bool      bt_source_last(uint8_t bda[6]);           /* the remembered one; false: there is none */
bool      bt_source_headset(uint8_t bda[6], char *name, size_t cap);      /* the last one with a microphone; name may be NULL */
void      bt_source_last_name(char *out, size_t cap);  /* its name, "" if not known */

/* Valid after TD_EVT_SPEAKER_CODEC. */
const bt_src_link_t *bt_source_link(void);
const td_codec_info_t *bt_source_codec(void);
bool      bt_source_speaker_supports_aac(void);

/* Media channel: start is asynchronous (TD_EVT_SPEAKER_STREAMING true when audio may flow). */
void      bt_source_stream_start(void);
void      bt_source_stream_stop(void);
bool      bt_source_streaming(void);
uint32_t  bt_source_delay_ms(void);                 /* from a packet to its sound: as the speaker reports it, else as most have it */

/* One A2DP packet: `frames` SBC frames back to back, or exactly one raw AAC access unit
 * (the stack adds LATM / the SBC media header). ts in samples. ESP_ERR_TIMEOUT if the
 * stack's queue stayed full. */
esp_err_t bt_source_send(const uint8_t *data, size_t len, uint16_t frames, uint32_t ts);
