/*
 * The recorder: one task that turns the A2DP stream into tagged files.
 *
 *   BT task ──push──▶ ring buffer (PSRAM, audio + control items) ──▶ rec task
 *
 * Two kinds of track:
 *   .m4a   TYPE I · DIRECT with an AAC source: AAC access units remuxed, bit-exact
 *   .opus  TYPE II · OPUS, or any SBC source: decode → (44.1→48 kHz) → Opus → Ogg
 *
 * The decoder and resampler run continuously across track splits, so cuts are
 * sample-accurate and gapless; every .opus file gets a fresh encoder.
 */
#include "rec/recorder.h"
#include "bt/bip_xml.h"
#include "rec/m4a_writer.h"
#include "rec/ogg_opus_writer.h"
#include "rec/rec_files.h"
#include "rec/resample.h"
#include "decoder/impl/esp_aac_dec.h"
#include "audio/vu.h"
#include "decoder/impl/esp_sbc_dec.h"
#include "encoder/impl/esp_opus_enc.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include "freertos/ringbuf.h"
#include "esp_heap_caps.h"
#include "esp_random.h"
#include "esp_log.h"
#include "nvs.h"
#include <dirent.h>
#include <inttypes.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>

static const char *TAG = "rec";

#define RB_BYTES         (1024 * 1024) /* in PSRAM: 5 s of microphone PCM, far more of Bluetooth audio */
#define SYNC_EVERY_MS    5000          /* worst-case loss on power cut */
#define MIC_MIN_MS       1000          /* a clip you made yourself is only dropped if it is a slip */
#define PARTIAL_AFTER_MS 5000          /* joined later than this = partial song */
#define HOLD_MS          8000          /* .opus: keep packets in RAM this long so tags/art are known */
#define HOLD_MAX_BYTES   (256 * 1024)
#define OPUS_FRAME       960           /* 20 ms at 48 kHz */
#define TAG_MAGIC        0x47415454u   /* "TTAG" */
#define FW_NAME          "Tape Deck 0.2"
#define REC_STACK        (32 * 1024)   /* libopus wants a deep stack */

typedef enum { IT_AUDIO = 1, IT_META, IT_ART, IT_BOUNDARY, IT_SPLIT_NOW, IT_CODEC, IT_PCM } item_type_t;
typedef struct { uint8_t type; uint8_t rsv; uint16_t len; } item_hdr_t;
typedef struct { uint8_t *jpeg; size_t len; } art_ref_t;

/* Sidecar written next to an in-progress file so a crash keeps its tags. */
typedef struct { uint32_t magic; td_track_meta_t meta; uint8_t partial; uint16_t tape_no; } tag_rec_t;

typedef enum { TK_NONE, TK_M4A, TK_OPUS } track_kind_t;

typedef struct {
    track_kind_t    kind;
    char            tmp[96];
    td_track_meta_t meta;
    uint8_t        *art;
    size_t          art_len;
    bool            partial;
    uint64_t        hash;
    /* .m4a */
    m4a_writer_t   *mw;
    uint32_t        last_sync_au;
    /* .opus */
    oo_writer_t    *ow;
    void           *enc;
    uint16_t        pre_skip;
    uint8_t         ch;
    int16_t        *frame;          /* OPUS_FRAME * ch samples being filled */
    uint32_t        frame_fill;
    uint8_t        *pkt;            /* encoder output */
    int             pkt_cap;
    uint8_t        *hold;           /* packets before the file exists: <u16 len><bytes>... */
    size_t          hold_len, hold_cap;
    uint64_t        real_samples;   /* 48 kHz samples fed (excl. padding) */
    uint64_t        last_sync_samples;
} track_t;

/* ---- shared state ---------------------------------------------------------- */
static RingbufHandle_t   s_rb;
static TaskHandle_t      s_task;
static SemaphoreHandle_t s_done, s_cache_lock;
static volatile bool     s_running, s_paused;
static rec_mode_t        s_mode;
static td_codec_info_t   s_codec_latest;           /* last negotiated (BT task) */
static td_track_meta_t   s_last_meta;              /* latest metadata, even when idle */
static uint8_t          *s_last_art;
static size_t            s_last_art_len;
static volatile uint32_t s_last_pos_ms;
static volatile uint32_t s_session_ms, s_track_ms, s_dropped;
static volatile uint16_t s_tape_no, s_saved;

/* ---- task-owned state ------------------------------------------------------ */
static td_codec_info_t   s_codec;
static track_t           s_cur;
static td_track_meta_t   s_next_meta;
static bool              s_next_meta_set;
static uint8_t          *s_next_art;
static size_t            s_next_art_len;
static int32_t           s_split_countdown = -1;   /* samples (of the track's stream) until a pending split */
static bool              s_note_sent, s_sd_failed;
static int               s_complexity = 8;

/* decode chain (continuous across tracks) */
typedef esp_audio_err_t (*dec_fn_t)(void *, esp_audio_dec_in_raw_t *, esp_audio_dec_out_frame_t *, esp_audio_dec_info_t *);
static void     *s_dec;
static dec_fn_t  s_dec_decode;
static esp_audio_err_t (*s_dec_close)(void *);
static uint8_t  *s_pcm;  static uint32_t s_pcm_cap;      /* decoder output */
static int16_t  *s_pcm48; static size_t s_pcm48_bytes;   /* resampler output */
static rs_t     *s_rs;   static uint8_t s_rs_ch;
static uint64_t  s_session_samples48;                    /* .opus session counter */
static uint32_t  s_m4a_session_aus;

static uint8_t *dup_art(const uint8_t *src, size_t len)
{
    if (!src || !len) return NULL;
    uint8_t *p = heap_caps_malloc(len, MALLOC_CAP_SPIRAM);
    if (p) memcpy(p, src, len);
    return p;
}

static void *ps_realloc(void *p, size_t n) { return heap_caps_realloc(p, n, MALLOC_CAP_SPIRAM); }

static void post_error(td_rec_error_t e) { td_post(TD_EVT_REC_ERROR, &e, sizeof e); }

