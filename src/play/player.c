#include "app/psram.h"
#include "play/player.h"
#include "play/ahead.h"
#include "app/disk.h"
#include "play/play_queue.h"
#include "audio/vu.h"
#include "play/decoder.h"
#include "play/wind.h"
#include "audio/spk_out.h"
#include "audio/usb_spk.h"
#include "lib/cover.h"
#include "lib/thumbs.h"
#include "lib/library.h"
#include "bt/bt_source.h"
#include "bt/bt_avrc_play.h"
#include "soundkit/resample.h"
#include "rec/recorder.h"      /* TD_LIB_DIR */
#include "radio/radio.h"
#include "server/decks.h"
#include "app/app_state.h"
#include "app/app_events.h"
#include "encoder/impl/esp_sbc_enc.h"
#include "encoder/impl/esp_aac_enc.h"
#include "esp_heap_caps.h"
#include "freertos/idf_additions.h"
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

#define FADE_MS        30       /* another song with a key: the old one goes on under the new one this long */
#define FADE_IN_MS     5
#define ART_LATEST_US  300000
#define LEAD_US        120000   /* keep this much audio queued ahead of real time in the stack */
#ifndef SPK_LEAD_US             /* the iPhone app has more, see ios/lib.sh */
#define SPK_LEAD_US    70000    /* the board's own speaker: 100 ms fit, and sliders answer sooner */
#endif
#define USB_LEAD_US    100000   /* a USB one: 100 ms fit too, and another 20 or 30 are on the way */
#define FRAME_MAX      MEDIA_FRAME_MAX
#define FIFO_FRAMES    16384    /* PCM FIFO, at 48 kHz: 120 ms of a decoder's sound have to fit in one go */
#define POS_EVERY_MS   1000

#include <stdatomic.h>
#include "play/vocals.h"
static _Atomic uint32_t s_looks = QUEUE_NONE;     /* the row asked for with player_look and not read yet */
typedef enum { C_PLAY, C_PAUSE, C_RESUME, C_TOGGLE, C_STOP, C_NEXT, C_PREV, C_WIND, C_SHUFFLE, C_JUMP, C_RADIO, C_ART, C_COVER, C_CHANGE, C_AGAIN, C_LOOK, C_SEEK } cmd_kind_t;
/* picks: C_PLAY and C_CHANGE, owned; NULL = the library. C_JUMP: arg = place in the queue, n = the song seen there */
typedef struct { cmd_kind_t kind; int32_t arg; pick_t *picks; uint32_t n, start_ms; station_t *st; } cmd_t;       /* st: C_RADIO, owned */

/* everything about the track being read (which, in transcode mode, is what is heard
 * give or take one encoder frame) */
typedef struct {
    media_reader_t *r;
    media_info_t    mi;
    lib_track_t     t;
    bool            net;           /* it comes from a music server, by way of the tuner; r is NULL */
    bool            made;          /* … which makes an MP3 of it, as it can't be had or played as it is */
    bool            wait;          /* its file is still coming from another Tape Deck (server/decks.h); r is NULL */
    decks_early_t  *early;         /* the same, but enough of it is there to play. r's, as long as that is open */
    bool            dry;           /* early: not enough any more, so it waits */
    bool            pass;          /* AAC passthrough */
    uint32_t        rate;          /* what the three below are counted in: AAC+ turns out to have twice as much */
    uint64_t        in_samples;    /* samples consumed from this track (after trim) */
    uint64_t        skip;          /* decoded samples still to drop (Opus and MP3: encoder delay, seek run-up) */
    uint64_t        end;           /* total samples to output (0 = unknown) */
} track_t;

static QueueHandle_t s_cmds;
static TaskHandle_t  s_task;

static bool      s_anew;                      /* C_PLAY: said with the song that comes of it */
static bool      s_leaves;                    /* the song that plays is off the list: gone once another one plays */
static bool      s_shuffle;                   /* how the queue (play_queue.c) was made */
static uint32_t  s_seed;                      /* of that shuffle: songs that come later find their places by it */
static bool change_queue(void);

/* state, written only by the player task */
static _Atomic td_play_state_t s_state = TD_PLAY_STOPPED;
static track_t   s_cur;
static _Atomic uint32_t s_pos_ms;

static _Atomic uint32_t s_cur_id = 0xFFFFFFFFu;
static pick_t  *s_list;                       /* what is being played: said, not listed (lib/pick.h); NULL = the library */
static uint32_t s_nlist;
static uint32_t  s_last_pos_post;

/* decode */
static decoder_t  s_dec;
static rs_t      *s_rs;   static uint32_t s_rs_in;      /* resampler and its input rate */
static int16_t   *s_rs_out; static size_t s_rs_out_cap;    /* samples */

/* channels: file -> mid -> output. One of the two does nothing unless there are effects in between. */
static cm_map_t   s_in_map, s_mid_map, s_out_map;
static cm_t      *s_cm_in, *s_cm_out;
static bool       s_planned;                                /* they are for the maps above */
static int16_t   *s_mix; static size_t s_mix_cap;           /* samples */

/* radio */
#define RADIO_FIRST_MS 2000                  /* so much is there before it begins, … */
#define RADIO_AGAIN_MS 5000                  /* … and after it had to stop for lack of it */
static _Atomic bool s_radio;
static bool         s_radio_go;              /* enough is there */
static uint32_t     s_radio_need, s_radio_tape;          /* the tape it was last told about: recorder_radio() */
static radio_song_t s_song;
static air_fmt_t    s_air;                   /* .rate 0: nothing came yet */

/* a song of a music server: s_cur.net. It shares s_radio_go and s_radio_need */
#define NET_AHEAD_MS 20000                   /* so long before a song of the card ends, the next is asked for */
static uint32_t     s_net_next = LIB_NONE;   /* the tuner has been told to go on with this one */
static bool         s_net_fresh;             /* nothing of s_cur has been taken yet */
static bool         s_net_busy;              /* the tuner still has something of an earlier song, or of s_cur */
static uint8_t      s_net_bad;               /* songs in a row that couldn't be had */
static uint32_t     s_net_at;                /* paused: the file goes on at this byte */
static int64_t      s_art_due;               /* its cover is to be read: once enough sound is on its way, or at this time. 0: no */
static _Atomic bool s_art_later;             /* it has no cover, so far */

static _Atomic bool s_file;                  /* the song that plays is read from a file, so it can be wound */
static _Atomic bool s_stems;                 /* it has the voice apart */
static uint32_t     s_lent_for = LIB_NONE;   /* the song during which the next one was asked for */
static uint8_t      s_lent_bad;              /* songs in a row that no other Tape Deck gave out */

/* winding */
static wind_t         s_wind;
static _Atomic int8_t s_wind_dir, s_wind_want;           /* what it does; what the key says, so that letting go is never missed */
static bool           s_wind_paused;                     /* it was, and will be again */
static uint32_t       s_wind_from;                       /* where in the song */

/* output */
static void      *s_enc;
static td_codec_t s_enc_codec;
static int        s_enc_in_bytes, s_enc_out_bytes;
static uint32_t   s_enc_frame_samples;
static uint8_t   *s_enc_out;
static uint8_t   *s_pkt; static size_t s_pkt_len; static uint16_t s_pkt_frames;
static int16_t   *s_fifo; static size_t s_fifo_n;        /* frames in FIFO */
static size_t     s_fifo_cap = FIFO_FRAMES;             /* more for USB speakers with higher rates */
static uint8_t    s_fifo_ch;                             /* it has room for */
static int16_t   *s_tail; static size_t s_tail_cap;      /* what the last song would have gone on with */
static size_t     s_tail_n, s_mix_at, s_mix_n;           /* frames of it; how far the change is, and how long it takes: 0 = none */
static int16_t   *s_back; static size_t s_back_cap;      /* what was still waiting at the speaker */
static bool       s_swap;                                /* the last song still waits there: once enough of the next is decoded, it takes its place */
static bool       s_quiet;                               /* decoding for s_tail: not for the meter */
static bool       s_have_enc;                            /* the output is set up */
static uint8_t   *s_frame;                               /* compressed input frame */
static uint32_t   s_rtp_ts;
static int64_t    s_t0_us; static uint64_t s_sent_us;    /* pacing */
static uint32_t   s_out_rate; static uint8_t s_out_ch;
static bool       s_local;                               /* to the board's own speaker or a USB one: PCM, no encoder */
static uint32_t s_pass_most;                 /* ms: see "the sound ran dry" */
static _Atomic int32_t s_lead_ms = INT32_MAX;           /* see player_lead_ms */
static _Atomic uint32_t s_heard_ms;

/* effects, set from the workbench screen */
static portMUX_TYPE s_fx_mux = portMUX_INITIALIZER_UNLOCKED;
static fx_params_t  s_fx_want;
static _Atomic bool s_fx_want_on;
static _Atomic uint32_t s_fx_gen;
static uint32_t     s_fx_seen;
static fx_params_t  s_fx_now;
static fx_t        *s_fx; static uint32_t s_fx_rate; static uint8_t s_fx_ch;
static bool         s_fx_on;

/* The voice, turned down: a file that has it apart does it in its decoder. A song that has a copy like that goes over into the copy. In the
 * apps the voice of every other song is found while it plays, last thing before the effects: there the rate is always the same, and the
 * sound goes on from one song to the next */
static _Atomic uint8_t s_voice = 100;        /* the fader */
static _Atomic uint32_t s_copy = LIB_NONE;   /* of the song that plays, on this card */
static _Atomic uint32_t s_copy_on = LIB_NONE;            /* it is the file that is open */
typedef enum { VOX_NONE, VOX_BUSY, VOX_HERE, VOX_CANT } vox_state_t;
static _Atomic vox_state_t s_vox_state;      /* BUSY: vox_task has the two below */
static vocals_t *s_vox; static uint32_t s_vox_rate;
static bool      s_live;                     /* the sound goes through it */
static uint32_t  s_live_held;                /* frames that are in there */
static float     s_live_hushed;
static bool      s_mix_same;                 /* what fades in is the same sound as what fades out */
static int64_t   s_live_last;                /* when it was last needed */
static int16_t  *s_live_voice; static size_t s_live_voice_cap;
#define VOX_KEEP_US 60000000                 /* 110 MB: not for longer than that */

/* ---- where it goes: a Bluetooth speaker, a USB one, or the one on the board ------------ */
static const bt_src_link_t k_spk = { .codec = TD_CODEC_UNKNOWN, .sample_rate = SPK_RATE, .channels = 2 };
static bt_src_link_t s_usb = { .codec = TD_CODEC_UNKNOWN };                /* filled in once it runs */
static const bt_src_link_t *out_link(void) { return usb_spk_selected() ? &s_usb : spk_out_selected() ? &k_spk : bt_source_link(); }
static bool out_streaming(void) { return usb_spk_selected() ? usb_spk_running() : spk_out_selected() ? spk_out_running() : bt_source_streaming(); }
static bool out_connected(void) { return usb_spk_selected() ? usb_spk_ready() : spk_out_selected() || bt_source_connected(); }
static bool s_reads_tape;                   /* the songs of the tape are gone through right now: see play_on */
static bool s_restarted;                    /* the next sound goes to an output that may be another than before */
static void out_start(void) { s_restarted = true; if (usb_spk_selected()) usb_spk_start(); else if (spk_out_selected()) spk_out_start(); else bt_source_stream_start(); }
static void out_stop(void) { usb_spk_stop(); spk_out_stop(); bt_source_stream_stop(); }
bool player_can_start(void) { return out_connected(); }

static void *ps_malloc(size_t n) { return heap_caps_malloc(n, MALLOC_CAP_SPIRAM); }

