#include "play/player.h"
#include "audio/vu.h"
#include "play/media_read.h"
#include "lib/cover.h"
#include "lib/library.h"
#include "bt/bt_source.h"
#include "bt/bt_avrc_play.h"
#include "rec/resample.h"
#include "rec/recorder.h"      /* TD_LIB_DIR */
#include "app/app_state.h"
#include "app/app_events.h"
#include "decoder/impl/esp_aac_dec.h"
#include "decoder/impl/esp_opus_dec.h"
#include "decoder/impl/esp_mp3_dec.h"
#include "encoder/impl/esp_sbc_enc.h"
#include "encoder/impl/esp_aac_enc.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_random.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const char *TAG = "player";

#define LEAD_US        120000   /* keep this much audio queued ahead of real time in the stack */
#define FRAME_MAX      8192     /* largest compressed input frame we read */
#define FIFO_FRAMES    16384    /* PCM FIFO at the output rate, stereo */
#define POS_EVERY_MS   1000

typedef enum { C_PLAY, C_PAUSE, C_RESUME, C_TOGGLE, C_STOP, C_NEXT, C_PREV, C_SEEK, C_SHUFFLE } cmd_kind_t;
typedef struct { cmd_kind_t kind; int32_t arg; uint32_t *ids, n; } cmd_t;    /* ids: C_PLAY, owned; NULL = the library */

typedef enum { DEC_NONE, DEC_AAC, DEC_OPUS, DEC_MP3 } dec_kind_t;

/* everything about the track being read (which, in transcode mode, is what is heard
 * give or take one encoder frame) */
typedef struct {
    media_reader_t *r;
    media_info_t    mi;
    lib_track_t     t;
    bool            pass;          /* AAC passthrough */
    uint64_t        in_samples;    /* source-rate samples consumed from this track (after trim) */
    uint64_t        skip;          /* decoded samples still to drop (Opus and MP3: encoder delay, seek run-up) */
    uint64_t        end;           /* total samples to output (0 = unknown) */
} track_t;

static QueueHandle_t s_cmds;
static TaskHandle_t  s_task;

/* queue */
static uint32_t *s_q;
static uint32_t  s_qlen, s_qpos;
static bool      s_shuffle;

/* state, written only by the player task */
static td_play_state_t s_state = TD_PLAY_STOPPED;
static track_t   s_cur;
static volatile uint32_t s_pos_ms;
static volatile uint32_t s_start_ms;          /* C_PLAY: start this far into the first track */
static volatile uint32_t s_cur_id = 0xFFFFFFFFu;
static uint32_t *s_list, s_nlist;             /* what is being played, in its own order; NULL = the library */
static uint32_t  s_last_pos_post;

/* decode */
static dec_kind_t s_dec_kind;
static void      *s_dec;
static uint8_t    s_dec_ch;
static uint32_t   s_dec_rate;
static int16_t   *s_pcm;  static size_t s_pcm_cap;      /* decoder output, bytes */
static rs_t      *s_rs;   static uint32_t s_rs_in;      /* resampler and its input rate */
static int16_t   *s_rs_out; static size_t s_rs_out_frames;

/* output */
static void      *s_enc;
static td_codec_t s_enc_codec;
static int        s_enc_in_bytes, s_enc_out_bytes;
static uint32_t   s_enc_frame_samples;
static uint8_t   *s_enc_out;
static uint8_t   *s_pkt; static size_t s_pkt_len; static uint16_t s_pkt_frames;
static int16_t   *s_fifo; static size_t s_fifo_n;        /* frames in FIFO */
static uint8_t   *s_frame;                               /* compressed input frame */
static uint32_t   s_rtp_ts;
static int64_t    s_t0_us; static uint64_t s_sent_us;    /* pacing */
static uint32_t   s_out_rate; static uint8_t s_out_ch;

static void *ps_malloc(size_t n) { return heap_caps_malloc(n, MALLOC_CAP_SPIRAM); }

/* how long until audio produced now comes out of the speaker: what is queued ahead of
 * real time plus a typical A2DP sink delay */
#define SPEAKER_DELAY_MS 150
static uint32_t heard_in_ms(void)
{
    int64_t ahead = s_t0_us ? (int64_t)s_sent_us - (esp_timer_get_time() - s_t0_us) : 0;
    return (uint32_t)((ahead > 0 ? ahead / 1000 : 0) + SPEAKER_DELAY_MS +
                      (s_out_rate ? s_fifo_n * 1000 / s_out_rate : 0));
}

