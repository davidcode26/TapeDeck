/*
 * The recorder: one task that turns the A2DP stream into tagged files.
 *
 *   BT task ──push──▶ ring buffer (PSRAM, audio + control items) ──▶ rec task
 *
 * Kinds of track:
 *   .m4a   a phone that sends AAC: its access units remuxed, bit-exact
 *   .opus  a phone that only sends SBC: decode → (44.1→48 kHz) → Opus → Ogg; and microphones
 *   .wav   microphones, if set so: the samples as they come
 *   .flac  the same, packed without loss
 *   .mp3   a radio station's frames, as they come
 *
 * The decoder and resampler run continuously across track splits, so cuts are
 * sample-accurate and gapless; every .opus file gets a fresh encoder.
 */
#include "app/psram.h"
#include "rec/recorder.h"
#include "audiofiles/flac_file.h"
#include "bt/bip_xml.h"
#include "audiofiles/m4a_writer.h"
#include "audiofiles/mp3_writer.h"
#include "audiofiles/mp3_file.h"
#include "board/board.h"
#include "audiofiles/ogg_opus_writer.h"
#include "rec/rec_files.h"
#include "soundkit/resample.h"
#include "audio/vu.h"
#include "audio/monitor.h"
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

#define RB_BYTES         (4096 * 1024) /* in PSRAM: 20 s of 48 kHz stereo, 1.8 s of 8 channels at 96 kHz 24 bit */
#define PRE_BYTES        (RB_BYTES / 2) /* the most kept from before the start: the rest is for a card that takes its time */
#define PRE_GAP_MS       500           /* the microphone was away: what came before doesn't belong to what follows */
#define SYNC_EVERY_MS    5000          /* worst-case loss on power cut */
#define MIC_MIN_MS       1000          /* a clip you made yourself is only dropped if it is a slip */
#define PARTIAL_AFTER_MS 5000          /* joined later than this = partial song */
#define HOLD_MS          8000          /* .opus: keep packets in RAM this long so tags/art are known */
#define HOLD_MAX_BYTES   (256 * 1024)
#define OPUS_FRAME       960           /* 20 ms at 48 kHz */
#define VOICE_KBPS       32            /* 16 kHz mono speech: more adds nothing */
#define TAG_MAGIC        0x33415454u   /* "TTA3" */
#define SPACE_EVERY_MS   2000
#define SPACE_MIN        (32ull * 1024 * 1024)   /* the tape ends here: enough for 2 s of anything, and for finishing files and repairing them */
#define FW_NAME          "Tape Deck 0.2"
/* A title that comes sooner takes over the file: a jingle before a song gets no file of its own, and a station
 * that changes its title all the time can't fill the card with them. */
#define MIN_SONG_MS      10000         /* from a phone: shorter ones, skipped or an ad, aren't kept */
#ifndef RADIO_SONG_MS
#define RADIO_SONG_MS    20000
#endif
#define REC_STACK        (32 * 1024)   /* libopus wants a deep stack */
static uint32_t s_stack_caps;          /* where the task's stack is */

typedef enum { IT_AUDIO = 1, IT_AUDIO_HEARD, IT_META, IT_ART, IT_BOUNDARY, IT_SPLIT_NOW, IT_CODEC, IT_PCM } item_type_t;      /* HEARD: the monitor has it, too */
typedef struct { uint8_t type; uint8_t rsv; uint16_t len; } item_hdr_t;
typedef struct { uint8_t *jpeg; size_t len; } art_ref_t;

/* Sidecar written next to an in-progress file so a crash keeps its tags. */
typedef struct { uint32_t magic; td_track_meta_t meta; uint8_t partial; uint16_t tape_no; char source[64], url[400]; } tag_rec_t;

typedef enum { TK_NONE, TK_M4A, TK_OPUS, TK_WAV, TK_FLAC, TK_MP3 } track_kind_t;

typedef struct {
    track_kind_t    kind;
    char            tmp[128];
    td_track_meta_t meta;
    uint8_t        *art;
    size_t          art_len;
    bool            partial;
    uint16_t        no;             /* on its album, once it is done (free_spot) */
    uint64_t        hash;
    /* .m4a */
    m4a_writer_t   *mw;
    uint32_t        last_sync_au;
    /* .opus */
    oo_writer_t    *ow;
    void           *enc;
    uint16_t        pre_skip;
    uint8_t         ch;
    int16_t        *frame;          /* frame_len * ch samples being filled */
    uint8_t         div;            /* the encoder runs at 48 kHz / div (Opus counts time at 48 kHz anyway) */
    size_t          frame_len;      /* 20 ms */
    bool            rest;           /* goes on from a file that was full: keep it however short */
    uint32_t        frame_fill;
    uint8_t        *pkt;            /* encoder output */
    int             pkt_cap;
    uint8_t        *hold;           /* packets before the file exists: <u16 len><bytes>... */
    size_t          hold_len, hold_cap;
    uint64_t        real_samples;   /* 48 kHz samples fed (excl. padding) */
    uint64_t        last_sync_samples;
    /* .wav and .flac (real_samples and last_sync_samples count its own frames) */
    wav_writer_t   *ww;
    flac_writer_t  *fw;
    /* .mp3 (real_samples: ms; last_sync_samples too) */
    mp3_writer_t   *pw;
    uint64_t        heard_us;       /* over the monitor */
} track_t;

/* ---- shared state ---------------------------------------------------------- */
static RingbufHandle_t   s_rb;
static TaskHandle_t      s_task;
static SemaphoreHandle_t s_done, s_cache_lock;
static _Atomic bool     s_running, s_paused;
/* What producers do with s_rb: nothing; keep only the last seconds in it (one microphone); fill it for rec_task. */
typedef enum { IN_OFF, IN_READY, IN_TAPE } in_t;
static _Atomic in_t     s_in;
static _Atomic int      s_busy;                    /* this many are at it right now */
static rec_input_t      s_pre_input;               /* IN_READY: what for, how much, and since when nothing came */
static size_t           s_pre_max, s_pre_bytes;
static uint32_t         s_pre_rate;                /* bytes a second */
static _Atomic TickType_t s_pre_at;
static _Atomic uint32_t s_pre_ms;
static _Atomic bool     s_alive;                   /* rec_task still has the state below */
static wav_fmt_t         s_wav;                    /* .rate 0: not to WAV or FLAC */
static bool              s_flac;
static _Atomic bool      s_radio;                  /* this tape is one of a radio station */
static _Atomic uint32_t  s_radio_no;
static char              s_station[64] IN_PSRAM, s_url[400] IN_PSRAM;           /* set while no tape runs */
static _Atomic bool      s_split;                  /* a file for each song; as set when the tape began */
static td_codec_info_t   s_codec_latest;           /* last negotiated (BT task) */
static td_track_meta_t   s_last_meta IN_PSRAM;              /* latest metadata, even when idle */
static uint8_t          *s_last_art;
static size_t            s_last_art_len;
static _Atomic uint32_t s_last_pos_ms;
static _Atomic uint32_t s_session_ms, s_track_ms, s_dropped;
static _Atomic uint16_t s_tape_no, s_saved;

