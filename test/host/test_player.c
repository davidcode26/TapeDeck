/* The player itself, winding: real files and readers, pretend codecs and speakers. The sound says where it is from: at t ms
 * into a song it is t / 2, so what comes out tells place, direction, speed and loudness. In real time: the player watches a clock. */
#include "fake.h"
#include "app/app_events.h"
#include "app/app_state.h"
#include "audio/spk_out.h"
#include "audio/usb_spk.h"
#include "audio/vu.h"
#include "bt/bt_avrc_play.h"
#include "bt/bt_source.h"
#include "encoder/impl/esp_aac_enc.h"
#include "lib/cover.h"
#include "lib/library.h"
#include "play/play_queue.h"
#include "play/player.h"
#include "server/decks.h"
#include "play/vocals.h"
#include "play/wind.h"
#include "radio/radio.h"
#include "audiofiles/m4a_writer.h"
#include "audiofiles/ogg_opus_writer.h"
#include "rec/recorder.h"
#include "audiofiles/wav_file.h"
#include <math.h>

#define CHECK(c) do { if (!(c)) { fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); _exit(1); } } while (0)
#define SOON(c) do { for (int i_ = 0; i_ < 3000 && !(c); i_++) usleep(1000); CHECK(c); } while (0)

/* ---- songs ---- */
enum { WAV, OPUS, MP3, AAC, SERVED, SCAPE, LENT, GONE, WAV_A, WAV_B, OPUS_A, OPUS_B, SUNG, BLOCKS, SONGS };          /* _A, _B: two short ones, for the join between two songs */
#define SHORT_MS 2000
/* LENT: another Tape Deck's; GONE: one that nobody gives out */
static _Atomic bool s_two;                                            /* its two sides differ */
#define LONG_MS 60000
static char s_path[SONGS][300];
static uint8_t k_fmt[SONGS] = { MF_WAV, MF_OPUS, MF_MP3, MF_M4A, MF_MP3, MF_SCAPE, MF_OPUS, MF_OPUS, MF_WAV, MF_WAV, MF_OPUS, MF_OPUS, MF_OPUS, MF_WMA };       /* SUNG: OPUS with the voice apart. BLOCKS: 370 ms in each, and only noise */
static int16_t at_ms(double ms) { return ms < 0 ? 0 : (int16_t)(ms / 2); }

#include "make_wma.h"
static void make(const char *dir)
{
    static const char *const ext[SONGS] = { "wav", "opus", "mp3", "m4a", "mp3", "scape", NULL, NULL, "wav", "wav", "opus", "opus", "opus", "wma" };
    for (int i = 0; i < SONGS; i++) snprintf(s_path[i], sizeof s_path[i], "%s/%d.%s", dir, i, ext[i]);
    asf_per = 8; asf_make(s_path[BLOCKS], 4, false, (const uint8_t *)"\xFF\xD8\xFF\xD9", 4);
    FILE *t = fopen(s_path[SCAPE], "w"); CHECK(t && fputs("scene = surf\nlength = 60 s\nseed = 3\nfade = 0\n", t) >= 0 && !fclose(t));
    const wav_fmt_t f = { 48000, 2, 16, false };
    wav_writer_t *w = wav_open(s_path[WAV], &f); CHECK(w);
    static int16_t b[LONG_MS * 48 * 2];
    for (int i = 0; i < LONG_MS * 48; i++) b[2 * i] = b[2 * i + 1] = at_ms(i / 48.0);
    CHECK(!wav_write(w, b, sizeof b) && !wav_close(w, &(rec_tags_t){ 0 }));
    for (int k = WAV_A; k <= WAV_B; k++) { w = wav_open(s_path[k], &f); CHECK(w && !wav_write(w, b, SHORT_MS * 48 * 4) && !wav_close(w, &(rec_tags_t){ 0 })); }
    for (int k = OPUS_A; k <= OPUS_B; k++) {
        oo_writer_t *q = oo_open(s_path[k], 2, 48000, 312, &(rec_tags_t){ 0 }, 0); CHECK(q);
        for (int32_t i = 0; i < SHORT_MS / 20 + 1; i++) { uint8_t pk[60] = { 0xfc }; memcpy(pk + 1, &i, 4); CHECK(!oo_write_packet(q, pk, sizeof pk, 960)); }
        CHECK(!oo_close(q, &(rec_tags_t){ 0 }, SHORT_MS * 48, NULL));
    }
    oo_writer_t *o = oo_open(s_path[OPUS], 2, 48000, 312, &(rec_tags_t){ 0 }, 0); CHECK(o);
    for (int32_t i = 0; i < LONG_MS / 20 + 1; i++) { uint8_t p[60] = { 0xfc }; memcpy(p + 1, &i, 4); CHECK(!oo_write_packet(o, p, sizeof p, 960)); }
    CHECK(!oo_close(o, &(rec_tags_t){ 0 }, LONG_MS * 48, NULL));
    const rec_tags_t apart = { .stems = true };
    CHECK((o = oo_open(s_path[SUNG], 4, 48000, 312, &apart, 0)));
    for (int32_t i = 0; i < LONG_MS / 20 + 1; i++) {
        uint8_t p[130]; size_t n = 0;
        for (int k = 0; k < 2; k++) { uint8_t q[60] = { 0xfc }; memcpy(q + 1, &i, 4); q[10] = k ? 1 : 3; n += oo_join(p + n, q, sizeof q, k); }
        CHECK(!oo_write_packet(o, p, n, 960));
    }
    CHECK(!oo_close(o, &apart, LONG_MS * 48, NULL));
    FILE *m = fopen(s_path[MP3], "wb"); CHECK(m);
    for (int32_t i = 0; i < LONG_MS * 441 / 11520; i++) {
        const size_t n = (size_t)((i + 1) * 18432000LL / 44100 - i * 18432000LL / 44100);       /* 128 kbit/s, some padded */
        uint8_t p[418] = { 0xFF, 0xFB, n > 417 ? 0x92 : 0x90, 0 }; memcpy(p + 40, &i, 4); CHECK(fwrite(p, n, 1, m) == 1);
    }
    fclose(m);
    uint8_t asc[2];
    m4a_aac_lc_asc(44100, 2, asc);
    m4a_writer_t *a = m4a_open(s_path[AAC], 44100, 2, asc, 2); CHECK(a);
    for (int32_t i = 0; i < LONG_MS * 441 / 10240; i++) { uint8_t p[300] = { 0x21 }; memcpy(p + 1, &i, 4); CHECK(!m4a_write_au(a, p, sizeof p)); }
    CHECK(!m4a_close(a, &(m4a_tags_t){ 0 }));
}