static void post_state(td_play_state_t st)
{
    if (s_state == st) return;
    s_state = st;
    td_post(TD_EVT_PLAYBACK_STATE, &st, sizeof st);
    bt_avrc_play_set_status(st, s_pos_ms);
}

/* ---- decoder --------------------------------------------------------------------- */
static void dec_close(void)
{
    if (s_dec_kind == DEC_AAC) esp_aac_dec_close(s_dec);
    else if (s_dec_kind == DEC_OPUS) esp_opus_dec_close(s_dec);
    else if (s_dec_kind == DEC_MP3) esp_mp3_dec_close(s_dec);
    s_dec = NULL;
    s_dec_kind = DEC_NONE;
}

static bool dec_open(const media_info_t *mi)
{
    dec_kind_t want = mi->fmt == MF_OPUS ? DEC_OPUS : mi->fmt == MF_MP3 ? DEC_MP3 : DEC_AAC;
    uint32_t rate = mi->fmt == MF_OPUS ? 48000 : mi->sample_rate;
    if (s_dec && s_dec_kind == want && s_dec_rate == rate && s_dec_ch == mi->channels) {
        /* same stream shape: keep the decoder for a gapless join, but drop its state */
        if (want == DEC_OPUS) esp_opus_dec_reset(s_dec);
        if (want == DEC_MP3) esp_mp3_dec_reset(s_dec);
        return true;
    }
    dec_close();
    esp_audio_err_t rc;
    if (want == DEC_AAC) {
        esp_aac_dec_cfg_t c = ESP_AAC_DEC_CONFIG_DEFAULT();
        c.sample_rate = rate;
        c.channel = mi->channels;
        c.bits_per_sample = 16;
        c.no_adts_header = true;
        rc = esp_aac_dec_open(&c, sizeof c, &s_dec);
    } else if (want == DEC_MP3) {
        rc = esp_mp3_dec_open(NULL, 0, &s_dec);
    } else {
        esp_opus_dec_cfg_t c = ESP_OPUS_DEC_CONFIG_DEFAULT();
        c.sample_rate = 48000;
        c.channel = mi->channels;
        c.frame_duration = ESP_OPUS_DEC_FRAME_DURATION_INVALID;   /* any packet length */
        c.self_delimited = false;
        c.enable_plc = false;
        rc = esp_opus_dec_open(&c, sizeof c, &s_dec);
    }
    if (rc != ESP_AUDIO_ERR_OK) { s_dec = NULL; ESP_LOGE(TAG, "decoder open failed: %d", rc); return false; }
    s_dec_kind = want;
    s_dec_rate = rate;
    s_dec_ch = mi->channels;
    return true;
}

/* ---- encoder ----------------------------------------------------------------------- */
static void enc_close(void)
{
    if (s_enc_codec == TD_CODEC_SBC && s_enc) esp_sbc_enc_close(s_enc);
    if (s_enc_codec == TD_CODEC_AAC && s_enc) esp_aac_enc_close(s_enc);
    s_enc = NULL;
    s_enc_codec = TD_CODEC_UNKNOWN;
}

static bool enc_open(const bt_src_link_t *l)
{
    if (s_enc && s_enc_codec == l->codec) return true;
    enc_close();
    esp_audio_err_t rc;
    if (l->codec == TD_CODEC_SBC) {
        esp_sbc_enc_config_t c = ESP_SBC_STD_ENC_CONFIG_DEFAULT();
        c.ch_mode = (esp_sbc_ch_mode_t)l->sbc_ch_mode;
        c.allocation_method = (esp_sbc_allocation_method_t)l->sbc_alloc;
        c.sample_rate = l->sample_rate;
        c.bitpool = l->sbc_bitpool;
        c.block_length = l->sbc_blocks;
        c.sub_bands_num = l->sbc_subbands;
        rc = esp_sbc_enc_open(&c, sizeof c, &s_enc);
        if (rc == ESP_AUDIO_ERR_OK) esp_sbc_enc_get_frame_size(s_enc, &s_enc_in_bytes, &s_enc_out_bytes);
    } else {
        /* CBR at a rate whose access units fit the link, ≤ 256 kbps (transparent for LC) */
        uint32_t room = (uint32_t)(l->mtu - BT_SRC_OVERHEAD) * 8u * l->sample_rate / 1024u;
        uint32_t br = room * 8 / 10;
        if (br > 256000) br = 256000;
        if (l->aac_max_bps && br > l->aac_max_bps) br = l->aac_max_bps;
        esp_aac_enc_config_t c = ESP_AAC_ENC_CONFIG_DEFAULT();
        c.sample_rate = l->sample_rate;
        c.channel = l->channels;
        c.bits_per_sample = 16;
        c.bitrate = (int)br;
        c.adts_used = false;
        rc = esp_aac_enc_open(&c, sizeof c, &s_enc);
        if (rc == ESP_AUDIO_ERR_OK) esp_aac_enc_get_frame_size(s_enc, &s_enc_in_bytes, &s_enc_out_bytes);
        ESP_LOGI(TAG, "AAC encoder %lu bps", (unsigned long)br);
    }
    if (rc != ESP_AUDIO_ERR_OK) { s_enc = NULL; ESP_LOGE(TAG, "encoder open failed: %d", rc); return false; }
    s_enc_codec = l->codec;
    s_enc_frame_samples = (uint32_t)s_enc_in_bytes / (2u * l->channels);
    free(s_enc_out);
    s_enc_out = malloc((size_t)s_enc_out_bytes);
    return s_enc_out != NULL;
}