/* ---- task-owned state ------------------------------------------------------ */
static td_codec_info_t   s_codec;
static track_t           s_cur;
static td_track_meta_t   s_next_meta IN_PSRAM;
static bool              s_next_meta_set;
static uint8_t          *s_next_art;
static size_t            s_next_art_len;
static int32_t           s_split_countdown = -1;   /* samples (of the track's stream) until a pending split */
static bool              s_note_sent, s_sd_failed;
static int               s_complexity = 8;

/* decode chain (continuous across tracks) */
static void     *s_dec;
static uint8_t  *s_pcm;  static uint32_t s_pcm_cap;      /* decoder output */
static int16_t  *s_pcm48; static size_t s_pcm48_bytes;   /* resampler output */
static rs_t     *s_rs;   static uint8_t s_rs_ch;
static uint64_t  s_session_samples48;                    /* .opus session counter */
static uint32_t  s_m4a_session_aus;
static uint64_t          s_mp3_session_us;
static uint64_t          s_space0; static TickType_t s_space_at, s_space_t0; static bool s_low_said;

static uint8_t *dup_art(const uint8_t *src, size_t len)
{
    if (!src || !len) return NULL;
    uint8_t *p = heap_caps_malloc(len, MALLOC_CAP_SPIRAM);
    if (p) memcpy(p, src, len);
    return p;
}

static void *ps_realloc(void *p, size_t n) { return heap_caps_realloc(p, n, MALLOC_CAP_SPIRAM); }

static void post_error(td_rec_error_t e) { td_post(TD_EVT_REC_ERROR, &e, sizeof e); }

bool recorder_full(void)
{
    uint64_t all, room;
    return board_sd_space(&all, &room) && room < SPACE_MIN;
}

/* nothing more is written on this tape */
static void card_failed(bool full)
{
    if (s_sd_failed) return;
    s_sd_failed = true;
    post_error(full || recorder_full() ? TD_REC_ERR_SD_FULL : TD_REC_ERR_SD_WRITE);
}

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
/* Between enter and leave a recording can't end, nor the next one start: nothing a producer has in its
 * hands gets into the wrong file, and s_codec and s_wav stay as they are. */
static in_t enter(void)
{
    s_busy++;
    const in_t in = s_in;
    if (in == IN_OFF) s_busy--;
    return in;
}
static bool leave(bool ok) { s_busy--; return ok; }
static bool enter_tape(void)
{
    const in_t in = enter();
    if (in == IN_READY) leave(false);
    return in == IN_TAPE;
}
static void add(item_type_t t, const void *data, size_t len) { if (enter_tape()) leave(rb_push(t, data, len, pdMS_TO_TICKS(10))); }
static void nobody_in(void) { while (s_busy) vTaskDelay(1); }       /* a push takes 10 ms at most */

/* ---- before the tape is started: the microphone's task both fills s_rb and empties it; rec_task doesn't exist yet ---- */
static void drop_oldest(void)
{
    size_t sz;
    uint8_t *it = xRingbufferReceive(s_rb, &sz, 0);
    if (!it) { s_pre_bytes = 0; return; }
    s_pre_bytes -= sz - sizeof(item_hdr_t);
    vRingbufferReturnItem(s_rb, it);
}
static void forget(void)
{
    while (s_pre_bytes) drop_oldest();
    s_pre_ms = 0;
}
static bool stale(void) { return xTaskGetTickCount() - s_pre_at > pdMS_TO_TICKS(PRE_GAP_MS); }

static void keep(const void *data, size_t len)
{
    if (stale()) forget();
    while (s_pre_bytes && s_pre_bytes + len > s_pre_max) drop_oldest();
    if (rb_push(IT_PCM, data, len, 0)) s_pre_bytes += len;
    else forget();                                 /* better none than some with a hole */
    s_pre_at = xTaskGetTickCount();
    s_pre_ms = (uint32_t)((uint64_t)s_pre_bytes * 1000 / s_pre_rate);
}

static esp_err_t push_audio(item_type_t t, const void *data, size_t len, uint8_t pcm_ch, bool raw)
{
    if (!len) return ESP_ERR_INVALID_SIZE;         /* a phone may send a packet with nothing in it */
    const in_t in = enter();
    if (in == IN_OFF) return ESP_ERR_INVALID_STATE;
    if ((in == IN_TAPE && s_paused) || (in == IN_READY && t != IT_PCM) || (pcm_ch && pcm_ch != s_codec.channels) || (raw && (!s_wav.rate || len % wav_frame_bytes(&s_wav)))) { leave(false); return ESP_ERR_INVALID_STATE; }
    if (in == IN_READY) { keep(data, len); leave(true); return ESP_OK; }
    if (leave(rb_push(t, data, len, 0))) return ESP_OK;
    s_dropped++;
    return ESP_ERR_NO_MEM;
}

static char s_source[64];                  /* under s_cache_lock */
void recorder_set_source(const char *name)
{
    if (!s_cache_lock) return;
    xSemaphoreTake(s_cache_lock, portMAX_DELAY);
    snprintf(s_source, sizeof s_source, "%s", name);
    xSemaphoreGive(s_cache_lock);
}

static bool is_mic(void);
static const char *from_word(void) { return media_from_word(s_radio ? FROM_RADIO : is_mic() ? FROM_LIVE : FROM_BLUETOOTH); }
static void get_source(char out[64])
{
    if (s_radio) { memcpy(out, s_station, sizeof s_station); return; }
    xSemaphoreTake(s_cache_lock, portMAX_DELAY);
    memcpy(out, s_source, sizeof s_source);
    xSemaphoreGive(s_cache_lock);
}

/* Producers run even without an SD card (no recorder_init): then they no-op. */
void recorder_set_input_codec(const td_codec_info_t *c)
{
    if (!s_cache_lock) return;
    xSemaphoreTake(s_cache_lock, portMAX_DELAY);
    s_codec_latest = *c;
    xSemaphoreGive(s_cache_lock);
    add(IT_CODEC, c, sizeof *c);
}

esp_err_t recorder_push_encoded(const uint8_t *data, size_t len, uint16_t frames, uint32_t ts)
{
    (void)frames; (void)ts;
    /* the speaker and the meters get it here, not from rec_task: that is away at the card between two songs */
    item_type_t t = IT_AUDIO;
    if (len && enter_tape()) {
        if (!s_paused && (s_codec_latest.codec == TD_CODEC_AAC || s_codec_latest.codec == TD_CODEC_SBC) && monitor_feed_phone(s_codec_latest.codec == TD_CODEC_SBC, data, len, s_codec_latest.channels ? s_codec_latest.channels : 2, s_codec_latest.sample_rate)) t = IT_AUDIO_HEARD;
        leave(true);
    }
    return push_audio(t, data, len, 0, false);
}

esp_err_t recorder_push_pcm(const int16_t *pcm, size_t frames, uint8_t ch)
{
    return push_audio(IT_PCM, pcm, frames * ch * sizeof(int16_t), ch, false);
}

esp_err_t recorder_push_raw(const void *samples, size_t len)
{
    return push_audio(IT_PCM, samples, len, 0, true);
}

void recorder_push_meta(const td_track_meta_t *m)
{
    if (!s_cache_lock) return;
    xSemaphoreTake(s_cache_lock, portMAX_DELAY);
    s_last_meta = *m;
    xSemaphoreGive(s_cache_lock);
    add(IT_META, m, sizeof *m);
}