/* ---- ring buffer ------------------------------------------------------------ */
static bool rb_push(uint8_t type, const void *data, size_t len, TickType_t wait)
{
    if (!s_rb || len > UINT16_MAX) return false;
    void *slot;
    if (xRingbufferSendAcquire(s_rb, &slot, sizeof(item_hdr_t) + len, wait) != pdTRUE) return false;
    item_hdr_t h = { .type = type, .len = (uint16_t)len };
    memcpy(slot, &h, sizeof h);
    if (len) memcpy((uint8_t *)slot + sizeof h, data, len);
    xRingbufferSendComplete(s_rb, slot);
    return true;
}

/* ---- producers ---------------------------------------------------------------- */
/* Producers run even without an SD card (no recorder_init): then they no-op. */
void recorder_set_input_codec(const td_codec_info_t *c)
{
    if (!s_cache_lock) return;
    xSemaphoreTake(s_cache_lock, portMAX_DELAY);
    s_codec_latest = *c;
    xSemaphoreGive(s_cache_lock);
    if (s_running) rb_push(IT_CODEC, c, sizeof *c, pdMS_TO_TICKS(10));
}

esp_err_t recorder_push_encoded(const uint8_t *data, size_t len, uint16_t frames, uint32_t ts)
{
    (void)frames; (void)ts;
    if (!s_running || s_paused) return ESP_ERR_INVALID_STATE;
    if (!rb_push(IT_AUDIO, data, len, 0)) { s_dropped++; return ESP_ERR_NO_MEM; }
    return ESP_OK;
}

esp_err_t recorder_push_pcm(const int16_t *pcm, size_t frames)
{
    if (!s_running || s_paused) return ESP_ERR_INVALID_STATE;
    if (!rb_push(IT_PCM, pcm, frames * 2 * sizeof(int16_t), 0)) { s_dropped++; return ESP_ERR_NO_MEM; }
    return ESP_OK;
}

void recorder_push_meta(const td_track_meta_t *m)
{
    if (!s_cache_lock) return;
    xSemaphoreTake(s_cache_lock, portMAX_DELAY);
    s_last_meta = *m;
    xSemaphoreGive(s_cache_lock);
    if (s_running) rb_push(IT_META, m, sizeof *m, pdMS_TO_TICKS(10));
}

void recorder_push_art(uint8_t *jpeg, size_t len)
{
    if (!s_cache_lock) { heap_caps_free(jpeg); return; }
    uint8_t *copy = s_running ? dup_art(jpeg, len) : NULL;
    xSemaphoreTake(s_cache_lock, portMAX_DELAY);
    uint8_t *old = s_last_art;
    s_last_art = jpeg; s_last_art_len = len;
    xSemaphoreGive(s_cache_lock);
    heap_caps_free(old);
    if (copy) {
        art_ref_t ref = { .jpeg = copy, .len = len };
        if (!rb_push(IT_ART, &ref, sizeof ref, pdMS_TO_TICKS(10))) heap_caps_free(copy);
    }
}

void recorder_mark_track_boundary(void) { if (s_running) rb_push(IT_BOUNDARY, NULL, 0, pdMS_TO_TICKS(10)); }
void recorder_split_now(void)          { if (s_running) rb_push(IT_SPLIT_NOW, NULL, 0, pdMS_TO_TICKS(10)); }
void recorder_note_position(uint32_t ms) { s_last_pos_ms = ms; }

/* ---- naming ------------------------------------------------------------------ */
typedef struct { char title[TD_META_STR + 16], artist[TD_META_STR], album[TD_META_STR]; } names_t;

static void make_names(const td_track_meta_t *m, names_t *n)
{
    if (m->title[0]) snprintf(n->title, sizeof n->title, "%s", m->title);
    else snprintf(n->title, sizeof n->title, "Track %02u", (unsigned)(s_saved + 1));
    snprintf(n->artist, sizeof n->artist, "%s", m->artist[0] ? m->artist : "Unknown Artist");
    if (m->album[0]) snprintf(n->album, sizeof n->album, "%s", m->album);
    else snprintf(n->album, sizeof n->album, "Tape %02u", (unsigned)s_tape_no);
}

static void now_iso(char *out, size_t cap)
{
    out[0] = 0;
    time_t now = time(NULL);
    struct tm tm;
    if (localtime_r(&now, &tm) && tm.tm_year + 1900 >= 2025) strftime(out, cap, "%Y-%m-%dT%H:%M:%S", &tm);
}

static bool is_mic(void) { return s_codec.codec == TD_CODEC_MIC; }

/* A clip is named after the moment it starts; without a clock it becomes "Track NN". */
static void mic_meta(td_track_meta_t *m)
{
    memset(m, 0, sizeof *m);
    now_iso(m->title, sizeof m->title);
    for (char *c = m->title; *c; c++) *c = *c == 'T' ? ' ' : *c == ':' ? '.' : *c;
    snprintf(m->artist, sizeof m->artist, "Microphones");
    snprintf(m->genre, sizeof m->genre, "Field Recording");
}

static void write_tag_sidecar(const track_t *t)
{
    char p[104];
    snprintf(p, sizeof p, "%s.tag", t->tmp);
    tag_rec_t r = { .magic = TAG_MAGIC, .meta = t->meta, .partial = t->partial, .tape_no = s_tape_no };
    rf_write_file(p, &r, sizeof r);
}

static void remove_tag_sidecar(const char *tmp)
{
    char p[104];
    snprintf(p, sizeof p, "%s.tag", tmp);
    remove(p);
}

/* Moves a finished file into Library/<Artist>/<Album>/, keeps the biggest cover
 * seen as cover.jpg, appends it to the current tape's playlist and announces it. */