/* ---- track handling ------------------------------------------------------------------ */
static bool can_pass(const media_info_t *mi, const bt_src_link_t *l)
{
    if (l->codec != TD_CODEC_AAC || mi->fmt != MF_M4A) return false;
    if (mi->aac_object != 2) return false;                         /* LC only */
    if (mi->sample_rate != l->sample_rate || mi->channels != l->channels) return false;
    if (mi->max_frame + BT_SRC_OVERHEAD > l->mtu) return false;
    if (l->aac_max_bps && mi->duration_ms) {
        uint64_t bytes = 0;      /* average bitrate estimate: max_frame is a poor proxy, use size */
        bytes = s_cur.t.size;
        if (bytes * 8000 / mi->duration_ms > (uint64_t)l->aac_max_bps * 11 / 10) return false;
    }
    return true;
}

static void route_name(char *out, size_t cap, const track_t *t, const bt_src_link_t *l)
{
    const char *in = t->mi.fmt == MF_OPUS ? "Opus" : t->mi.fmt == MF_MP3 ? "MP3" : "AAC";
    const char *o = l->codec == TD_CODEC_AAC ? "AAC" : "SBC";
    if (t->pass) snprintf(out, cap, "AAC passthrough \xE2\x9C\x93");
    else snprintf(out, cap, "%s \xE2\x86\x92 %s %u kHz", in, o, (unsigned)(l->sample_rate / 1000));
}

static void load_art(const lib_track_t *t)
{
    uint8_t *img = NULL;
    size_t len = 0;
    bt_avrc_play_set_art_path(t->path);                    /* for the album's thumb.jpg */
    cover_load(t, &img, &len);
    bt_avrc_play_set_art(img, len, t->id);                 /* copies what it needs */
    if (img) {
        td_cover_art_t a = { .jpeg = img, .len = len, .is_thumbnail = false };
        if (td_post(TD_EVT_PLAYBACK_ART, &a, sizeof a) != ESP_OK) free(img);   /* receiver owns it */
    } else {
        td_cover_art_t a = { 0 };
        td_post(TD_EVT_PLAYBACK_ART, &a, sizeof a);
    }
}

static void close_track(void)
{
    s_cur_id = 0xFFFFFFFFu;
    mr_close(s_cur.r);
    memset(&s_cur, 0, sizeof s_cur);
}

