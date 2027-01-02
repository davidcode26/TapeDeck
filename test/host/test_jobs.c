/* The workbench's background jobs, with the real library, playlists, files and renderer; the codecs are
 * pretend. Run with no argument: everything. "make N": a card with N recordings and jobs for them.
 * "crash MS": works on them and is gone after MS. "finish": the rest, and nothing may be lost or doubled. */
#include "fake.h"
#include "app/app_state.h"
#include "app/power.h"
#include "lib/library.h"
#include "lib/playlist.h"
#include "play/decoder.h"
#include "audiofiles/media_read.h"
#include "play/player.h"
#include "rec/rec_files.h"
#include "rec/recorder.h"
#include "audiofiles/wav_file.h"
#include "audiofiles/flac_file.h"
#include "audiofiles/ogg_opus_writer.h"
#include "work/jobs.h"
#include <math.h>
#include "heap.h"
#include <sys/stat.h>
bool decks_ready(void);
bool decks_ready(void) { return true; }                  /* no other Tape Decks here */
bool decks_here(uint32_t id);
bool decks_here(uint32_t id) { (void)id; return false; }
uint32_t decks_there(void);
uint32_t decks_there(void) { return 0; }

#define CHECK(c) do { if (!(c)) { fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); _exit(1); } } while (0)

/* ---- the rest of the deck ---- */
static _Atomic deck_state_t s_deck = DECK_STOPPED; deck_state_t app_state_get(void) { return s_deck; }
static _Atomic int s_at_work; static _Atomic bool s_rest; static _Atomic int s_works; void power_work(bool on) { if (on) while (s_rest) usleep(1000); s_works += on; s_at_work += on ? 1 : -1; } bool power_rest(void) { return s_rest; }
uint32_t recorder_radio(void) { return 0; }
static _Atomic uint32_t s_playing = LIB_NONE; uint32_t player_current_id(void) { return s_playing; } uint32_t player_copy_id(void) { return LIB_NONE; }
static _Atomic int s_done, s_failed, s_events;
esp_err_t td_post(td_event_id_t id, const void *d, size_t n)
{ const td_job_ev_t *e = d; CHECK(id == TD_EVT_JOBS && n == sizeof *e); s_events++; if (e->state == JOB_DONE) s_done++; if (e->state == JOB_FAILED) s_failed++; return 0; }

/* ---- codecs: a packet holds the first sample of each channel ---- */
typedef struct { int ch, n; uint32_t frames; } enc_t;
static _Atomic int s_open, s_slow, s_kbps;
esp_audio_err_t esp_opus_enc_open(void *c, uint32_t n, void **h)
{ esp_opus_enc_config_t *e = c; (void)n; enc_t *x = calloc(1, sizeof *x); x->ch = e->channel; x->n = e->sample_rate / 50 * e->channel; s_kbps = e->bitrate / 1000; *h = x; s_open++; return 0; }
esp_audio_err_t esp_opus_enc_process(void *h, esp_audio_enc_in_frame_t *i, esp_audio_enc_out_frame_t *o)
{ enc_t *x = h; CHECK(i->len == (uint32_t)x->n * 2); if (s_slow) usleep((useconds_t)s_slow); o->buffer[0] = x->ch == 2 ? 0xfc : 0xf8; memcpy(o->buffer + 1, i->buffer, 4); o->encoded_bytes = 5; return 0; }
esp_audio_err_t esp_opus_enc_get_info(void *h, esp_audio_enc_info_t *i) { (void)h; (void)i; return -1; }
esp_audio_err_t esp_opus_enc_get_frame_size(void *h, int *in, int *out) { *in = ((enc_t *)h)->n * 2; *out = 1500; return 0; }
void esp_opus_enc_close(void *h) { s_open--; free(h); }
esp_audio_err_t esp_opus_dec_open(void *c, uint32_t n, void **h) { (void)n; int *x = malloc(sizeof *x); *x = ((esp_opus_dec_cfg_t *)c)->channel; *h = x; s_open++; return 0; }
esp_audio_err_t esp_opus_dec_decode(void *h, esp_audio_dec_in_raw_t *i, esp_audio_dec_out_frame_t *o, esp_audio_dec_info_t *f)
{ int ch = *(int *)h; CHECK(i->len == 5 && o->len >= 960u * 2 * (uint32_t)ch); int16_t v; memcpy(&v, i->buffer + 1, 2); for (int k = 0; k < 960 * ch; k++) ((int16_t *)o->buffer)[k] = v; o->decoded_size = 1920u * (uint32_t)ch; i->consumed = 5; f->channel = (uint8_t)ch; return 0; }
esp_audio_err_t esp_opus_dec_close(void *h) { s_open--; free(h); return 0; }
esp_audio_err_t esp_opus_dec_reset(void *h) { (void)h; return 0; }
esp_audio_err_t esp_aac_dec_open(void *c, uint32_t n, void **h) { (void)c; (void)n; (void)h; return -1; }
esp_audio_err_t esp_aac_dec_decode(void *h, esp_audio_dec_in_raw_t *i, esp_audio_dec_out_frame_t *o, esp_audio_dec_info_t *f) { (void)h; (void)i; (void)o; (void)f; return -1; }
esp_audio_err_t esp_aac_dec_close(void *h) { (void)h; return 0; }

/* the voice: a quarter of what there is, and it comes 100 frames late */
#include "play/vocals.h"
struct vocals { int16_t held[200]; uint32_t n; };
bool vocals_here(void) { return true; }
vocals_t *vocals_open(uint32_t rate) { (void)rate; s_open++; return calloc(1, sizeof(vocals_t)); }
void vocals_close(vocals_t *v) { if (v) s_open--; free(v); }
void vocals_reset(vocals_t *v) { v->n = 0; }
uint32_t vocals_late(const vocals_t *v) { (void)v; return 100; }
size_t vocals_split(vocals_t *v, const int16_t *pcm, size_t n, int16_t *music, int16_t *voice)
{
    size_t out = 0;
    for (size_t i = 0; i < n; i++) {
        int16_t in[2] = { pcm[2 * i], pcm[2 * i + 1] }, *h = v->held + 2 * (v->n % 100);
        if (v->n >= 100) { for (int c = 0; c < 2; c++) { voice[2 * out + (size_t)c] = h[c] / 4; music[2 * out + (size_t)c] = (int16_t)(h[c] - h[c] / 4); } out++; }
        memcpy(h, in, 4); v->n++;
    }
    return out;
}
static double s_two; static size_t s_ntwo;
static void two(void *ctx, int16_t *pcm, size_t frames, uint8_t ch) { (void)ctx; CHECK(ch == 2); for (size_t i = 0; i < frames; i++) s_two += pcm[2 * i]; s_ntwo += frames; }