static void file_into_library(const char *tmp, const char *ext, const names_t *n, uint16_t track_no,
                              const uint8_t *art, size_t art_len, uint32_t dur_ms, bool partial)
{
    char artist[RF_NAME_MAX + 1], album[RF_NAME_MAX + 1], title[RF_NAME_MAX + 1];
    rf_sanitize(artist, sizeof artist, n->artist, "Unknown Artist");
    rf_sanitize(album, sizeof album, n->album, "Unknown Album");
    rf_sanitize(title, sizeof title, n->title, "Untitled");

    static char dir[384], dest[384], extra[384];   /* only the rec task / init get here */
    snprintf(dir, sizeof dir, "%s/%s/%s", TD_LIB_DIR, artist, album);
    char stem[RF_NAME_MAX + 8];
    if (track_no) snprintf(stem, sizeof stem, "%02u %s", (unsigned)track_no, title);
    else snprintf(stem, sizeof stem, "%s", title);

    if (rf_mkdirs(dir) != 0 || rf_unique_path(dest, sizeof dest, dir, stem, ext) != 0 || rename(tmp, dest) != 0) {
        ESP_LOGE(TAG, "could not move %s into the library", tmp);
        post_error(TD_REC_ERR_SD_WRITE);
        return;
    }

    if (art && art_len) {
        struct stat st;
        snprintf(extra, sizeof extra, "%s/cover.jpg", dir);
        if (stat(extra, &st) != 0 || (size_t)st.st_size < art_len) rf_write_file(extra, art, art_len);
        /* A phone's BIP thumbnail (200x200) is what speakers ask for first when we play: keep it. */
        uint16_t w, h;
        if (jpeg_size(art, art_len, &w, &h) && w <= 300 && h <= 300) {
            snprintf(extra, sizeof extra, "%s/thumb.jpg", dir);
            if (stat(extra, &st) != 0) rf_write_file(extra, art, art_len);
        }
    }

    char pl[96];
    snprintf(pl, sizeof pl, "%s/Tape %02u.m3u8", TD_TAPE_DIR, (unsigned)s_tape_no);
    snprintf(extra, sizeof extra, "..%s", dest + strlen(TD_ROOT));   /* "../Library/…" */
    rf_m3u_append(pl, extra, dur_ms / 1000, n->artist, n->title);

    td_saved_track_t ev = { .duration_ms = dur_ms, .partial = partial };
    snprintf(ev.path, sizeof ev.path, "%s", dest);
    snprintf(ev.title, sizeof ev.title, "%s", n->title);
    snprintf(ev.artist, sizeof ev.artist, "%s", n->artist);
    s_saved++;
    ESP_LOGI(TAG, "saved %s (%" PRIu32 " s%s)", dest, dur_ms / 1000, partial ? ", partial" : "");
    td_post(TD_EVT_REC_TRACK_SAVED, &ev, sizeof ev);
}

static void announce_discard(const track_t *t, const names_t *n, uint32_t dur)
{
    td_saved_track_t ev = { .duration_ms = dur, .partial = t->partial };
    snprintf(ev.title, sizeof ev.title, "%s", n->title);
    snprintf(ev.artist, sizeof ev.artist, "%s", n->artist);
    ESP_LOGI(TAG, "discarded \"%s\" (%" PRIu32 " ms%s)", n->title, dur, t->partial ? ", partial" : "");
    td_post(TD_EVT_REC_DISCARDED, &ev, sizeof ev);
}

static bool keep_track(const track_t *t, uint32_t dur)
{
    if (is_mic()) return dur >= MIC_MIN_MS;
    const deck_settings_t *cfg = app_settings();
    return dur >= cfg->min_track_seconds * 1000u && !(t->partial && !cfg->keep_partial_tracks);
}

static const char *codec_name(td_codec_t c) { return c == TD_CODEC_AAC ? "AAC" : c == TD_CODEC_SBC ? "SBC" : c == TD_CODEC_MIC ? "Microphones" : "?"; }

/* Which kind of file the current source and mode produce. */
static track_kind_t kind_for_source(void)
{
    if (s_codec.codec == TD_CODEC_AAC) return s_mode == REC_MODE_LOSSLESS ? TK_M4A : TK_OPUS;
    if (s_codec.codec == TD_CODEC_SBC) return TK_OPUS;
    return TK_NONE;
}

static void new_tmp_path(track_t *t, const char *ext)
{
    snprintf(t->tmp, sizeof t->tmp, "%s/rec-%08" PRIx32 ".%s", TD_REC_DIR, esp_random(), ext);
}

/* ======================= .m4a tracks ====================================== */
static bool m4a_begin(track_t *t)
{
    uint8_t asc[2];
    uint8_t ch = s_codec.channels ? s_codec.channels : 2;
    if (!m4a_aac_lc_asc(s_codec.sample_rate, ch, asc)) {
        if (!s_note_sent) { s_note_sent = true; post_error(TD_REC_ERR_RATE); }
        return false;
    }
    new_tmp_path(t, "m4a");
    t->mw = m4a_open(t->tmp, s_codec.sample_rate, ch, asc, sizeof asc);
    if (!t->mw) {
        ESP_LOGE(TAG, "cannot create %s", t->tmp);
        s_sd_failed = true;
        post_error(TD_REC_ERR_SD_WRITE);
        return false;
    }
    t->kind = TK_M4A;
    t->hash = RF_FNV64_INIT;
    write_tag_sidecar(t);
    ESP_LOGI(TAG, "recording %s (AAC %" PRIu32 " Hz, remux)", t->tmp, s_codec.sample_rate);
    return true;
}

static void close_track(track_t *t);
static void rotate(bool carry);