/* opens queue entry qpos; false if unreadable */
static bool open_track(uint32_t qpos, bool announce)
{
    close_track();
    if (qpos >= s_qlen || !library_get(s_q[qpos], &s_cur.t)) return false;
    s_cur.r = mr_open(s_cur.t.path, &s_cur.mi);
    if (!s_cur.r) { ESP_LOGW(TAG, "can't read %s", s_cur.t.path); return false; }
    s_cur_id = s_cur.t.id;
    const bt_src_link_t *l = bt_source_link();
    s_cur.pass = can_pass(&s_cur.mi, l);
    s_cur.skip = s_cur.mi.pre_skip;            /* 0 for AAC */
    s_cur.end = s_cur.mi.total_samples;        /* trims encoder padding at the end */
    if (!s_cur.pass && !dec_open(&s_cur.mi)) { close_track(); return false; }
    s_qpos = qpos;
    s_pos_ms = 0;
    s_last_pos_post = 0;
    if (announce) {
        td_now_playing_t np = { .id = s_cur.t.id, .queue_pos = qpos, .queue_len = s_qlen,
                                .track_no = s_cur.t.track_no, .track_total = s_cur.t.track_total,
                                .duration_ms = s_cur.mi.duration_ms ? s_cur.mi.duration_ms : s_cur.t.duration_ms };
        strlcpy(np.title, s_cur.t.title, sizeof np.title);
        strlcpy(np.artist, s_cur.t.artist, sizeof np.artist);
        strlcpy(np.album, s_cur.t.album, sizeof np.album);
        strlcpy(np.genre, s_cur.t.genre, sizeof np.genre);
        route_name(np.route, sizeof np.route, &s_cur, l);
        ESP_LOGI(TAG, "[%u/%u] %s — %s (%s)", (unsigned)qpos + 1, (unsigned)s_qlen, np.artist, np.title, np.route);
        td_post(TD_EVT_PLAYBACK_TRACK, &np, sizeof np);
        bt_avrc_play_set_track(&np);
        load_art(&s_cur.t);
    }
    return true;
}

/* next queue position honouring repeat; LIB_NONE at the end */
static uint32_t next_pos(bool user)
{
    uint8_t rep = app_settings()->repeat;
    if (rep == 2 && !user) return s_qpos;                     /* repeat one */
    if (s_qpos + 1 < s_qlen) return s_qpos + 1;
    if (rep >= 1 || user) return s_qlen ? 0 : LIB_NONE;       /* repeat all; user NEXT wraps */
    return LIB_NONE;
}

/* advance to the following playable track; false at the end of the queue */
static bool advance(bool user)
{
    for (uint32_t tries = 0; tries < s_qlen; tries++) {
        uint32_t p = next_pos(user);
        if (p == LIB_NONE) return false;
        s_qpos = p;
        if (open_track(p, true)) return true;
        user = true;                                          /* skip broken files */
    }
    return false;
}

/* ---- PCM path -------------------------------------------------------------------------- */
static void fifo_push(const int16_t *pcm, size_t frames, uint8_t ch)
{
    if (s_fifo_n + frames > FIFO_FRAMES) frames = FIFO_FRAMES - s_fifo_n;
    int16_t *d = s_fifo + s_fifo_n * s_out_ch;
    for (size_t i = 0; i < frames; i++) {
        if (ch == s_out_ch) {
            d[i * s_out_ch] = pcm[i * ch];
            if (s_out_ch == 2) d[i * 2 + 1] = pcm[i * 2 + 1];
        } else if (ch == 1) {                                 /* mono file, stereo link */
            d[i * 2] = d[i * 2 + 1] = pcm[i];
        } else {                                              /* stereo file, mono link */
            d[i] = (int16_t)(((int32_t)pcm[i * 2] + pcm[i * 2 + 1]) / 2);
        }
    }
    s_fifo_n += frames;
}

/* decoded PCM at the decoder rate → trim → resample → FIFO */
static void pcm_in(int16_t *pcm, size_t frames, uint8_t ch)
{
    if (s_cur.skip) {
        size_t k = s_cur.skip < frames ? (size_t)s_cur.skip : frames;
        s_cur.skip -= k;
        pcm += k * ch;
        frames -= k;
    }
    if (s_cur.end && s_cur.in_samples + frames > s_cur.end)
        frames = s_cur.in_samples < s_cur.end ? (size_t)(s_cur.end - s_cur.in_samples) : 0;
    if (!frames) return;
    s_cur.in_samples += frames;
    uint32_t rate = s_dec_rate;
    s_pos_ms = (uint32_t)(s_cur.in_samples * 1000 / rate);
    if (rate == s_out_rate) { fifo_push(pcm, frames, ch); return; }
    if (!s_rs || s_rs_in != rate || rs_channels(s_rs) != ch) {
        rs_destroy(s_rs);
        s_rs = rs_create_rate(ch, rate, s_out_rate);
        s_rs_in = rate;
        if (!s_rs) { ESP_LOGE(TAG, "no resampler %lu -> %lu", (unsigned long)rate, (unsigned long)s_out_rate); return; }
    }
    size_t need = rs_max_out_of(s_rs, frames);
    if (need > s_rs_out_frames) {
        free(s_rs_out);
        s_rs_out = ps_malloc(need * 2 * sizeof(int16_t));
        s_rs_out_frames = s_rs_out ? need : 0;
        if (!s_rs_out) return;
    }
    size_t n = rs_process(s_rs, pcm, frames, s_rs_out, s_rs_out_frames);
    fifo_push(s_rs_out, n, ch);
}