static size_t s_six;
static void six(void *ctx, int16_t *pcm, size_t frames, uint8_t ch) { (void)ctx; CHECK(ch == 6); for (size_t i = 0; i < frames * 6; i++) if (pcm[i]) CHECK(abs(pcm[i] - 1000 * (int)(i % 6 + 1)) < 700); s_six += frames; }

/* ---- */
#define DIR_MIC TD_LIB_DIR "/Microphones/Tape 01"
static void make(const char *path, wav_fmt_t f, double sec)
{
    wav_writer_t *w = wav_open(path, &f); CHECK(w);
    size_t fb = wav_frame_bytes(&f), n = (size_t)(sec * f.rate); uint8_t *b = calloc(n, fb);
    for (size_t i = 0; i < n; i++) for (int c = 0; c < f.channels; c++) { int16_t v = (int16_t)(1000 * (c + 1)); memcpy(b + i * fb + (size_t)(c + 1) * f.bits / 8 - 2, &v, 2); }
    CHECK(wav_write(w, b, n * fb) == 0); free(b);
    const char *s = strrchr(path, '/') + 1; char t[64]; snprintf(t, sizeof t, "%.*s", (int)strcspn(s, "."), s);
    rec_tags_t g = { .title = t, .artist = "Microphones", .album = "Tape 01", .genre = "Field", .source = "Zoom H4n", .encoder = "Tape Deck 0.1", .recorded = "2026-12-22T01:02:03", .track_no = 3 };
    CHECK(wav_close(w, &g) == 0);
}
/* the same samples in both */
static bool same(const char *wav, const char *flac)
{
    bf_t *a = bf_open(wav, BF_READ), *b = bf_open(flac, BF_READ); wav_info_t wi; flac_info_t fi;
    CHECK(a && b && wav_parse(a, &wi) == 0 && flac_parse(b, &fi) == 0 && fi.frames == wi.frames && fi.fmt.bits == wi.fmt.bits && fi.fmt.channels == wi.fmt.channels && fi.fmt.rate == wi.fmt.rate);
    size_t n = (size_t)wi.frames, fb = wav_frame_bytes(&wi.fmt); uint8_t *x = malloc(n * fb), *y = malloc(n * fb); flac_reader_t *r = flac_reader(b, &fi);
    bf_seek(a, wi.data_off); bool ok = bf_read(a, x, n * fb) == n * fb && flac_read(r, y, n) == n && !memcmp(x, y, n * fb);
    flac_reader_free(r); bf_close(a); bf_close(b); free(x); free(y); return ok;
}
static void song(const char *path, const char *title, const char *artist, int sec, bool partial)
{
    rec_tags_t g = { .title = title, .artist = artist, .album = "FM", .partial = partial }; uint8_t k[5] = { 0xfc };
    oo_writer_t *w = oo_open(path, 2, 48000, 312, &g, 0); CHECK(w); for (int i = 0; i <= sec * 50; i++) CHECK(oo_write_packet(w, k, 5, 960) == 0);
    CHECK(oo_close(w, NULL, (uint64_t)sec * 48000, NULL) == 0 && library_add(path) != LIB_NONE);
}
static bool exists(const char *p) { return rf_exists(p); }
static void add(job_kind_t k, const char *src, bool del, int to) { job_t j = { .kind = (uint8_t)k, .delete_source = del, .to = (uint8_t)to, .kbps = 160, .fx = FX_DEFAULTS }; snprintf(j.src, sizeof j.src, "%s", src); CHECK(jobs_add(&j)); }
static void until(_Atomic int *v, int n) { for (int i = 0; *v < n; i++) { CHECK(i < 20000); usleep(1000); } }
static uint32_t list(job_t *l) { return jobs_list(l, JOBS_MAX); }
static void start(void) { CHECK(rf_mkdirs(DIR_MIC) == 0 && rf_mkdirs(TD_TAPE_DIR) == 0); rf_playlists_repair(TD_TAPE_DIR);        /* as the recorder does at the start */
    CHECK(library_init_at(TD_LIB_DIR, TD_ROOT "/index.bin") == 0 && jobs_init()); }
/* nobody has a codec open for good: the prints are made at the same time */
static bool all_closed(void) { for (int i = 0; s_open && i < 10000; i++) usleep(1000); return !s_open; }
static bool tmp_empty(void) { return !exists(TD_ROOT "/.jobs/work.opus") && !exists(TD_ROOT "/.jobs/work.wav") && !exists(TD_ROOT "/.jobs/work.flac"); }

/* another task looking at everything all the time, as the screen does */
static _Atomic bool s_look = true;
static void *look(void *a) { job_t *l = a; while (s_look) { list(l); lib_shelf_t s; if (library_shelf(LIB_BY_ARTIST, NULL, 0, &s)) library_shelf_free(&s); jobs_hold(); library_find(DIR_MIC "/a.wav"); usleep(300); } return NULL; }