/* ---- codecs: a frame holds its number; the decoder makes the sound that belongs there ---- */
static _Atomic int s_skip;                                            /* what the encoder of the open file put in front */
static esp_audio_err_t sound(esp_audio_dec_in_raw_t *in, esp_audio_dec_out_frame_t *o, esp_audio_dec_info_t *f, int at, int n, int rate)
{
    int32_t k;
    memcpy(&k, in->buffer + at, 4);
    CHECK(o->len >= (uint32_t)n * 4);
    const int part = at == 1 && rate == 48000 ? in->buffer[10] : 0;         /* the music, or the voice: a quarter of the sound */
    for (int i = 0; i < n; i++) {
        const int16_t v = at_ms(((double)k * n + i - s_skip) * 1000 / rate);
        ((int16_t *)o->buffer)[2 * i] = ((int16_t *)o->buffer)[2 * i + 1] = part == 3 ? v - v / 4 : part == 1 ? v / 4 : v;
    }
    o->decoded_size = (uint32_t)n * 4;
    in->consumed = in->len;
    f->channel = 2;
    f->sample_rate = (uint32_t)rate;
    return 0;
}
esp_audio_err_t esp_opus_dec_open(void *c, uint32_t n, void **h) { (void)c; (void)n; *h = malloc(1); return 0; }
esp_audio_err_t esp_opus_dec_decode(void *h, esp_audio_dec_in_raw_t *i, esp_audio_dec_out_frame_t *o, esp_audio_dec_info_t *f) { (void)h; return sound(i, o, f, 1, 960, 48000); }
esp_audio_err_t esp_opus_dec_close(void *h) { free(h); return 0; }
esp_audio_err_t esp_opus_dec_reset(void *h) { (void)h; return 0; }
esp_audio_err_t esp_aac_dec_open(void *c, uint32_t n, void **h) { (void)c; (void)n; *h = malloc(1); return 0; }
esp_audio_err_t esp_aac_dec_decode(void *h, esp_audio_dec_in_raw_t *i, esp_audio_dec_out_frame_t *o, esp_audio_dec_info_t *f)
{ (void)h; return i->buffer[0] == 0xFF ? sound(i, o, f, 40, 1152, 44100) : sound(i, o, f, 1, 1024, 44100); }
esp_audio_err_t esp_aac_dec_close(void *h) { free(h); return 0; }
esp_audio_err_t esp_aac_enc_open(void *c, uint32_t n, void **h) { (void)c; (void)n; *h = malloc(1); return 0; }
esp_audio_err_t esp_aac_enc_process(void *h, esp_audio_enc_in_frame_t *i, esp_audio_enc_out_frame_t *o)
{ (void)h; CHECK(i->len == 4096); o->buffer[0] = 0xEE; memcpy(o->buffer + 1, i->buffer, 2); o->encoded_bytes = 3; return 0; }
esp_audio_err_t esp_aac_enc_get_frame_size(void *h, int *in, int *out) { (void)h; *in = 4096; *out = 1536; return 0; }
void esp_aac_enc_close(void *h) { free(h); }
esp_audio_err_t esp_sbc_enc_open(void *c, uint32_t n, void **h) { (void)c; (void)n; (void)h; return -1; }
esp_audio_err_t esp_sbc_enc_process(void *h, esp_audio_enc_in_frame_t *i, esp_audio_enc_out_frame_t *o) { (void)h; (void)i; (void)o; return -1; }
esp_audio_err_t esp_sbc_enc_get_frame_size(void *h, int *in, int *out) { (void)h; (void)in; (void)out; return -1; }
void esp_sbc_enc_close(void *h) { (void)h; }

/* ---- the voice of any song: a quarter of it, and it comes out late ---- */
#define VOX_LATE 6000
struct vocals { int16_t q[2 * VOX_LATE]; uint32_t at, held; };
static _Atomic int s_vox_open;
static _Atomic bool s_board;                 /* it can't tell a voice from the music */
bool vocals_here(void) { return !s_board; }
vocals_t *vocals_open(uint32_t rate) { CHECK(rate == 48000); usleep(300000); s_vox_open++; return calloc(1, sizeof(vocals_t)); }
void vocals_close(vocals_t *v) { if (v) s_vox_open--; free(v); }
void vocals_reset(vocals_t *v) { v->at = v->held = 0; }
uint32_t vocals_late(const vocals_t *v) { (void)v; return VOX_LATE; }
size_t vocals_split(vocals_t *v, const int16_t *pcm, size_t n, int16_t *music, int16_t *voice)
{
    size_t out = 0;
    for (size_t i = 0; i < n; i++) {
        int16_t *q = v->q + 2 * v->at; const int16_t l = q[0], r = q[1];
        q[0] = pcm[2 * i]; q[1] = pcm[2 * i + 1];
        if (++v->at == VOX_LATE) v->at = 0;
        if (v->held < VOX_LATE) { v->held++; continue; }
        voice[2 * out] = l / 4; voice[2 * out + 1] = r / 4; music[2 * out] = l - l / 4; music[2 * out + 1] = r - r / 4; out++;
    }
    return out;
}

/* ---- speakers ---- */
static pthread_mutex_t s_m = PTHREAD_MUTEX_INITIALIZER;
static int16_t s_out[48000 * 60]; static size_t s_n;            /* what the board's speaker was given */
static _Atomic bool s_bt, s_run;
static _Atomic int s_whole, s_coded, s_last_whole;            /* Bluetooth: frames of the file, and frames made here */
bool spk_out_selected(void) { return !s_bt; }
bool spk_out_start(void) { s_run = true; return true; }
void spk_out_stop(void) { s_run = false; }
bool spk_out_running(void) { return s_run; }
bool spk_out_write(const int16_t *p, size_t n)
{
    pthread_mutex_lock(&s_m);
    for (size_t i = 0; i < n && s_n < sizeof s_out / 2; i++) { CHECK(s_two || p[2 * i] == p[2 * i + 1]); s_out[s_n++] = p[2 * i]; }
    pthread_mutex_unlock(&s_m);
    return true;
}
static _Atomic int s_swaps;
/* up to 90 ms of it hadn't been heard yet */
int32_t spk_out_swap(int16_t *old, size_t want, void (*cross)(size_t), const int16_t *fresh, size_t n)
{
    pthread_mutex_lock(&s_m);
    const size_t back = s_n < 4320 ? s_n : 4320, got = back < want ? back : want;
    s_n -= back;
    for (size_t i = 0; i < got; i++) old[2 * i] = old[2 * i + 1] = s_out[s_n + i];
    pthread_mutex_unlock(&s_m);
    cross(got);
    spk_out_write(fresh, n);
    s_swaps++;
    return (int32_t)back;
}
static const bt_src_link_t k_link = { .codec = TD_CODEC_AAC, .sample_rate = 44100, .channels = 2, .mtu = 1000 };
static const td_codec_info_t k_codec;
const bt_src_link_t *bt_source_link(void) { return &k_link; }
const td_codec_info_t *bt_source_codec(void) { return &k_codec; }
bool bt_source_connected(void) { return s_bt; }
bool bt_source_streaming(void) { return s_bt && s_run; }
uint32_t bt_source_delay_ms(void) { return 150; }
void bt_source_stream_start(void) { s_run = true; }
void bt_source_stream_stop(void) { s_run = false; }
esp_err_t bt_source_send(const uint8_t *d, size_t len, uint16_t frames, uint32_t ts)
{
    (void)ts; CHECK(frames == 1);
    if (d[0] == 0xEE) { s_coded++; return 0; }
    int32_t k; CHECK(len == 300 && d[0] == 0x21); memcpy(&k, d + 1, 4); s_last_whole = k; s_whole++;
    return 0;
}
bool usb_spk_selected(void) { return false; }
bool usb_spk_ready(void) { return false; }
bool usb_spk_start(void) { return false; }
void usb_spk_stop(void) { }
bool usb_spk_running(void) { return false; }
uint32_t usb_spk_rate(void) { return 48000; }
void usb_spk_map(cm_map_t *m) { cm_default(m, 2); }
bool usb_spk_write(const int16_t *p, size_t n) { (void)p; (void)n; return false; }
uint32_t usb_spk_queued_us(void) { return 0; }