static int decode_frame(const uint8_t *data, size_t len)
{
    esp_audio_dec_in_raw_t in = { .buffer = (uint8_t *)data, .len = (uint32_t)len };
    for (int guard = 0; in.len && guard < 4; guard++) {
        esp_audio_dec_out_frame_t out = { .buffer = (uint8_t *)s_pcm, .len = (uint32_t)s_pcm_cap };
        esp_audio_dec_info_t info = { 0 };
        esp_audio_err_t rc = s_dec_kind == DEC_AAC ? esp_aac_dec_decode(s_dec, &in, &out, &info)
                           : s_dec_kind == DEC_MP3 ? esp_mp3_dec_decode(s_dec, &in, &out, &info)
                                                   : esp_opus_dec_decode(s_dec, &in, &out, &info);
        if (rc == ESP_AUDIO_ERR_BUFF_NOT_ENOUGH && out.needed_size > s_pcm_cap) {
            int16_t *nb = heap_caps_realloc(s_pcm, out.needed_size, MALLOC_CAP_SPIRAM);
            if (!nb) return -1;
            s_pcm = nb;
            s_pcm_cap = out.needed_size;
            continue;
        }
        if (rc != ESP_AUDIO_ERR_OK) return -1;
        uint8_t ch = info.channel ? info.channel : s_dec_ch;
        if (out.decoded_size) {
            vu_feed(s_pcm, out.decoded_size / (2u * ch), ch, s_dec_rate, heard_in_ms());
            pcm_in(s_pcm, out.decoded_size / (2u * ch), ch);
        }
        if (s_dec_kind != DEC_AAC || !in.consumed) break;      /* Opus, MP3: one packet per call */
        in.buffer += in.consumed;
        in.len -= in.consumed;
    }
    return 0;
}

/* ---- sending ----------------------------------------------------------------------------- */
static bool send_packet(const uint8_t *data, size_t len, uint16_t frames, uint32_t samples)
{
    esp_err_t e = bt_source_send(data, len, frames, s_rtp_ts);
    s_rtp_ts += samples;
    s_sent_us += (uint64_t)samples * 1000000u / s_out_rate;   /* count it as played even if dropped */
    if (e != ESP_OK && e != ESP_ERR_INVALID_SIZE) ESP_LOGW(TAG, "send: %s", esp_err_to_name(e));
    return e != ESP_ERR_INVALID_STATE;
}

static bool flush_pkt(void)
{
    if (!s_pkt_len) return true;
    bool ok = send_packet(s_pkt, s_pkt_len, s_pkt_frames, s_pkt_frames * s_enc_frame_samples);
    s_pkt_len = 0;
    s_pkt_frames = 0;
    return ok;
}

/* encode one encoder frame from the FIFO; packs SBC frames up to the MTU */
static bool encode_one(void)
{
    esp_audio_enc_in_frame_t in = { .buffer = (uint8_t *)s_fifo, .len = (uint32_t)s_enc_in_bytes };
    esp_audio_enc_out_frame_t out = { .buffer = s_enc_out, .len = (uint32_t)s_enc_out_bytes };
    esp_audio_err_t rc = s_enc_codec == TD_CODEC_SBC ? esp_sbc_enc_process(s_enc, &in, &out)
                                                     : esp_aac_enc_process(s_enc, &in, &out);
    size_t used = s_enc_frame_samples;
    memmove(s_fifo, s_fifo + used * s_out_ch, (s_fifo_n - used) * s_out_ch * sizeof(int16_t));
    s_fifo_n -= used;
    if (rc != ESP_AUDIO_ERR_OK || !out.encoded_bytes) return true;
    const bt_src_link_t *l = bt_source_link();
    size_t room = l->mtu - BT_SRC_OVERHEAD;
    if (s_enc_codec == TD_CODEC_AAC) return send_packet(s_enc_out, out.encoded_bytes, 1, s_enc_frame_samples);
    if (s_pkt_len + out.encoded_bytes > room || s_pkt_frames >= 15) {   /* 4-bit frame count */
        if (!flush_pkt()) return false;
    }
    memcpy(s_pkt + s_pkt_len, s_enc_out, out.encoded_bytes);
    s_pkt_len += out.encoded_bytes;
    s_pkt_frames++;
    /* send as soon as another frame would not fit */
    if (s_pkt_len + out.encoded_bytes > room) return flush_pkt();
    return true;
}