void recorder_push_art(uint8_t *jpeg, size_t len)
{
    if (!s_cache_lock) { heap_caps_free(jpeg); return; }
    uint8_t *copy = s_in == IN_TAPE ? dup_art(jpeg, len) : NULL;
    xSemaphoreTake(s_cache_lock, portMAX_DELAY);
    uint8_t *old = s_last_art;
    s_last_art = jpeg; s_last_art_len = len;
    xSemaphoreGive(s_cache_lock);
    heap_caps_free(old);
    if (copy) {
        art_ref_t ref = { .jpeg = copy, .len = len };
        if (!enter_tape()) heap_caps_free(copy);
        else if (!leave(rb_push(IT_ART, &ref, sizeof ref, pdMS_TO_TICKS(10)))) heap_caps_free(copy);
    }
}

void recorder_mark_track_boundary(void) { add(IT_BOUNDARY, NULL, 0); }
void recorder_split_now(void)          { add(IT_SPLIT_NOW, NULL, 0); }
void recorder_note_position(uint32_t ms) { s_last_pos_ms = ms; }

/* ---- radio ---- */
void recorder_radio_station(const char *name, const char *url)
{
    if (s_running || s_alive) return;
    memset(s_station, 0, sizeof s_station);
    memset(s_url, 0, sizeof s_url);
    snprintf(s_station, sizeof s_station, "%s", name);
    if (strlen(name) >= sizeof s_station)    /* don't leave half a character at the end */
        for (size_t n = strlen(s_station); n && (s_station[n - 1] & 0x80);) { const char c = s_station[--n]; s_station[n] = 0; if ((c & 0xC0) == 0xC0) break; }
    snprintf(s_url, sizeof s_url, "%s", url);
}

uint32_t recorder_radio(void) { return s_running && s_radio ? (uint32_t)s_radio_no : 0; }
void     recorder_radio_codec(const td_codec_info_t *c) { add(IT_CODEC, c, sizeof *c); }
esp_err_t recorder_radio_frame(const uint8_t *data, size_t len) { return push_audio(IT_AUDIO, data, len, 0, false); }

static void past_iso(char *out, size_t cap, uint32_t ago_ms);
static void name_ok(char *iso);
void recorder_radio_song(const char *artist, const char *title, bool first)
{
    if (!first && !s_split) return;          /* one file for all: it is named after when it began */
    const bool song = title[0] && s_split;
    td_track_meta_t m = { 0 };
    if (song) snprintf(m.title, sizeof m.title, "%s", title);
    else { past_iso(m.title, sizeof m.title, 0); name_ok(m.title); }
    snprintf(m.artist, sizeof m.artist, "%s", song && artist[0] ? artist : s_station);
    snprintf(m.album, sizeof m.album, "%s", s_station);
    snprintf(m.genre, sizeof m.genre, "Radio");
    if (!first) add(IT_BOUNDARY, NULL, 0);
    add(IT_META, &m, sizeof m);
}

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

static void past_iso(char *out, size_t cap, uint32_t ago_ms)
{
    out[0] = 0;
    time_t now = time(NULL) - (time_t)((ago_ms + 500) / 1000);
    struct tm tm;
    if (localtime_r(&now, &tm) && tm.tm_year + 1900 >= 2025) strftime(out, cap, "%Y-%m-%dT%H:%M:%S", &tm);
}

static void now_iso(char *out, size_t cap) { past_iso(out, cap, 0); }

static bool is_mic(void) { return s_codec.codec == TD_CODEC_MIC; }
static bool is_voice(void) { return is_mic() && s_codec.channels == 1; }       /* 16 kHz mono, noise reduced */
static unsigned opus_kbps(void)
{
    unsigned k = app_settings()->opus_bitrate_kbps;
    return is_voice() && k > VOICE_KBPS ? VOICE_KBPS : k;
}

static void name_ok(char *iso) { for (char *c = iso; *c; c++) *c = *c == 'T' ? ' ' : *c == ':' ? '.' : *c; }

/* A clip is named after the moment it starts; without a clock it becomes "Track NN". */
static void mic_meta(td_track_meta_t *m, uint32_t ago_ms)
{
    memset(m, 0, sizeof *m);
    past_iso(m->title, sizeof m->title, ago_ms);
    name_ok(m->title);
    snprintf(m->artist, sizeof m->artist, "Microphones");
    snprintf(m->genre, sizeof m->genre, "Field Recording");
}

static void write_tag_sidecar(const track_t *t)
{
    char p[136];
    snprintf(p, sizeof p, "%s.tag", t->tmp);
    tag_rec_t r = { .magic = TAG_MAGIC, .meta = t->meta, .partial = t->partial, .tape_no = s_tape_no };
    get_source(r.source);
    if (s_radio) memcpy(r.url, s_url, sizeof r.url);
    rf_write_file(p, &r, sizeof r);
}

static void remove_tag_sidecar(const char *tmp)
{
    char p[136];
    snprintf(p, sizeof p, "%s.tag", tmp);
    remove(p);
}

/* The radio is only taped while it plays; a phone is heard while the monitor is on. A microphone never counts: that is
 * listening to the sound of it, not to music. */
static uint32_t heard_ms(const track_t *t, uint32_t dur)
{
    const uint64_t ms = s_radio ? dur : t->heard_us / 1000;
    return ms < dur ? (uint32_t)ms : dur;
}

static void album_dir(char *out, size_t cap, const names_t *n)
{
    char artist[RF_NAME_MAX + 1], album[RF_NAME_MAX + 1];
    rf_sanitize(artist, sizeof artist, n->artist, "Unknown Artist");
    rf_sanitize(album, sizeof album, n->album, "Unknown Album");
    snprintf(out, cap, "%s/%s/%s", TD_SAVE_DIR, artist, album);
}
/* The number a phone's song gets: the first one that no recorded song of its album has, so what was skipped or deleted is filled again.
 * What the phone says over Bluetooth is no use: that is the song's place in what it plays. */
static uint16_t free_spot(const names_t *n)
{
    char dir[384];
    album_dir(dir, sizeof dir, n);
    return (uint16_t)rf_free_number(dir);
}

/* Moves a finished file into Library/Recorded/<Artist>/<Album>/, keeps the biggest cover
 * seen as cover.jpg, appends it to the current tape's playlist and announces it. no: on its album, 0: none */