/* ---- the rest of the deck ---- */
static deck_settings_t s_cfg; deck_settings_t *app_settings(void) { return &s_cfg; }
int64_t esp_timer_get_time(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1000000LL + t.tv_nsec / 1000; }
bool library_served(uint32_t id);
static _Atomic uint32_t s_all_served;                          /* a bit for each song: the music server's (test_stream.c) */
static _Atomic int s_cant, s_cant_over;
static void forget(void);
static _Atomic bool s_fresh;      /* what was heard before the next song begins doesn't count: the one before plays on until then */
static _Atomic int s_state = -1, s_ended; static _Atomic int s_stops, s_anews; static _Atomic uint32_t s_song = LIB_NONE;
esp_err_t td_post(td_event_id_t id, const void *d, size_t n)
{
    (void)n;
    if (id == TD_EVT_PLAYBACK_STATE) { s_state = *(const td_play_state_t *)d; s_stops += s_state == TD_PLAY_STOPPED; }
    if (id == TD_EVT_PLAYBACK_TRACK) { if (atomic_exchange(&s_fresh, false)) forget(); s_anews += ((const td_now_playing_t *)d)->anew; s_song = ((const td_now_playing_t *)d)->id; }
    if (id == TD_EVT_PLAYBACK_ENDED) s_ended++;
    if (id == TD_EVT_PLAYBACK_CANT) { const td_cant_play_t *c = d; CHECK((c->deck || s_all_served) && c->served); s_cant++; s_cant_over = c->over; }
    return 0;
}
bool library_get(uint32_t id, lib_track_t *t)
{
    if (id >= SONGS) return false;
    *t = (lib_track_t){ .id = id, .format = k_fmt[id], .duration_ms = LONG_MS, .sample_rate = 48000, .channels = 2, .served = library_served(id), .size = 1000000 };
    snprintf(t->path, sizeof t->path, "%.255s", s_path[id]);
    return true;
}
static _Atomic bool s_here, s_off; static _Atomic uint32_t s_want[2];
static uint32_t s_other = LIB_NONE;          /* the music server has GONE's song, too */
static _Atomic int s_firsts;
void library_first(bool on) { s_firsts += on ? 1 : -1; if (s_firsts < 0 || s_firsts > 1) { puts("library_first: not in turn"); abort(); } }
uint32_t library_elsewhere(uint32_t id) { return id == GONE ? s_other : LIB_NONE; }
static bool s_not_lent;                      /* they are other songs then */
bool library_lent(uint32_t id) { return !s_not_lent && (id == LENT || id == GONE); }
bool library_served(uint32_t id) { return id == SERVED || (id < SONGS && s_all_served >> id & 1) || library_lent(id); }
void decks_want(uint32_t now, uint32_t next) { s_want[0] = now; s_want[1] = next; }
bool decks_reach(uint32_t id) { return !s_off && library_lent(id); }
decks_song_t decks_song(uint32_t id, char path[DECKS_PATH])
{
    if (id == GONE) return DECKS_GONE;
    if (id != LENT || !s_here) return DECKS_COMING;
    CHECK(snprintf(path, DECKS_PATH, "%s", s_path[OPUS]) < DECKS_PATH);
    return DECKS_HERE;
}
/* LENT while it comes: the WAV, as much of it as s_some says */
struct decks_early { FILE *f; uint64_t size; };
static _Atomic uint64_t s_some; static _Atomic bool s_broke, s_slow; static _Atomic int s_opened; static void (*_Atomic s_told)(void);
static size_t some_read(void *c, uint64_t at, void *b, size_t n) { decks_early_t *e = c; const uint64_t is = s_some; if (s_broke || at >= is) return 0; if (n > is - at) n = (size_t)(is - at); return fseek(e->f, (long)at, SEEK_SET) ? 0 : fread(b, 1, n, e->f); }
static uint64_t some_size(void *c) { return ((decks_early_t *)c)->size; }
static void some_close(void *c) { decks_early_t *e = c; fclose(e->f); free(e); s_opened--; }
const bf_source_t decks_early_file = { .read = some_read, .size = some_size, .close = some_close };
uint64_t decks_early_have(void *e) { (void)e; return s_broke ? DECKS_LOST : s_some; }
void decks_early_tell(void (*more)(void)) { s_told = more; }
bool decks_early_enough(const decks_early_t *e, uint64_t at) { return s_some == e->size || (!s_slow && s_some >= at + 192 * 1024); }
bool decks_early_ready(uint32_t id, uint32_t ms) { return id == LENT && !s_here && !s_broke && s_some && !s_slow && s_some >= (uint64_t)ms * 192 + 192 * 1024; }
decks_early_t *decks_early(uint32_t id, media_fmt_t *fmt)
{
    if (!decks_early_ready(id, 0)) return NULL;
    decks_early_t *e = calloc(1, sizeof *e); CHECK(e && (e->f = fopen(s_path[WAV], "rb")) && !fseek(e->f, 0, SEEK_END));
    e->size = (uint64_t)ftell(e->f); *fmt = MF_WAV; s_opened++;
    return e;
}
static void comes(uint64_t n) { s_some = n; void (*t)(void) = s_told; if (t) t(); }
static _Atomic int s_has, s_has_us;                       /* so often it was asked; and how long that takes */
bool library_has(uint32_t id) { s_has++; if (s_has_us) usleep((useconds_t)s_has_us); return id < SONGS; }
uint32_t library_count(void) { return SONGS; }
static _Atomic uint32_t s_sung = SUNG;                                 /* the copy, or a file that isn't one */
uint32_t library_karaoke(uint32_t id) { return id == OPUS || id == SUNG ? s_sung : LIB_NONE; }
bool library_aside(uint32_t id) { return id == SUNG; }
void library_all_aside(lib_all_t *a) { (void)a; }
uint32_t library_queue(uint32_t *ids, uint32_t cap, bool sh, uint32_t seed, uint32_t first) { (void)ids; (void)cap; (void)sh; (void)seed; (void)first; CHECK(0); return 0; }
uint32_t library_arrange(uint32_t *ids, uint32_t n, bool sh, uint32_t seed, uint32_t first) { (void)ids; (void)sh; (void)seed; (void)first; return n; }
lib_all_t *library_all(bool sh, uint32_t first) { (void)sh; (void)first; CHECK(0); return NULL; }
bool library_all_next(void *a, uint32_t *id) { (void)a; (void)id; return false; }
void library_all_free(lib_all_t *a) { (void)a; }
bool library_all_prev(void *a, uint32_t *id) { (void)a; (void)id; return false; }
void library_all_end(lib_all_t *a) { (void)a; }
uint32_t library_find(const char *path) { (void)path; return LIB_NONE; }
const char *library_from_name(uint32_t id) { (void)id; return ""; }
lib_all_t *library_by(lib_by_t by) { (void)by; return NULL; }           /* the shelves' views: nothing here looks at shelves */
bool library_together(lib_by_t by, uint32_t a, uint32_t b) { (void)by; return a == b; }
lib_at_t library_all_tell(const lib_all_t *a) { (void)a; return (lib_at_t){ 0, 0 }; }
void library_all_seek(lib_all_t *a, lib_at_t at) { (void)a; (void)at; }
void library_all_letter(lib_all_t *a, char c) { (void)a; (void)c; }
bool library_all_song(lib_all_t *a, uint32_t id) { (void)a; (void)id; return false; }
uint64_t library_song_key(uint32_t id) { (void)id; return 0; }
uint64_t library_file_key(uint32_t id) { (void)id; return 0; }
uint32_t library_of_song(uint64_t k) { (void)k; return LIB_NONE; }
uint32_t library_of_file(uint64_t k) { (void)k; return LIB_NONE; }
uint32_t library_changes(uint32_t *since, lib_change_t *out, uint32_t cap) { (void)since; (void)out; (void)cap; return 0; }
lib_shuffle_t *library_shuffle(uint32_t seed, bool often) { (void)seed; (void)often; return NULL; }
uint32_t library_shuffle_pos(void *s, uint32_t id) { (void)s; return id; }
void library_shuffle_free(lib_shuffle_t *s) { (void)s; }
void library_reading(bool on) { (void)on; }
const char *library_text(uint32_t id, lib_text_t what) { (void)id; (void)what; return ""; }
const char *library_title(uint32_t id, char *out) { (void)id; out[0] = 0; return out; }
uint32_t playlist_load(const char *dir, const char *name, uint32_t **ids) { (void)dir; (void)name; *ids = NULL; return 0; }
bool search_same(const char *name, const char *words) { (void)name; (void)words; return false; }
cover_t cover_find(const lib_track_t *t, uint8_t **img, size_t *len) { (void)t; (void)img; (void)len; return COVER_NONE; }
void thumbs_offer(uint32_t id, const uint8_t *img, size_t len) { (void)id; (void)img; (void)len; }
void bt_avrc_play_set_track(const td_now_playing_t *np) { (void)np; }
void bt_avrc_play_set_status(td_play_state_t st, uint32_t ms) { (void)st; (void)ms; }
void bt_avrc_play_set_art(const uint8_t *j, size_t n, uint32_t id) { (void)j; (void)n; (void)id; }
void bt_avrc_play_set_art_path(const char *p) { (void)p; }
void vu_feed(const int16_t *p, size_t n, uint8_t ch, uint32_t rate, uint32_t in) { (void)p; (void)n; (void)ch; (void)rate; (void)in; }
void vu_feed_aac(const uint8_t *a, size_t n, uint32_t rate, uint8_t ch, uint32_t in, void (*to)(const int16_t *, size_t, uint8_t, uint32_t)) { (void)a; (void)n; (void)rate; (void)ch; (void)in; (void)to; }
void vu_reset(void) { }
void vu_sooner(uint32_t ms) { (void)ms; }
#ifndef STREAMS                              /* test_stream.c has the real one */
void radio_tune(const station_t *s) { (void)s; }
void radio_play(const radio_file_t *f) { (void)f; }
bool radio_follow(const radio_file_t *f) { (void)f; return false; }
void radio_off(void) { }
radio_state_t radio_state(void) { return RADIO_JOINING; }
radio_trouble_t radio_trouble(void) { return 0; }
bool radio_is_song(void) { return true; }
void radio_station(station_t *o) { memset(o, 0, sizeof *o); }
uint32_t radio_ahead_ms(void) { return 0; }
bool radio_any(void) { return false; }
radio_got_t radio_read(uint8_t *b, size_t cap, size_t *len, air_fmt_t *f, radio_song_t *s) { (void)b; (void)cap; (void)len; (void)f; (void)s; return 0; }
void radio_trim(uint32_t *s, uint64_t *t) { *s = 0; *t = 0; }
uint32_t radio_at(void) { return 0; }
bool radio_enough(uint32_t ms) { (void)ms; return false; }
const radio_info_t *radio_info(void) { return NULL; }
#endif
uint32_t recorder_radio(void) { return 0; }
void recorder_radio_codec(const td_codec_info_t *c) { (void)c; }
void recorder_radio_song(const char *a, const char *t, bool j) { (void)a; (void)t; (void)j; }
esp_err_t recorder_radio_frame(const uint8_t *data, size_t len) { (void)data; (void)len; return 0; }