/* Produce and send roughly one packet's worth. Returns false at the end of the queue. */
static bool pump(void)
{
    if (!s_cur.r) return false;
    if (s_cur.pass) {
        size_t len;
        uint32_t samples;
        int rc = mr_read(s_cur.r, s_frame, FRAME_MAX, &len, &samples);
        if (rc == 1 && len <= FRAME_MAX) {
            s_pos_ms = mr_pos_ms(s_cur.r);
            vu_feed_aac(s_frame, len, s_cur.mi.sample_rate, s_cur.mi.channels, heard_in_ms());
            if (!send_packet(s_frame, len, 1, samples)) return true;
            return true;
        }
        /* end of track (or an oversized frame, which we treat as the end) */
        return advance(false);
    }

    /* transcode: fill the FIFO to one encoder frame */
    while (s_fifo_n < s_enc_frame_samples) {
        size_t len;
        uint32_t samples;
        int rc = mr_read(s_cur.r, s_frame, FRAME_MAX, &len, &samples);
        if (rc == 1 && len <= FRAME_MAX) {
            if (decode_frame(s_frame, len) < 0) {
                ESP_LOGD(TAG, "bad frame");
                /* right after an MP3 seek the first frames lack their predecessors: they still count */
                s_cur.skip -= s_cur.skip < samples ? s_cur.skip : samples;
            }
            if (s_cur.end && s_cur.in_samples >= s_cur.end) rc = 0;     /* trimmed to the end */
            else continue;
        }
        /* end of this track: on to the next, gapless (the FIFO carries over) */
        track_t prev_mode = s_cur;
        (void)prev_mode;
        if (!advance(false)) {
            if (s_fifo_n) {                                   /* pad the final frame with silence */
                memset(s_fifo + s_fifo_n * s_out_ch, 0, (s_enc_frame_samples - s_fifo_n) * s_out_ch * sizeof(int16_t));
                s_fifo_n = s_enc_frame_samples;
                encode_one();
            }
            flush_pkt();
            return false;
        }
        if (s_cur.pass) {                                     /* next file can pass through */
            s_fifo_n = 0;                                     /* (drops < 1 frame of the previous tail) */
            return true;
        }
    }
    encode_one();
    return true;
}

/* ---- queue ------------------------------------------------------------------------------- */
static bool build_queue(uint32_t first, bool shuffle)
{
    uint32_t n = s_list ? s_nlist : library_count();
    if (!n) return false;
    uint32_t *q = ps_malloc(n * sizeof *q);
    if (!q) return false;
    if (s_list) {
        memcpy(q, s_list, n * sizeof *q);
        s_qlen = library_arrange(q, n, shuffle, esp_random(), first);
    } else {
        s_qlen = library_queue(q, n, shuffle, esp_random(), first);
    }
    free(s_q);
    s_q = q;
    s_qpos = 0;
    s_shuffle = shuffle;
    return s_qlen > 0;
}

static void reset_output(void)
{
    vu_reset();
    s_fifo_n = 0;
    s_pkt_len = 0;
    s_pkt_frames = 0;
    if (s_rs) rs_reset(s_rs);
    s_t0_us = 0;
    s_sent_us = 0;
}

static void stop_all(void)
{
    close_track();
    dec_close();
    reset_output();
    bt_source_stream_stop();
    post_state(TD_PLAY_STOPPED);
    s_pos_ms = 0;
}