static int crash_test(int argc, char **argv)
{
    char p[300];
    if (!strcmp(argv[1], "make")) {
        rf_mkdirs(DIR_MIC); rf_mkdirs(TD_TAPE_DIR);
        for (int i = 0; i < atoi(argv[2]); i++) { snprintf(p, sizeof p, DIR_MIC "/r%02d.wav", i); make(p, (wav_fmt_t){ 48000, 2, 16, false }, 1); snprintf(p, sizeof p, "../Library/Microphones/Tape 01/r%02d.wav", i); rf_m3u_append(TD_TAPE_DIR "/Tape 01.m3u8", p, 1, "Microphones", "r"); }
        start();
        jobs_pause(true);
        for (int i = 0; i < atoi(argv[2]); i++) { snprintf(p, sizeof p, DIR_MIC "/r%02d.wav", i); add(JOB_CONVERT, p, true, false); if (i % 3 == 0) CHECK(jobs_label(p, "Named", "Here")); }
        usleep(100000); jobs_pause(false); usleep(1000);
        return 0;
    }
    if (!strcmp(argv[1], "grow")) {                      /* the same work over and over: memory in use must not creep */
        rf_mkdirs(DIR_MIC); make(DIR_MIC "/g.wav", (wav_fmt_t){ 48000, 2, 16, false }, 1); start();
        static job_t l[JOBS_MAX]; size_t first = 0, last = 0;
        for (int round = 0; round < 60; round++) {
            for (int k = 0; k < 3; k++) {
                int want = s_done + 1;
                add(k == 1 ? JOB_EFFECTS : JOB_CONVERT, DIR_MIC "/g.wav", false, k == 1); until(&s_done, want);
                uint32_t n = list(l); char made[sizeof l[0].dst]; snprintf(made, sizeof made, "%s", l[n - 1].dst);
                CHECK(library_remove(made)); remove(made);
            }
            jobs_clear_done(); while (list(l)) usleep(500);
            usleep(2000);
            last = heap_in_use(); if (round == 20) first = last;
        }
        printf("180 jobs: %zu bytes in use after 60, %zu after 180\n", first, last);
        CHECK(last < first + 16384 && all_closed());
        return 0;
    }
    if (!strcmp(argv[1], "doom")) {                      /* a tape to be deleted, and a song on it and another tape that isn't */
        rf_mkdirs(DIR_MIC); rf_mkdirs(TD_TAPE_DIR);
        for (int i = 0; i < atoi(argv[2]) + 2; i++) {
            char q[200]; snprintf(p, sizeof p, DIR_MIC "/r%03d.wav", i); make(p, (wav_fmt_t){ 8000, 1, 16, false }, 0.1); snprintf(q, sizeof q, "../Library/Microphones/Tape 01/r%03d.wav", i);
            if (i < atoi(argv[2])) rf_m3u_append(TD_TAPE_DIR "/Tape 01.m3u8", q, 1, "Microphones", "r");
            if (i % 10 == 0) rf_m3u_append(TD_TAPE_DIR "/Tape 02.m3u8", q, 1, "Microphones", "r");
        }
        s_deck = DECK_RECORDING; start(); CHECK(jobs_delete_tape("Tape 01")); usleep(200000);
        return 0;
    }
    if (!strcmp(argv[1], "doomed")) {
        start(); static job_t l[JOBS_MAX]; for (int i = 0; list(l); i++) { CHECK(i < 20000); usleep(1000); }
        CHECK(library_count() == 2 && !exists(TD_ROOT "/.jobs/tape1.m3u8") && !exists(TD_TAPE_DIR "/Tape 01.m3u8"));
        uint32_t *ids; CHECK(playlist_load(TD_TAPE_DIR, "Tape 02", &ids) == 1); CHECK(exists(library_path(ids[0], (char[LIB_PATH_MAX]){ 0 })));
        char **q; CHECK(playlist_paths(TD_TAPE_DIR, TD_TAPE_DIR "/Tape 02.m3u8", &q) == 1 && !strcmp(q[0], DIR_MIC "/r200.wav"));
        puts("the tape and its songs are gone, the others are there");
        return 0;
    }
    s_slow = 150;
    if (!strcmp(argv[1], "crash")) { start(); jobs_pause(false); usleep((useconds_t)atoi(argv[2]) * 1000); _exit(0); }
    start(); jobs_pause(false); s_slow = 0; (void)argc;         /* "make" may be gone before its own is saved */
    static job_t l[JOBS_MAX]; uint32_t n, busy, named = 0;
    for (int i = 0; ; i++) { n = list(l); busy = 0; for (uint32_t k = 0; k < n; k++) busy += l[k].state != JOB_DONE; if (!busy) break; CHECK(i < 20000); usleep(1000); }
    CHECK(library_count() == n);
    for (uint32_t i = 0; i < n; i++) { CHECK(l[i].source_deleted && !exists(l[i].src) && !strstr(l[i].dst, "(2)")); media_info_t mi; CHECK(media_probe(l[i].dst, &mi) == 0 && mi.duration_ms == 1000 && !strcmp(mi.artist, "Microphones")); named += !strcmp(mi.title, "Named") && !strcmp(mi.place, "Here"); }
    CHECK(named == (n + 2) / 3 && !exists(TD_ROOT "/.jobs/label.bin"));
    uint32_t *ids; CHECK(playlist_load(TD_TAPE_DIR, "Tape 01", &ids) == n); for (uint32_t i = 0; i < n; i++) CHECK(strstr(library_path(ids[i], (char[LIB_PATH_MAX]){ 0 }), ".opus"));
    CHECK(tmp_empty());
    printf("%u recordings converted once each, in spite of the crashes\n", n);
    return 0;
}