/* ---- one piece, of every kind of file ---- */
static void pieces(int song)
{
    static uint8_t buf[65536];
    media_info_t mi;
    media_reader_t *r = mr_open(s_path[song], &mi); CHECK(r);
    static decoder_t d; CHECK(decoder_open(&d, &mi));
    s_skip = mi.pre_skip;
    wind_t w = { 0 };
    for (int back = 0; back < 2; back++)
        for (uint32_t from = 0; from < LONG_MS - 1000; from += 7777) {
            CHECK(wind_piece(&w, r, &mi, &d, buf, sizeof buf, from, back) == 1);
            const size_t n = d.rate * WIND_PIECE_MS / 1000;
            CHECK(w.ch == 2 && w.frames == n && !w.pcm[0] && !w.pcm[2 * n - 1]);
            for (size_t i = n / 10; i < n * 9 / 10; i += 97) {
                const double ms = from + (double)(back ? n - 1 - i : i) * 1000 / d.rate;
                if (abs(w.pcm[2 * i] - at_ms(ms) / 4) > (song == MP3 ? 4 : 1))      /* its places are estimated: a frame */
                    { fprintf(stderr, "song %d from %u back %d sample %zu: %d, not %d\n", song, from, back, i, w.pcm[2 * i], at_ms(ms) / 4); CHECK(0); }
            }
        }
    CHECK(wind_piece(&w, r, &mi, &d, buf, sizeof buf, LONG_MS + 100, false) == 0);
    const int last = wind_piece(&w, r, &mi, &d, buf, sizeof buf, mi.duration_ms - 100, false);
    CHECK(last == 1 && w.frames && w.frames < d.rate / 5);
    wind_free(&w);
    decoder_close(&d);
    mr_close(r);
}

/* ---- the player ---- */
/* Two songs one after the other, the first ending by itself: at the join no sample is missing, none is there twice, none is made
 * quieter or mixed with the other song's. Each song's sound rises with its time, so every sample says where in its song it is from */