static void file_into_library(const char *tmp, const char *ext, const names_t *n, unsigned no,
                              const uint8_t *art, size_t art_len, uint32_t dur_ms, uint32_t heard_ms, bool partial)
{
    char title[RF_NAME_MAX + 1];
    rf_sanitize(title, sizeof title, n->title, "Untitled");

    static char dir[384], dest[384], extra[384];   /* only the rec task / init get here */
    album_dir(dir, sizeof dir, n);
    char stem[RF_NAME_MAX + 16];
    if (no) snprintf(stem, sizeof stem, "%02u %s", no, title);
    else snprintf(stem, sizeof stem, "%s", title);

    bool filed = rf_mkdirs(dir) == 0 && rf_unique_path(dest, sizeof dest, dir, stem, ext) == 0 && rename(tmp, dest) == 0;
    if (!filed && rf_exists(tmp)) {                /* a name the card won't take: a plain one, the tags have the real one */
        snprintf(dir, sizeof dir, "%s/Unknown Artist/Unknown Album", TD_SAVE_DIR);
        snprintf(stem, sizeof stem, "Recording %08" PRIx32, esp_random());
        filed = rf_mkdirs(dir) == 0 && rf_unique_path(dest, sizeof dest, dir, stem, ext) == 0 && rename(tmp, dest) == 0;
    }
    if (!filed) {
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

    snprintf(extra, sizeof extra, "..%s", dest + strlen(TD_ROOT));   /* "../Library/…" */
    rf_tape_append(TD_TAPE_DIR, s_tape_no, extra, dur_ms / 1000, n->artist, n->title);

    td_saved_track_t ev = { .duration_ms = dur_ms, .heard_ms = heard_ms, .partial = partial };
    snprintf(ev.path, sizeof ev.path, "%s", dest);
    snprintf(ev.title, sizeof ev.title, "%s", n->title);
    snprintf(ev.artist, sizeof ev.artist, "%s", n->artist);
    s_saved++;
    ESP_LOGI(TAG, "saved %s (%" PRIu32 " s%s)", dest, dur_ms / 1000, partial ? ", partial" : "");
    td_post(TD_EVT_REC_TRACK_SAVED, &ev, sizeof ev);
}

static void announce_discard(const track_t *t, const names_t *n, uint32_t dur)
{
    td_saved_track_t ev = { .duration_ms = dur, .heard_ms = s_radio ? 0 : heard_ms(t, dur), .partial = t->partial };
    snprintf(ev.title, sizeof ev.title, "%s", n->title);
    snprintf(ev.artist, sizeof ev.artist, "%s", n->artist);
    ESP_LOGI(TAG, "discarded \"%s\" (%" PRIu32 " ms%s)", n->title, dur, t->partial ? ", partial" : "");
    td_post(TD_EVT_REC_DISCARDED, &ev, sizeof ev);
}

static bool keep_track(const track_t *t, uint32_t dur)
{
    if (t->rest) return dur > 0;
    if (is_mic() || s_radio) return dur >= MIC_MIN_MS;
    return dur >= MIN_SONG_MS && (!t->partial || app_settings()->keep_partial_tracks);
}

static const char *codec_name(td_codec_t c) { return c == TD_CODEC_AAC ? "AAC" : c == TD_CODEC_SBC ? "SBC" : c == TD_CODEC_MIC ? "Microphones" : "?"; }

/* Which kind of file the current source produces. */
static track_kind_t kind_for_source(void)
{
    if (s_radio) return s_codec.codec == TD_CODEC_MP3 ? TK_MP3 : s_codec.codec == TD_CODEC_AAC ? TK_M4A : TK_NONE;
    if (s_codec.codec == TD_CODEC_AAC) return TK_M4A;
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
    uint8_t asc[7];
    uint8_t ch = s_codec.channels ? s_codec.channels : 2;
    const uint8_t asc_len = s_codec.plus ? m4a_aac_plus_asc(s_codec.sample_rate, ch, asc) : m4a_aac_lc_asc(s_codec.sample_rate, ch, asc);
    if (!asc_len) {
        if (!s_note_sent) { s_note_sent = true; post_error(TD_REC_ERR_RATE); }
        return false;
    }
    new_tmp_path(t, "m4a");
    t->mw = m4a_open(t->tmp, s_codec.sample_rate, ch, asc, asc_len);
    if (!t->mw) {
        ESP_LOGE(TAG, "cannot create %s", t->tmp);
        card_failed(false);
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

static void count_session(void)
{
    s_session_ms = (s_codec.sample_rate ? (uint32_t)((uint64_t)s_m4a_session_aus * M4A_SAMPLES_PER_AU * 1000 / s_codec.sample_rate) : 0)
                 + (uint32_t)(s_session_samples48 / 48) + (uint32_t)(s_mp3_session_us / 1000);
}

static void m4a_audio(const uint8_t *au, uint16_t len)
{
    track_t *t = &s_cur;
    if (!t->mw && !m4a_begin(t)) return;
    if (m4a_write_au(t->mw, au, len) != 0) {
        ESP_LOGE(TAG, "write failed (card full or removed?)");
        card_failed(false);
        close_track(t);
        return;
    }
    t->hash = rf_fnv1a64(t->hash, au, len);
    uint32_t aus = m4a_au_count(t->mw);
    s_m4a_session_aus++;
    s_track_ms = m4a_duration_ms(t->mw);
    count_session();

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
    if (!s_radio) t->no = free_spot(n);
    char comment[160], id[20], when[24], from[64];
    get_source(from);
    snprintf(comment, sizeof comment, "Recorded by Tape Deck%s%s · AAC %" PRIu32 " kbps", from[0] ? " from " : "", from,
             (uint32_t)(m4a_bytes(t->mw) * 8 / (dur ? dur : 1)));
    snprintf(id, sizeof id, "%016" PRIx64, t->hash);
    now_iso(when, sizeof when);
    rec_tags_t tags = {
        .title = n->title, .artist = n->artist, .album = n->album, .genre = t->meta.genre,
        .comment = comment, .source = from, .from = from_word(), .url = s_radio ? s_url : NULL, .encoder = FW_NAME, .track_id = id, .recorded = when,
        .track_no = t->no, .partial = t->partial, .cover_jpeg = t->art, .cover_len = t->art_len,
    };
    if (m4a_close(t->mw, &tags) == 0) {
        file_into_library(t->tmp, "m4a", n, t->no, t->art, t->art_len, dur, heard_ms(t, dur), t->partial);
    } else {
        ESP_LOGE(TAG, "finishing %s failed; journal kept for recovery", t->tmp);
        card_failed(false);
    }
}

/* ======================= .opus tracks ===================================== */
static void opus_tags(const track_t *t, const names_t *n, rec_tags_t *g, char *comment, size_t clen,
                      char *id, char *when, char *from, bool with_art)
{
    get_source(from);
    if (is_mic()) snprintf(comment, clen, "Recorded by Tape Deck from %s · Opus %u kbps", from[0] ? from : codec_name(s_codec.codec), opus_kbps());
    else snprintf(comment, clen, "Recorded by Tape Deck%s%s · %s → Opus %u kbps", from[0] ? " from " : "", from, codec_name(s_codec.codec), opus_kbps());
    snprintf(id, 20, "%016" PRIx64, t->hash);
    now_iso(when, 24);
    *g = (rec_tags_t){
        .title = n->title, .artist = n->artist, .album = n->album, .genre = t->meta.genre,
        .comment = comment, .source = from, .from = from_word(), .encoder = FW_NAME, .track_id = id, .recorded = when,
        .track_no = t->no, .partial = t->partial,
        .cover_jpeg = with_art ? t->art : NULL, .cover_len = with_art ? t->art_len : 0,
    };
}

static bool opus_encoder_open(track_t *t, uint8_t ch)
{
    /* Lower complexity when the ring buffer shows we are falling behind real time. */
    size_t free_b = xRingbufferGetCurFreeSize(s_rb);
    if (free_b < RB_BYTES / 2 && s_complexity > 2) s_complexity -= 2;
    else if (free_b > RB_BYTES * 9 / 10 && s_complexity < 8) s_complexity++;

    esp_opus_enc_config_t ec = ESP_OPUS_ENC_CONFIG_DEFAULT();
    t->div = is_voice() ? 3 : 1;
    t->frame_len = OPUS_FRAME / t->div;
    ec.sample_rate = OO_RATE / t->div;
    ec.channel = ch;
    ec.bits_per_sample = 16;
    ec.bitrate = (int)opus_kbps() * 1000;
    ec.frame_duration = ESP_OPUS_ENC_FRAME_DURATION_20_MS;
    ec.application_mode = is_voice() ? ESP_OPUS_ENC_APPLICATION_VOIP : ESP_OPUS_ENC_APPLICATION_AUDIO;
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
    t->frame = heap_caps_calloc(t->frame_len * ch, sizeof(int16_t), MALLOC_CAP_SPIRAM);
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
             opus_kbps(), s_complexity, t->pre_skip);
    return true;
}

/* Creates the .opus file and writes everything held so far. */
static bool opus_file_open(track_t *t)
{
    names_t n;
    make_names(&t->meta, &n);
    rec_tags_t g;
    char comment[160], id[20], when[24], from[64];
    opus_tags(t, &n, &g, comment, sizeof comment, id, when, from, true);
    size_t need = oo_tags_size(&g);
    /* room for tags that are still to come: a little if we already have art, more if not */
    size_t reserve = need + (t->art || is_mic() ? 4096 : 48 * 1024);
    t->ow = oo_open(t->tmp, t->ch, s_codec.sample_rate, t->pre_skip, &g, reserve);
    if (!t->ow) {
        ESP_LOGE(TAG, "cannot create %s", t->tmp);
        card_failed(false);
        return false;
    }
    write_tag_sidecar(t);
    for (size_t o = 0; o + 2 <= t->hold_len;) {
        uint16_t len = t->hold[o] | t->hold[o + 1] << 8;
        if (oo_write_packet(t->ow, t->hold + o + 2, len, OPUS_FRAME) != 0) {
            card_failed(false);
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
            card_failed(false);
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
    esp_audio_enc_in_frame_t in = { .buffer = (uint8_t *)t->frame, .len = (uint32_t)(t->frame_len * t->ch * sizeof(int16_t)) };
    esp_audio_enc_out_frame_t out = { .buffer = t->pkt, .len = (uint32_t)t->pkt_cap };
    if (esp_opus_enc_process(t->enc, &in, &out) == ESP_AUDIO_ERR_OK && out.encoded_bytes)
        opus_emit(t, t->pkt, out.encoded_bytes);
    t->frame_fill = 0;
}

/* A phone's AAC can change between mono and stereo in the middle of a song; the file stays as it began. */
static void as_track(int16_t *to, uint8_t to_ch, const int16_t *pcm, uint8_t ch, size_t frames)
{
    for (; frames--; to += to_ch, pcm += ch) {
        if (to_ch == 1) { to[0] = (int16_t)((pcm[0] + pcm[1]) / 2); continue; }
        for (int c = 0; c < to_ch; c++) to[c] = pcm[c < ch ? c : 0];
    }
}

/* Feeds n frames of 48 kHz PCM (16 kHz for voice) to the current .opus track. */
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
        size_t take = t->frame_len - t->frame_fill;
        if (take > n) take = n;
        int16_t *to = t->frame + t->frame_fill * t->ch;
        if (ch == t->ch) memcpy(to, pcm, take * ch * sizeof(int16_t));
        else as_track(to, t->ch, pcm, ch, take);
        t->frame_fill += take;
        pcm += take * ch;
        n -= take;
        t->real_samples += take * t->div;
        s_session_samples48 += take * t->div;
        if (t->frame_fill == t->frame_len) opus_encode_frame(t);
    }
    s_track_ms = (uint32_t)(t->real_samples / 48);
    count_session();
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
        memset(t->frame + t->frame_fill * t->ch, 0, (t->frame_len - t->frame_fill) * t->ch * sizeof(int16_t));
        opus_encode_frame(t);
    }
    memset(t->frame, 0, t->frame_len * t->ch * sizeof(int16_t));
    opus_encode_frame(t);
    if (!t->ow && (s_sd_failed || !opus_file_open(t))) return;

    if (!is_mic() && !s_radio) t->no = free_spot(n);
    rec_tags_t g;
    char comment[160], id[20], when[24], from[64];
    opus_tags(t, n, &g, comment, sizeof comment, id, when, from, true);
    if (oo_tags_size(&g) > oo_tags_capacity(t->ow)) {
        /* Art too big for the space reserved at the start: keep it in cover.jpg only. */
        opus_tags(t, n, &g, comment, sizeof comment, id, when, from, false);
        if (oo_tags_size(&g) > oo_tags_capacity(t->ow)) ESP_LOGW(TAG, "tags grew too much; keeping the early ones");
    }
    bool fit = false;
    if (oo_close(t->ow, &g, t->real_samples, &fit) == 0) {
        file_into_library(t->tmp, "opus", n, t->no, t->art, t->art_len, dur, heard_ms(t, dur), t->partial);
    } else {
        ESP_LOGE(TAG, "finishing %s failed; will be repaired on next boot", t->tmp);
        card_failed(false);
    }
}

/* ======================= .wav tracks ====================================== */
static void wav_fail(void)
{
    ESP_LOGE(TAG, "write failed (card full or removed?)");
    card_failed(false);
}

static void wav_feed(const uint8_t *data, size_t len)
{
    track_t *t = &s_cur;
    if (!t->ww && !t->fw) {
        new_tmp_path(t, s_flac ? "flac" : "wav");
        if (s_flac) t->fw = flac_open(t->tmp, &s_wav, NULL); else t->ww = wav_open(t->tmp, &s_wav);
        if (!t->ww && !t->fw) { wav_fail(); return; }
        t->kind = s_flac ? TK_FLAC : TK_WAV;
        t->hash = rf_fnv1a64(RF_FNV64_INIT, data, len);
        write_tag_sidecar(t);
        ESP_LOGI(TAG, "recording %s (%u ch, %u bit, %" PRIu32 " Hz)", t->tmp, s_wav.channels, s_wav.bits, s_wav.rate);
    }
    if (t->fw ? flac_write(t->fw, data, len) : wav_write(t->ww, data, len)) { wav_fail(); return; }
    size_t n = len / wav_frame_bytes(&s_wav);
    t->real_samples += n;
    s_session_samples48 += (uint64_t)n * OO_RATE / s_wav.rate;
    if (t->real_samples - t->last_sync_samples >= (uint64_t)s_wav.rate * SYNC_EVERY_MS / 1000) {
        t->last_sync_samples = t->real_samples;
        if (t->fw ? flac_sync(t->fw) : wav_sync(t->ww)) { wav_fail(); return; }
    }
    s_track_ms = (uint32_t)(t->real_samples * 1000 / s_wav.rate);
    count_session();
}

static void wav_finish(track_t *t, const names_t *n)
{
    uint32_t dur = (uint32_t)(t->real_samples * 1000 / s_wav.rate);
    if (!keep_track(t, dur)) {
        if (t->fw) flac_abort(t->fw); else wav_abort(t->ww);
        announce_discard(t, n, dur);
        return;
    }
    char comment[160], when[24], from[64];
    get_source(from);
    snprintf(comment, sizeof comment, "Recorded by Tape Deck%s%s · %u channel%s, %u bit, %.1f kHz", from[0] ? " from " : "", from, s_wav.channels,
             s_wav.channels == 1 ? "" : "s", s_wav.bits, s_wav.rate / 1000.0);
    now_iso(when, sizeof when);
    rec_tags_t g = { .title = n->title, .artist = n->artist, .album = n->album, .genre = t->meta.genre,
                     .comment = comment, .source = from, .from = from_word(), .encoder = FW_NAME, .recorded = when };
    const bool flac = t->fw != NULL;
    if ((flac ? flac_close(t->fw, &g) : wav_close(t->ww, &g)) == 0) file_into_library(t->tmp, flac ? "flac" : "wav", n, 0, NULL, 0, dur, 0, false);
    else wav_fail();                              /* repaired at the next start */
}

/* ======================= .mp3 tracks ====================================== */
static void mp3_audio(const uint8_t *frame, size_t len)
{
    track_t *t = &s_cur;
    mp3_hdr_t h;
    if (len < 4 || !mp3_header(frame, &h) || h.size != len) return;            /* nothing the writer would take */
    if (!t->pw) {
        new_tmp_path(t, "mp3");
        if (!(t->pw = mp3w_open(t->tmp))) { ESP_LOGE(TAG, "cannot create %s", t->tmp); card_failed(false); return; }
        t->kind = TK_MP3;
        t->hash = RF_FNV64_INIT;
        write_tag_sidecar(t);
        ESP_LOGI(TAG, "recording %s", t->tmp);
    }
    if (mp3w_frame(t->pw, frame, len)) { wav_fail(); return; }
    t->hash = rf_fnv1a64(t->hash, frame, len);
    s_mp3_session_us += (uint64_t)h.spf * 1000000 / h.rate;
    s_track_ms = mp3w_duration_ms(t->pw);
    t->real_samples = s_track_ms;
    if (t->real_samples - t->last_sync_samples >= SYNC_EVERY_MS) {
        t->last_sync_samples = t->real_samples;
        if (mp3w_sync(t->pw)) wav_fail();
    }
    count_session();
}

static void mp3_finish(track_t *t, const names_t *n)
{
    const uint32_t dur = mp3w_duration_ms(t->pw);
    if (!keep_track(t, dur)) {
        mp3w_abort(t->pw);
        announce_discard(t, n, dur);
        return;
    }
    char comment[160], id[20], when[24];
    snprintf(comment, sizeof comment, "Recorded by Tape Deck from %s · MP3 %u kbps", s_station, (unsigned)(mp3w_bytes(t->pw) * 8 / dur));
    snprintf(id, sizeof id, "%016" PRIx64, t->hash);
    now_iso(when, sizeof when);
    const rec_tags_t g = { .title = n->title, .artist = n->artist, .album = n->album, .genre = t->meta.genre, .comment = comment, .source = s_station, .from = from_word(),
                           .url = s_url, .encoder = FW_NAME, .track_id = id, .recorded = when, .partial = t->partial };
    if (mp3w_close(t->pw, &g) == 0) file_into_library(t->tmp, "mp3", n, 0, NULL, 0, dur, heard_ms(t, dur), t->partial);
    else wav_fail();                              /* repaired at the next start */
}

/* ======================= decode chain ===================================== */
static void dec_close(void)
{
    if (s_dec) esp_sbc_dec_close(s_dec);
    s_dec = NULL;
    rs_destroy(s_rs);
    s_rs = NULL;
}

static bool dec_open(void)
{
    esp_audio_err_t rc;
    if (s_codec.codec != TD_CODEC_SBC) return false;
    esp_sbc_dec_cfg_t c = ESP_SBC_DEC_CONFIG_DEFAULT();
    c.sbc_mode = ESP_SBC_MODE_STD;
    c.ch_num = 2;                         /* mono sources come out duplicated */
    rc = esp_sbc_dec_open(&c, sizeof c, &s_dec);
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

static void opus_audio(const uint8_t *data, size_t len, bool heard)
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
        esp_audio_err_t rc = esp_sbc_dec_decode(s_dec, &in, &out, &info);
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
        if (out.decoded_size && info.channel) {
            const uint32_t rate = info.sample_rate ? info.sample_rate : s_codec.sample_rate;
            if (!heard) vu_feed((const int16_t *)s_pcm, out.decoded_size / (2u * info.channel), info.channel, rate, 0);
            else if (rate) s_cur.heard_us += (uint64_t)(out.decoded_size / (2u * info.channel)) * 1000000 / rate;       /* the monitor decodes it, too */
        }
        if (out.decoded_size && info.channel)
            pcm_out((const int16_t *)s_pcm, out.decoded_size / (2u * info.channel),
                    info.sample_rate ? info.sample_rate : s_codec.sample_rate, info.channel);
        if (!in.consumed || in.consumed > in.len) break;
        in.buffer += in.consumed;
        in.len -= in.consumed;
    }
}