int64_t esp_timer_get_time(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1000000LL + t.tv_nsec / 1000; }
int main(int argc, char **argv)
{
    if (argc > 1) return crash_test(argc, argv);
    static job_t l[JOBS_MAX], l2[JOBS_MAX]; media_info_t mi; uint32_t n;
    rf_mkdirs(DIR_MIC); rf_mkdirs(TD_TAPE_DIR);
    make(DIR_MIC "/a.wav", (wav_fmt_t){ 48000, 2, 16, false }, 3.3);
    make(DIR_MIC "/b.wav", (wav_fmt_t){ 96000, 6, 24, false }, 1.5);
    make(DIR_MIC "/c.wav", (wav_fmt_t){ 16000, 1, 16, false }, 2);
    make(DIR_MIC "/d.wav", (wav_fmt_t){ 44100, 2, 24, false }, 2);
    rf_m3u_append(TD_TAPE_DIR "/Tape 01.m3u8", "../Library/Microphones/Tape 01/a.wav", 3, "x", "a");
    rf_m3u_append(TD_TAPE_DIR "/Tape 01.m3u8", "../Library/Microphones/Tape 01/b.wav", 3, "x", "b");
    start();
    pthread_t t; pthread_create(&t, NULL, look, l2);
    CHECK(library_count() == 4);
    uint32_t *ids; CHECK(library_of_format(MF_WAV, false, &ids) == 4); free(ids);

    /* stereo, and the WAV goes: tags, length, playlist and library follow. Asked twice, done once. */
    s_deck = DECK_RECORDING;                             /* it goes on beside a recording, with what is left of the processor */
    add(JOB_CONVERT, DIR_MIC "/a.wav", true, false); add(JOB_CONVERT, DIR_MIC "/a.wav", true, false);
    until(&s_done, 1);
    n = list(l); CHECK(n == 1 && l[0].state == JOB_DONE && l[0].source_deleted && l[0].permille == 1000 && s_kbps == 160);
    CHECK(!exists(DIR_MIC "/a.wav") && !strcmp(l[0].dst, DIR_MIC "/a.opus") && media_probe(l[0].dst, &mi) == 0);
    CHECK(mi.channels == 2 && mi.duration_ms == 3300 && !strcmp(mi.title, "a") && !strcmp(mi.album, "Tape 01") && !strcmp(mi.genre, "Field") && !strcmp(mi.source, "Zoom H4n") && mi.track_no == 3);
    CHECK(library_count() == 4 && library_find(DIR_MIC "/a.wav") == LIB_NONE && library_find(l[0].dst) != LIB_NONE);
    CHECK(playlist_load(TD_TAPE_DIR, "Tape 01", &ids) == 2 && ids[0] == library_find(l[0].dst)); free(ids);

    /* six channels at 96 kHz: all six, the WAV stays; mono speech at its own rate; 44.1 kHz */
    add(JOB_CONVERT, DIR_MIC "/b.wav", false, false); add(JOB_CONVERT, DIR_MIC "/c.wav", false, false); add(JOB_CONVERT, DIR_MIC "/d.wav", false, false);
    until(&s_done, 4);
    CHECK(exists(DIR_MIC "/b.wav") && media_probe(DIR_MIC "/b.opus", &mi) == 0 && mi.channels == 6 && mi.streams == 6 && !mi.file_channels && mi.duration_ms == 1500);
    CHECK(media_probe(DIR_MIC "/c.opus", &mi) == 0 && mi.channels == 1 && mi.duration_ms == 2000);
    CHECK(media_probe(DIR_MIC "/d.opus", &mi) == 0 && mi.channels == 2 && mi.duration_ms == 2000);
    /* and every one of them where it belongs: channel c carries 1000 (c + 1) */
    bf_t *f = bf_open(DIR_MIC "/b.opus", BF_READ); size_t sz = (size_t)bf_size(f); uint8_t *d = malloc(sz); CHECK(bf_read(f, d, sz) == sz); bf_close(f);
    int seen = 0;
    for (size_t i = 0; i + 36 < sz; i++) {               /* 5 x (length, packet), then a packet */
        bool hit = true;
        for (int c = 0; c < 6 && hit; c++) { const uint8_t *q = d + i + c * 6; const uint8_t *k = q; hit = k[0] == 0xf8; if (hit && c < 5) hit = k[1] == 4; int16_t v; memcpy(&v, k + (c < 5 ? 2 : 1), 2); hit = hit && abs(v - 1000 * (c + 1)) < 30; }
        seen += hit;
    }
    free(d); CHECK(seen > 60);

    /* the same six back through six decoders: 1 3 5 to the left and 2 4 6 to the right */
    { decoder_t dec = { 0 }; media_reader_t *mr = mr_open(DIR_MIC "/b.opus", &mi); CHECK(mr && media_playable(&mi) && decoder_open(&dec, &mi) && dec.streams == 6);
      uint8_t pk[4096]; size_t len; uint32_t smp; int packets = 0;
      while (mr_read(mr, pk, sizeof pk, &len, &smp) == 1) { s_six = 0; CHECK(decoder_run(&dec, pk, len, six, NULL) == 0); CHECK(s_six == 960); packets++; }
      CHECK(packets > 70 && decoder_run(&dec, pk, 0, six, NULL) != 0);
      for (int i = 0; i < 20000; i++) { size_t n = (size_t)(rand() % 60), at = 0; uint8_t *raw = malloc(n + 1), out[64]; for (size_t k = 0; k < n; k++) raw[k] = (uint8_t)rand();
          for (int k = 0; k < 7; k++) { size_t got = opus_stream(raw, n, &at, k == 6, out, sizeof out); CHECK(got <= sizeof out && at <= n); if (!got) break; } free(raw); }
      mr_close(mr); decoder_free(&dec); }

    /* effects, to WAV and to Opus, from WAV and from Opus; the original stays */
    add(JOB_EFFECTS, DIR_MIC "/d.wav", false, true); add(JOB_EFFECTS, DIR_MIC "/a.opus", false, false);
    until(&s_done, 6);
    n = list(l);
    CHECK(!strcmp(l[4].dst, DIR_MIC "/d (edited).wav") && media_probe(l[4].dst, &mi) == 0 && mi.sample_rate == 44100 && mi.duration_ms >= 2000 && !strcmp(mi.title, "d (edited)") && exists(DIR_MIC "/d.wav"));
    CHECK(!strcmp(l[5].dst, DIR_MIC "/a (edited).opus") && media_probe(l[5].dst, &mi) == 0 && mi.duration_ms >= 3300 && !strcmp(mi.title, "a (edited)") && exists(DIR_MIC "/a.opus"));

    /* taken off the list half way: no trace, and the recording is still there */
    make(DIR_MIC "/e.wav", (wav_fmt_t){ 48000, 2, 16, false }, 20); CHECK(library_add(DIR_MIC "/e.wav") != LIB_NONE);
    s_deck = DECK_PLAYING; s_slow = 200; add(JOB_CONVERT, DIR_MIC "/e.wav", true, false);
    for (int i = 0; !exists(TD_ROOT "/.jobs/work.opus"); i++) { CHECK(i < 10000); usleep(1000); }
    CHECK(exists(TD_ROOT "/.jobs/work.opus"));
    n = list(l); CHECK(n == 7 && l[6].state == JOB_RUNNING); jobs_cancel(l[6].id); usleep(300000);
    CHECK(list(l) == 6 && tmp_empty() && exists(DIR_MIC "/e.wav") && !exists(DIR_MIC "/e.opus"));
    s_slow = 0;

    /* the song is being played: it is deleted only when that is over */
    s_playing = library_find(DIR_MIC "/e.wav"); add(JOB_CONVERT, DIR_MIC "/e.wav", true, false);
    for (int i = 0; library_find(DIR_MIC "/e.wav") != LIB_NONE; i++) { CHECK(i < 10000); usleep(1000); }
    usleep(700000); CHECK(exists(DIR_MIC "/e.wav") && exists(DIR_MIC "/e.opus")); s_playing = LIB_NONE; until(&s_done, 7); CHECK(!exists(DIR_MIC "/e.wav"));

    /* not a WAV file: says so, can be tried again; paused: nothing starts */
    rf_write_file(DIR_MIC "/bad.wav", "RIFFxxxxWAVEnonsense", 20);
    add(JOB_CONVERT, DIR_MIC "/bad.wav", true, false); until(&s_failed, 1);
    n = list(l); CHECK(l[n - 1].state == JOB_FAILED && l[n - 1].error == RN_ERR_READ && exists(DIR_MIC "/bad.wav"));
    jobs_pause(true); remove(DIR_MIC "/bad.wav"); make(DIR_MIC "/bad.wav", (wav_fmt_t){ 8000, 1, 16, false }, 1);
    jobs_retry(l[n - 1].id); usleep(300000); CHECK(jobs_paused() && jobs_hold() == HOLD_PAUSED && s_done == 7);
    jobs_pause(false); until(&s_done, 8);
    jobs_clear_done(); usleep(100000); CHECK(list(l) == 0 && all_closed());

    /* to FLAC, bit for bit; from FLAC to Opus; effects to FLAC; and what FLAC can't hold */
    add(JOB_CONVERT, DIR_MIC "/b.wav", false, RN_TO_FLAC); add(JOB_CONVERT, DIR_MIC "/d.wav", false, RN_TO_FLAC); until(&s_done, 10);
    CHECK(same(DIR_MIC "/b.wav", DIR_MIC "/b.flac") && same(DIR_MIC "/d.wav", DIR_MIC "/d.flac"));
    CHECK(media_probe(DIR_MIC "/b.flac", &mi) == 0 && mi.channels == 6 && mi.track_no == 3 && !strcmp(mi.title, "b") && library_find(DIR_MIC "/b.flac") != LIB_NONE);
    add(JOB_CONVERT, DIR_MIC "/b.flac", true, RN_TO_OPUS); add(JOB_EFFECTS, DIR_MIC "/d.flac", false, RN_TO_FLAC); until(&s_done, 12);
    n = list(l); CHECK(!exists(DIR_MIC "/b.flac") && media_probe(l[n - 2].dst, &mi) == 0 && mi.channels == 6 && mi.duration_ms == 1500 && !strcmp(mi.title, "b"));
    CHECK(!strcmp(l[n - 1].dst, DIR_MIC "/d (edited).flac") && media_probe(l[n - 1].dst, &mi) == 0 && mi.fmt == MF_FLAC && mi.duration_ms >= 2000 && mi.sample_rate == 44100);
    make(DIR_MIC "/m.wav", (wav_fmt_t){ 48000, 12, 24, false }, 1); n = (uint32_t)s_failed + 1; add(JOB_CONVERT, DIR_MIC "/m.wav", true, RN_TO_FLAC); until(&s_failed, (int)n);
    n = list(l); CHECK(l[n - 1].error == RN_ERR_KIND && exists(DIR_MIC "/m.wav") && tmp_empty() && all_closed());

    /* the speech filter, on whatever there is: 16 kHz mono, as long as the original to the sample, and in time with it: hiss, and a
     * tone from 1.000 to 1.200 s. The hiss goes down, the tone stays where it was. */
    {
        const wav_fmt_t sf[] = { { 48000, 2, 16, false }, { 44100, 1, 16, false }, { 96000, 6, 24, false }, { 16000, 1, 16, false } };
        for (int i = 0; i < 4; i++) {
            char src[200], dst[200]; snprintf(src, sizeof src, DIR_MIC "/s%d.wav", i); snprintf(dst, sizeof dst, DIR_MIC "/s%d (speech).wav", i);
            const wav_fmt_t *g = &sf[i]; const size_t fb = wav_frame_bytes(g), len = g->rate * 5 / 2 + 77; uint8_t *raw = calloc(len, fb); wav_writer_t *w = wav_open(src, g);
            for (size_t k = 0; k < len; k++) { const double sec = (double)k / g->rate; int v = rand() % 400 - 200; if (sec >= 1 && sec < 1.2) v += (int)(8000 * sin(6.2831853 * 700 * sec)); const int16_t q = (int16_t)v; for (int c = 0; c < g->channels; c++) memcpy(raw + k * fb + (size_t)(c + 1) * g->bits / 8 - 2, &q, 2); }
            CHECK(wav_write(w, raw, len * fb) == 0 && wav_close(w, &(rec_tags_t){ .title = "s", .artist = "Microphones", .album = "Tape 01" }) == 0); free(raw);
            const int want = s_done + 1; add(JOB_SPEECH, src, false, RN_TO_WAV); until(&s_done, want);
            bf_t *b = bf_open(dst, BF_READ); wav_info_t wi; CHECK(b && wav_parse(b, &wi) == 0 && wi.fmt.rate == 16000 && wi.fmt.channels == 1 && wi.frames == (uint64_t)len * 16000 / g->rate);
            int16_t *o = malloc((size_t)wi.frames * 2); CHECK(bf_seek(b, wi.data_off) == 0 && bf_read(b, o, (size_t)wi.frames * 2) == wi.frames * 2); bf_close(b);
            size_t on = 0, off = 0; double hiss = 0; for (size_t k = 0; k < wi.frames; k++) { if (abs(o[k]) > 2500) { if (!on) on = k; off = k; } if (k >= 8000 && k < 14000) hiss += (double)o[k] * o[k]; }
            fprintf(stderr, "speech %d: tone %.1f to %.1f ms, hiss %.0f\n", i, on / 16.0, off / 16.0, sqrt(hiss / 6000));
            CHECK(on >= 15840 && on <= 16160 && off >= 19040 && off <= 19360 && sqrt(hiss / 6000) < 40); free(o);
            CHECK(exists(src) && media_probe(dst, &mi) == 0 && !strcmp(mi.title, "s (speech)"));
        }
        const int want = s_done + 2; add(JOB_SPEECH, DIR_MIC "/s0.wav", false, RN_TO_OPUS); add(JOB_SPEECH, DIR_MIC "/s1.wav", false, RN_TO_FLAC); until(&s_done, want);
        CHECK(s_kbps == 32 && media_probe(DIR_MIC "/s0 (speech).opus", &mi) == 0 && mi.channels == 1 && mi.duration_ms >= 2499 && mi.duration_ms <= 2503 && media_probe(DIR_MIC "/s1 (speech).flac", &mi) == 0 && mi.sample_rate == 16000 && all_closed());
    }

    /* a karaoke copy, of stereo and of mono: two stereo streams that add up, the same song, the album's name with a word more, and its lyrics */
    {
        rf_write_file(DIR_MIC "/d.lrc", "[00:01.00]la", 12);
        const int want = s_done + 2; add(JOB_VOCALS, DIR_MIC "/d.wav", false, 0); add(JOB_VOCALS, DIR_MIC "/c.wav", false, 0); until(&s_done, want);
        const char *const made[] = { DIR_MIC "/d.karaoke.opus", DIR_MIC "/c.karaoke.opus" };
        for (int i = 0; i < 2; i++) {
            CHECK(media_probe(made[i], &mi) == 0 && mi.stems && mi.channels == 2 && mi.file_channels == 4 && mi.duration_ms == 2000 && mi.from == FROM_KARAOKE && !strcmp(mi.album, "Tape 01 (Karaoke)") && !strcmp(mi.title, i ? "c" : "d"));
            const uint32_t src = library_find(i ? DIR_MIC "/c.wav" : DIR_MIC "/d.wav"), is = library_find(made[i]);
            CHECK(src != LIB_NONE && library_song_key(src) == library_song_key(is) && library_karaoke(src) == is && library_aside(is));
            double level[2];
            for (int down = 0; down < 2; down++) {
                decoder_t dec = { 0 }; media_reader_t *mr = mr_open(made[i], &mi); decoder_voice(&dec, down ? 0 : 100); CHECK(mr && decoder_open(&dec, &mi) && dec.streams == 2);
                uint8_t pk[4096]; size_t len; uint32_t smp; s_two = 0; s_ntwo = 0;
                while (mr_read(mr, pk, sizeof pk, &len, &smp) == 1) CHECK(decoder_run(&dec, pk, len, two, NULL) == 0);
                level[down] = s_two / (double)s_ntwo; mr_close(mr); decoder_free(&dec);
            }
            fprintf(stderr, "karaoke: %.0f, without the voice %.0f\n", level[0], level[1]);
            CHECK(level[0] > 900 && level[0] < 1010 && fabs(level[1] / level[0] - 0.75) < 0.03);
        }
        char *words = media_lyrics(made[0]); CHECK(words && !strcmp(words, "[00:01.00]la") && !media_lyrics(made[1])); free(words);
        const int bad = s_failed + 1; add(JOB_VOCALS, made[0], false, 0); until(&s_failed, bad); n = list(l); CHECK(l[n - 1].error == RN_ERR_KIND && tmp_empty() && all_closed());
        add(JOB_EFFECTS, made[0], false, 0); until(&s_done, want + 1); n = list(l); CHECK(media_probe(l[n - 1].dst, &mi) == 0 && !mi.stems && mi.channels == 2 && mi.from != FROM_KARAOKE && !strcmp(mi.album, "Tape 01"));
    }

    /* names for recordings: seen at once, in the file when nobody uses it; paused or not; the last one counts */
    {
        #define L(p) DIR_MIC "/l" p
        for (int i = 0; i < 4; i++) { char p[200]; snprintf(p, sizeof p, L("%d.wav"), i); make(p, (wav_fmt_t){ 48000, 2, 16, false }, i == 3 ? 20 : 1); CHECK(library_add(p) != LIB_NONE); }
        const uint32_t a = library_find(L("0.wav")); lib_track_t t; const int done = s_done;
        s_deck = DECK_RECORDING; jobs_pause(true);
        CHECK(jobs_label(L("0.wav"), "First", "") && jobs_label(L("0.wav"), "Rehearsal", "Kitchen") && !jobs_label(L("0.wav"), "", "x")); usleep(300000);
        CHECK(library_get(a, &t) && !strcmp(t.title, "Rehearsal") && !strcmp(t.place, "Kitchen") && media_probe(L("0.wav"), &mi) == 0 && !strcmp(mi.title, "l0"));
        n = list(l); CHECK(l[n - 1].kind == JOB_LABEL && l[n - 2].kind != JOB_LABEL && !jobs_busy());
        s_deck = DECK_PLAYING; s_playing = a; CHECK(jobs_label(L("1.wav"), "Second", "")); usleep(400000);       /* this one may */
        CHECK(media_probe(L("0.wav"), &mi) == 0 && !strcmp(mi.title, "l0") && media_probe(L("1.wav"), &mi) == 0 && !strcmp(mi.title, "Second"));
        s_playing = LIB_NONE; CHECK(jobs_label(L("2.wav"), "Third", "Work")); usleep(400000);
        CHECK(media_probe(L("0.wav"), &mi) == 0 && !strcmp(mi.title, "Rehearsal") && !strcmp(mi.place, "Kitchen") && mi.duration_ms == 1000 && library_find(L("0.wav")) == a);
        CHECK(media_probe(L("2.wav"), &mi) == 0 && !strcmp(mi.place, "Work") && !exists(TD_ROOT "/.jobs/label.bin") && jobs_paused() && s_done == done);
        n = list(l); for (uint32_t i = 0; i < n; i++) CHECK(l[i].kind != JOB_LABEL);
        jobs_pause(false);
        /* named while it is being converted and the original goes: the copy has the name in the end */
        s_slow = 200; add(JOB_CONVERT, L("3.wav"), true, RN_TO_OPUS); usleep(60000); CHECK(jobs_label(L("3.wav"), "Long one", "Outdoors")); s_slow = 0;
        for (int i = 0; ; i++) { CHECK(i < 20000); usleep(1000); if (exists(L("3.wav")) || media_probe(L("3.opus"), &mi)) continue; if (!strcmp(mi.title, "Long one")) break; }
        usleep(200000); CHECK(!strcmp(mi.place, "Outdoors") && library_get(library_find_any(L("3.wav")), &t) && !strcmp(t.title, "Long one") && mi.duration_ms == 20000 && all_closed());
        /* the converted copy of a labelled one keeps both */
        const int want = s_done + 1; add(JOB_CONVERT, L("0.wav"), false, RN_TO_FLAC); until(&s_done, want); CHECK(media_probe(L("0.flac"), &mi) == 0 && !strcmp(mi.title, "Rehearsal") && !strcmp(mi.place, "Kitchen"));
        /* not one of ours: says so, and the library shows what the file says */
        rec_tags_t g = { .title = "Theirs", .artist = "x", .album = "y", .encoder = "Another" }; const wav_fmt_t fm = { 48000, 1, 16, false }; int16_t z[480] = { 0 };
        wav_writer_t *w = wav_open(L("x.wav"), &fm); CHECK(wav_write(w, z, sizeof z) == 0 && wav_close(w, &g) == 0 && library_add(L("x.wav")) != LIB_NONE);
        const int f = s_failed + 1; CHECK(jobs_label(L("x.wav"), "Mine", "")); until(&s_failed, f); CHECK(library_get(library_find(L("x.wav")), &t) && !strcmp(t.title, "Theirs"));
        s_deck = DECK_STOPPED;
    }

    /* the same song recorded over and over. May go: the one cut short, and the smaller of two as long. Not: a longer version, the
     * front and the back of one, and what has no name */
    #define FM TD_LIB_DIR "/The Band/FM"
    rf_mkdirs(FM); lib_double_t *db;
    CHECK(library_doubles(&db) == 0); free(db);
    song(FM "/s1.opus", "Song", "The Band", 10, false); song(FM "/s2.opus", "song", "The Band", 4, true); song(FM "/s3.opus", "Song", "The Band", 12, false); song(FM "/s4.opus", "Song", "The Band", 30, false);
    song(FM "/h1.opus", "Half", "The Band", 5, true); song(FM "/h2.opus", "Half", "The Band", 5, true); song(FM "/t1.opus", "Track 01", "The Band", 5, false); song(FM "/t2.opus", "Track 01", "The Band", 5, false);
    song(FM "/x1.opus", "Song", "Other", 10, false); song(FM "/u1.opus", "News", "Unknown Artist", 5, false); song(FM "/u2.opus", "News", "Unknown Artist", 5, false);
    rf_m3u_append(TD_TAPE_DIR "/Tape 02.m3u8", "../Library/The Band/FM/s2.opus", 3, "x", "a");
    n = library_doubles(&db);
    for (uint32_t i = 0; i < n; i++) fprintf(stderr, "delete %s, keep %s\n", library_path(db[i].drop, (char[LIB_PATH_MAX]){ 0 }), library_path(db[i].keep, (char[LIB_PATH_MAX]){ 0 }));
    /* the 4 s are part of the 30 s as well: the largest complete one takes its place */
    CHECK(n == 2 && library_find(FM "/s2.opus") == db[0].drop + db[1].drop - library_find(FM "/s1.opus") && db[0].keep != db[1].keep);
    jobs_clear_done(); usleep(50000); int was = s_done;
    for (uint32_t i = 0; i < n; i++) { job_t j = { .kind = JOB_DOUBLE }; snprintf(j.src, sizeof j.src, "%s", library_path(db[i].drop, (char[LIB_PATH_MAX]){ 0 })); snprintf(j.dst, sizeof j.dst, "%s", library_path(db[i].keep, (char[LIB_PATH_MAX]){ 0 })); CHECK(jobs_add(&j) && jobs_add(&j)); }
    free(db); until(&s_done, was + 2); usleep(50000);
    CHECK(s_done == was + 2 && !exists(FM "/s1.opus") && !exists(FM "/s2.opus") && exists(FM "/s3.opus") && exists(FM "/s4.opus") && library_doubles(&db) == 0); free(db);
    CHECK(playlist_load(TD_TAPE_DIR, "Tape 02", &ids) == 1 && ids[0] == library_find(FM "/s4.opus")); free(ids);
    /* the one to keep is gone or damaged: nothing is deleted */
    rf_write_file(FM "/broken.opus", "OggS", 4); was = s_failed;
    for (int i = 0; i < 2; i++) { job_t j = { .kind = JOB_DOUBLE, .src = FM "/s3.opus" }; snprintf(j.dst, sizeof j.dst, i ? FM "/none.opus" : FM "/broken.opus"); CHECK(jobs_add(&j)); until(&s_failed, was + 1 + i); }
    CHECK(exists(FM "/s3.opus") && library_find(FM "/s3.opus") != LIB_NONE);

    /* deleting: gone from the library at once; the file, its line and its title on every tape when nobody plays it and nothing is
     * recorded, paused or not. The rest of the tapes stays as it was, to the letter */
    #define DEL TD_LIB_DIR "/Del"
    rf_mkdirs(DEL); char p[300], q[300]; uint32_t v[60]; const int bad = s_failed; jobs_clear_done(); usleep(50000); const uint32_t before = list(l);
    for (int i = 0; i < 60; i++) { snprintf(p, sizeof p, DEL "/n%02d.opus", i); song(p, "N", "Del", 1, false); v[i] = library_find(p); CHECK(v[i] != LIB_NONE); }
    #define ON(tape, i) do { snprintf(q, sizeof q, "../Library/Del/n%02d.opus", i); CHECK(rf_m3u_append(TD_TAPE_DIR "/" tape ".m3u8", q, 1, "Del", "N") == 0); } while (0)
    for (int i = 0; i < 50; i++) ON("Tape 08", i);
    ON("Tape 09", 55); ON("Tape 09", 3); ON("Tape 09", 56); ON("Tape 09", 3); ON("Tape 10", 57);
    uint32_t songs; CHECK(playlist_shared(TD_TAPE_DIR, "Tape 08", v, 50, &songs) == 1 && songs == 1 && playlist_shared(TD_TAPE_DIR, "", &v[3], 1, &songs) == 2 && playlist_shared(TD_TAPE_DIR, "", &v[59], 1, &songs) == 0 && !songs);
    s_deck = DECK_RECORDING; jobs_pause(true); CHECK(jobs_delete(DEL "/n55.opus")); usleep(200000);
    CHECK(library_find(DEL "/n55.opus") == LIB_NONE && exists(DEL "/n55.opus") && list(l) == before + 1 && !jobs_busy());
    jobs_cancel(l[before].id); usleep(100000); CHECK(library_find(DEL "/n55.opus") != LIB_NONE && list(l) == before);      /* changed their mind */
    CHECK(jobs_delete(DEL "/n55.opus")); usleep(100000);
    s_playing = library_find(DEL "/n56.opus"); s_deck = DECK_PLAYING; CHECK(jobs_delete(DEL "/n56.opus")); usleep(300000);
    CHECK(!exists(DEL "/n55.opus") && exists(DEL "/n56.opus") && library_find(DEL "/n56.opus") == LIB_NONE);
    s_playing = LIB_NONE; CHECK(jobs_delete(DEL "/n57.opus")); usleep(300000); CHECK(!exists(DEL "/n56.opus") && !exists(DEL "/n57.opus") && list(l) == before);
    { FILE *g = fopen(TD_TAPE_DIR "/Tape 09.m3u8", "rb"); char s[1000] = ""; fread(s, 1, sizeof s - 1, g); fclose(g); fprintf(stderr, "%s", s);
      CHECK(!strcmp(s, "#EXTM3U\n#EXTINF:1,Del - N\n../Library/Del/n03.opus\n#EXTINF:1,Del - N\n../Library/Del/n03.opus\n")); }
    /* the tape alone; then one with its 50 songs, one of which is playing and one waits to be converted. A new recording that gets the
     * name of one already deleted stays, and so does what is on a new tape of the same name */
    CHECK(playlist_delete(TD_TAPE_DIR, "Tape 10") == 0 && playlist_delete(TD_TAPE_DIR, "Tape 10") != 0 && !jobs_delete_tape("Tape 10"));
    s_playing = v[7]; add(JOB_CONVERT, DEL "/n09.opus", true, RN_TO_FLAC); usleep(50000);
    CHECK(jobs_delete_tape("Tape 08") && !exists(TD_TAPE_DIR "/Tape 08.m3u8"));
    for (int i = 0; exists(DEL "/n49.opus") || exists(DEL "/n30.opus"); i++) { CHECK(i < 5000); usleep(1000); }
    usleep(200000); CHECK(exists(DEL "/n07.opus") && library_find(DEL "/n07.opus") == LIB_NONE && list(l) == before + 1 && l[before].kind == JOB_DELETE && !strcmp(l[before].dst, "Tape 08"));
    for (int i = 0; i < 50; i++) { snprintf(p, sizeof p, DEL "/n%02d.opus", i); CHECK(exists(p) == (i == 7)); }
    song(DEL "/n20.opus", "New", "Del", 1, false); ON("Tape 08", 20);
    s_playing = LIB_NONE; jobs_pause(false); for (int i = 0; exists(DEL "/n07.opus"); i++) { CHECK(i < 8000); usleep(1000); } usleep(200000);
    CHECK(list(l) == before && exists(DEL "/n20.opus") && library_find(DEL "/n20.opus") != LIB_NONE && !exists(TD_ROOT "/.jobs/tape1.m3u8"));
    CHECK(playlist_load(TD_TAPE_DIR, "Tape 08", &ids) == 1); free(ids); CHECK(playlist_load(TD_TAPE_DIR, "Tape 09", &ids) == 0); free(ids);
    /* the card won't: it says so, the songs are back, and once it does RETRY goes on */
    ON("Tape 11", 58); ON("Tape 11", 59); chmod(DEL, 0555); CHECK(jobs_delete_tape("Tape 11")); until(&s_failed, bad + 1);
    n = list(l); CHECK(l[n - 1].state == JOB_FAILED && library_find(DEL "/n58.opus") != LIB_NONE && exists(DEL "/n59.opus"));
    chmod(DEL, 0755); jobs_retry(l[n - 1].id); usleep(300000); CHECK(!exists(DEL "/n58.opus") && !exists(DEL "/n59.opus") && list(l) == before && exists(DEL "/n54.opus") && s_failed == bad + 1);
    /* taken off the list: the tape and its songs are there again */
    ON("Tape 12", 53); ON("Tape 12", 54); s_deck = DECK_RECORDING; CHECK(jobs_delete_tape("Tape 12")); usleep(100000); n = list(l); CHECK(library_find(DEL "/n53.opus") == LIB_NONE); jobs_cancel(l[n - 1].id); usleep(100000);
    CHECK(playlist_load(TD_TAPE_DIR, "Tape 12", &ids) == 2); free(ids);
    /* a board that records, or waits to: what isn't on the bench waits, however often it is woken */
    for (int k = 0; k < 3; k++) {
        s_deck = (deck_state_t[]){ DECK_REC_STANDBY, DECK_RECORDING, DECK_REC_PAUSED }[k]; usleep(300000);
        const int was = s_works;
        for (int i = 0; i < 5; i++) { CHECK(jobs_label(DEL "/n54.opus", "N", "Del")); usleep(40000); }
        CHECK(s_works == was);
        s_deck = DECK_STOPPED;
        for (int i = 0; s_works == was; i++) { CHECK(i < 15000); usleep(1000); }
    }
    s_look = false; pthread_join(t, NULL);
    puts("test_jobs OK");
    return 0;
}