static void gapless(uint32_t a, uint32_t b, const char *what)
{
    uint32_t *ids = malloc(2 * sizeof *ids);
    ids[0] = a; ids[1] = b;
    media_info_t mi;
    mr_close(mr_open(s_path[b], &mi)); s_skip = mi.pre_skip;      /* what the pretended decoder has to know; the WAV has none */
    forget();
    s_song = LIB_NONE; s_ended = 0;
    const int swaps = s_swaps;
    CHECK(player_play_list(ids, 2, LIB_NONE, false) == ESP_OK);
    for (int i = 0; i < 15000 && !s_ended; i++) usleep(1000);
    CHECK(s_ended == 1);
    SOON(s_state == TD_PLAY_STOPPED);
    usleep(200000);
    CHECK(s_swaps == swaps);                                  /* nothing was faded into something else */
    pthread_mutex_lock(&s_m);
    const size_t all = (size_t)SHORT_MS * 48;
    size_t j = 0;
    for (size_t i = 1; i < s_n && !j; i++) if (s_out[i] < s_out[i - 1] - 500) j = i;      /* from the end of the first to the start of the second */
    printf("  %s: %zu samples heard, the second song begins at %zu\n", what, s_n, j);
    CHECK(j >= all && s_n >= j + all);
    for (size_t k = 0; k < all; k++) {
        const int was = s_out[j - all + k], is = s_out[j + k], should = at_ms((double)k / 48.0);
        if (was != should || is != should) { fprintf(stderr, "%s, sample %zu of %zu: %d in the first song and %d in the second, not %d\n", what, k, all, was, is, should); CHECK(0); }
    }
    for (size_t i = j + all; i < s_n; i++) CHECK(!s_out[i]);  /* and nothing but silence behind the second */
    pthread_mutex_unlock(&s_m);
}
/* A block of WMA is far longer than what the player asks for at once. All of it is heard: as long as the file says, and then the next song */
static void wma_whole(void)
{
    media_info_t mi;
    mr_close(mr_open(s_path[BLOCKS], &mi)); s_skip = 0;
    CHECK(mi.duration_ms > 110000);
    const uint32_t from = mi.duration_ms - 6000;      /* the player takes none nearer to the end than 5000 */
    uint32_t *ids = malloc(2 * sizeof *ids);
    ids[0] = BLOCKS; ids[1] = WAV_A;
    forget();
    s_two = true;
    s_song = LIB_NONE; s_ended = 0;
    CHECK(player_play_list_at(ids, 2, LIB_NONE, false, from) == ESP_OK);
    for (int i = 0; i < 20000 && !s_ended; i++) usleep(1000);
    CHECK(s_ended == 1);
    SOON(s_state == TD_PLAY_STOPPED);
    usleep(200000);
    pthread_mutex_lock(&s_m);
    const int ms = (int)(s_n / 48) - 6000 - SHORT_MS;
    pthread_mutex_unlock(&s_m);
    printf("  WMA in long blocks: %d ms more than it should be\n", ms);
    s_two = false;
    CHECK(ms > -60 && ms < 60);
}
static void forget(void) { pthread_mutex_lock(&s_m); s_n = 0; pthread_mutex_unlock(&s_m); }
static bool enough(size_t n) { pthread_mutex_lock(&s_m); const bool b = s_n > n; pthread_mutex_unlock(&s_m); return b; }
static int now_sound(void) { int v = 0; pthread_mutex_lock(&s_m); if (s_n > 400) v = s_out[s_n - 400]; pthread_mutex_unlock(&s_m); return v; }

static void play(uint32_t song, uint32_t from)
{
    media_info_t mi;
    if (song != SERVED) { mr_close(mr_open(s_path[song], &mi)); s_skip = mi.pre_skip; }
    uint32_t *ids = malloc(2 * sizeof *ids);
    ids[0] = song; ids[1] = WAV;
    s_song = LIB_NONE;
    const int stops = s_stops, anews = s_anews;
    CHECK(player_play_list(ids, 2, LIB_NONE, false) == ESP_OK);
    SOON(s_song == song);
    CHECK(s_stops == stops && s_anews == anews + 1);         /* one song in place of another isn't a stop: the screen would blink */
    (void)from;
}

/* While it winds: the sound goes that way within each piece, is a quarter as loud and an octave up. Returns where it was last. */
static double listen_back(int dir, double from)
{
    pthread_mutex_lock(&s_m);
    int right = 0, wrong = 0;
    double last = from;
    for (size_t i = 0; i + 960 < s_n; i += 480) {
        const int a = s_out[i], b = s_out[i + 960];             /* 20 ms: 40 of the song, so 20 / 4 */
        if (a < 200 || b < 200 || abs(b - a) > 12) continue;    /* the edge of a piece */
        if (abs(b - a - dir * 5) <= 2) right++; else wrong++;
        last = b * 8.0;
    }
    printf("   %+d: %d of %d as they should be, heard last %.1f s\n", dir, right, right + wrong, last / 1000);
    CHECK(right > 50 && wrong * 10 < right);
    pthread_mutex_unlock(&s_m);
    return last;
}

static void winds(uint32_t song)
{
    printf("  song %u\n", song);
    play(song, 0);
    SOON(now_sound() > 100);                                  /* at 200 ms, as loud as it is */
    CHECK(player_can_wind());
    player_wind(1);
    SOON(player_winding() == 1);
    forget();
    usleep(3000000);
    double at = listen_back(1, 0);
    CHECK(at > 9000 && at < 14500);                           /* 3 s at 4 times */
    player_wind(0);
    SOON(!player_winding());
    forget();
    SOON(now_sound() > 1000);
    double on = now_sound() * 2.0;
    printf("   goes on at %.1f s\n", on / 1000);
    CHECK(fabs(on - at) < 2500);
    usleep(200000);
    CHECK(now_sound() * 2.0 > on + 50 && now_sound() * 2.0 < on + 900);      /* at its own speed */

    player_wind(-1);
    SOON(player_winding() == -1);
    forget();
    usleep(1200000);
    const double back = listen_back(-1, on);
    CHECK(back < on - 2500 && back > on - 8000);
    player_wind(0);
    SOON(!player_winding());
    forget();
    SOON(now_sound() > 400);
    CHECK(fabs(now_sound() * 2.0 - back) < 1800);
}

/* With a cue key while it plays: no jump in the sound, no hole, and the old song is gone after 30 ms, though 90 were waiting at the speaker */
static void changes(uint32_t song, bool back)
{
    media_info_t mi;
    mr_close(mr_open(s_path[song], &mi)); s_skip = mi.pre_skip;
    uint32_t *ids = malloc(2 * sizeof *ids);
    ids[0] = song; ids[1] = WAV;
    CHECK(player_play_list_at(ids, 2, LIB_NONE, false, 20000) == ESP_OK);
    SOON(now_sound() > 9000 && now_sound() < 12000);
    forget(); SOON(enough(4800));
    const int swaps = s_swaps;
    if (back) player_prev(); else player_next();
    SOON(now_sound() < 1000);
    usleep(200000);
    pthread_mutex_lock(&s_m);
    int jump = 0;
    size_t left = 0, there = 0;
    for (size_t i = 1; i < s_n; i++) {
        const int d = abs(s_out[i] - s_out[i - 1]);
        if (d > jump) jump = d;
        if (!left && s_out[i] < 9000) left = i;
        if (!there && s_out[i] < 100) there = i;
    }
    pthread_mutex_unlock(&s_m);
    printf("  song %u, %s: steps up to %d, %zu ms\n", song, back ? "from the start" : "to the next", jump, (there - left) / 48);
    CHECK(left && there > left && jump < 60 && there - left < 48 * 40 && there - left > 48 * 10);
    CHECK(s_swaps == swaps + 1 && s_state == TD_PLAY_PLAYING && s_song == (back ? song : WAV));
}