static void m4a_audio(const uint8_t *au, uint16_t len)
{
    track_t *t = &s_cur;
    if (!t->mw && !m4a_begin(t)) return;
    if (m4a_write_au(t->mw, au, len) != 0) {
        ESP_LOGE(TAG, "write failed (card full or removed?)");
        s_sd_failed = true;
        post_error(TD_REC_ERR_SD_WRITE);
        close_track(t);
        return;
    }
    t->hash = rf_fnv1a64(t->hash, au, len);
    uint32_t aus = m4a_au_count(t->mw);
    s_m4a_session_aus++;
    s_track_ms = m4a_duration_ms(t->mw);
    s_session_ms = (uint32_t)((uint64_t)s_m4a_session_aus * M4A_SAMPLES_PER_AU * 1000 / s_codec.sample_rate)
                 + (uint32_t)(s_session_samples48 / 48);

    uint32_t sync_aus = s_codec.sample_rate * (SYNC_EVERY_MS / 1000) / M4A_SAMPLES_PER_AU;
    if (aus - t->last_sync_au >= sync_aus) {
        m4a_sync(t->mw);
        t->last_sync_au = aus;
    }
    if (s_split_countdown >= 0) {
        s_split_countdown -= M4A_SAMPLES_PER_AU;
        if (s_split_countdown <= 0) rotate(false);
    }
}

static void m4a_finish(track_t *t, const names_t *n)
{
    uint32_t dur = m4a_duration_ms(t->mw);
    if (!keep_track(t, dur)) {
        m4a_abort(t->mw);
        announce_discard(t, n, dur);
        return;
    }
    char comment[64], id[20], when[24];
    snprintf(comment, sizeof comment, "Recorded by Tape Deck · AAC %" PRIu32 " kbps",
             (uint32_t)(m4a_bytes(t->mw) * 8 / (dur ? dur : 1)));
    snprintf(id, sizeof id, "%016" PRIx64, t->hash);
    now_iso(when, sizeof when);
    rec_tags_t tags = {
        .title = n->title, .artist = n->artist, .album = n->album, .genre = t->meta.genre,
        .comment = comment, .encoder = FW_NAME, .track_id = id, .recorded = when,
        .track_no = t->meta.track_no, .track_total = t->meta.track_total,
        .partial = t->partial, .cover_jpeg = t->art, .cover_len = t->art_len,
    };
    if (m4a_close(t->mw, &tags) == 0) {
        file_into_library(t->tmp, "m4a", n, t->meta.track_no, t->art, t->art_len, dur, t->partial);
    } else {
        ESP_LOGE(TAG, "finishing %s failed; journal kept for recovery", t->tmp);
        s_sd_failed = true;
        post_error(TD_REC_ERR_SD_WRITE);
    }
}

/* ======================= .opus tracks ===================================== */
static void opus_tags(const track_t *t, const names_t *n, rec_tags_t *g, char *comment, size_t clen,
                      char *id, char *when, bool with_art)
{
    snprintf(comment, clen, "Recorded by Tape Deck · %s → Opus %u kbps", codec_name(s_codec.codec),
             (unsigned)app_settings()->opus_bitrate_kbps);
    snprintf(id, 20, "%016" PRIx64, t->hash);
    now_iso(when, 24);
    *g = (rec_tags_t){
        .title = n->title, .artist = n->artist, .album = n->album, .genre = t->meta.genre,
        .comment = comment, .encoder = FW_NAME, .track_id = id, .recorded = when,
        .track_no = t->meta.track_no, .track_total = t->meta.track_total, .partial = t->partial,
        .cover_jpeg = with_art ? t->art : NULL, .cover_len = with_art ? t->art_len : 0,
    };
}

static bool opus_encoder_open(track_t *t, uint8_t ch)
{
    const deck_settings_t *cfg = app_settings();
    /* Lower complexity when the ring buffer shows we are falling behind real time. */
    size_t free_b = xRingbufferGetCurFreeSize(s_rb);
    if (free_b < RB_BYTES / 2 && s_complexity > 2) s_complexity -= 2;
    else if (free_b > RB_BYTES * 9 / 10 && s_complexity < 8) s_complexity++;

    esp_opus_enc_config_t ec = ESP_OPUS_ENC_CONFIG_DEFAULT();
    ec.sample_rate = OO_RATE;
    ec.channel = ch;
    ec.bits_per_sample = 16;
    ec.bitrate = cfg->opus_bitrate_kbps * 1000;
    ec.frame_duration = ESP_OPUS_ENC_FRAME_DURATION_20_MS;
    ec.application_mode = ESP_OPUS_ENC_APPLICATION_AUDIO;
    ec.complexity = s_complexity;
    ec.enable_vbr = true;
    if (esp_opus_enc_open(&ec, sizeof ec, &t->enc) != ESP_AUDIO_ERR_OK) {
        t->enc = NULL;
        return false;
    }
    int in_sz = 0, out_sz = 0;
    esp_opus_enc_get_frame_size(t->enc, &in_sz, &out_sz);
    t->ch = ch;
    t->pkt_cap = out_sz > 0 ? out_sz : 1500;
    t->frame = heap_caps_calloc(OPUS_FRAME * ch, sizeof(int16_t), MALLOC_CAP_SPIRAM);
    t->pkt = heap_caps_malloc(t->pkt_cap, MALLOC_CAP_SPIRAM);
    if (!t->frame || !t->pkt) return false;

    /* pre-skip = encoder lookahead; the wrapper exposes it through its OpusHead */
    t->pre_skip = 312;
    esp_audio_enc_info_t info = { 0 };
    if (esp_opus_enc_get_info(t->enc, &info) == ESP_AUDIO_ERR_OK && info.codec_spec_info &&
        info.spec_info_len >= 12 && !memcmp(info.codec_spec_info, "OpusHead", 8))
        t->pre_skip = info.codec_spec_info[10] | info.codec_spec_info[11] << 8;

    t->kind = TK_OPUS;
    t->hash = RF_FNV64_INIT;
    new_tmp_path(t, "opus");
    ESP_LOGI(TAG, "encoding %s → Opus %u kbps, complexity %d, pre-skip %u", codec_name(s_codec.codec),
             (unsigned)cfg->opus_bitrate_kbps, s_complexity, t->pre_skip);
    return true;
}