/* how long until audio produced now comes out of the speaker: what is queued ahead of
 * real time plus the speaker's own delay */
#ifdef TD_ON_A_MAC
uint32_t mac_out_delay_ms(void);            /* it may be a Bluetooth headset */
#define LOCAL_DELAY_MS mac_out_delay_ms()
#else
#define LOCAL_DELAY_MS 30
#endif
#define SPEAKER_DELAY_MS (s_local ? LOCAL_DELAY_MS : bt_source_delay_ms())
/* A USB speaker has a clock of its own, so what waits for it is counted; the others keep time with us. */
static int64_t ahead_us(void)
{
    if (usb_spk_selected()) return usb_spk_queued_us();
    return s_t0_us ? (int64_t)s_sent_us - (esp_timer_get_time() - s_t0_us) : 0;
}

static uint32_t heard_in_ms(void)
{
    const int64_t ahead = ahead_us();
    return (uint32_t)((ahead > 0 ? ahead / 1000 : 0) + SPEAKER_DELAY_MS +
                      (s_out_rate ? (s_fifo_n + s_live_held) * 1000 / s_out_rate : 0));
}

static void post_state(td_play_state_t st)
{
    if (s_state == st) return;
    s_state = st;
    td_post(TD_EVT_PLAYBACK_STATE, &st, sizeof st);
    bt_avrc_play_set_status(st, s_pos_ms);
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
        /* The encoder's access units are not all alike: at 80 % of the room one in eight was larger than
         * the link takes (seen with a speaker of MTU 666: 516 bytes on average, up to 650 and more) and was
         * left out, which is heard as dropouts and as a speaker that changes its speed. At 60 % the average
         * is 390 bytes and one of 1.6 times that still fits. */
        uint32_t br = room * 6 / 10;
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
    if (s_radio) return false;
    if (l->codec != TD_CODEC_AAC || mi->fmt != MF_M4A || s_fx_on) return false;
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
    char in[20];
    int k = snprintf(in, sizeof in, "%s%s", t->net ? "\xEF\x87\xAB " : "", t->mi.fmt == MF_OPUS ? "Opus" : t->mi.fmt == MF_MP3 ? "MP3" : t->mi.fmt == MF_WAV ? "WAV" : t->mi.fmt == MF_AIFF ? "AIFF" : t->mi.fmt == MF_FLAC ? "FLAC" : t->mi.fmt == MF_SCAPE ? "Synth" : t->mi.fmt == MF_ALAC ? "ALAC" : t->mi.fmt == MF_VORBIS ? "Vorbis" : t->mi.fmt == MF_WMA ? "WMA" : "AAC");
    if (t->mi.channels > 2) { in[k++] = ' '; cm_name(&t->mi.map, in + k, sizeof in - (size_t)k); }
    const char *o = l->codec == TD_CODEC_AAC ? "AAC" : "SBC";
    if (l == &k_spk) snprintf(out, cap, "%s \xE2\x86\x92 this device", in);
    else if (l == &s_usb) snprintf(out, cap, "%s \xE2\x86\x92 USB", in);
    else if (t->pass) snprintf(out, cap, "AAC passthrough \xE2\x9C\x93");
    else snprintf(out, cap, "%s \xE2\x86\x92 %s %u kHz", in, o, (unsigned)(l->sample_rate / 1000));
}

static void find_art(const lib_track_t *t)
{
    uint8_t *img = NULL;
    size_t len = 0;
    bt_avrc_play_set_art_path(t ? t->path : "");           /* for the album's thumb.jpg */
    s_art_later = t && cover_find(t, &img, &len) != COVER_HERE;
    bt_avrc_play_set_art(img, len, t ? t->id : LIB_NONE);                 /* copies what it needs */
    if (img && library_lent(t->id)) thumbs_offer(t->id, img, len);        /* the group may send it much later */
    if (img) {
        td_cover_art_t a = { .jpeg = img, .len = len, .is_thumbnail = false };
        if (td_post(TD_EVT_PLAYBACK_ART, &a, sizeof a) != ESP_OK) free(img);   /* receiver owns it */
    } else {
        td_cover_art_t a = { 0 };
        td_post(TD_EVT_PLAYBACK_ART, &a, sizeof a);
    }
}

#if defined(ESP_PLATFORM) && !defined(TD_APP)
/* On a board a cover takes a quarter of a second to find and read, and 70 ms of sound are on their way to its speaker: every song
 * stuttered once as it began. The task of the small covers (thumbs.c) does it, before those. Only the last one asked for counts */
typedef struct { bool none; lib_track_t t; } art_want_t;
static _Atomic(art_want_t *) s_art_want;
static void art_now(void)
{
    art_want_t *w = atomic_exchange(&s_art_want, NULL);
    if (w) find_art(w->none ? NULL : &w->t);
    free(w);
}
static void load_art(const lib_track_t *t)
{
    s_art_due = 0;
    art_want_t *w = ps_malloc(sizeof *w);
    if (!w) { find_art(t); return; }
    w->none = !t;
    if (t) w->t = *t;
    s_art_later = t != NULL;                       /* until it is found: one that comes meanwhile is looked for again */
    free(atomic_exchange(&s_art_want, w));
    if (!thumbs_first(art_now)) art_now();         /* no card, no such task */
}
#else
static void load_art(const lib_track_t *t) { s_art_due = 0; find_art(t); }
#endif

static void close_track(void)
{
    mr_close(s_cur.r);
    s_file = s_stems = false;
    s_cur_id = 0xFFFFFFFFu;
    s_copy = s_copy_on = LIB_NONE;
    memset(&s_cur, 0, sizeof s_cur);
}

/* ---- songs of a music server ---- */
static bool net_file(const lib_track_t *t, bool made, uint32_t from_ms, uint32_t at, radio_file_t *f)
{
    const char *id = strrchr(t->path, '/');
    *f = (radio_file_t){ .fmt = made ? MF_UNKNOWN : t->format, .from_ms = from_ms, .size = t->size, .at = at };
    return id && strlcpy(f->id, id + 1, sizeof f->id) < sizeof f->id;
}

/* at: the byte that is at from_ms, 0: about there will do */
static bool net_tune(uint32_t from_ms, uint32_t at)
{
    static radio_file_t f;
    static lib_track_t t IN_PSRAM;
    if (s_copy_on != LIB_NONE && !library_get(s_copy_on, &t)) return false;
    if (!net_file(s_copy_on != LIB_NONE ? &t : &s_cur.t, s_cur.made, from_ms, at, &f)) return false;
    s_net_next = LIB_NONE;
    s_net_fresh = true;
    s_net_at = at;
    s_radio_go = false;
    s_radio_need = RADIO_FIRST_MS;
    if (s_state == TD_PLAY_PAUSED) return true;               /* C_RESUME does it */
    s_net_busy = true;
    radio_play(&f);
    return true;
}

/* The song's copy with the voice apart, if its file is on this card; or the music server's, of a song that comes from there too. The apps
 * don't need that one: they find the voice themselves, and nobody waits for another file */
static uint32_t copy_of(uint32_t id)
{
    const uint32_t k = library_karaoke(id);
    if (k == LIB_NONE || !library_served(k)) return k;
    return !vocals_here() && k != id && library_served(id) && !library_lent(id) ? k : LIB_NONE;
}

/* The server's copy can't be had, or hasn't got the voice apart: the song itself, then */
static bool copy_left(void)
{
    if (!s_cur.net || s_copy_on == LIB_NONE) return false;
    s_copy = s_copy_on = LIB_NONE;
    s_cur.made = s_cur.mi.stems = s_stems = false;
    return net_tune(s_pos_ms, 0);
}

static bool           s_any;                   /* also those of a Tape Deck that isn't here now */
static uint32_t       s_asked = LIB_NONE;      /* the file that was asked for: it plays, not a better one of the same song */
/* Only a Tape Deck that isn't here now has it: gone past, without trying. Who is here is known at once, without the card */
static bool away(uint32_t id) { return !s_any && library_lent(id) && !decks_reach(id) && library_elsewhere(id) == LIB_NONE; }
/* The one that will play after this one; of many that aren't here only the first few are looked at */
static uint32_t next_song(void)
{
    uint32_t p = queue_next(app_settings()->repeat, false), id = p == QUEUE_NONE ? LIB_NONE : queue_fetch(p);
    for (int i = 0; i < 16 && id != LIB_NONE && away(id); i++) id = ++p < queue_len() ? queue_fetch(p) : LIB_NONE;
    return id != LIB_NONE && away(id) ? LIB_NONE : id;
}

/* The next song, while this one still plays: then there is no gap */
static void net_ahead(void)
{
    if (s_radio || s_net_next != LIB_NONE || (s_cur.net ? radio_state() != RADIO_DONE : !s_cur.mi.duration_ms || s_pos_ms + NET_AHEAD_MS < s_cur.mi.duration_ms)) return;
    uint32_t id = next_song();
    static uint32_t of = LIB_NONE, now = LIB_NONE, copy = LIB_NONE;      /* looked up on the card: once, not with every piece of the last 20 seconds */
    if (s_voice < 100 && (of != id || now != s_cur.t.id)) { copy = id != LIB_NONE ? copy_of(id) : LIB_NONE; of = id; now = s_cur.t.id; }
    if (s_voice < 100 && copy != LIB_NONE) id = copy;                          /* if that is a file it isn't the tuner's */
    static lib_track_t t IN_PSRAM;
    static radio_file_t f;
    if (!library_served(id) || library_lent(id) || !library_get(id, &t) || !net_file(&t, false, 0, 0, &f)) return;
    if (s_cur.net) { if (!radio_follow(&f)) return; }
    else radio_play(&f);
    s_net_next = id;
}

static void net_off(void)
{
    s_net_next = LIB_NONE;
    s_net_busy = false;
    radio_off();
}

/* A song that is still coming: this much has to be there beyond what has been read, or reading would have to wait */
#define EARLY_LOW (64u * 1024)
#ifndef TD_APP
static uint32_t s_early_not = LIB_NONE;      /* this one can't be read so */
#endif
static bool early_short(void)
{
#ifndef TD_APP
    const uint64_t have = s_cur.early ? decks_early_have(s_cur.early) : 0;
    return s_cur.early && have != decks_early_file.size(s_cur.early) && (have == DECKS_LOST || have < ahead_at() + EARLY_LOW);
#else
    return false;
#endif
}
static bool has_track(void) { return s_cur.r || s_cur.net || s_cur.wait; }

/* The next one, if another Tape Deck has it: early, as all of its file has to be here. Again near the end, the queue may have changed */
static void lent_ahead(void)
{
    const uint32_t all = s_cur.mi.duration_ms;
    const uint32_t mark = s_cur.t.id * 2 + (all && s_pos_ms + 2 * NET_AHEAD_MS > all);
    if (s_radio || s_lent_for == mark || s_pos_ms < 2000) return;
    s_lent_for = mark;
    decks_want(s_cur.t.id, next_song());
}

static void tail_out(void);