/* ======================= track lifecycle ================================== */
static bool track_has_audio(const track_t *t)
{
    if (t->kind == TK_M4A) return t->mw && m4a_au_count(t->mw) > 0;
    if (t->kind == TK_OPUS || t->kind == TK_WAV || t->kind == TK_FLAC || t->kind == TK_MP3) return t->real_samples > 0;
    return false;
}

static void close_track(track_t *t)
{
    if (t->kind != TK_NONE) {
        names_t n;
        make_names(&t->meta, &n);
        if (t->kind == TK_M4A && t->mw) m4a_finish(t, &n);
        else if (t->kind == TK_OPUS && t->real_samples) opus_finish(t, &n);
        else if (t->kind == TK_WAV || t->kind == TK_FLAC) wav_finish(t, &n);
        else if (t->kind == TK_MP3) mp3_finish(t, &n);
        if (t->tmp[0] && !rf_exists(t->tmp)) remove_tag_sidecar(t->tmp);           /* a file that is left behind needs it */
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
        if (is_mic()) mic_meta(&next.meta, 0);
        if (s_radio && !s_split) past_iso(next.meta.title, sizeof next.meta.title, 0), name_ok(next.meta.title);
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

/* FAT32 can't hold a file over 4 GB, and an .m4a's index is kept in memory while recording. Go on
 * in a new file, without a gap. On exFAT an .opus or .wav file can be as long as the card. */
#define MIN_ROOM       (4u * 1024 * 1024)
#define M4A_MAX_AUS    (1u << 20)                          /* 6 h 46 min at 44.1 kHz */
static void rotate_if_full(void)
{
    if (s_split_countdown >= 0 || s_sd_failed) return;     /* cut coming up anyway */
    if ((s_cur.ow && oo_room(s_cur.ow) < MIN_ROOM) || (s_cur.ww && wav_room(s_cur.ww) < MIN_ROOM) || (s_cur.fw && flac_room(s_cur.fw) < MIN_ROOM) || (s_cur.pw && mp3w_bytes(s_cur.pw) >= MP3W_MAX) || (s_cur.mw && m4a_au_count(s_cur.mw) >= M4A_MAX_AUS)) {
        ESP_LOGI(TAG, "file is full, going on in a new one");
        rotate(true);
        s_cur.rest = true;
    }
}

static void handle_audio(const uint8_t *data, uint16_t len, bool heard)
{
    if (s_sd_failed) return;
    track_kind_t k = kind_for_source();
    if (k == TK_NONE) return;
    if (k == TK_OPUS && !s_note_sent) {
        s_note_sent = true;
        post_error(TD_REC_NOTE_SBC_AS_OPUS);
    }
    if (k == TK_MP3) mp3_audio(data, len);
    else if (k == TK_M4A) {
        m4a_audio(data, len);
        if (s_radio) { rotate_if_full(); return; }                 /* the player has decoded it for the meters */
        /* never decoded; a side decoder drives the meters (the file is untouched) */
        if (heard && s_codec.sample_rate) s_cur.heard_us += (uint64_t)M4A_SAMPLES_PER_AU * 1000000 / s_codec.sample_rate;      /* the monitor does it */
        else if (!heard) vu_feed_aac(data, len, s_codec.sample_rate, s_codec.channels ? s_codec.channels : 2, 0, NULL);
    }
    else opus_audio(data, len, heard);
    rotate_if_full();
}

static void handle_meta(const td_track_meta_t *m)
{
    if (s_split_countdown >= 0) { s_next_meta = *m; s_next_meta_set = true; return; }
    s_cur.meta = *m;
    if (s_cur.mw || s_cur.ow || s_cur.pw) write_tag_sidecar(&s_cur);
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
    if (s_radio) { if (track_has_audio(&s_cur) && s_track_ms >= RADIO_SONG_MS) rotate(false); return; }    /* the title is about to follow */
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
    bool changed = c->codec != s_codec.codec || c->plus != s_codec.plus || c->sample_rate != s_codec.sample_rate || c->channels != s_codec.channels;
    if (!changed) return;
    if (s_cur.kind != TK_NONE) rotate(true);
    dec_close();
    s_codec = *c;
    s_note_sent = false;
}

static void handle_pcm(const uint8_t *p, size_t len)
{
    if (s_sd_failed) return;
    if (s_wav.rate) wav_feed(p, len);
    else opus_feed((const int16_t *)(const void *)p, len / (s_codec.channels * sizeof(int16_t)), s_codec.channels);
    rotate_if_full();
}

/* Ends the tape before the card is full, and says so some minutes before: how fast it fills is seen from what was free
 * at the start, whatever is recorded and whoever else is writing. */
#ifndef SPACE_LOOK_S
#define SPACE_LOOK_S 30           /* it watches this long before it says how much time is left */
#endif
static void mind_space(void)
{
    const TickType_t now = xTaskGetTickCount();
    uint64_t all, room;
    if (s_sd_failed || now - s_space_at < pdMS_TO_TICKS(SPACE_EVERY_MS) || !board_sd_space(&all, &room)) return;
    s_space_at = now;
    if (room < SPACE_MIN) {
        ESP_LOGW(TAG, "the card is full: the tape ends here");
        close_track(&s_cur);
        card_failed(true);       /* finishing the file may just have made a little room again */
        return;
    }
    if (!s_space0) { s_space0 = room; s_space_t0 = now; return; }
    const uint32_t took = (uint32_t)(now - s_space_t0) / pdMS_TO_TICKS(1000);
    if (s_low_said || took < SPACE_LOOK_S || room >= s_space0) return;
    if ((room - SPACE_MIN) * took / (s_space0 - room) >= REC_LOW_MIN * 60) return;
    s_low_said = true;
    post_error(TD_REC_NOTE_SD_LOW);
}

static void rec_task(void *arg)
{
    (void)arg;
    uint32_t dropped_seen = 0;
    for (;;) {
        if (!s_paused) mind_space();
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
        case IT_AUDIO:
        case IT_AUDIO_HEARD: handle_audio(p, h.len, h.type == IT_AUDIO_HEARD); break;
        case IT_PCM:       handle_pcm(p, h.len); break;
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
    s_alive = false;
    xSemaphoreGive(s_done);
    vTaskDeleteWithCaps(NULL);     /* made with xTaskCreatePinnedToCoreWithCaps */
}

/* ---- crash recovery ------------------------------------------------------------- */
static bool has_ext(const char *name, const char *ext)
{
    size_t l = strlen(name), e = strlen(ext);
    return l > e && !strcmp(name + l - e, ext);
}

#define RECOVER_MAX 128           /* files at one start: some that can't be repaired mustn't keep the others out */
static void recover_pending(void)
{
    DIR *d = opendir(TD_REC_DIR);
    if (!d) return;
    char (*names)[32] = heap_caps_malloc(RECOVER_MAX * sizeof *names, MALLOC_CAP_SPIRAM);
    if (!names) { closedir(d); return; }
    int count = 0;
    struct dirent *e;
    while ((e = readdir(d)) && count < RECOVER_MAX) {
        if (strlen(e->d_name) < sizeof names[0] && (has_ext(e->d_name, ".m4a") || has_ext(e->d_name, ".opus") || has_ext(e->d_name, ".wav") || has_ext(e->d_name, ".flac") || has_ext(e->d_name, ".mp3")))
            strcpy(names[count++], e->d_name);
    }
    closedir(d);

    uint16_t tape = s_tape_no;
    for (int i = 0; i < count; i++) {
        char path[128], side[136];
        bool opus = has_ext(names[i], ".opus"), wav = has_ext(names[i], ".wav"), flac = has_ext(names[i], ".flac"), mp3 = has_ext(names[i], ".mp3");
        snprintf(path, sizeof path, "%s/%s", TD_REC_DIR, names[i]);
        tag_rec_t tr = { 0 };
        snprintf(side, sizeof side, "%s.tag", path);
        FILE *f = fopen(side, "rb");
        if (f) { if (fread(&tr, 1, sizeof tr, f) != sizeof tr || tr.magic != TAG_MAGIC) memset(&tr, 0, sizeof tr); fclose(f); }
#define ENDED(a) (a)[sizeof(a) - 1] = 0            /* whatever the card says */
        ENDED(tr.meta.title); ENDED(tr.meta.artist); ENDED(tr.meta.album); ENDED(tr.meta.genre); ENDED(tr.source); ENDED(tr.url);
#undef ENDED

        names_t n;
        if (tr.tape_no) s_tape_no = tr.tape_no;
        make_names(&tr.meta, &n);
        uint32_t dur = 0;
        const bool phone = !tr.url[0] && !wav && !flac && !mp3 && strcmp(tr.meta.genre, "Field Recording");
        const unsigned no = phone ? free_spot(&n) : 0;
        rec_tags_t tags = { .title = n.title, .artist = n.artist, .album = n.album, .genre = tr.meta.genre,
                            .encoder = FW_NAME, .comment = "Recovered after power loss", .source = tr.source, .url = tr.url,
                            .from = media_from_word(tr.url[0] ? FROM_RADIO : wav || flac || !strcmp(tr.meta.genre, "Field Recording") ? FROM_LIVE : FROM_BLUETOOTH),
                            .track_no = (uint16_t)no, .partial = true };
        int rc;
        if (opus) {
            rc = oo_recover(path, &tags, &dur);
        } else if (wav) {
            rc = wav_recover(path, &tags, &dur);
        } else if (flac) {
            rc = flac_recover(path, &tags, &dur);
        } else if (mp3) {
            rc = mp3w_recover(path, &tags, &dur);
        } else {
            snprintf(side, sizeof side, "%s.idx", path);
            rc = rf_exists(side) ? m4a_recover(path, &tags, &dur) : 0;   /* no journal = closed cleanly */
        }
        if (rc != 0) {
            ESP_LOGW(TAG, "could not recover %s; leaving it in .rec", path);
            continue;
        }
        ESP_LOGI(TAG, "recovered %s (%" PRIu32 " s)", path, dur / 1000);
        file_into_library(path, opus ? "opus" : wav ? "wav" : flac ? "flac" : mp3 ? "mp3" : "m4a", &n, no, NULL, 0, dur, 0, true);
        if (!rf_exists(path)) remove_tag_sidecar(path);
    }
    heap_caps_free(names);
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
    if (rf_playlists_repair(TD_TAPE_DIR)) ESP_LOGW(TAG, "a playlist was being rewritten when the power went: saved");
    recover_pending();
    return ESP_OK;
}

void recorder_new_tape(void)
{
    s_tape_no = nvs_tape(true);
    ESP_LOGI(TAG, "new tape: Tape %02u", (unsigned)s_tape_no);
}

static void set_mic_format(rec_input_t input, const wav_fmt_t *wav)
{
    const bool voice = input == REC_IN_VOICE;
    s_wav = wav ? *wav : (wav_fmt_t){ 0 };
    s_codec = (td_codec_info_t){ .codec = TD_CODEC_MIC, .sample_rate = voice ? OO_RATE / 3 : OO_RATE, .channels = voice ? 1 : 2, .bits_per_sample = 16 };
}

static bool same_format(const wav_fmt_t *a, const wav_fmt_t *w)
{
    const wav_fmt_t none = { 0 }, *b = w ? w : &none;
    return a->rate == b->rate && a->channels == b->channels && a->bits == b->bits && a->is_float == b->is_float;
}

void recorder_unready(void)
{
    if (s_in != IN_READY) return;
    s_in = IN_OFF;
    nobody_in();
    forget();
}

void recorder_ready(rec_input_t input, const wav_fmt_t *wav, unsigned ms)
{
    recorder_unready();
    if (!s_rb || s_running || s_alive || !ms || input == REC_IN_PHONE || input == REC_IN_RADIO) return;
    set_mic_format(input, wav);
    s_pre_input = input;
    s_pre_rate = s_wav.rate ? s_wav.rate * (uint32_t)wav_frame_bytes(&s_wav) : s_codec.sample_rate * s_codec.channels * (uint32_t)sizeof(int16_t);
    const uint64_t want = (uint64_t)s_pre_rate * ms / 1000;
    s_pre_max = want < PRE_BYTES ? (size_t)want : PRE_BYTES;
    s_pre_at = xTaskGetTickCount();
    s_in = IN_READY;
}

uint32_t recorder_ready_ms(void) { return s_pre_ms; }

esp_err_t recorder_start(rec_input_t input, const wav_fmt_t *wav, bool flac)
{
    if (s_running) return ESP_OK;
    if (!s_rb) return ESP_ERR_INVALID_STATE;   /* no SD card */
    if (s_alive) { ESP_LOGE(TAG, "still busy with the last recording"); return ESP_ERR_INVALID_STATE; }   /* the card has hung */
    xSemaphoreTake(s_done, 0);                 /* one that came too late for recorder_stop */

    /* the last seconds are in the buffer already, and more is being added while we are here */
    const bool ready = s_in == IN_READY && s_pre_input == input && same_format(&s_wav, wav) && !stale();
    if (!ready) recorder_unready();
    memset(&s_cur, 0, sizeof s_cur);
    s_flac = flac && wav && flac_can(wav);
    s_radio = input == REC_IN_RADIO;
    s_split = app_settings()->auto_split_tracks;
    if (s_radio) { s_wav = (wav_fmt_t){ 0 }; s_codec = (td_codec_info_t){ .codec = TD_CODEC_UNKNOWN }; }
    else if (input != REC_IN_PHONE && !ready) set_mic_format(input, wav);
    xSemaphoreTake(s_cache_lock, portMAX_DELAY);
    if (input == REC_IN_PHONE) {
        s_wav = (wav_fmt_t){ 0 };
        s_codec = s_codec_latest;
        s_cur.meta = s_last_meta;
        s_cur.art = dup_art(s_last_art, s_last_art_len);
        s_cur.art_len = s_cur.art ? s_last_art_len : 0;
        s_cur.partial = s_last_pos_ms > PARTIAL_AFTER_MS;   /* joined mid-song */
    }
    xSemaphoreGive(s_cache_lock);

    s_session_ms = s_track_ms = s_dropped = 0;
    s_session_samples48 = 0;
    s_m4a_session_aus = 0;
    s_mp3_session_us = 0;
    s_space0 = 0;
    s_space_at = xTaskGetTickCount();
    s_low_said = false;
    s_note_sent = s_sd_failed = false;
    s_split_countdown = -1;
    s_paused = false;
    s_in = IN_TAPE;                            /* nothing is dropped from the front any more … */
    nobody_in();                               /* … not even by a push that began before that */
    if (s_radio) { s_cur.partial = true; s_radio_no++; }                   /* joined mid-song, as a rule */
    else if (input != REC_IN_PHONE) mic_meta(&s_cur.meta, s_pre_ms);
    s_pre_bytes = 0;
    s_pre_ms = 0;
    s_running = s_alive = true;
    /* Its 32 KB of stack come from PSRAM when the chip's own memory is short: with Bluetooth up on the
     * ESP32-S31 30 KB were free, the task could not be made and nothing was recorded ("cannot record"). */
    s_stack_caps = heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL) > REC_STACK + 64 * 1024 ? MALLOC_CAP_INTERNAL : MALLOC_CAP_SPIRAM;
    if (xTaskCreatePinnedToCoreWithCaps(rec_task, "rec", REC_STACK, NULL, 10, &s_task, 1, s_stack_caps | MALLOC_CAP_8BIT) != pdPASS) {
        s_running = s_alive = false;
        s_in = IN_OFF;
        nobody_in();
        size_t sz;
        for (void *it; (it = xRingbufferReceive(s_rb, &sz, 0)); ) vRingbufferReturnItem(s_rb, it);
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
    s_in = IN_OFF;
    nobody_in();
    s_running = false;
    if (xSemaphoreTake(s_done, pdMS_TO_TICKS(15000)) != pdTRUE) ESP_LOGE(TAG, "recorder did not stop in time");
    td_post(TD_EVT_REC_STOPPED, NULL, 0);
}

uint32_t recorder_elapsed_ms(void) { return s_session_ms; }
uint32_t recorder_track_ms(void)   { return s_track_ms; }
uint16_t recorder_tape_no(void)    { return s_tape_no; }
uint16_t recorder_saved_count(void) { return s_saved; }