/* Creates the .opus file and writes everything held so far. */
static bool opus_file_open(track_t *t)
{
    names_t n;
    make_names(&t->meta, &n);
    rec_tags_t g;
    char comment[80], id[20], when[24];
    opus_tags(t, &n, &g, comment, sizeof comment, id, when, true);
    size_t need = oo_tags_size(&g);
    /* room for tags that are still to come: a little if we already have art, more if not */
    size_t reserve = need + (t->art || is_mic() ? 4096 : 48 * 1024);
    t->ow = oo_open(t->tmp, t->ch, s_codec.sample_rate, t->pre_skip, &g, reserve);
    if (!t->ow) {
        ESP_LOGE(TAG, "cannot create %s", t->tmp);
        s_sd_failed = true;
        post_error(TD_REC_ERR_SD_WRITE);
        return false;
    }
    write_tag_sidecar(t);
    for (size_t o = 0; o + 2 <= t->hold_len;) {
        uint16_t len = t->hold[o] | t->hold[o + 1] << 8;
        if (oo_write_packet(t->ow, t->hold + o + 2, len, OPUS_FRAME) != 0) {
            s_sd_failed = true;
            post_error(TD_REC_ERR_SD_WRITE);
            return false;
        }
        o += 2u + len;
    }
    heap_caps_free(t->hold);
    t->hold = NULL;
    t->hold_len = t->hold_cap = 0;
    oo_sync(t->ow);
    t->last_sync_samples = t->real_samples;
    return true;
}

static void opus_emit(track_t *t, const uint8_t *pkt, size_t len)
{
    if (t->ow) {
        if (oo_write_packet(t->ow, pkt, len, OPUS_FRAME) != 0) {
            ESP_LOGE(TAG, "write failed (card full or removed?)");
            s_sd_failed = true;
            post_error(TD_REC_ERR_SD_WRITE);
            return;
        }
        if (t->real_samples - t->last_sync_samples >= (uint64_t)OO_RATE * SYNC_EVERY_MS / 1000) {
            oo_sync(t->ow);
            t->last_sync_samples = t->real_samples;
        }
        return;
    }
    if (t->hold_len + 2 + len > t->hold_cap) {
        size_t cap = t->hold_cap ? t->hold_cap * 2 : 32 * 1024;
        uint8_t *nb = ps_realloc(t->hold, cap);
        if (!nb) return;
        t->hold = nb;
        t->hold_cap = cap;
    }
    t->hold[t->hold_len] = len & 0xFF;
    t->hold[t->hold_len + 1] = len >> 8;
    memcpy(t->hold + t->hold_len + 2, pkt, len);
    t->hold_len += 2 + len;
    /* Tags and cover art have usually arrived by now; start writing to the card. */
    uint32_t hold_ms = is_mic() ? MIC_MIN_MS : HOLD_MS;      /* nothing more to learn about a clip */
    if (!s_sd_failed && (t->real_samples >= (uint64_t)OO_RATE * hold_ms / 1000 || t->hold_len >= HOLD_MAX_BYTES))
        opus_file_open(t);
}

static void opus_encode_frame(track_t *t)
{
    esp_audio_enc_in_frame_t in = { .buffer = (uint8_t *)t->frame, .len = OPUS_FRAME * t->ch * sizeof(int16_t) };
    esp_audio_enc_out_frame_t out = { .buffer = t->pkt, .len = (uint32_t)t->pkt_cap };
    if (esp_opus_enc_process(t->enc, &in, &out) == ESP_AUDIO_ERR_OK && out.encoded_bytes)
        opus_emit(t, t->pkt, out.encoded_bytes);
    t->frame_fill = 0;
}

/* Feeds n frames of 48 kHz PCM to the current .opus track. */
static void opus_feed(const int16_t *pcm, size_t n, uint8_t ch)
{
    track_t *t = &s_cur;
    if (!t->enc) {
        if (s_sd_failed) return;
        if (!opus_encoder_open(t, ch)) {
            ESP_LOGE(TAG, "Opus encoder failed to start");
            post_error(TD_REC_ERR_CODEC);
            close_track(t);
            s_sd_failed = true;            /* stop retrying every packet */
            return;
        }
    }
    t->hash = rf_fnv1a64(t->hash, pcm, n * ch * sizeof(int16_t));
    while (n) {
        size_t take = OPUS_FRAME - t->frame_fill;
        if (take > n) take = n;
        memcpy(t->frame + t->frame_fill * ch, pcm, take * ch * sizeof(int16_t));
        t->frame_fill += take;
        pcm += take * ch;
        n -= take;
        t->real_samples += take;
        s_session_samples48 += take;
        if (t->frame_fill == OPUS_FRAME) opus_encode_frame(t);
    }
    s_track_ms = (uint32_t)(t->real_samples / 48);
    s_session_ms = (uint32_t)(s_session_samples48 / 48)
                 + (s_codec.sample_rate ? (uint32_t)((uint64_t)s_m4a_session_aus * M4A_SAMPLES_PER_AU * 1000 / s_codec.sample_rate) : 0);
}

static void opus_release(track_t *t)
{
    if (t->enc) esp_opus_enc_close(t->enc);
    heap_caps_free(t->frame);
    heap_caps_free(t->pkt);
    heap_caps_free(t->hold);
}

static void opus_finish(track_t *t, const names_t *n)
{
    uint32_t dur = (uint32_t)(t->real_samples * 1000 / OO_RATE);
    if (!keep_track(t, dur)) {
        if (t->ow) oo_abort(t->ow);
        announce_discard(t, n, dur);
        return;
    }
    /* flush: finish the partial frame, then one silent frame to push out the lookahead */
    if (t->frame_fill) {
        memset(t->frame + t->frame_fill * t->ch, 0, (OPUS_FRAME - t->frame_fill) * t->ch * sizeof(int16_t));
        opus_encode_frame(t);
    }
    memset(t->frame, 0, OPUS_FRAME * t->ch * sizeof(int16_t));
    opus_encode_frame(t);
    if (!t->ow && (s_sd_failed || !opus_file_open(t))) return;

    rec_tags_t g;
    char comment[80], id[20], when[24];
    opus_tags(t, n, &g, comment, sizeof comment, id, when, true);
    if (oo_tags_size(&g) > oo_tags_capacity(t->ow)) {
        /* Art too big for the space reserved at the start: keep it in cover.jpg only. */
        opus_tags(t, n, &g, comment, sizeof comment, id, when, false);
        if (oo_tags_size(&g) > oo_tags_capacity(t->ow)) ESP_LOGW(TAG, "tags grew too much; keeping the early ones");
    }
    bool fit = false;
    if (oo_close(t->ow, &g, t->real_samples, &fit) == 0) {
        file_into_library(t->tmp, "opus", n, t->meta.track_no, t->art, t->art_len, dur, t->partial);
    } else {
        ESP_LOGE(TAG, "finishing %s failed; will be repaired on next boot", t->tmp);
        s_sd_failed = true;
        post_error(TD_REC_ERR_SD_WRITE);
    }
}