/* On a deck the card is shared with much that reads and writes it */
static media_reader_t *song_open(const char *path, media_info_t *mi)
{
#ifndef TD_APP
    bf_t *f = ahead_open(path);
    return f ? mr_open_from(f, media_fmt_from_path(path), mi) : NULL;
#else
    return mr_open(path, mi);
#endif
}
static bool early_ready(uint32_t ms)
{
#ifndef TD_APP
    return s_cur.t.id != s_early_not && decks_early_ready(s_cur.t.id, ms);
#else
    (void)ms;
    return false;                                             /* a phone or a Mac has the whole file in a moment */
#endif
}
static bool open_early(void)
{
#ifndef TD_APP
    media_fmt_t fmt;
    decks_early_t *e = early_ready(0) ? decks_early(s_cur.t.id, &fmt) : NULL;
    if (!e) return false;
    decks_early_tell(ahead_more);
    const uint32_t id = s_cur.t.id;
    bf_t *f = ahead_early(&decks_early_file, e, decks_early_have);
    s_cur.r = f ? mr_open_from(f, fmt, &s_cur.mi) : NULL;
    if (!s_cur.r) { s_early_not = id; s_cur.mi = (media_info_t){ 0 }; return false; }
    s_cur.early = e;
    ESP_LOGI(TAG, "it begins with %u of %u KB", (unsigned)(decks_early_have(e) / 1024), (unsigned)(decks_early_file.size(e) / 1024));
    if (!s_cur.mi.duration_ms) s_cur.mi.duration_ms = s_cur.t.duration_ms;
#endif
    return s_cur.r != NULL;
}
static bool open_copy(void)
{
    static lib_track_t t IN_PSRAM;
    if (s_copy == LIB_NONE || library_served(s_copy)) return false;
    s_copy_on = s_copy;                                       /* said before looking, as s_cur_id is */
    if (library_get(s_copy, &t) && (s_cur.r = song_open(t.path, &s_cur.mi)) && s_cur.mi.stems) { net_off(); return true; }
    mr_close(s_cur.r);
    s_cur.r = NULL;
    s_cur.mi = (media_info_t){ 0 };
    s_copy = s_copy_on = LIB_NONE;
    return false;
}

/* opens queue entry qpos; false if unreadable */
static bool open_track(uint32_t qpos, bool announce)
{
    close_track();
    uint32_t id = queue_fetch(qpos), qlen = queue_len();
    if (id == QUEUE_NONE) return false;
    if (library_lent(id) && !decks_reach(id)) {               /* the music server's, perhaps; else a deck may have to be woken */
        const uint32_t other = library_elsewhere(id);
        if (other != LIB_NONE) queue_be(qpos, id = other);
    }
    /* said before looking: a workbench job takes a song out of the library, then checks that it isn't
     * this one, then deletes the file */
    s_cur_id = id;
    if (!library_get(id, &s_cur.t)) { close_track(); return false; }
    s_copy = copy_of(id);
    if (s_voice < 100 && open_copy()) { }
    else if (s_cur.t.served && !library_lent(id)) {
        s_cur.net = true;
        if (s_voice < 100) s_copy_on = s_copy;                /* the server's: no other is left here */
        /* what it really is shows when it comes */
        s_cur.mi = (media_info_t){ .fmt = s_cur.t.format ? (media_fmt_t)s_cur.t.format : MF_MP3, .sample_rate = 44100, .channels = 2, .file_channels = 2, .duration_ms = s_cur.t.duration_ms };
        cm_default(&s_cur.mi.map, 2);
        if (s_net_next == (s_copy_on != LIB_NONE ? s_copy_on : id) && !s_net_busy) {                /* it is on its way already */
            s_net_next = LIB_NONE;
            s_net_at = 0;
            s_net_fresh = s_net_busy = true;
            s_radio_go = radio_enough(RADIO_AGAIN_MS / 10) || radio_state() == RADIO_DONE;
            s_radio_need = RADIO_FIRST_MS;
        }
        else if (!net_tune(0, 0)) { close_track(); return false; }
    } else if (s_cur.t.served) {
        char file[DECKS_PATH];
        net_off();
        s_lent_for = LIB_NONE;
        decks_want(id, LIB_NONE);
        const decks_song_t is = decks_song(id, file);
        if (is == DECKS_HERE) s_cur.r = song_open(file, &s_cur.mi); else if (is == DECKS_COMING) open_early();
        if (!s_cur.r) {
            /* the loop opens it once it is here, or says that it can't be had */
            s_cur.wait = true;
            s_cur.mi = (media_info_t){ .fmt = (media_fmt_t)s_cur.t.format, .sample_rate = 44100, .channels = 2, .file_channels = 2, .duration_ms = s_cur.t.duration_ms };
            cm_default(&s_cur.mi.map, 2);
        }
    } else {
        net_off();
        s_cur.r = song_open(s_cur.t.path, &s_cur.mi);
    }
    if (!has_track()) { ESP_LOGW(TAG, "can't read %s", s_cur.t.path); close_track(); return false; }
    if (!media_playable(&s_cur.mi)) {
        td_cant_play_t no = { .channels = s_cur.mi.channels, .locked = s_cur.mi.locked };
        strlcpy(no.title, s_cur.t.title, sizeof no.title);
        td_post(TD_EVT_PLAYBACK_CANT, &no, sizeof no);
        close_track();
        return false;
    }
    const bt_src_link_t *l = out_link();
    s_file = s_cur.r && !s_cur.early;                         /* until all of it is there it isn't wound */
    s_stems = s_cur.mi.stems;
    if (s_cur.r) s_lent_bad = 0;
    s_cur.pass = can_pass(&s_cur.mi, l);
    s_cur.skip = s_cur.mi.pre_skip;            /* 0 for AAC */
    s_cur.rate = s_cur.mi.sample_rate;
    s_cur.end = s_cur.mi.total_samples;        /* trims encoder padding at the end */
    if (s_cur.r && !s_cur.pass && !decoder_open(&s_dec, &s_cur.mi)) { close_track(); return false; }      /* without a reader: once it is known what it is */
    if (s_mix_n && (s_cur.net || s_cur.wait || s_cur.pass)) tail_out();      /* nothing to mix it with */
    queue_go(qpos);
    if (s_leaves && s_list) { s_leaves = !change_queue(); qpos = queue_pos(); qlen = queue_len(); }
    s_pos_ms = 0;
    s_last_pos_post = 0;
    if (announce) {
        td_now_playing_t np = { .id = s_cur.t.id, .anew = s_anew, .queue_pos = qpos, .queue_len = qlen,
                                .track_no = s_cur.t.track_no, .track_total = s_cur.t.track_total,
                                .duration_ms = s_cur.mi.duration_ms ? s_cur.mi.duration_ms : s_cur.t.duration_ms };
        strlcpy(np.title, s_cur.t.title, sizeof np.title);
        strlcpy(np.artist, s_cur.t.artist, sizeof np.artist);
        strlcpy(np.album, s_cur.t.album, sizeof np.album);
        strlcpy(np.genre, s_cur.t.genre, sizeof np.genre);
        route_name(np.route, sizeof np.route, &s_cur, l);
        ESP_LOGI(TAG, "[%u/%u] %s — %s (%s)", (unsigned)qpos + 1, (unsigned)qlen, np.artist, np.title, np.route);
        s_anew = false;
        td_post(TD_EVT_PLAYBACK_TRACK, &np, sizeof np);
        bt_avrc_play_set_track(&np);
        s_art_due = esp_timer_get_time() + ART_LATEST_US;
    }
    return true;
}


/* advance to the following playable track; false at the end of the queue */
static bool advance(bool user)
{
    for (uint32_t tries = 0; tries < queue_len(); tries++) {      /* as far as the tape is known, which grows with going on */
        uint32_t p = queue_next(app_settings()->repeat, user);
        if (p == QUEUE_NONE) return false;
        queue_go(p);
        if (away(queue_fetch(p))) {                           /* not "user": that would begin again at the end of the tape */
            if (app_settings()->repeat == REPEAT_ONE) user = true;
            continue;
        }
        if (open_track(p, true)) return true;
        user = true;                                          /* skip broken files */
    }
    return false;
}

/* ---- PCM path -------------------------------------------------------------------------- */
/* room for that many samples; what was in it is lost */
static bool grow(int16_t **b, size_t *cap, size_t need)
{
    if (need <= *cap) return true;
    free(*b);
    *b = ps_malloc(need * sizeof(int16_t));
    *cap = *b ? need : 0;
    return *b != NULL;
}

/* How the channels of what is coming in get to those of the output. Asked for every block, worked out
 * only when one of the two has changed. */
static void plan(uint8_t ch)
{
    cm_map_t odd;
    const cm_map_t *in = &s_cur.mi.map;
    if (in->n != ch) { cm_default(&odd, ch); in = &odd; }        /* the decoder knows better: mono AAC with a hidden stereo part */
    cm_map_t mid;
    if (s_fx) cm_default(&mid, s_fx_ch);
    else if (s_live) cm_default(&mid, 2);
    else mid = in->n <= s_out_map.n ? *in : s_out_map;           /* resample as few as possible */
    if (s_planned && cm_same(in, &s_in_map) && cm_same(&mid, &s_mid_map)) return;
    s_in_map = *in;
    s_mid_map = mid;
    cm_setup(s_cm_in, &s_in_map, &s_mid_map, s_dec.rate);
    cm_setup(s_cm_out, &s_mid_map, &s_out_map, s_out_rate);
    s_planned = true;
}

/* From one song to another: the old one, decoded already, fades out under the new one. So one decoder is enough. */
static void mix_tail(int16_t *b, size_t frames)
{
    const size_t in = s_out_rate / 1000 * FADE_IN_MS;
    for (; frames && s_mix_at < s_mix_n; frames--, s_mix_at++) {
        float up = s_mix_at < in ? (float)s_mix_at / (float)in : 1;
        float down = s_mix_at < s_tail_n ? 1 - (float)s_mix_at / (float)s_tail_n : 0;
        if (s_mix_same) up = 1 - down; else down *= down;
        const int16_t *old = s_tail + s_mix_at * s_out_ch;
        for (int c = 0; c < s_out_ch; c++, b++) {
            const float v = (float)*b * up + (down > 0 ? (float)old[c] * down : 0);
            *b = v > 32767 ? 32767 : v < -32768 ? -32768 : (int16_t)v;
        }
    }
    if (s_mix_at >= s_mix_n) s_mix_n = 0;
}

static void fifo_put(int16_t *pcm, size_t frames)
{
    if (s_fifo_n + frames > s_fifo_cap) {
        ESP_LOGW(TAG, "%u ms of sound don't fit: left out", (unsigned)((s_fifo_n + frames - s_fifo_cap) * 1000 / s_out_rate));
        frames = s_fifo_cap - s_fifo_n;
    }
    if (s_fx) fx_process(s_fx, pcm, frames);
    cm_run(s_cm_out, pcm, frames, s_fifo + s_fifo_n * s_out_ch);
    if (s_mix_n && !s_swap) mix_tail(s_fifo + s_fifo_n * s_out_ch, frames);
    s_fifo_n += frames;
}

/* ---- the voice of a song that hasn't got it apart ---- */
static void live_reset(void)                                 /* other sound follows */
{
    if (s_live && s_live_held) vocals_reset(s_vox);
    s_live_held = 0;
    s_live_hushed = stems_hush(s_voice);                     /* it begins as loud as it is to be */
}
static bool live_wanted(void) { return !s_radio && !s_cur.mi.stems && (s_voice < 100 || s_live_hushed > 0); }

static void live_push(int16_t *pcm, size_t frames)
{
    if (!grow(&s_live_voice, &s_live_voice_cap, frames * 2)) { s_live = false; s_live_held = 0; fifo_put(pcm, frames); return; }
    const size_t got = vocals_split(s_vox, pcm, frames, pcm, s_live_voice);
    s_live_held += (uint32_t)(frames - got);
    stems_mix(pcm, s_live_voice, 2, got, s_out_rate, stems_hush(s_voice), &s_live_hushed, pcm);
    if (got) fifo_put(pcm, got);
}
/* What is in there still comes out: as much silence goes in */
static void live_flush(void)
{
    static int16_t none[2 * 512];
    if (!s_live || !s_live_held) return;
    for (uint32_t left = vocals_late(s_vox), n; left; left -= n) {
        n = left < 512 ? left : 512;
        memset(none, 0, sizeof none);
        live_push(none, n);
        if (!s_live) return;
    }
    live_reset();
}