/* The fader while a song plays: every sample is where it would have been, only the voice leaves and comes back. exact: to the bit */
static void voices(uint32_t song, uint32_t next, bool copy, const char *what)
{
    media_info_t mi; mr_close(mr_open(s_path[song], &mi)); s_skip = mi.pre_skip;
    uint32_t *ids = malloc(2 * sizeof *ids); ids[0] = song; ids[1] = next;
    player_voice(100); forget(); s_song = LIB_NONE;
    CHECK(player_play_list_at(ids, 2, LIB_NONE, false, 20000) == ESP_OK);
    SOON(s_song == song); SOON(enough(24000)); CHECK(player_can_voice());
    player_voice(0); usleep(1500000); CHECK(s_song == song && player_copy_id() == (copy ? SUNG : LIB_NONE));
    player_voice(100); usleep(1000000);
    pthread_mutex_lock(&s_m);
    size_t from = 0; while (s_out[from] < 9990) from++;                      /* the song's sound begins, at 20 s; what silence came before */
    double worst = 0; size_t low = 0, high = 0; int jump = 0;
    size_t s0 = from; while (s_out[s0] == s_out[from]) s0++;                 /* a step, each 2 ms */
    const int v0 = s_out[s0];
    for (size_t i = s0; i < s_n; i++) {
        const double v = v0 + (double)((i - s0) / 96), x = s_out[i] / v;
        if (abs(s_out[i] - s_out[i - 1]) > jump) jump = abs(s_out[i] - s_out[i - 1]);
        const double off = x > 1 ? s_out[i] - v : x < 0.75 ? 0.75 * v - s_out[i] : 0;
        if (off > worst) worst = off;
        if (fabs(s_out[i] - 0.75 * v) < 3) low++;
        if (low && fabs(s_out[i] - v) < 3) high++;
    }
    printf("  %s: %zu ms without the voice, then %zu ms with it; steps up to %d, never more than %.1f off\n", what, low / 48, high / 48, jump, worst);
    CHECK(low > 48 * 400 && high > 48 * 400 && worst < 3 && jump < 12);
    pthread_mutex_unlock(&s_m);
}
/* and from one song to the next without it: nothing is missing, not even at the end, where some of it still is on its way */
static void voiceless(void)
{
    uint32_t *ids = malloc(2 * sizeof *ids); ids[0] = WAV; ids[1] = WAV; s_skip = 0;
    player_voice(0); CHECK(player_play_list_at(ids, 2, LIB_NONE, false, 20000) == ESP_OK);
    SOON(now_sound() > 7000 && now_sound() < 9000);
    ids = malloc(2 * sizeof *ids); ids[0] = WAV_A; ids[1] = WAV_B; s_ended = 0; s_song = LIB_NONE;
    player_stop(); SOON(s_state == TD_PLAY_STOPPED); forget();
    CHECK(player_play_list(ids, 2, LIB_NONE, false) == ESP_OK);
    for (int i = 0; i < 15000 && !s_ended; i++) usleep(1000);
    CHECK(s_ended == 1); SOON(s_state == TD_PLAY_STOPPED); usleep(100000);
    pthread_mutex_lock(&s_m);
    const size_t all = SHORT_MS * 48;
    CHECK(s_n >= 2 * all && s_n < 2 * all + 480);
    for (size_t i = 0; i < 2 * all; i++) { const int v = at_ms((double)(i % all) / 48.0); if (s_out[i] != v - v / 4) { fprintf(stderr, "sample %zu: %d, not %d\n", i, s_out[i], v - v / 4); CHECK(0); } }
    pthread_mutex_unlock(&s_m);
    /* the next one has it apart in its file, and one after that hasn't */
    ids = malloc(3 * sizeof *ids); ids[0] = SUNG; ids[1] = WAV; ids[2] = OPUS; s_skip = 312;
    CHECK(player_play_list(ids, 3, LIB_NONE, false) == ESP_OK); SOON(s_song == SUNG); SOON(now_sound() > 300); CHECK(player_can_voice() && player_copy_id() == SUNG);
    player_next(); SOON(s_song == WAV); SOON(now_sound() < 50); SOON(now_sound() > 300); CHECK(player_copy_id() == LIB_NONE);
    player_next(); SOON(s_song == OPUS); CHECK(player_copy_id() == SUNG);
    player_pause(true); SOON(s_state == TD_PLAY_PAUSED); player_voice(100); usleep(50000); player_pause(false); SOON(s_state == TD_PLAY_PLAYING);
    player_voice(0); player_wind(1); SOON(player_winding() == 1); usleep(300000); player_wind(0); SOON(!player_winding());
    player_voice(100); player_stop(); SOON(s_state == TD_PLAY_STOPPED); CHECK(s_vox_open == 1);
    puts("  the voice ok");
}