static void seek_to(uint32_t ms)
{
    if (!s_cur.r) return;
    if (s_cur.mi.duration_ms && ms >= s_cur.mi.duration_ms) ms = s_cur.mi.duration_ms > 1000 ? s_cur.mi.duration_ms - 1000 : 0;
    if (mr_seek_ms(s_cur.r, ms) != 0) ESP_LOGW(TAG, "seek failed");
    reset_output();
    uint32_t at = mr_pos_ms(s_cur.r);
    if (s_cur.mi.fmt != MF_M4A) {
        /* the reader lands early for decoder pre-roll; drop up to the target */
        uint64_t raw = mr_raw_samples(s_cur.r);
        uint64_t want = (uint64_t)ms * s_cur.mi.sample_rate / 1000;
        s_cur.skip = want + s_cur.mi.pre_skip > raw ? want + s_cur.mi.pre_skip - raw : 0;
        s_cur.in_samples = want;
        /* position only estimated: play to the end of the file rather than trim it */
        s_cur.end = mr_pos_exact(s_cur.r) ? s_cur.mi.total_samples : 0;
        if (s_dec_kind == DEC_OPUS) esp_opus_dec_reset(s_dec);
        if (s_dec_kind == DEC_MP3) esp_mp3_dec_reset(s_dec);
    } else {
        s_cur.skip = 0;
        s_cur.in_samples = (uint64_t)at * s_dec_rate / 1000;
        if (s_dec_kind == DEC_AAC) { dec_close(); dec_open(&s_cur.mi); }
    }
    s_pos_ms = s_cur.mi.fmt == MF_M4A ? at : ms;
    bt_avrc_play_set_status(s_state, s_pos_ms);
    td_post(TD_EVT_PLAYBACK_POS, (const void *)&s_pos_ms, sizeof s_pos_ms);
}

/* the link's codec is known: set up output for it */
static bool link_ready(void)
{
    const bt_src_link_t *l = bt_source_link();
    if (l->codec != TD_CODEC_AAC && l->codec != TD_CODEC_SBC) return false;
    s_out_rate = l->sample_rate;
    s_out_ch = l->channels;
    return enc_open(l);
}

static void handle(const cmd_t *c)
{
    switch (c->kind) {
    case C_PLAY:
        stop_all();
        free(s_list);
        s_list = c->ids;
        s_nlist = c->n;
        if (!build_queue((uint32_t)c->arg, app_settings()->shuffle)) { ESP_LOGW(TAG, "library is empty"); break; }
        if (!open_track(0, true) && !advance(true)) { stop_all(); break; }
        if (s_start_ms && s_qpos == 0 && s_start_ms + 5000 < s_cur.mi.duration_ms) seek_to(s_start_ms);
        s_start_ms = 0;
        post_state(bt_source_streaming() ? TD_PLAY_PLAYING : TD_PLAY_WAITING);
        bt_source_stream_start();
        break;
    case C_PAUSE:
    case C_RESUME:
    case C_TOGGLE: {
        if (!s_cur.r) break;
        bool pause = c->kind == C_PAUSE || (c->kind == C_TOGGLE && s_state != TD_PLAY_PAUSED);
        if (pause) {
            flush_pkt();
            bt_source_stream_stop();
            post_state(TD_PLAY_PAUSED);
        } else {
            reset_output();
            post_state(bt_source_streaming() ? TD_PLAY_PLAYING : TD_PLAY_WAITING);
            bt_source_stream_start();
        }
        break;
    }
    case C_STOP:
        stop_all();
        break;
    case C_NEXT:
        if (!s_cur.r) break;
        reset_output();
        if (!advance(true)) stop_all();
        break;
    case C_PREV:
        if (!s_cur.r) break;
        if (s_pos_ms > 3000 || s_qpos == 0) { seek_to(0); break; }
        reset_output();
        if (!open_track(s_qpos - 1, true)) stop_all();
        break;
    case C_SEEK: {
        if (!s_cur.r) break;
        int64_t t = (int64_t)s_pos_ms + c->arg;
        seek_to(t < 0 ? 0 : (uint32_t)t);
        break;
    }
    case C_SHUFFLE:
        if (s_cur.r && (bool)c->arg != s_shuffle) {
            uint32_t cur = s_cur.t.id;
            if (build_queue(cur, c->arg)) s_qpos = 0;        /* current track stays put, rest re-ordered */
        }
        s_shuffle = c->arg;
        break;
    }
}