/* in the middle layout, at the output rate; may be changed */
static void fifo_push(int16_t *pcm, size_t frames)
{
    if (s_live && !s_wind_dir) {
        if (live_wanted()) { live_push(pcm, frames); return; }
        live_flush();
        s_live = false;
    }
    fifo_put(pcm, frames);
}

/* PCM at that rate → resample → FIFO */
static void to_fifo(int16_t *pcm, size_t frames, uint8_t ch, uint32_t rate)
{
    if (!s_cm_in->copy) {
        if (!grow(&s_mix, &s_mix_cap, frames * s_mid_map.n)) return;
        cm_run(s_cm_in, pcm, frames, s_mix);
        pcm = s_mix;
        ch = s_mid_map.n;
    }
    if (rate == s_out_rate) { fifo_push(pcm, frames); return; }
    if (!s_rs || s_rs_in != rate || rs_channels(s_rs) != ch) {
        rs_destroy(s_rs);
        s_rs = rs_create_rate(ch, rate, s_out_rate);
        s_rs_in = rate;
        if (!s_rs) { ESP_LOGE(TAG, "no resampler %lu -> %lu", (unsigned long)rate, (unsigned long)s_out_rate); return; }
    }
    const size_t most = rs_max_out_of(s_rs, frames);
    if (!grow(&s_rs_out, &s_rs_out_cap, most * ch)) return;
    fifo_push(s_rs_out, rs_process(s_rs, pcm, frames, s_rs_out, most));
}

/* decoded PCM at the decoder rate → trim → resample → FIFO */
static void pcm_in(int16_t *pcm, size_t frames, uint8_t ch)
{
    if (s_dec.rate != s_cur.rate) {
        if (s_cur.rate) { s_cur.in_samples = s_cur.in_samples * s_dec.rate / s_cur.rate; s_cur.end = s_cur.end * s_dec.rate / s_cur.rate; }
        s_cur.rate = s_dec.rate;
    }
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
    s_pos_ms = (uint32_t)(s_cur.in_samples * 1000 / s_dec.rate);
    to_fifo(pcm, frames, ch, s_dec.rate);
}

static void decoded(void *ctx, int16_t *pcm, size_t frames, uint8_t ch)
{
    (void)ctx;
    plan(ch);
    if (!s_quiet) vu_feed(pcm, frames, ch, s_dec.rate, heard_in_ms());
    pcm_in(pcm, frames, ch);
}