int main(int argc, char **argv)
{
    CHECK(argc == 2);
    make(argv[1]);
    for (int i = WAV; i <= AAC; i++) pieces(i);

    CHECK(player_init() == ESP_OK);
    for (uint32_t i = WAV; i <= AAC; i++) winds(i);

    for (uint32_t i = WAV; i <= AAC; i++) { changes(i, false); changes(i, true); }
    /* the third song of an album: it starts there, and the one before it is still before it */
    uint32_t *album = malloc(4 * sizeof *album);
    memcpy(album, (uint32_t[]){ WAV, OPUS, MP3, AAC }, 4 * sizeof *album);
    s_song = LIB_NONE; CHECK(player_play_list(album, 4, MP3, false) == ESP_OK); SOON(s_song == MP3); CHECK(queue_pos() == 2 && queue_len() == 4);
    player_prev(); SOON(s_song == OPUS);
    player_next(); SOON(s_song == MP3); player_next(); SOON(s_song == AAC);
    play(AAC, 0); SOON(now_sound() > 1000);

    /* back to the start: it plays on from there, though the key is still held */
    player_wind(-1); SOON(player_winding() == -1); SOON(!player_winding());
    forget(); SOON(now_sound() > 20); CHECK(now_sound() < 700);
    usleep(300000); CHECK(!player_winding() && s_song == AAC && s_state == TD_PLAY_PLAYING);
    player_wind(0);

    /* another key while it winds */
    player_wind(1); SOON(player_winding() == 1); usleep(200000);
    s_skip = 0;
    player_next(); SOON(s_song == WAV); CHECK(!player_winding());
    player_wind(0);

    /* paused: heard while the key is down, and paused again further on */
    SOON(now_sound() > 50); player_pause(true); SOON(s_state == TD_PLAY_PAUSED);
    player_wind(1); SOON(player_winding() == 1); forget(); usleep(1500000);
    const double at = listen_back(1, 0);
    player_wind(0); SOON(s_state == TD_PLAY_PAUSED && !player_winding() && !s_run);
    forget(); usleep(200000); CHECK(!s_n);
    player_pause(false); SOON(now_sound() > 1000); CHECK(fabs(now_sound() * 2.0 - at) < 1500);

    /* to the end of the last song: that is the end of the tape */
    CHECK(!s_ended);
    player_wind(1); for (int i = 0; i < 20000 && !s_ended; i++) usleep(1000);
    CHECK(s_ended == 1 && s_state == TD_PLAY_STOPPED && !player_winding() && !player_can_wind());
    player_wind(0);

    /* a soundscape, made while it plays: at its start and from the middle, wound both ways, then a song after it, and one that ends by itself */
    s_two = true; s_ended = 0;
    play(SCAPE, 0); forget(); SOON(enough(48000)); CHECK(s_state == TD_PLAY_PLAYING);
    pthread_mutex_lock(&s_m); { double e = 0; for (size_t i = 0; i < s_n; i++) e += (double)s_out[i] * s_out[i]; CHECK(e / s_n > 100.0 * 100.0); } pthread_mutex_unlock(&s_m);
    CHECK(player_can_wind()); player_wind(1); SOON(player_winding() == 1); usleep(700000); player_wind(-1); SOON(player_winding() == -1); usleep(400000);
    player_wind(0); SOON(!player_winding()); CHECK(s_state == TD_PLAY_PLAYING && s_song == SCAPE);
    player_next(); SOON(s_song == WAV);
    uint32_t *late = malloc(2 * sizeof *late); late[0] = SCAPE; late[1] = WAV;
    CHECK(player_play_list_at(late, 2, LIB_NONE, false, 54500) == ESP_OK); SOON(s_song == SCAPE); SOON(player_position_ms() >= 54000);
    for (int i = 0; i < 12000 && s_song != WAV; i++) usleep(1000);
    CHECK(s_song == WAV);
    player_stop(); SOON(s_state == TD_PLAY_STOPPED); usleep(200000); s_two = false; forget();
    puts("  soundscape ok");
    gapless(WAV_A, WAV_B, "WAV to WAV");
    gapless(OPUS_A, OPUS_B, "Opus to Opus");
    gapless(WAV_A, OPUS_B, "WAV to Opus");
    wma_whole();
    puts("  gapless ok");
    voices(OPUS, WAV, true, "a song with a karaoke copy");
    voices(WAV, OPUS, false, "one without");
    voiceless();

    /* a tape that takes more than half a second to go through: put in another order while it plays, without a gap */
    enum { MANY = 20000 };
    uint32_t *many = malloc(MANY * sizeof *many); for (int i = 0; i < MANY; i++) many[i] = i % 2 ? OPUS : WAV;
    s_song = LIB_NONE; CHECK(player_play_list(many, MANY, WAV, false) == ESP_OK); SOON(s_song == WAV); SOON(now_sound() > 1000);
    s_has_us = 20;
    for (int k = 0; k < 4; k++) {
        const int asked = s_has;
        int still = 0, most = 0, done = 0;
        forget();
        player_set_shuffle(!(k % 2));
        for (int was = 0, i = 0; i < 400; i++) { usleep(5000); pthread_mutex_lock(&s_m); const int n = (int)s_n; pthread_mutex_unlock(&s_m); still = n == was ? still + 5 : 0; was = n; if (still > most) most = still; if (!done && s_has - asked >= MANY) done = i * 5; }
        fprintf(stderr, "  another order of %d songs: %d ms to go through them, the sound stood still for %d ms\n", MANY, done, most);
        CHECK(k % 2 || (s_has - asked >= MANY && done > 200));        /* back in order: nothing to go through */
        CHECK(most < 200);
    }
    s_has_us = 0; player_stop(); SOON(s_state == TD_PLAY_STOPPED);

    /* a music server's song: nothing at all */
    play(SERVED, 0);
    CHECK(!player_can_wind());
    player_wind(1); usleep(300000); CHECK(!player_winding()); player_wind(0);

    /* a song of another Tape Deck: it waits until its file is here, then it is a file like any other */
    player_stop(); SOON(s_state == TD_PLAY_STOPPED);
    uint32_t *far = malloc(3 * sizeof *far); far[0] = LENT; far[1] = GONE; far[2] = WAV;
    s_song = LIB_NONE; CHECK(player_play_list_at(far, 3, LIB_NONE, false, 20000) == ESP_OK);
    SOON(s_song == LENT); SOON(s_state == TD_PLAY_WAITING); CHECK(!player_can_wind() && s_want[0] == LENT);
    player_wind(1); usleep(100000); CHECK(!player_winding()); player_wind(0);
    forget(); usleep(100000); CHECK(!s_n);
    { media_info_t o; mr_close(mr_open(s_path[OPUS], &o)); s_skip = o.pre_skip; }
    s_here = true; SOON(s_state == TD_PLAY_PLAYING); SOON(enough(20000)); CHECK(player_can_wind() && player_position_ms() >= 20000 && player_position_ms() < 23000 && now_sound() > 9000);
    SOON(s_want[1] == GONE);                                 /* the next one is asked for already */
    player_wind(1); SOON(player_winding() == 1); usleep(300000); player_wind(0); SOON(!player_winding());
    s_skip = 0;
    player_next(); SOON(s_song == WAV); SOON(s_cant == 1); CHECK(!s_cant_over); SOON(s_state == TD_PLAY_PLAYING);         /* past the one nobody has */
    /* none of them is there: it stops, once */
    uint32_t *none = malloc(9 * sizeof *none); for (int i = 0; i < 9; i++) none[i] = GONE;
    s_cant = 0; CHECK(player_play_list(none, 9, LIB_NONE, false) == ESP_OK); SOON(s_cant_over); CHECK(s_cant == 5); SOON(s_state == TD_PLAY_STOPPED);
    /* stopped and changed while it waits */
    s_here = false; play(LENT, 0); player_pause(true); usleep(50000); player_pause(false); player_next(); SOON(s_song == WAV); play(LENT, 0); player_stop(); SOON(s_state == TD_PLAY_STOPPED);
    /* that Tape Deck isn't here: its songs are left out, but for the one that was asked for; if there are only such, they are tried */
    s_off = true; s_cant = 0;
    uint32_t *some = malloc(4 * sizeof *some); some[0] = WAV; some[1] = LENT; some[2] = GONE; some[3] = MP3;
    CHECK(player_play_list(some, 4, LIB_NONE, false) == ESP_OK); SOON(s_song == WAV); SOON(s_state == TD_PLAY_PLAYING); player_next(); SOON(s_song == MP3); CHECK(!s_cant);
    some = malloc(2 * sizeof *some); some[0] = GONE; some[1] = WAV;
    CHECK(player_play_list(some, 2, GONE, false) == ESP_OK); SOON(s_song == WAV); SOON(s_cant == 1);
    s_other = SERVED; s_cant = 0;                            /* the house's music server has it: that one plays */
    some = malloc(2 * sizeof *some); some[0] = GONE; some[1] = WAV;
    CHECK(player_play_list(some, 2, GONE, false) == ESP_OK); SOON(s_song == SERVED); CHECK(!s_cant);
    player_stop(); s_other = LIB_NONE;
    some = malloc(2 * sizeof *some); some[0] = some[1] = GONE;
    s_cant = 0; s_cant_over = false; CHECK(player_play_list(some, 2, LIB_NONE, false) == ESP_OK); SOON(s_cant_over); SOON(s_state == TD_PLAY_STOPPED);
    /* it leaves while the tape plays: its songs are gone past, without trying; the one that is waited for, too */
    s_off = false; s_here = false; s_cant = 0;
    some = malloc(4 * sizeof *some); some[0] = WAV; some[1] = LENT; some[2] = LENT; some[3] = MP3;
    CHECK(player_play_list(some, 4, LIB_NONE, false) == ESP_OK); SOON(s_song == WAV); SOON(s_state == TD_PLAY_PLAYING);
    s_off = true; s_want[0] = LIB_NONE; player_next(); SOON(s_song == MP3); CHECK(!s_cant && s_want[0] != LENT && queue_pos() == 3);
    player_jump(0, WAV); SOON(s_song == WAV); s_off = false; player_next(); SOON(s_song == LENT); SOON(s_state == TD_PLAY_WAITING);
    s_off = true; player_pause(true); player_pause(false); SOON(s_song == MP3); CHECK(s_cant == 1 && !s_cant_over);
    s_off = false;
    puts("  another deck's song ok");

    /* the same, begun while it is still coming */
    { FILE *w_ = fopen(s_path[WAV], "rb"); CHECK(w_ && !fseek(w_, 0, SEEK_END)); const uint64_t all = (uint64_t)ftell(w_), kb = 1024; fclose(w_);
      #define HEARD(ms) (now_sound() >= at_ms(ms) - 60 && now_sound() <= at_ms(ms) + 250)
      player_stop(); SOON(s_state == TD_PLAY_STOPPED); CHECK(!s_opened); s_skip = 0; s_here = false; s_cant = 0;
      uint32_t *l = malloc(3 * sizeof *l); l[0] = LENT; l[1] = WAV; l[2] = MP3; comes(100 * kb);
      CHECK(player_play_list(l, 3, LIB_NONE, false) == ESP_OK); SOON(s_song == LENT); SOON(s_state == TD_PLAY_WAITING); usleep(100000); CHECK(!s_opened);
      forget(); comes(300 * kb); SOON(s_state == TD_PLAY_PLAYING); CHECK(s_opened == 1 && !player_can_wind()); player_wind(1); usleep(100000); CHECK(!player_winding()); player_wind(0);
      /* no more comes: it waits, at what hasn't come, and goes on from there */
      SOON(s_state == TD_PLAY_WAITING); { const uint32_t at = player_position_ms(); CHECK(at > 900 && at < 1600); forget(); usleep(200000); CHECK(player_position_ms() == at && s_opened == 1);
        comes(600 * kb); SOON(s_state == TD_PLAY_PLAYING); SOON(enough(2000)); CHECK(HEARD(at)); }
      /* paused, and on again */
      comes(2000 * kb); player_pause(true); SOON(s_state == TD_PLAY_PAUSED); player_pause(false); SOON(s_state == TD_PLAY_PLAYING);
      /* to what is there, and to what isn't yet */
      player_seek(5000); SOON(player_position_ms() >= 5000); forget(); SOON(enough(3000)); CHECK(player_position_ms() < 7000 && HEARD(5000) && s_opened == 1);
      player_seek(30000); SOON(s_state == TD_PLAY_WAITING); SOON(!s_opened); CHECK(player_position_ms() == 30000 && s_song == LENT); usleep(100000); CHECK(s_state == TD_PLAY_WAITING);
      forget(); comes(6400 * kb); SOON(s_state == TD_PLAY_PLAYING); SOON(enough(3000)); CHECK(HEARD(30000) && player_position_ms() >= 30000 && player_position_ms() < 32000);
      /* all of it: it can be wound */
      comes(all); SOON(player_can_wind()); CHECK(s_state == TD_PLAY_PLAYING && s_opened == 1); player_wind(1); SOON(player_winding() == 1); player_wind(0); SOON(!player_winding());
      /* another one is asked for */
      player_next(); SOON(s_song == WAV); SOON(!s_opened); CHECK(!s_cant);
      /* it breaks off, and comes from somewhere else, whole */
      comes(600 * kb); player_jump(0, LENT); SOON(s_song == LENT); SOON(s_state == TD_PLAY_PLAYING); SOON(player_position_ms() > 400);
      s_broke = true; comes(600 * kb); SOON(s_state == TD_PLAY_WAITING); CHECK(!s_opened && s_song == LENT && player_position_ms() > 200);
      { media_info_t o; mr_close(mr_open(s_path[OPUS], &o)); s_skip = o.pre_skip; } s_here = true; SOON(s_state == TD_PLAY_PLAYING); CHECK(!s_opened); SOON(player_can_wind()); s_skip = 0;
      /* it breaks off, and nobody has it: the next one */
      player_next(); SOON(s_song == WAV); s_here = s_broke = false; player_jump(0, LENT); SOON(s_song == LENT); SOON(s_state == TD_PLAY_PLAYING); SOON(s_opened == 1);
      s_broke = s_off = true; s_told(); SOON(s_song == WAV || s_cant); player_next(); player_jump(0, LENT); s_off = s_broke = false;
      player_stop(); SOON(s_state == TD_PLAY_STOPPED); CHECK(!s_opened); s_some = 0; s_cant = 0; }
    puts("  another deck's song, begun before all of it is there ok");

    /* AAC goes to a Bluetooth speaker as it is; winding it has to be made anew, and afterwards it goes as it is again */
    player_stop(); SOON(s_state == TD_PLAY_STOPPED);
    s_bt = true;
    play(AAC, 0);
    SOON(s_whole > 30); CHECK(!s_coded);
    player_wind(1); SOON(player_winding() == 1); usleep(1500000);
    CHECK(s_coded > 30);
    const int w0 = s_whole, l0 = s_last_whole;
    player_wind(0); SOON(!player_winding()); SOON(s_whole > w0 + 10);
    const int c0 = s_coded; usleep(300000); CHECK(s_coded == c0);
    printf("  Bluetooth: from frame %d to %d\n", l0, s_last_whole);
    CHECK(s_last_whole > l0 + 100 && s_last_whole < l0 + 500);     /* 1.5 s at 4 times: 6 s, 260 frames */
    player_next(); SOON(s_song == WAV); SOON(s_coded > c0 + 20);
    const int c1 = s_coded, w1 = s_whole;
    player_prev(); SOON(s_song == AAC); SOON(s_whole > w1 + 20);     /* WAV fades out by itself, then the file's own frames */
    CHECK(s_coded > c1 + 1);                                 /* 30 ms */
    puts("winding ok");
    fflush(stdout);
    _exit(0);                                                 /* the player's task has no end */
}