static void player_task(void *arg)
{
    (void)arg;
    s_fifo = ps_malloc((FIFO_FRAMES + 4096) * 2 * sizeof(int16_t));
    s_frame = ps_malloc(FRAME_MAX);
    s_pkt = malloc(1024 * 3);
    s_pcm_cap = 6 * 1024 * 4;
    s_pcm = ps_malloc(s_pcm_cap);
    configASSERT(s_fifo && s_frame && s_pkt && s_pcm);
    bool have_enc = false;

    for (;;) {
        bool playing = s_cur.r && s_state != TD_PLAY_PAUSED && s_state != TD_PLAY_STOPPED;
        bool streaming = bt_source_streaming();
        TickType_t wait = portMAX_DELAY;
        if (playing && streaming) {
            if (!s_t0_us) s_t0_us = esp_timer_get_time();
            int64_t ahead = (int64_t)s_sent_us - (esp_timer_get_time() - s_t0_us);
            wait = ahead > LEAD_US ? pdMS_TO_TICKS((ahead - LEAD_US) / 1000 + 1) : 0;
        } else if (playing) {
            wait = pdMS_TO_TICKS(50);                         /* waiting for the speaker */
        }

        cmd_t c;
        if (xQueueReceive(s_cmds, &c, wait) == pdTRUE) { handle(&c); continue; }
        if (!playing) continue;

        if (!streaming) {
            if (s_state == TD_PLAY_PLAYING) post_state(TD_PLAY_WAITING);
            have_enc = false;
            s_t0_us = 0;
            s_sent_us = 0;
            if (bt_source_connected()) bt_source_stream_start();
            continue;
        }
        if (!have_enc) {
            if (!link_ready()) { vTaskDelay(pdMS_TO_TICKS(100)); continue; }
            have_enc = true;
            /* the speaker's codec decides passthrough: re-evaluate for the open track */
            bool pass = can_pass(&s_cur.mi, bt_source_link());
            if (pass != s_cur.pass) {
                uint32_t at = s_pos_ms;
                open_track(s_qpos, true);
                if (at) seek_to(at);
            }
            post_state(TD_PLAY_PLAYING);
        }
        if (s_state == TD_PLAY_WAITING) post_state(TD_PLAY_PLAYING);

        if (!pump()) {
            ESP_LOGI(TAG, "end of queue");
            stop_all();
            td_post(TD_EVT_PLAYBACK_ENDED, NULL, 0);
            continue;
        }
        if (s_pos_ms / POS_EVERY_MS != s_last_pos_post / POS_EVERY_MS) {
            s_last_pos_post = s_pos_ms;
            uint32_t p = s_pos_ms;
            td_post(TD_EVT_PLAYBACK_POS, &p, sizeof p);
            bt_avrc_play_set_status(s_state, p);
        }
    }
}

/* ---- public ---------------------------------------------------------------------------- */
esp_err_t player_init(void)
{
    if (s_task) return ESP_OK;
    s_cmds = xQueueCreate(8, sizeof(cmd_t));
    if (!s_cmds) return ESP_ERR_NO_MEM;
    if (xTaskCreatePinnedToCore(player_task, "play", 16 * 1024, NULL, 9, &s_task, 1) != pdPASS) return ESP_ERR_NO_MEM;
    return ESP_OK;
}

static bool send(cmd_t c) { return s_cmds && xQueueSend(s_cmds, &c, pdMS_TO_TICKS(50)) == pdTRUE; }
static void send_cmd(cmd_kind_t k, int32_t arg) { send((cmd_t){ .kind = k, .arg = arg }); }

esp_err_t player_play_list(uint32_t *ids, uint32_t n, uint32_t first_id, bool shuffle)
{
    s_start_ms = 0;
    app_settings()->shuffle = shuffle;
    if (send((cmd_t){ .kind = C_PLAY, .arg = (int32_t)first_id, .ids = ids, .n = n })) return ESP_OK;
    free(ids);
    return ESP_FAIL;
}

esp_err_t player_play_at(uint32_t first_id, bool shuffle, uint32_t start_ms)
{
    app_settings()->shuffle = shuffle;
    s_start_ms = start_ms;
    send_cmd(C_PLAY, (int32_t)first_id);
    return ESP_OK;
}
esp_err_t player_play(uint32_t first_id, bool shuffle) { return player_play_at(first_id, shuffle, 0); }
uint32_t player_current_id(void) { return s_cur_id; }
void     player_pause(bool p)        { send_cmd(p ? C_PAUSE : C_RESUME, 0); }
void     player_toggle(void)         { send_cmd(C_TOGGLE, 0); }
void     player_stop(void)           { send_cmd(C_STOP, 0); }
void     player_next(void)           { send_cmd(C_NEXT, 0); }
void     player_prev(void)           { send_cmd(C_PREV, 0); }
void     player_seek_ms(int32_t d)   { send_cmd(C_SEEK, d); }
void     player_set_shuffle(bool on) { send_cmd(C_SHUFFLE, on); }
uint32_t player_position_ms(void)    { return s_pos_ms; }
bool     player_active(void)         { return s_state != TD_PLAY_STOPPED; }