/* ======================= decode chain ===================================== */
static void dec_close(void)
{
    if (s_dec) s_dec_close(s_dec);
    s_dec = NULL;
    rs_destroy(s_rs);
    s_rs = NULL;
}

static bool dec_open(void)
{
    esp_audio_err_t rc;
    if (s_codec.codec == TD_CODEC_AAC) {
        esp_aac_dec_cfg_t c = ESP_AAC_DEC_CONFIG_DEFAULT();
        c.sample_rate = s_codec.sample_rate;
        c.channel = s_codec.channels ? s_codec.channels : 2;
        c.bits_per_sample = 16;
        c.no_adts_header = true;          /* the stack hands us raw access units */
        rc = esp_aac_dec_open(&c, sizeof c, &s_dec);
        s_dec_decode = esp_aac_dec_decode;
        s_dec_close = esp_aac_dec_close;
    } else if (s_codec.codec == TD_CODEC_SBC) {
        esp_sbc_dec_cfg_t c = ESP_SBC_DEC_CONFIG_DEFAULT();
        c.sbc_mode = ESP_SBC_MODE_STD;
        c.ch_num = 2;                     /* mono sources come out duplicated */
        rc = esp_sbc_dec_open(&c, sizeof c, &s_dec);
        s_dec_decode = esp_sbc_dec_decode;
        s_dec_close = esp_sbc_dec_close;
    } else {
        return false;
    }
    if (rc != ESP_AUDIO_ERR_OK) { s_dec = NULL; return false; }
    if (!s_pcm) {
        s_pcm_cap = 16 * 1024;
        s_pcm = heap_caps_malloc(s_pcm_cap, MALLOC_CAP_SPIRAM);
    }
    return s_pcm != NULL;
}

/* PCM at the decoder's rate → 48 kHz → split logic → encoder */
static void pcm_out(const int16_t *pcm, size_t frames, uint32_t rate, uint8_t ch)
{
    const int16_t *p48 = pcm;
    size_t n48 = frames;
    if (rate == 44100) {
        if (!s_rs || s_rs_ch != ch) { rs_destroy(s_rs); s_rs = rs_create(ch); s_rs_ch = ch; }
        size_t need = rs_max_out(frames), bytes = need * ch * sizeof(int16_t);
        if (!s_rs) return;
        if (bytes > s_pcm48_bytes) {
            int16_t *nb = ps_realloc(s_pcm48, bytes * 2);
            if (!nb) return;
            s_pcm48 = nb;
            s_pcm48_bytes = bytes * 2;
        }
        n48 = rs_process(s_rs, pcm, frames, s_pcm48, need);
        p48 = s_pcm48;
    } else if (rate != OO_RATE) {
        if (!s_note_sent) { s_note_sent = true; post_error(TD_REC_ERR_RATE); }
        return;
    }
    /* sample-accurate split inside the block */
    while (n48) {
        size_t take = n48;
        if (s_split_countdown >= 0 && (size_t)s_split_countdown < take) take = (size_t)s_split_countdown;
        if (take) opus_feed(p48, take, ch);
        p48 += take * ch;
        n48 -= take;
        if (s_split_countdown >= 0) {
            s_split_countdown -= (int32_t)take;
            if (s_split_countdown <= 0) rotate(false);
        }
    }
}

static void opus_audio(const uint8_t *data, size_t len)
{
    if (!s_dec && !dec_open()) {
        ESP_LOGE(TAG, "%s decoder failed to start", codec_name(s_codec.codec));
        if (!s_note_sent) { s_note_sent = true; post_error(TD_REC_ERR_CODEC); }
        return;
    }
    esp_audio_dec_in_raw_t in = { .buffer = (uint8_t *)data, .len = (uint32_t)len };
    while (in.len) {
        esp_audio_dec_out_frame_t out = { .buffer = s_pcm, .len = s_pcm_cap };
        esp_audio_dec_info_t info = { 0 };
        esp_audio_err_t rc = s_dec_decode(s_dec, &in, &out, &info);
        if (rc == ESP_AUDIO_ERR_BUFF_NOT_ENOUGH && out.needed_size > s_pcm_cap) {
            uint8_t *nb = ps_realloc(s_pcm, out.needed_size);
            if (!nb) return;
            s_pcm = nb;
            s_pcm_cap = out.needed_size;
            continue;
        }
        if (rc != ESP_AUDIO_ERR_OK) {
            ESP_LOGD(TAG, "decode error %d, skipping packet", rc);
            return;
        }
        if (out.decoded_size && info.channel)
            vu_feed((const int16_t *)s_pcm, out.decoded_size / (2u * info.channel), info.channel,
                    info.sample_rate ? info.sample_rate : s_codec.sample_rate, 0);
        if (out.decoded_size && info.channel)
            pcm_out((const int16_t *)s_pcm, out.decoded_size / (2u * info.channel),
                    info.sample_rate ? info.sample_rate : s_codec.sample_rate, info.channel);
        if (!in.consumed) break;
        in.buffer += in.consumed;
        in.len -= in.consumed;
    }
}

/* ======================= track lifecycle ================================== */
static bool track_has_audio(const track_t *t)
{
    if (t->kind == TK_M4A) return t->mw && m4a_au_count(t->mw) > 0;
    if (t->kind == TK_OPUS) return t->real_samples > 0;
    return false;
}