/* ---- sending ----------------------------------------------------------------------------- */
static bool send_packet(const uint8_t *data, size_t len, uint16_t frames, uint32_t samples)
{
    esp_err_t e = bt_source_send(data, len, frames, s_rtp_ts);
    s_rtp_ts += samples;
    s_sent_us += (uint64_t)samples * 1000000u / s_out_rate;   /* count it as played even if dropped */
    if (e == ESP_ERR_INVALID_SIZE) {                           /* too large for the link: left out, and that is heard */
        static uint32_t left_out;
        if (left_out++ % 50 == 0) ESP_LOGW(TAG, "a packet of %u bytes is too large for the speaker's link: left out (%u so far)", (unsigned)len, (unsigned)left_out);
    } else if (e != ESP_OK) ESP_LOGW(TAG, "send: %s", esp_err_to_name(e));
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
    if (s_local) {
        if (usb_spk_selected()) usb_spk_write(s_fifo, s_enc_frame_samples);
        else spk_out_write(s_fifo, s_enc_frame_samples);
        s_sent_us += (uint64_t)s_enc_frame_samples * 1000000u / s_out_rate;
        s_fifo_n -= s_enc_frame_samples;
        memmove(s_fifo, s_fifo + s_enc_frame_samples * s_out_ch, s_fifo_n * s_out_ch * sizeof(int16_t));
        return true;
    }
    esp_audio_enc_in_frame_t in = { .buffer = (uint8_t *)s_fifo, .len = (uint32_t)s_enc_in_bytes };
    esp_audio_enc_out_frame_t out = { .buffer = s_enc_out, .len = (uint32_t)s_enc_out_bytes };
    esp_audio_err_t rc = s_enc_codec == TD_CODEC_SBC ? esp_sbc_enc_process(s_enc, &in, &out)
                                                     : esp_aac_enc_process(s_enc, &in, &out);
    size_t used = s_enc_frame_samples;
    memmove(s_fifo, s_fifo + used * s_out_ch, (s_fifo_n - used) * s_out_ch * sizeof(int16_t));
    s_fifo_n -= used;
    if (rc != ESP_AUDIO_ERR_OK || !out.encoded_bytes) return true;
    const bt_src_link_t *l = out_link();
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

/* What waits at the speaker comes first, then what the decoder still had */
static void cross(size_t got)
{
    if (got > s_mix_n) got = s_mix_n;
    const size_t more = s_mix_n - got < s_tail_n ? s_mix_n - got : s_tail_n;
    memmove(s_tail + got * s_out_ch, s_tail, more * s_out_ch * sizeof(int16_t));
    memcpy(s_tail, s_back, got * s_out_ch * sizeof(int16_t));
    s_tail_n = got + more;
    mix_tail(s_fifo, s_fifo_n);
}
static void swap_in(void)
{
    s_swap = false;
    const size_t want = s_mix_n, room = s_out_rate * SPK_SWAP_MS / 1000, n = s_fifo_n < room ? s_fifo_n : room;
    const int32_t back = grow(&s_back, &s_back_cap, want * s_out_ch) && grow(&s_tail, &s_tail_cap, want * s_out_ch) ? spk_out_swap(s_back, want, cross, s_fifo, n) : -1;
    if (back < 0) { mix_tail(s_fifo, s_fifo_n); return; }          /* then it comes after it, as before */
    s_sent_us = s_sent_us + (uint64_t)n * 1000000u / s_out_rate - (uint64_t)back * 1000000u / s_out_rate;
    vu_sooner((uint32_t)((uint64_t)back * 1000 / s_out_rate));
    s_fifo_n -= n;
    memmove(s_fifo, s_fifo + n * s_out_ch, s_fifo_n * s_out_ch * sizeof(int16_t));
}

/* ---- radio ---- */
static void radio_announce(void)
{
    station_t st;
    radio_station(&st);
    td_now_playing_t np = { .id = LIB_NONE, .queue_len = 1, .radio = true };
    strlcpy(np.title, s_song.title, sizeof np.title);
    strlcpy(np.artist, s_song.artist, sizeof np.artist);
    np.duration_ms = s_song.ms;
    strlcpy(np.album, st.name, sizeof np.album);
    if (s_air.rate) route_name(np.route, sizeof np.route, &s_cur, out_link());
    td_post(TD_EVT_PLAYBACK_TRACK, &np, sizeof np);
    if (!np.title[0]) strlcpy(np.title, st.name, sizeof np.title);
    bt_avrc_play_set_track(&np);
}

static void radio_to_tape(const uint8_t *frame, size_t len)
{
    const uint32_t tape = recorder_radio();
    if (tape && tape != s_radio_tape) {
        /* whether AAC has a hidden half is known once some has been played; without a speaker, it's a good guess */
        const bool known = s_dec.fmt == MF_M4A && s_dec.in_rate == s_air.rate && s_cur.in_samples;
        const td_codec_info_t c = { .codec = s_air.codec == AIR_MP3 ? TD_CODEC_MP3 : TD_CODEC_AAC, .sample_rate = s_air.rate, .channels = s_air.ch, .bitrate_kbps = s_air.kbps,
                                    .plus = s_air.codec == AIR_AAC && (known ? s_dec.rate > s_air.rate : s_air.rate <= 24000) };
        recorder_radio_codec(&c);
        recorder_radio_song(s_song.artist, s_song.title, true);
    }
    s_radio_tape = tape;
    if (tape) recorder_radio_frame(frame, len);
}

#define RADIO_AT_ONCE 32
/* takes one thing out of what is waiting; false: nothing is */
static bool radio_take(bool play)
{
    air_fmt_t f;
    radio_song_t song;
    size_t len;
    const radio_got_t got = radio_read(s_frame, FRAME_MAX, &len, &f, &song);
    if (got == RADIO_NOTHING) return false;
    if (got == RADIO_SONG) {
        s_song = song;
        if (s_radio_tape && s_radio_tape == recorder_radio()) recorder_radio_song(song.artist, song.title, false);
        radio_announce();
        return true;
    }
    if (f.codec != s_air.codec || f.rate != s_air.rate || f.ch != s_air.ch) {
        const bool first = !s_air.rate;
        s_air = f;
        s_radio_tape = 0;                                     /* the tape has to know */
        s_cur.mi = (media_info_t){ .fmt = f.codec == AIR_MP3 ? MF_MP3 : MF_M4A, .sample_rate = f.rate, .channels = f.ch, .file_channels = f.ch };
        cm_default(&s_cur.mi.map, f.ch);
        if (!decoder_open(&s_dec, &s_cur.mi)) ESP_LOGE(TAG, "no decoder for this station");
        if (first) radio_announce();
    }
    if (play && decoder_run(&s_dec, s_frame, len, decoded, NULL) < 0) ESP_LOGD(TAG, "bad frame");
    radio_to_tape(s_frame, len);
    return true;
}

/* a file: from here on it is at ms, or as near as its frames allow. raw, exact, at: see mr_raw_samples, mr_pos_exact, mr_pos_ms */
static void landed(uint32_t ms, uint64_t raw, bool exact, uint32_t at)
{
    if (s_cur.mi.fmt != MF_M4A) {
        /* the reader lands early for decoder pre-roll; drop up to the target */
        uint64_t want = (uint64_t)ms * s_cur.mi.sample_rate / 1000;
        s_cur.skip = want + s_cur.mi.pre_skip > raw ? want + s_cur.mi.pre_skip - raw : 0;
        s_cur.in_samples = want;
        /* position only estimated: play to the end of the file rather than trim it */
        s_cur.end = exact ? s_cur.mi.total_samples : 0;
    } else {
        s_cur.skip = 0;
        s_cur.in_samples = (uint64_t)at * s_cur.rate / 1000;
    }
}

/* It comes as it is, and this is what it is */
static void net_info(const radio_info_t *i)
{
    const uint32_t ms = s_cur.mi.duration_ms;
    s_net_fresh = false;
    if (!i->mi.stems && copy_left()) return;
    s_cur.mi = i->mi;
    if (!s_cur.mi.duration_ms) s_cur.mi.duration_ms = ms;
    s_cur.rate = s_cur.mi.sample_rate;
    s_cur.end = s_cur.mi.total_samples;
    landed(i->from_ms, i->raw, i->exact, i->at_ms);
    s_air.rate = 0;                                           /* should an MP3 come after all */
    s_stems = s_cur.mi.stems;
    if (decoder_open(&s_dec, &s_cur.mi) || copy_left()) return;
    ESP_LOGW(TAG, "no decoder for this song: as an MP3");
    s_cur.made = true;
    s_stems = false;
    net_tune(s_pos_ms, 0);
}

static radio_got_t net_take(void)
{
    if (decoder_more(&s_dec)) { decoder_next(&s_dec, decoded, NULL); return RADIO_FRAME; }
    air_fmt_t f;
    radio_song_t none;
    size_t len;
    const radio_got_t got = radio_read(s_frame, FRAME_MAX, &len, &f, &none);
    if (got == RADIO_TRIM && s_net_fresh) {
        uint64_t total;
        uint32_t skip;
        radio_trim(&skip, &total);
        s_cur.skip = skip;
        s_cur.end = total;
    }
    if (got == RADIO_INFO) net_info(radio_info());
    if (got != RADIO_FRAME) return got;
    s_net_bad = 0;
    if (f.codec != AIR_NONE && (s_net_fresh || f.codec != s_air.codec || f.rate != s_air.rate || f.ch != s_air.ch)) {
        const bool other = !s_net_fresh && s_air.rate && f.rate != s_air.rate;
        if (copy_left()) return RADIO_NOTHING;
        s_net_fresh = false;
        s_cur.made = true;
        s_air = f;
        s_cur.mi.stems = s_stems = false;
        s_cur.mi.streams = 0;
        s_cur.mi.fmt = f.codec == AIR_MP3 ? MF_MP3 : MF_M4A;
        s_cur.mi.sample_rate = f.rate;
        s_cur.mi.channels = s_cur.mi.file_channels = f.ch;
        cm_default(&s_cur.mi.map, f.ch);
        if (!other && s_cur.rate != f.rate) { s_cur.in_samples = (uint64_t)s_pos_ms * f.rate / 1000; s_cur.rate = f.rate; }      /* until now it was a guess */
        if (!decoder_open(&s_dec, &s_cur.mi)) ESP_LOGE(TAG, "no decoder for this song");
    }
    if (decoder_begin(&s_dec, s_frame, len, decoded, NULL) < 0) {
        ESP_LOGD(TAG, "bad frame");                           /* after a jump the first ones lack what was before them: they count */
        s_cur.skip -= s_cur.skip < f.samples ? s_cur.skip : f.samples;
    }
    return got;
}

static void radio_begin(const station_t *st)
{
    memset(&s_song, 0, sizeof s_song);
    memset(&s_air, 0, sizeof s_air);
    s_radio_go = false;
    s_radio_need = RADIO_FIRST_MS;
    s_radio_tape = 0;
    radio_tune(st);
}

/* ---- winding ---- */
static void handle(const cmd_t *c);
static void seek_file(uint32_t ms);
static void early_back(uint32_t ms);
static void pause_cmd(bool on) { handle(&(cmd_t){ .kind = on ? C_PAUSE : C_RESUME }); }

static void wind_start(int dir)
{
    if (s_wind_dir == dir) return;
    if (!s_cur.r || s_cur.early || s_radio || s_state == TD_PLAY_STOPPED) return;
    if (s_cur.pass && !decoder_open(&s_dec, &s_cur.mi)) return;
    if (!s_wind_dir && s_state == TD_PLAY_PAUSED) { s_wind_paused = true; pause_cmd(false); }
    else if (!s_wind_dir) {                                  /* from what is heard now */
        const uint32_t lag = heard_in_ms();
        s_pos_ms = s_pos_ms > lag ? s_pos_ms - lag : 0;
        flush_pkt();
    }
    s_fifo_n = 0;
    live_reset();
    s_wind_from = s_pos_ms;
    s_wind_dir = (int8_t)dir;
}

static void wind_off(void)
{
    s_wind_dir = 0;
    wind_free(&s_wind);
}

/* It goes on from the piece that is heard as the key comes up, not from the one read last */
static void wind_end(void)
{
    if (!s_wind_dir) return;
    const bool back = s_wind_dir < 0;
    const uint32_t gone = back ? s_wind_from - s_pos_ms : s_pos_ms - s_wind_from;
    uint32_t over = heard_in_ms() * WIND_SPEED;
    if (over > gone) over = gone;
    const uint32_t at = back ? s_pos_ms + over : s_pos_ms - over;
    wind_off();
    seek_file(at);
    if (s_wind_paused) { s_wind_paused = false; pause_cmd(true); }
}

static bool wind_pump(void)
{
    if (s_fifo_n < s_enc_frame_samples) {
        const bool back = s_wind_dir < 0;
        const uint32_t pos = s_pos_ms, dur = s_cur.mi.duration_ms;
        if (back && !pos) { wind_end(); return true; }       /* the start of the tape */
        const int64_t t0 = esp_timer_get_time();
        const int rc = wind_piece(&s_wind, s_cur.r, &s_cur.mi, &s_dec, s_frame, FRAME_MAX, !back ? pos : pos > WIND_PIECE_MS ? pos - WIND_PIECE_MS : 0, back);
        if (rc < 0) { ESP_LOGW(TAG, "can't wind this one"); wind_end(); return true; }
        if (!rc) {
            wind_off();
            const bool more = advance(false);
            if (more && s_wind_paused) pause_cmd(true);
            s_wind_paused = false;
            return more;
        }
        const uint32_t rate = s_dec.rate * WIND_PITCH;
        plan(s_wind.ch);
        vu_feed(s_wind.pcm, s_wind.frames, s_wind.ch, rate, heard_in_ms());
        to_fifo(s_wind.pcm, s_wind.frames, s_wind.ch, rate);
        /* if the deck can't keep up, the steps get longer: the tape goes as fast */
        const uint32_t took = (uint32_t)((esp_timer_get_time() - t0) / 1000), heard = WIND_PIECE_MS / WIND_PITCH;
        const uint32_t step = (took > heard ? took : heard) * WIND_SPEED;
        s_pos_ms = !back ? (dur && pos + step > dur ? dur : pos + step) : pos > step ? pos - step : 0;
    }
    if (s_fifo_n >= s_enc_frame_samples) encode_one();
    return true;
}

/* The end of the tape */
static void last_out(void)
{
    live_flush();
    while (s_fifo_n > s_enc_frame_samples) encode_one();
    if (s_fifo_n) {                                           /* pad the final frame with silence */
        memset(s_fifo + s_fifo_n * s_out_ch, 0, (s_enc_frame_samples - s_fifo_n) * s_out_ch * sizeof(int16_t));
        s_fifo_n = s_enc_frame_samples;
        encode_one();
    }
    flush_pkt();
}

/* Produce and send roughly one packet's worth. Returns false at the end of the queue. */
static bool pump(void)
{
    if (s_wind_dir) return wind_pump();
    if (!s_reads_tape) { net_ahead(); lent_ahead(); }
    if (s_radio) {
        for (int i = 0; s_fifo_n < s_enc_frame_samples; i++) {
            if (i == RADIO_AT_ONCE) return true;              /* whatever it sends: look at the keys in between */
            if (radio_take(true)) continue;
            flush_pkt();
            s_radio_go = false;                               /* ran dry: gather some more first */
            s_radio_need = RADIO_AGAIN_MS;
            return true;
        }
        encode_one();
        return true;
    }
    if (s_cur.net) {
        for (int i = 0; s_fifo_n < s_enc_frame_samples; i++) {
            if (i == RADIO_AT_ONCE) return true;
            const radio_got_t got = net_take();
            if (got == RADIO_END) {
                s_net_busy = false;
                if (!advance(false)) { last_out(); return false; }
                if (s_cur.pass) s_fifo_n = 0;
                if (!s_cur.net) return true;                  /* a file, or one that is waited for */
                if (!radio_any() && radio_state() == RADIO_OFF) return true;      /* the loop says why */
            } else if (got == RADIO_NOTHING) {
                live_flush();
                flush_pkt();
                s_radio_go = false;
                s_radio_need = RADIO_AGAIN_MS;
                return true;
            }
        }
        encode_one();
        return true;
    }
    if (!s_cur.r) return false;
    if (s_cur.pass) {
        size_t len;
        uint32_t samples;
        int rc = mr_read(s_cur.r, s_frame, FRAME_MAX, &len, &samples);
        if (rc == 1 && len <= FRAME_MAX) {
            s_pos_ms = mr_pos_ms(s_cur.r);
            vu_feed_aac(s_frame, len, s_cur.mi.sample_rate, s_cur.mi.channels, heard_in_ms(), NULL);
            if (!send_packet(s_frame, len, 1, samples)) return true;
            return true;
        }
        /* end of track (or an oversized frame, which we treat as the end) */
        if (!s_reads_tape && s_cur.early && decks_early_have(s_cur.early) == DECKS_LOST) { early_back(s_pos_ms); return true; }
        return s_reads_tape || advance(false);
    }

    /* transcode: fill the FIFO to one encoder frame */
    while (s_fifo_n < (s_swap ? s_out_rate * SPK_SWAP_MS / 1000 : s_enc_frame_samples)) {
        size_t len;
        uint32_t samples;
        const bool more = decoder_more(&s_dec);
        int rc = more ? 1 : mr_read(s_cur.r, s_frame, FRAME_MAX, &len, &samples);
        if (more || (rc == 1 && len <= FRAME_MAX)) {
            if (more) decoder_next(&s_dec, decoded, NULL);
            else if (decoder_begin(&s_dec, s_frame, len, decoded, NULL) < 0) {
                ESP_LOGD(TAG, "bad frame");
                /* right after an MP3 seek the first frames lack their predecessors: they still count */
                if (s_cur.mi.fmt != MF_WMA) s_cur.skip -= s_cur.skip < samples ? s_cur.skip : samples;      /* its decoder gives silence for them */
            }
            if (s_cur.end && s_cur.in_samples >= s_cur.end) rc = 0;     /* trimmed to the end */
            else continue;
        }
        if (s_reads_tape) return true;
        if (s_cur.early && decks_early_have(s_cur.early) == DECKS_LOST) { early_back(s_pos_ms); return true; }
        /* end of this track: on to the next, gapless (the FIFO carries over) */
#ifdef __ANDROID__
        decoder_rest(&s_dec, decoded, NULL);
#endif
        track_t prev_mode = s_cur;
        (void)prev_mode;
        if (!advance(false)) {
            if (s_swap) swap_in();
            last_out();
            return false;
        }
        if (s_cur.net || s_cur.wait) { if (s_cur.wait) live_flush(); return true; }
        if (s_cur.pass) {                                     /* next file can pass through */
            s_fifo_n = 0;                                     /* (drops < 1 frame of the previous tail) */
            return true;
        }
    }
    if (s_swap) swap_in(); else encode_one();
    return true;
}

/* ---- queue ------------------------------------------------------------------------------- */
/* The songs of the tape as the queue reads them, from the first to the last, whenever it needs some: nobody lists them. The
 * library's, or those of s_list */
typedef struct { lib_all_t *all; picked_t *picked; } tape_src_t;
static lib_shuffle_t *s_sh;                    /* while they are read */
/* Going through 35,000 songs takes a third of a second and more, and the speaker has less than a tenth in hand: in between, the song that
 * plays goes on. Not over its end, as what comes next is being found out */
static void play_on(void);
static void *tape_open(void *arg)
{
    (void)arg;
    tape_src_t *t = calloc(1, sizeof *t);
    if (!t) return NULL;
    if (s_list) t->picked = picked_open(s_list, s_nlist); else t->all = library_all(s_shuffle, s_asked);
    if (!t->picked && !t->all) { free(t); return NULL; }
    s_reads_tape = true;
    picked_beat(t->picked, play_on);
    library_first(true);                        /* the song that was asked for, or the next one, waits for this */
    if (s_shuffle) s_sh = library_shuffle(s_seed, s_list && s_nlist && s_list[0].often);
    return t;
}
static bool tape_next(void *arg, uint32_t *id)
{
    tape_src_t *t = arg;
    static uint32_t count;
    while ((!t->all || ++count % 32 || (play_on(), true)) && (t->all ? library_all_next(t->all, id) : picked_next(t->picked, id)))
        if (*id == s_asked || !away(*id)) return true;
    return false;
}
static void tape_close(void *arg)
{
    tape_src_t *t = arg;
    library_first(false);
    s_reads_tape = false;
    library_all_free(t->all);
    picked_close(t->picked);
    free(t);
    library_shuffle_free(s_sh);
    s_sh = NULL;
}
static uint32_t tape_pos(void *arg, uint32_t id) { (void)arg; return s_sh ? library_shuffle_pos(s_sh, id) : id * 2654435761u; }
static const queue_src_t s_tape_src = { tape_open, tape_next, tape_close, NULL };

static bool build_queue(uint32_t first, bool shuffle)
{
    if (!(s_list ? s_nlist : library_count())) return false;
    s_shuffle = shuffle;
    s_seed = esp_random() | 1;
    s_asked = first;
    s_any = false;
    bool ok = queue_make(&s_tape_src, shuffle ? tape_pos : NULL, NULL, first);
    if (ok && !queue_len()) { s_any = true; ok = queue_make(&s_tape_src, shuffle ? tape_pos : NULL, NULL, first); }       /* none can be had: it says so */
    s_leaves = false;
    return ok && queue_len() > 0;
}

/* The tape has other songs now, or the library has: the queue reads them again. The others stay where they are */
static bool change_queue(void) { return queue_again(); }

static void reset_output(void)
{
    vu_reset();
    s_fifo_n = 0;
    s_mix_n = 0;
    s_swap = false;
    s_pkt_len = 0;
    s_pkt_frames = 0;
    if (s_rs) rs_reset(s_rs);
    s_t0_us = 0;
    s_sent_us = 0;
}

/* Before another song, or another place in this one: while it plays, the output goes on as if nothing had happened, and
 * the next fractions of a second are kept to fade out. AAC that goes to the speaker as it is can't be: it is just cut.
 * soon: what waits at the board's own speaker isn't waited for */
static void leave_song_as(bool soon);
static void leave_song(void) { s_mix_same = false; leave_song_as(true); live_reset(); }
static void leave_song_as(bool soon)
{
    if (s_state != TD_PLAY_PLAYING || !s_have_enc || s_restarted || !out_streaming() || s_radio) { reset_output(); return; }
    if (s_swap) { s_fifo_n = 0; vu_reset(); if (s_rs) rs_reset(s_rs); return; }              /* skipped before it was heard: the one before still waits there */
    const size_t want = s_out_rate * FADE_MS / 1000;
    s_quiet = true;
    if (s_cur.net) for (int i = 0; i < 4 * RADIO_AT_ONCE && s_fifo_n < want; i++) {
        const radio_got_t got = net_take();
        if (got == RADIO_END || got == RADIO_NOTHING) break;
    }
    while (s_cur.r && !s_cur.pass && s_fifo_n < want) {
        size_t len;
        uint32_t samples;
        if (decoder_more(&s_dec)) decoder_next(&s_dec, decoded, NULL);
        else if (mr_read(s_cur.r, s_frame, FRAME_MAX, &len, &samples) != 1 || len > FRAME_MAX) break;
        else decoder_begin(&s_dec, s_frame, len, decoded, NULL);
        if (s_cur.end && s_cur.in_samples >= s_cur.end) break;
    }
    s_quiet = false;
    s_tail_n = s_fifo_n < want ? s_fifo_n : want;
    if (!grow(&s_tail, &s_tail_cap, want * s_out_ch)) s_tail_n = 0;
    if (s_tail_n) memcpy(s_tail, s_fifo, s_tail_n * s_out_ch * sizeof(int16_t));
    s_fifo_n = 0;
    s_mix_at = 0;
    s_mix_n = want;
    s_swap = soon && s_local && spk_out_selected() && !usb_spk_selected();
    if (s_swap) vu_reset();
    if (s_rs) rs_reset(s_rs);
}

/* it fades out alone: what comes now can't be mixed, or isn't there yet */
static void tail_out(void)
{
    s_fifo_n = 0;
    if (s_swap && s_mix_n <= s_fifo_cap) {
        memset(s_fifo, 0, s_mix_n * s_out_ch * sizeof(int16_t));
        s_fifo_n = s_mix_n;
        swap_in();
        s_mix_n = 0;
    }
    while (s_mix_n && s_mix_at < s_tail_n) {
        memset(s_fifo, 0, s_enc_frame_samples * s_out_ch * sizeof(int16_t));
        mix_tail(s_fifo, s_enc_frame_samples);
        s_fifo_n = s_enc_frame_samples;
        encode_one();
    }
    flush_pkt();
    s_mix_n = 0;
}

static void halt(void)
{
    wind_off();
    s_wind_paused = false;
    s_art_due = 0;
    net_off();
    s_radio = false;
    close_track();
    decoder_close(&s_dec);
    if (s_fx) fx_reset(s_fx);
    reset_output();
    live_reset();
    out_stop();
    s_pos_ms = 0;
}

static void stop_all(void)
{
    halt();
    post_state(TD_PLAY_STOPPED);
}

static void net_seek(uint32_t ms, uint32_t at)
{
    reset_output();
    live_reset();
    s_cur.skip = s_cur.end = 0;
    s_cur.in_samples = (uint64_t)ms * s_cur.rate / 1000;
    decoder_reset(&s_dec);
    net_tune(ms, at);
    s_pos_ms = ms;
}

static void seek_song(uint32_t ms);
static void seek_to(uint32_t ms)
{
    if (s_cur.net) {
        const uint32_t all = s_cur.mi.duration_ms;
        net_seek(all && ms >= all ? (all > 1000 ? all - 1000 : 0) : ms, 0);
        bt_avrc_play_set_status(s_state, s_pos_ms);
        const uint32_t p = s_pos_ms;
        td_post(TD_EVT_PLAYBACK_POS, &p, sizeof p);
        return;
    }
    if (s_cur.wait) s_pos_ms = ms;                            /* it begins there */
    if (!s_cur.r) return;
    reset_output();
    live_reset();
    seek_song(ms);
}

/* the same while it plays: what is heard now goes over into it */
static void seek_file(uint32_t ms)
{
    if (!s_cur.r) { seek_to(ms); return; }
    leave_song();
    if (s_mix_n && s_cur.pass) tail_out();
    seek_song(ms);
}

/* What has come of the song doesn't do for that place, or no more is coming: it waits, as if none of it had been there */
static void early_back(uint32_t ms)
{
    mr_close(s_cur.r);
    s_cur.r = NULL;
    s_cur.early = NULL;
    s_cur.dry = s_cur.pass = false;
    s_cur.wait = true;
    reset_output();
    live_reset();
    s_pos_ms = ms;
    bt_avrc_play_set_status(s_state, ms);
    td_post(TD_EVT_PLAYBACK_POS, &ms, sizeof ms);
}

static void seek_song(uint32_t ms)                           /* a file; what was on its way has been seen to */
{
    if (s_cur.mi.duration_ms && ms >= s_cur.mi.duration_ms) ms = s_cur.mi.duration_ms > 1000 ? s_cur.mi.duration_ms - 1000 : 0;
    if (s_cur.early && !early_ready(ms)) { early_back(ms); return; }
    if (mr_seek_ms(s_cur.r, ms) != 0) ESP_LOGW(TAG, "seek failed");
    uint32_t at = mr_pos_ms(s_cur.r);
    landed(ms, mr_raw_samples(s_cur.r), mr_pos_exact(s_cur.r), at);
    if (!s_cur.pass) decoder_reset(&s_dec);
    s_pos_ms = s_cur.mi.fmt == MF_M4A ? at : ms;
    bt_avrc_play_set_status(s_state, s_pos_ms);
    uint32_t p = s_pos_ms;
    td_post(TD_EVT_PLAYBACK_POS, &p, sizeof p);
}

/* ---- the voice, turned down ---------------------------------------------------------------- */
/* Over into the copy that has it apart, where the sound that is made next belongs. That is a while before it is heard, so nothing jumps.
 * The server's copy has to come first: a jump, to where what is made already ends */
static void to_copy(void)
{
    const uint32_t made = s_out_rate ? (uint32_t)((s_fifo_n + s_live_held) * 1000 / s_out_rate) : 0, at = s_pos_ms > made ? s_pos_ms - made : 0;
    if (library_served(s_copy)) {
        flush_pkt();
        s_copy_on = s_copy;
        s_cur.made = s_live = false;
        seek_to(at);
        return;
    }
    leave_song_as(false);
    s_mix_same = true;
    live_reset();
    s_live = false;
    if (!open_track(queue_pos(), false)) { if (!advance(true)) stop_all(); return; }
    if (s_cur.r) seek_song(at); else seek_to(at);
}

static void vox_task(void *arg)                              /* it takes up to a second */
{
    const uint32_t rate = (uint32_t)(uintptr_t)arg;
    vocals_close(s_vox);
    s_vox_rate = rate;
    s_vox = rate ? vocals_open(rate) : NULL;
    s_vox_state = s_vox ? VOX_HERE : rate ? VOX_CANT : VOX_NONE;
    vTaskDelete(NULL);
}
static void vox_ask(uint32_t rate)                           /* 0: not needed any more */
{
    const vox_state_t was = s_vox_state;
    s_vox_state = VOX_BUSY;
    if (xTaskCreatePinnedToCore(vox_task, "vocals", 4096, (void *)(uintptr_t)rate, 3, NULL, 0) != pdPASS) s_vox_state = was;
}

static void voice_poll(void)
{
    decoder_voice(&s_dec, s_voice);
    const bool song = has_track() && !s_cur.wait && !s_wind_dir && s_state != TD_PLAY_STOPPED;
    if (s_voice < 100 && song && s_copy != LIB_NONE && s_copy_on == LIB_NONE && !s_cur.mi.stems) to_copy();
    if (!vocals_here() || s_vox_state == VOX_BUSY) return;
    const bool want = song && s_voice < 100 && !s_radio && !s_cur.mi.stems && s_out_ch >= 2 && s_out_rate;
    const int64_t now = esp_timer_get_time();
    if (song && (want || s_live)) s_live_last = now;
    if (s_live && s_vox_rate != s_out_rate) { s_live = false; s_live_held = 0; }      /* another speaker */
    if (want && !s_live) {
        if (s_vox_state == VOX_NONE || s_vox_rate != s_out_rate) vox_ask(s_out_rate);
        else if (s_vox_state == VOX_HERE) { vocals_reset(s_vox); s_live_held = 0; s_live_hushed = 0; s_live = true; }
    } else if (!want && s_vox_state == VOX_HERE && now - s_live_last > VOX_KEEP_US) { s_live = false; s_live_held = 0; vox_ask(0); }
}

void player_voice(int level) { s_voice = (uint8_t)(level < 0 ? 0 : level > 100 ? 100 : level); }
bool player_can_voice(void) { return s_stems || s_copy != LIB_NONE || (vocals_here() && !s_radio && s_vox_state != VOX_CANT); }
uint32_t player_copy_id(void) { return s_copy_on; }

/* ---- effects ------------------------------------------------------------------------------ */
static void fx_ready(void)                                   /* one for the output as it is now */
{
    if (!s_out_rate) return;                                 /* link_ready comes back here */
    if (!s_fx_on && s_out_ch > 2) {                          /* switched off: don't keep surround sound folded for nothing */
        fx_destroy(s_fx);
        s_fx = NULL;
        return;
    }
    const uint8_t ch = s_out_ch > 2 ? 2 : s_out_ch;
    if (!s_fx || s_fx_rate != s_out_rate || s_fx_ch != ch) {
        fx_destroy(s_fx);
        s_fx = fx_create(s_out_rate, ch);
        s_fx_rate = s_out_rate;
        s_fx_ch = ch;
        if (!s_fx) ESP_LOGE(TAG, "no memory for effects");
    }
    if (s_fx) fx_set(s_fx, &s_fx_now);
}

/* a slider has moved. True: switched on or off, so passthrough has to be looked at again */
static bool fx_poll(void)
{
    if (s_fx_gen == s_fx_seen) return false;
    taskENTER_CRITICAL(&s_fx_mux);
    s_fx_seen = s_fx_gen;
    bool on = s_fx_want_on;
    s_fx_now = on ? s_fx_want : (fx_params_t){ 0 };          /* off: glides to nothing, then costs nothing */
    taskEXIT_CRITICAL(&s_fx_mux);
    bool was = s_fx_on;
    s_fx_on = on;
    if (on || s_fx) fx_ready();
    return on != was;
}

void player_set_fx(const fx_params_t *p)
{
    taskENTER_CRITICAL(&s_fx_mux);
    s_fx_want_on = p != NULL;
    if (p) s_fx_want = *p;
    s_fx_gen++;
    taskEXIT_CRITICAL(&s_fx_mux);
}

/* the link's codec is known: set up output for it */
static bool link_ready(void)
{
    const bt_src_link_t *l = out_link();
    if (l == &s_usb) {
        usb_spk_map(&s_out_map);
        s_usb.sample_rate = usb_spk_rate();
        s_usb.channels = s_out_map.n;
        if (!s_out_map.n) return false;
    } else {
        cm_default(&s_out_map, l->channels);
    }
    s_planned = false;
    s_local = l == &k_spk || l == &s_usb;
    if (!s_local && l->codec != TD_CODEC_AAC && l->codec != TD_CODEC_SBC) return false;
    if (s_out_rate != l->sample_rate && s_rs) { rs_destroy(s_rs); s_rs = NULL; }
    if (s_out_rate != l->sample_rate || s_out_ch != l->channels) s_fifo_n = 0;
    s_out_rate = l->sample_rate;
    s_out_ch = l->channels;
    const size_t want = FIFO_FRAMES * (size_t)((s_out_rate + 47999) / 48000);
    if (s_out_ch > s_fifo_ch || want > s_fifo_cap) {
        free(s_fifo);
        s_fifo_n = 0;
        s_fifo_cap = want;
        s_fifo = ps_malloc((want + 4096) * s_out_ch * sizeof(int16_t));
        s_fifo_ch = s_fifo ? s_out_ch : 0;
        if (!s_fifo) { ESP_LOGE(TAG, "no memory for %u channels", s_out_ch); return false; }
    }
    s_pkt_len = 0;
    s_pkt_frames = 0;
    if (s_fx_on || s_fx) fx_ready();                         /* even when off: it is still asked, and has to fit */
    if (!s_local) return enc_open(l);
    enc_close();
    s_enc_frame_samples = s_out_rate / 100;
    return true;
}

static void handle(const cmd_t *c)
{
    if (c->kind != C_WIND && c->kind != C_SHUFFLE && c->kind != C_ART && c->kind != C_COVER && c->kind != C_CHANGE && c->kind != C_AGAIN && c->kind != C_LOOK) wind_end();
    switch (c->kind) {
    case C_PLAY: {
        s_anew = true;
        halt();                                                  /* not said to be stopped: the next one is on its way, and every key and title would blink */
        pick_free(s_list, s_nlist);
        s_list = c->picks;
        s_nlist = c->picks ? c->n : 0;
        if (!build_queue((uint32_t)c->arg, app_settings()->shuffle)) { ESP_LOGW(TAG, "library is empty"); post_state(TD_PLAY_STOPPED); break; }
        const uint32_t from = queue_pos();                       /* those before it stay on the tape, before it */
        if (!open_track(from, true) && !advance(true)) { stop_all(); break; }
        if (c->start_ms && queue_pos() == from && c->start_ms + 5000 < s_cur.mi.duration_ms) seek_to(c->start_ms);
        post_state(out_streaming() ? TD_PLAY_PLAYING : TD_PLAY_WAITING);
        out_start();
        break;
    }
    case C_PAUSE:
    case C_RESUME:
    case C_TOGGLE: {
        if (!has_track() && !s_radio) break;
        if (s_radio && c->kind == C_RESUME && s_state != TD_PLAY_PAUSED) break;
        bool pause = c->kind == C_PAUSE || (c->kind == C_TOGGLE && s_state != TD_PLAY_PAUSED);
        if (pause) {
            flush_pkt();
            out_stop();
            if (s_cur.net && !s_net_fresh) s_net_at = radio_at();
            net_off();
            post_state(TD_PLAY_PAUSED);
        } else {
            reset_output();
            if (s_radio) {
                station_t st;
                radio_station(&st);
                radio_begin(&st);
                post_state(TD_PLAY_WAITING);
                out_start();
                break;
            }
            post_state(!s_cur.net && out_streaming() ? TD_PLAY_PLAYING : TD_PLAY_WAITING);
            if (s_cur.net) net_seek(s_pos_ms, s_net_at);      /* the server wasn't kept waiting */
            out_start();
        }
        break;
    }
    case C_RADIO:
        if (!s_radio) halt();
        else reset_output();
        s_cur.in_samples = 0;
        s_pos_ms = 0;
        s_last_pos_post = 0;
        s_radio = true;
        radio_begin(c->st);
        free(c->st);
        radio_announce();
        load_art(NULL);
        post_state(TD_PLAY_WAITING);
        out_start();
        break;
    case C_STOP:
        stop_all();
        break;
    case C_NEXT:
        if (!has_track()) break;
        leave_song();
        if (!advance(true)) stop_all();
        break;
    case C_PREV:
        if (!has_track()) break;
        if (s_pos_ms > 3000 || queue_pos() == 0) {
            if (s_cur.net) { seek_to(0); break; }
            seek_file(0);
            break;
        }
        leave_song();
        {
            uint32_t p = queue_pos();
            bool ok = false;
            while (!ok && p) ok = !away(queue_fetch(--p)) && open_track(p, true);         /* over those that are gone, or on a server that isn't connected */
            if (!ok && !advance(true)) stop_all();
        }
        break;
    case C_JUMP:
        /* the queue may have changed since it was on the screen: then the tap means nothing */
        if (!has_track() || queue_fetch((uint32_t)c->arg) != c->n) break;
        leave_song();
        queue_go((uint32_t)c->arg);
        if (!open_track((uint32_t)c->arg, true) && !advance(true)) { stop_all(); break; }
        if (s_state == TD_PLAY_PAUSED) {                         /* choosing a song means hearing it */
            post_state(!s_cur.net && out_streaming() ? TD_PLAY_PLAYING : TD_PLAY_WAITING);
            if (s_cur.net) net_seek(0, 0);
            out_start();
        }
        break;
    case C_SEEK:
        if (has_track() && !s_radio) seek_file((uint32_t)c->arg);
        break;
    case C_WIND:
        if (s_wind_want) wind_start(s_wind_want); else wind_end();
        break;
    case C_SHUFFLE:
        if (has_track() && (bool)c->arg != s_shuffle) {
            /* the same songs in another order, with the song that plays at the top */
            s_shuffle = c->arg;
            s_seed = esp_random() | 1;
            s_asked = s_cur.t.id;
            if (!queue_order(s_shuffle ? tape_pos : NULL, NULL)) build_queue(s_cur.t.id, c->arg);
        }
        s_shuffle = c->arg;
        break;
    case C_LOOK:                                  /* a screen was scrolled to rows that aren't kept */
        s_looks = QUEUE_NONE;
        queue_look((uint32_t)c->arg, c->n);
        break;
    case C_AGAIN:                                 /* the library has other songs: those the tape takes come in, those that are gone leave */
        if (has_track()) s_leaves = !change_queue();
        if (has_track() && s_copy_on == LIB_NONE) s_copy = copy_of(s_cur.t.id);
        break;
    case C_CHANGE:
        if (!has_track() || !s_list) { pick_free(c->picks, c->n); break; }
        pick_free(s_list, s_nlist);
        s_list = c->picks;
        s_nlist = c->picks ? c->n : 0;
        s_leaves = !change_queue();
        break;
    case C_ART:
        if (s_art_later && s_cur_id == s_cur.t.id) load_art(&s_cur.t);
        break;
    case C_COVER: {
        lib_track_t t;
        td_cover_art_t a = { 0 };
        if (has_track() || s_radio || !library_get((uint32_t)c->arg, &t) || cover_find(&t, &a.jpeg, &a.len) != COVER_HERE) break;
        if (td_post(TD_EVT_PLAYBACK_ART, &a, sizeof a) != ESP_OK) free(a.jpeg);
        break;
    }
    }
}

/* The song can't be had. If that is because of the song, the others may be */
static void net_gave_up(void)
{
    const radio_trouble_t why = radio_trouble();
    const bool on = why == RADIO_CANT_PLAY || why == RADIO_REFUSED;
    td_cant_play_t no = { .served = true, .trouble = (uint8_t)why };
    strlcpy(no.title, s_cur.t.title, sizeof no.title);
    reset_output();
    s_net_busy = false;
    if (copy_left()) return;
    no.over = !on || ++s_net_bad >= 5 || !advance(false);     /* not a whole library the server can't convert */
    if (no.over) { s_net_bad = 0; stop_all(); }
    td_post(TD_EVT_PLAYBACK_CANT, &no, sizeof no);
}

/* its file was asked for: is it here? true: something has happened */
static bool lent_came(void)
{
    char file[DECKS_PATH];
    const uint32_t at = s_pos_ms;
    const decks_song_t is = library_lent(s_cur.t.id) ? decks_song(s_cur.t.id, file) : DECKS_GONE;
    const bool some = is == DECKS_COMING && early_ready(at);
    if (is == DECKS_COMING && !some && (s_cur.t.id == s_asked || !away(s_cur.t.id))) return false;       /* what was asked for is waited for */
    if ((is == DECKS_HERE || some) && open_track(queue_pos(), true)) {
        if (s_cur.r && at) seek_to(at);
        if (s_cur.r) return true;
        if (some) { s_pos_ms = at; return false; }
    }
    const uint32_t other = library_elsewhere(s_cur.t.id);      /* it was there just now, but isn't any more */
    if (other != LIB_NONE) {
        queue_be(queue_pos(), other);
        if (open_track(queue_pos(), true)) return true;
    }
    td_cant_play_t no = { .served = true, .deck = true, .trouble = RADIO_NO_ANSWER };
    strlcpy(no.title, s_cur.t.title, sizeof no.title);
    reset_output();
    no.over = ++s_lent_bad >= 5 || !advance(false);           /* nobody is there any more: not the whole library one by one */
    if (no.over) { s_lent_bad = 0; stop_all(); }
    td_post(TD_EVT_PLAYBACK_CANT, &no, sizeof no);
    return true;
}

static void play_on(void)
{
    if (!s_cur.r || early_short() || s_radio || s_cur.net || s_cur.wait || s_wind_dir || s_state != TD_PLAY_PLAYING || !s_have_enc || !s_t0_us || s_restarted || !out_streaming()) return;
    const int64_t lead = usb_spk_selected() ? USB_LEAD_US : spk_out_selected() ? SPK_LEAD_US : LEAD_US;
    for (int i = 0; i < 8 && ahead_us() < lead * 3 / 4; i++) pump();
}

static void player_task(void *arg)
{
    (void)arg;
    s_fifo = ps_malloc((FIFO_FRAMES + 4096) * 2 * sizeof(int16_t));
    s_fifo_ch = 2;
    s_cm_in = ps_malloc(sizeof *s_cm_in);
    s_cm_out = ps_malloc(sizeof *s_cm_out);
    s_frame = ps_malloc(FRAME_MAX);
    s_pkt = malloc(1024 * 3);
    configASSERT(s_fifo && s_frame && s_pkt && s_cm_in && s_cm_out);
    for (;;) {
        if (!s_wind_want) wind_end();
        bool playing = (has_track() || s_radio) && s_state != TD_PLAY_PAUSED && s_state != TD_PLAY_STOPPED;
        if (fx_poll()) s_have_enc = false;
        voice_poll();
        if (s_restarted) { s_restarted = false; s_have_enc = false; }
        bool streaming = out_streaming();
        const int64_t lead = usb_spk_selected() ? USB_LEAD_US : spk_out_selected() ? SPK_LEAD_US : LEAD_US;
        TickType_t wait = vocals_here() && s_vox_state != VOX_NONE && s_vox_state != VOX_CANT ? pdMS_TO_TICKS(1000) : portMAX_DELAY;
        if (playing && s_cur.wait) {
            s_lead_ms = INT32_MAX;
            if (lent_came()) continue;
            if (s_state == TD_PLAY_PLAYING) post_state(TD_PLAY_WAITING);
            if (!streaming) { s_have_enc = false; if (out_connected()) out_start(); }
            if (s_art_due) load_art(&s_cur.t);
            cmd_t c;
            if (xQueueReceive(s_cmds, &c, pdMS_TO_TICKS(50)) == pdTRUE) handle(&c);
            continue;
        }
#ifndef TD_APP
        if (s_cur.early) {
            const uint64_t have = decks_early_have(s_cur.early);
            if (have == DECKS_LOST) { early_back(s_heard_ms < s_pos_ms ? s_heard_ms : s_pos_ms); continue; }      /* from another deck, perhaps, or the next song */
            if (have == decks_early_file.size(s_cur.early)) {  /* all of it: a file like any other */
                s_cur.early = NULL;
                s_cur.dry = false;
                s_file = true;
                if (s_art_later) s_art_due = esp_timer_get_time();             /* it may be in it */
            } else if (playing && (s_cur.dry ? !decks_early_enough(s_cur.early, ahead_at()) : early_short())) {
                if (!s_cur.dry) ESP_LOGW(TAG, "more was played than has come: waiting");
                s_cur.dry = true;
                s_lead_ms = INT32_MAX;
                if (s_state == TD_PLAY_PLAYING) post_state(TD_PLAY_WAITING);
                cmd_t c;
                if (xQueueReceive(s_cmds, &c, pdMS_TO_TICKS(50)) == pdTRUE) handle(&c);
                continue;
            } else if (s_cur.dry) { s_cur.dry = false; s_t0_us = s_sent_us = 0; }
        }
#endif
        if (playing && (s_radio || s_cur.net)) {
            const radio_state_t rs = radio_state();           /* before looking: what came with it is there then */
            const bool there = radio_enough(s_radio_need);
            if (rs == RADIO_OFF && !radio_any()) {            /* it has given up; the controller says why */
                if (s_cur.net) net_gave_up(); else stop_all();
                continue;
            }
            if (!s_radio_go && (there || rs == RADIO_OFF || rs == RADIO_DONE)) { s_radio_go = true; s_t0_us = 0; s_sent_us = 0; }
            if (!s_radio_go || !streaming) {
                s_lead_ms = INT32_MAX;
                if (s_state == TD_PLAY_PLAYING) post_state(TD_PLAY_WAITING);
                if (!streaming) {                             /* nobody hears it, but it may be recorded */
                    s_have_enc = false;
                    if (s_radio && recorder_radio()) for (int i = 0; i < 4 * RADIO_AT_ONCE && radio_take(false); i++) { }
                    if (out_connected()) out_start();
                }
                if (s_art_due && !s_radio) load_art(&s_cur.t);
                cmd_t c;
                if (xQueueReceive(s_cmds, &c, pdMS_TO_TICKS(50)) == pdTRUE) handle(&c);
                continue;
            }
        }
        if (!playing || !streaming) s_lead_ms = INT32_MAX;
        if (playing && streaming) {
            if (!s_t0_us) s_t0_us = esp_timer_get_time();
            /* it ran dry, opening a song took long: from here on it is counted anew, or the lead would stay short for good */
            if (!usb_spk_selected() && ahead_us() < 0) {
                const int late = (int)(-ahead_us() / 1000);
                /* where the time went: the longest pass of reading, decoding and handing on since the last such line, and how
                 * much of all passes was waiting for room at the board's speaker */
#ifdef ESP_PLATFORM                          /* where the time went, on a board: the apps' and the tests' speakers don't keep these */
                uint32_t slow[3];
                spk_out_slowest(slow);
                if (late > 5) ESP_LOGW(TAG, "the sound ran dry: %d ms late (longest pass %u ms, %u ms waiting for the speaker; its task: read %u, mix %u, write %u ms)", late, (unsigned)s_pass_most, (unsigned)spk_out_waited_ms(), (unsigned)slow[0], (unsigned)slow[1], (unsigned)slow[2]);
                if (late > 300) disk_log();                    /* was it the card? */
#else
                if (late > 5) ESP_LOGW(TAG, "the sound ran dry: %d ms late", late);
#endif
                s_pass_most = 0;
                s_t0_us = esp_timer_get_time();
                s_sent_us = 0;
            }
            const int64_t ahead = ahead_us();
            wait = ahead > lead && !s_swap ? pdMS_TO_TICKS((ahead - lead) / 1000 + 1) : 0;
            /* a larger store than usual counts by how full it is */
            s_lead_ms = lead > LEAD_US ? (int32_t)(ahead * (LEAD_US / 1000) / lead) : (int32_t)(ahead / 1000) + (int32_t)((LEAD_US - lead) / 1000);
        } else if (playing) {
            wait = pdMS_TO_TICKS(50);                         /* waiting for the speaker */
        }

        if (s_art_due && (wait || esp_timer_get_time() > s_art_due) && has_track()) { load_art(&s_cur.t); continue; }

        cmd_t c;
        if (xQueueReceive(s_cmds, &c, wait) == pdTRUE) { handle(&c); continue; }
        if (!playing) continue;

        if (!streaming) {
            if (s_state == TD_PLAY_PLAYING) post_state(TD_PLAY_WAITING);
            s_have_enc = false;
            s_t0_us = 0;
            s_sent_us = 0;
            if (out_connected()) out_start();
            continue;
        }
        if (!s_have_enc) {
            if (!link_ready()) { vTaskDelay(pdMS_TO_TICKS(100)); continue; }
            s_have_enc = true;
            /* the speaker's codec decides passthrough: re-evaluate for the open track */
            bool pass = can_pass(&s_cur.mi, out_link());
            if (!s_radio && !s_cur.net && pass != s_cur.pass) {
                uint32_t at = s_pos_ms;
                open_track(queue_pos(), true);
                if (at) seek_to(at);
            }
            post_state(TD_PLAY_PLAYING);
        }
        if (s_state == TD_PLAY_WAITING) post_state(TD_PLAY_PLAYING);

        const int64_t pass_at = esp_timer_get_time();
        const bool more = pump();
        const uint32_t pass = (uint32_t)((esp_timer_get_time() - pass_at) / 1000);
        if (pass > s_pass_most) s_pass_most = pass;
        if (!more) {
            ESP_LOGI(TAG, "end of queue");
            stop_all();
            td_post(TD_EVT_PLAYBACK_ENDED, NULL, 0);
            continue;
        }
        uint32_t lag = heard_in_ms();
        s_heard_ms = s_wind_dir ? s_pos_ms : s_pos_ms > lag ? s_pos_ms - lag : 0;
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
    if (xTaskCreatePinnedToCoreWithCaps(player_task, "play", 16 * 1024, NULL, 9, &s_task, 1, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) != pdPASS) return ESP_ERR_NO_MEM;
    return ESP_OK;
}

static bool send(cmd_t c) { return s_cmds && xQueueSend(s_cmds, &c, pdMS_TO_TICKS(50)) == pdTRUE; }
static void send_cmd(cmd_kind_t k, int32_t arg) { send((cmd_t){ .kind = k, .arg = arg }); }

esp_err_t player_play_picks_at(pick_t *picks, uint32_t n, uint32_t first_id, bool shuffle, uint32_t start_ms)
{
    app_settings()->shuffle = shuffle;
    if (picks && send((cmd_t){ .kind = C_PLAY, .arg = (int32_t)first_id, .picks = picks, .n = n, .start_ms = start_ms })) return ESP_OK;
    pick_free(picks, n);
    return ESP_FAIL;
}
static pick_t *of_list(uint32_t *ids, uint32_t n)             /* takes ids */
{
    pick_t *p = calloc(1, sizeof *p);
    if (!p) { free(ids); return NULL; }
    p->by = PICK_SONGS;
    p->ids = ids;
    p->n = n;
    return p;
}
esp_err_t player_play_list_at(uint32_t *ids, uint32_t n, uint32_t first_id, bool shuffle, uint32_t start_ms)
{
    return player_play_picks_at(of_list(ids, n), 1, first_id, shuffle, start_ms);
}
esp_err_t player_play_list(uint32_t *ids, uint32_t n, uint32_t first_id, bool shuffle) { return player_play_list_at(ids, n, first_id, shuffle, 0); }

esp_err_t player_play_at(uint32_t first_id, bool shuffle, uint32_t start_ms)
{
    app_settings()->shuffle = shuffle;
    return send((cmd_t){ .kind = C_PLAY, .arg = (int32_t)first_id, .start_ms = start_ms }) ? ESP_OK : ESP_FAIL;
}
esp_err_t player_play(uint32_t first_id, bool shuffle) { return player_play_at(first_id, shuffle, 0); }
esp_err_t player_radio(const station_t *s)
{
    station_t *mine = ps_malloc(sizeof *mine);
    if (!mine) return ESP_ERR_NO_MEM;
    *mine = *s;
    if (send((cmd_t){ .kind = C_RADIO, .st = mine })) return ESP_OK;
    free(mine);
    return ESP_FAIL;
}
bool     player_radio_on(void)   { return s_radio; }
void player_change_list(uint32_t *ids, uint32_t n)
{
    player_change_picks(of_list(ids, n), 1);
}
void player_library_changed(void) { send_cmd(C_AGAIN, 0); }
void player_look(uint32_t at, uint32_t rows) { if (atomic_exchange(&s_looks, at) != at && at != QUEUE_NONE) send((cmd_t){ .kind = C_LOOK, .arg = (int32_t)at, .n = rows }); }
void player_change_picks(pick_t *picks, uint32_t n)
{
    if (!picks || !send((cmd_t){ .kind = C_CHANGE, .picks = picks, .n = n })) pick_free(picks, n);
}

uint32_t player_current_id(void) { return s_cur_id; }
void     player_pause(bool p)        { send_cmd(p ? C_PAUSE : C_RESUME, 0); }
void     player_toggle(void)         { send_cmd(C_TOGGLE, 0); }
void     player_stop(void)           { send_cmd(C_STOP, 0); }
void     player_cover(uint32_t id)    { send_cmd(C_COVER, (int32_t)id); }
void     player_cover_came(void)     { send_cmd(C_ART, 0); }
void     player_next(void)           { send_cmd(C_NEXT, 0); }
void     player_prev(void)           { send_cmd(C_PREV, 0); }
void     player_seek(uint32_t ms) { send_cmd(C_SEEK, (int32_t)ms); }
void     player_jump(uint32_t at, uint32_t id) { send((cmd_t){ .kind = C_JUMP, .arg = (int32_t)at, .n = id }); }
bool     player_can_wind(void)       { const uint32_t id = s_cur_id; return id != LIB_NONE && !s_radio && (s_file || !library_served(id)); }
void     player_wind(int dir)        { s_wind_want = (int8_t)dir; send_cmd(C_WIND, 0); }
int      player_winding(void)        { return s_wind_dir; }
void     player_set_shuffle(bool on) { send_cmd(C_SHUFFLE, on); }
uint32_t player_position_ms(void)    { return s_pos_ms; }
int32_t  player_lead_ms(void)        { return s_lead_ms; }
uint32_t player_heard_ms(void)       { return s_heard_ms; }
bool     player_active(void)         { return s_state != TD_PLAY_STOPPED; }