static void close_track(track_t *t)
{
    if (t->kind != TK_NONE) {
        names_t n;
        make_names(&t->meta, &n);
        if (t->kind == TK_M4A && t->mw) m4a_finish(t, &n);
        else if (t->kind == TK_OPUS && t->real_samples) opus_finish(t, &n);
        if (t->tmp[0]) remove_tag_sidecar(t->tmp);
    }
    if (t->kind == TK_OPUS) opus_release(t);
    heap_caps_free(t->art);
    memset(t, 0, sizeof *t);
    s_track_ms = 0;
}

/* Close the current file and start the next one. carry = keep the same tags
 * (manual split, codec change); otherwise take whatever arrived for the next song. */
static void rotate(bool carry)
{
    track_t next = { 0 };
    if (carry) {
        next.meta = s_cur.meta;
        if (is_mic()) mic_meta(&next.meta);
        next.art = dup_art(s_cur.art, s_cur.art_len);
        next.art_len = next.art ? s_cur.art_len : 0;
    } else {
        if (s_next_meta_set) next.meta = s_next_meta;
        next.art = s_next_art; next.art_len = s_next_art_len;
        s_next_art = NULL; s_next_art_len = 0;
    }
    s_next_meta_set = false;
    s_split_countdown = -1;
    close_track(&s_cur);
    s_cur = next;
}

static void handle_audio(const uint8_t *data, uint16_t len)
{
    if (s_sd_failed) return;
    track_kind_t k = kind_for_source();
    if (k == TK_NONE) return;
    if (k == TK_OPUS && s_mode == REC_MODE_LOSSLESS && !s_note_sent) {
        s_note_sent = true;
        post_error(TD_REC_NOTE_SBC_AS_OPUS);
    }
    if (k == TK_M4A) {
        m4a_audio(data, len);
        /* DIRECT never decodes; a side decoder drives the meters (the file is untouched) */
        vu_feed_aac(data, len, s_codec.sample_rate, s_codec.channels ? s_codec.channels : 2, 0);
    }
    else opus_audio(data, len);
}

static void handle_meta(const td_track_meta_t *m)
{
    if (s_split_countdown >= 0) { s_next_meta = *m; s_next_meta_set = true; return; }
    s_cur.meta = *m;
    if (s_cur.mw || s_cur.ow) write_tag_sidecar(&s_cur);
}

static void handle_art(const art_ref_t *a)
{
    if (s_split_countdown >= 0) {
        heap_caps_free(s_next_art);
        s_next_art = a->jpeg; s_next_art_len = a->len;
    } else {
        heap_caps_free(s_cur.art);
        s_cur.art = a->jpeg; s_cur.art_len = a->len;
    }
}

static void handle_boundary(void)
{
    if (!app_settings()->auto_split_tracks) return;
    if (s_split_countdown >= 0) rotate(false);      /* two changes in quick succession */
    if (!track_has_audio(&s_cur)) {
        /* Nothing recorded for the old song yet: just forget its tags. */
        heap_caps_free(s_cur.art);
        s_cur.art = NULL; s_cur.art_len = 0;
        memset(&s_cur.meta, 0, sizeof s_cur.meta);
        s_cur.partial = false;
        return;
    }
    uint32_t sr = s_cur.kind == TK_OPUS ? OO_RATE : (s_codec.sample_rate ? s_codec.sample_rate : 44100);
    s_split_countdown = (int32_t)((uint64_t)app_settings()->split_delay_ms * sr / 1000);
    if (s_split_countdown <= 0) rotate(false);
}

static void handle_codec(const td_codec_info_t *c)
{
    bool changed = c->codec != s_codec.codec || c->sample_rate != s_codec.sample_rate || c->channels != s_codec.channels;
    if (!changed) return;
    if (s_cur.kind != TK_NONE) rotate(true);
    dec_close();
    s_codec = *c;
    s_note_sent = false;
}

static void rec_task(void *arg)
{
    (void)arg;
    uint32_t dropped_seen = 0;
    for (;;) {
        size_t sz;
        uint8_t *it = xRingbufferReceive(s_rb, &sz, pdMS_TO_TICKS(100));
        if (!it) {
            if (!s_running) break;     /* stopped and drained */
            continue;
        }
        item_hdr_t h;
        memcpy(&h, it, sizeof h);
        const uint8_t *p = it + sizeof h;
        switch (h.type) {
        case IT_AUDIO:     handle_audio(p, h.len); break;
        case IT_PCM:       if (!s_sd_failed) pcm_out((const int16_t *)p, h.len / (2 * sizeof(int16_t)), OO_RATE, 2); break;
        case IT_META:      { td_track_meta_t m; memcpy(&m, p, sizeof m); handle_meta(&m); } break;
        case IT_ART:       { art_ref_t a; memcpy(&a, p, sizeof a); handle_art(&a); } break;
        case IT_BOUNDARY:  handle_boundary(); break;
        case IT_SPLIT_NOW: if (track_has_audio(&s_cur)) rotate(true); break;
        case IT_CODEC:     { td_codec_info_t c; memcpy(&c, p, sizeof c); handle_codec(&c); } break;
        default: break;
        }
        vRingbufferReturnItem(s_rb, it);

        if (s_dropped != dropped_seen) {
            dropped_seen = s_dropped;
            ESP_LOGW(TAG, "falling behind: %" PRIu32 " packets dropped", dropped_seen);
            if (dropped_seen == 1) post_error(TD_REC_ERR_OVERRUN);
        }
    }
    close_track(&s_cur);
    dec_close();
    heap_caps_free(s_next_art);
    s_next_art = NULL; s_next_art_len = 0; s_next_meta_set = false;
    s_task = NULL;
    xSemaphoreGive(s_done);
    vTaskDelete(NULL);
}

/* ---- crash recovery ------------------------------------------------------------- */
static bool has_ext(const char *name, const char *ext)
{
    size_t l = strlen(name), e = strlen(ext);
    return l > e && !strcmp(name + l - e, ext);
}

static void recover_pending(void)
{
    DIR *d = opendir(TD_REC_DIR);
    if (!d) return;
    char names[16][32];
    int count = 0;
    struct dirent *e;
    while ((e = readdir(d)) && count < 16) {
        if (strlen(e->d_name) < sizeof names[0] && (has_ext(e->d_name, ".m4a") || has_ext(e->d_name, ".opus")))
            strcpy(names[count++], e->d_name);
    }
    closedir(d);

    uint16_t tape = s_tape_no;
    for (int i = 0; i < count; i++) {
        char path[96], side[104];
        bool opus = has_ext(names[i], ".opus");
        snprintf(path, sizeof path, "%s/%s", TD_REC_DIR, names[i]);
        tag_rec_t tr = { 0 };
        snprintf(side, sizeof side, "%s.tag", path);
        FILE *f = fopen(side, "rb");
        if (f) { if (fread(&tr, 1, sizeof tr, f) != sizeof tr || tr.magic != TAG_MAGIC) memset(&tr, 0, sizeof tr); fclose(f); }

        names_t n;
        if (tr.tape_no) s_tape_no = tr.tape_no;
        make_names(&tr.meta, &n);
        uint32_t dur = 0;
        rec_tags_t tags = { .title = n.title, .artist = n.artist, .album = n.album, .genre = tr.meta.genre,
                            .encoder = FW_NAME, .comment = "Recovered after power loss",
                            .track_no = tr.meta.track_no, .track_total = tr.meta.track_total, .partial = true };
        int rc;
        if (opus) {
            rc = oo_recover(path, &tags, &dur);
        } else {
            snprintf(side, sizeof side, "%s.idx", path);
            rc = rf_exists(side) ? m4a_recover(path, &tags, &dur) : 0;   /* no journal = closed cleanly */
        }
        if (rc != 0) {
            ESP_LOGW(TAG, "could not recover %s; leaving it in .rec", path);
            continue;
        }
        ESP_LOGI(TAG, "recovered %s (%" PRIu32 " s)", path, dur / 1000);
        file_into_library(path, opus ? "opus" : "m4a", &n, tr.meta.track_no, NULL, 0, dur, true);
        remove_tag_sidecar(path);
    }
    s_tape_no = tape;
}

/* ---- public control ---------------------------------------------------------------- */
static uint16_t nvs_tape(bool increment)
{
    nvs_handle_t h;
    uint16_t v = 0;
    if (nvs_open("deck", NVS_READWRITE, &h) == ESP_OK) {
        nvs_get_u16(h, "tape_no", &v);
        if (increment || v == 0) { v++; nvs_set_u16(h, "tape_no", v); nvs_commit(h); }
        nvs_close(h);
    }
    return v ? v : 1;
}

esp_err_t recorder_init(void)
{
    if (rf_mkdirs(TD_REC_DIR) || rf_mkdirs(TD_LIB_DIR) || rf_mkdirs(TD_TAPE_DIR)) return ESP_FAIL;
    if (!s_cache_lock) s_cache_lock = xSemaphoreCreateMutex();
    if (!s_done) s_done = xSemaphoreCreateBinary();
    if (!s_rb) s_rb = xRingbufferCreateWithCaps(RB_BYTES, RINGBUF_TYPE_NOSPLIT, MALLOC_CAP_SPIRAM);
    if (!s_rb || !s_cache_lock || !s_done) return ESP_ERR_NO_MEM;
    s_tape_no = nvs_tape(false);
    recover_pending();
    return ESP_OK;
}

void recorder_new_tape(void)
{
    s_tape_no = nvs_tape(true);
    ESP_LOGI(TAG, "new tape: Tape %02u", (unsigned)s_tape_no);
}

esp_err_t recorder_start(rec_mode_t mode, bool mic)
{
    if (s_running) return ESP_OK;
    if (!s_rb) return ESP_ERR_INVALID_STATE;   /* no SD card */

    memset(&s_cur, 0, sizeof s_cur);
    xSemaphoreTake(s_cache_lock, portMAX_DELAY);
    if (mic) {
        s_codec = (td_codec_info_t){ .codec = TD_CODEC_MIC, .sample_rate = OO_RATE, .channels = 2, .bits_per_sample = 16 };
        mic_meta(&s_cur.meta);
    } else {
        s_codec = s_codec_latest;
        s_cur.meta = s_last_meta;
        s_cur.art = dup_art(s_last_art, s_last_art_len);
        s_cur.art_len = s_cur.art ? s_last_art_len : 0;
        s_cur.partial = s_last_pos_ms > PARTIAL_AFTER_MS;   /* joined mid-song */
    }
    xSemaphoreGive(s_cache_lock);

    s_mode = mode;
    s_session_ms = s_track_ms = s_dropped = 0;
    s_session_samples48 = 0;
    s_m4a_session_aus = 0;
    s_note_sent = s_sd_failed = false;
    s_split_countdown = -1;
    s_paused = false;
    s_running = true;
    if (xTaskCreatePinnedToCore(rec_task, "rec", REC_STACK, NULL, 10, &s_task, 1) != pdPASS) {
        s_running = false;
        return ESP_ERR_NO_MEM;
    }
    td_post(TD_EVT_REC_STARTED, NULL, 0);
    return ESP_OK;
}

void recorder_pause(bool p) { s_paused = p; }
bool recorder_is_running(void) { return s_running; }
bool recorder_is_paused(void) { return s_paused; }

void recorder_stop(void)
{
    if (!s_running) return;
    s_running = false;
    if (xSemaphoreTake(s_done, pdMS_TO_TICKS(15000)) != pdTRUE) ESP_LOGE(TAG, "recorder did not stop in time");
    td_post(TD_EVT_REC_STOPPED, NULL, 0);
}

uint32_t recorder_elapsed_ms(void) { return s_session_ms; }
uint32_t recorder_track_ms(void)   { return s_track_ms; }
uint16_t recorder_tape_no(void)    { return s_tape_no; }
uint16_t recorder_saved_count(void) { return s_saved; }
