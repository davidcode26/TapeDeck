/*
 * The libraries on an emulated ESP32-S31, the boards' chip: 32 bits, its C library and memory, and FAT in flash where a board
 * has its card. Each part checks itself and says so; "EMULATOR TESTS OK" at the end is what test/emulator/run.sh looks for.
 * Kept small: the big cases run on a computer (each library's test/run.sh).
 */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "esp_heap_caps.h"
#include "esp_timer.h"
#include "esp_vfs_fat.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#define AUDIOPRINTS_OLD_PRINTS                /* still in use here, knowingly: audioprints/old.h */
#include "audioprints/print.h"
#include "audioprints/slices.h"
#include "audioprints/tones.h"
#include "lib/last_of.h"
#include "songid/song_id.h"
#include <sys/stat.h>
#include "soundscapes/scape.h"
#include "streamdb/flow.h"
#ifdef WITH_DECODER
#include "decoder/impl/esp_aac_dec.h"
#include "decoder/impl/esp_sbc_dec.h"
#include "encoder/impl/esp_sbc_enc.h"
#include "freertos/semphr.h"
#include "play/aac_room.h"
#endif

#define CHECK(x) do { if (!(x)) { printf("EMULATOR TESTS FAILED %s:%d: %s\n", __FILE__, __LINE__, #x); fflush(stdout); abort(); } } while (0)
#define D "/fat"

static uint32_t s_seed = 7;
static uint32_t chance(uint32_t n) { s_seed = s_seed * 1664525u + 1013904223u; return (uint32_t)((uint64_t)s_seed * n >> 32); }

/* ---- StreamDB ---- */
enum { ROWS = 1500 };
static bool made_up(void *arg, flow_row_t *r)
{
    static flow_new_t x;
    int *i = arg;
    if (*i == ROWS) return false;
    char title[32];
    snprintf(title, sizeof title, "Song %u", (unsigned)((uint32_t)*i * 2654435761u % 100000));
    flow_new(&x, (uint64_t)((uint32_t)*i * 2654435761u), 1, 2 + (uint32_t)*i);          /* keys in no order */
    flow_add_text(&x, title);
    flow_add_num(&x, (uint64_t)*i);
    ++*i;
    *r = x.r;
    return true;
}
static bool things(void *arg, int *at, flow_thing_t *t) { (void)arg; if (*at == 600) return false; *t = (flow_thing_t){ 1000u + (uint32_t)*at * 7, (uint32_t)*at }; ++*at; return true; }
static int s_at;
static int next_thing(void *arg, bool first, flow_thing_t *t) { if (first) s_at = 0; return things(arg, &s_at, t); }
static bool row_of(void *arg, const flow_thing_t *t, uint8_t *row) { (void)arg; for (int c = 0; c < 8; c++) row[c] = (uint8_t)(t->key * 31 + (uint32_t)c * 13); return true; }

static void streamdb(void)
{
    flow_row_t r;
    int i = 0;
    /* sorted with too little memory for all of it, so that it has to go by files */
    flow_out_t *o = flow_out_list(D "/songs.tbl", "head", 4);
    flow_t *f = flow_tee(flow_sort(flow_calls(made_up, &i), 4 * FLOW_TEXT, D "/run-"), flow_put, o);
    uint64_t last = 0;
    uint32_t n = 0;
    CHECK(o && f);
    while (flow_next(f, &r)) { CHECK(!n || r.key > last); last = r.key; n++; }
    CHECK(n == ROWS && flow_ok(f));
    flow_free(f);
    CHECK(flow_done(o, true));

    /* a change and a deletion noted beside it, and the table as it is now */
    static flow_new_t x;
    flow_row_t note[2];
    char head[4];
    flow_new(&x, 2654435761u, 1, 100000); flow_add_text(&x, "Changed"); flow_add_num(&x, 1);
    note[0] = x.r;
    note[1] = (flow_row_t){ .key = (uint64_t)(2u * 2654435761u), .n = 0, .at = 100001 };
    remove(D "/songs.new");
    CHECK(flow_note(D "/songs.new", &note[0], 1) && flow_note(D "/songs.new", &note[1], 1));
    f = flow_now(flow_table(D "/songs.tbl", head, 4), D "/songs.new", 4 * FLOW_TEXT, D "/run-");
    bool changed = false;
    for (n = 0; flow_next(f, &r); n++) {
        CHECK(r.key != (uint64_t)(2u * 2654435761u));
        if (r.key == 2654435761u) { flow_cols_t c = flow_cols(&r); changed = !strcmp(flow_text(&c), "Changed") && flow_num(&c) == 1; }
    }
    CHECK(n == ROWS - 1 && changed && flow_ok(f) && !memcmp(head, "head", 4));
    flow_free(f);

    /* any row by its number, and where a key is */
    flow_list_t *l = flow_list(D "/songs.tbl");
    uint32_t at;
    CHECK(l && flow_list_rows(l) == ROWS);
    for (int k = 0; k < 50; k++) {
        const uint32_t row = chance(ROWS);
        CHECK(flow_list_at(l, row, &r));
        const uint64_t key = r.key;
        CHECK(flow_list_find(l, key, "", 0, &at) && at == row);
    }
    flow_list_free(l);

    /* a grid with a small one beside it */
    const flow_pair_of_t of = { NULL, next_thing, row_of, NULL };
    uint32_t rows = 0, fit = 0, said = 0;
    int written = 0;
    remove(D "/fits.grid"); remove(D "/fits-new.grid");
    CHECK(flow_pair_update(D "/fits.grid", D "/fits-new.grid", 1, 1, 8, 50, &of, &rows, &written) && rows == 600 && written == 1);
    flow_pair_t *p = flow_pair(D "/fits.grid", D "/fits-new.grid", 1, 1, 8);
    static uint8_t set[600 / 8 + 1], col[600];
    memset(set, 0xff, sizeof set);
    CHECK(p && flow_pair_rows(p) == 600 && flow_pair_read(p, 3, col) && flow_pair_pick(p, 3, 128, set, true, &said));
    for (int k = 0; k < 600; k++) { CHECK(col[k] == (uint8_t)((1000u + (uint32_t)k * 7) * 31 + 39)); fit += col[k] >= 128; }
    CHECK(said == fit && fit > 100);
    flow_pair_free(p);
    printf("StreamDB: %d rows sorted by way of files, changes, a list, a grid of %u: ok\n", ROWS, (unsigned)rows);
}

/* ---- Soundscapes ---- */
static void soundscapes(void)
{
    static const char *const text[] = { "scene = surf\nseed = 3\nlength = 10 s\nfade = 0\n", "scene = rain\nseed = 3\nlength = 10 s\nfade = 0\nthunder = 0.5\n",
                                        "scene = brook\nseed = 3\nlength = 10 s\nfade = 0\n" };
    static int16_t pcm[2 * 1024];
    for (int k = 0; k < 3; k++) {
        static scape_t sc;
        CHECK(scape_parse(text[k], strlen(text[k]), &sc));
        scape_player_t *p = scape_open(&sc);
        CHECK(p);
        double sum = 0;
        int peak = 0;
        size_t all = 0;
        for (int b = 0; b < 12; b++) {                       /* a quarter of a second */
            const size_t n = scape_read(p, pcm, 1024);
            CHECK(n == 1024);
            for (size_t i = 0; i < 2 * n; i++) { sum += (double)pcm[i] * pcm[i]; if (abs(pcm[i]) > peak) peak = abs(pcm[i]); }
            all += 2 * n;
        }
        scape_close(p);
        const double db = 10 * log10(sum / (double)all / (32768.0 * 32768.0) + 1e-12);
        printf("Soundscapes: scene %d at %.1f dB, peak %d\n", k, db, peak);
        CHECK(db > -70 && db < -6 && peak < 32767);
    }
    CHECK(!scape_parse("scene = desert\n", 15, &(scape_t){ 0 }));
}

/* ---- SongID ---- */
static void songid(void)
{
    song_id_t id, back;
    char t[SONG_ID_TEXT];
    song_id_of(&id, "Africa", "Toto", "Toto IV", "1982", 295000);
    song_id_text(&id, t);
    CHECK(!strcmp(t, "506d4581-c7b8-5601-89ab-b220208496a4"));         /* what a Mac gives for it */
    CHECK(song_id_read(&back, t) && !memcmp(&back, &id, sizeof id) && !song_id_read(&back, "not one"));
    CHECK(file_id_random() != file_id_random());
    printf("SongID: %s: ok\n", t);
}

/* ---- AudioPrints ---- */
typedef struct { uint8_t steps[80 * PRINT_STEP]; int n; } heard_t;
static void to_print(void *arg, uint32_t n, const float v[TONES])
{
    heard_t *h = arg;
    if (n % TONES_STEP || h->n == 80) return;
    print_pack(v, h->steps + (size_t)h->n++ * PRINT_STEP);
}
/* a tune of its own for each number, 12 s at 8 kHz */
static void tune(int which, heard_t *h)
{
    static int16_t pcm[800];
    tones_t *t = tones_create(8000, 1, to_print, h);
    CHECK(t);
    h->n = 0;
    uint32_t s = 99u + (uint32_t)which * 7919u;
    double ph = 0, hz = 440;
    for (int b = 0; b < 120; b++) {
        if (b % 3 == 0) { s = s * 1664525u + 1013904223u; hz = 220 * pow(2, (double)(s >> 24) / 256.0 * 2.5); }
        for (int i = 0; i < 800; i++) { ph += 2 * 3.14159265358979 * hz / 8000; pcm[i] = (int16_t)(9000 * sin(ph) + 3000 * sin(2 * ph)); }
        tones_feed(t, pcm, 800);
    }
    tones_destroy(t);
}
static void audioprints(void)
{
    static heard_t a, again, b;
    uint8_t wa[PRINT_STEP], wagain[PRINT_STEP], wb[PRINT_STEP];
    tune(1, &a); tune(1, &again); tune(2, &b);
    CHECK(a.n >= 20 && a.n == again.n && !memcmp(a.steps, again.steps, (size_t)a.n * PRINT_STEP));
    print_whole(a.steps, a.n, wa); print_whole(again.steps, again.n, wagain); print_whole(b.steps, b.n, wb);
    const float same = print_alike(wa, wagain), other = print_alike(wa, wb);
    printf("AudioPrints: %d steps; a tune is %.2f like itself and %.2f like another\n", a.n, (double)same, (double)other);
    CHECK(same >= PRINT_ALIKE && other < same);
}

/* ---- AudioPrints' slices: a print made and a noisy piece of the song found in it, on each core. Core 1 has the SIMD
 * instructions, core 0 adds up in plain C, and both have to give the same, bit for bit. ---- */
enum { SL_SECS = 20, SL_HEARD = 10, SL_FROM = 49723 };
static uint32_t sl_mix(uint32_t song, uint32_t k) { uint32_t x = (song * 2654435761u) ^ (k * 40503u + 977u); x ^= x >> 13; x *= 1274126177u; return x ^ x >> 16; }
/* a made-up song: a bass note, two voices that change every 0.4 s, and a burst of hiss in some eighths of a second */
static int16_t sl_sample(uint32_t song, uint32_t i)
{
    static const float STEP[12] = { 1, 1.0595f, 1.1225f, 1.1892f, 1.2599f, 1.3348f, 1.4142f, 1.4983f, 1.5874f, 1.6818f, 1.7818f, 1.8877f };
    const uint32_t note = i / 3200;
    /* the chip's own arithmetic is of single floats: the time within the note, so that they are fine enough */
    const float t = (float)(i % 3200) / 8000, W = 6.2831853f;
    float v = 5000 * sinf(W * 55 * STEP[sl_mix(song, note / 4) % 5] * t)
            + 4000 * sinf(W * 330 * STEP[sl_mix(song, note + 1000) % 12] * t)
            + 3000 * sinf(W * 880 * STEP[sl_mix(song, note + 2000) % 12] * t);
    if (sl_mix(song, i / 1000 + 5000) % 4 == 0) v += (int)(sl_mix(song, i + 100000) % 6001) - 3000;
    return (int16_t)v;
}
typedef struct { int core; uint8_t *print[2]; int blocks; float fit[2]; long at; int sums; int64_t made_us, fit_us, scan_us; uint32_t scan_song; long scan_at; float scan_like; TaskHandle_t back; } sl_run_t;
static void sl_task(void *arg)
{
    sl_run_t *r = arg;
    slices_plan_t plan;
    CHECK(slices_plan(&plan, SLICES_CONFIRM_WIDTH, 90));      /* the wide slice, every fourth sample of it */
    const size_t B = slices_record(plan);
    static int16_t piece[2000];
    r->sums = slices_sums();
    int64_t t0 = esp_timer_get_time();
    for (uint32_t song = 0; song < 2; song++) {
        slices_t *s = slices_create(plan, 0, 0);
        CHECK(s && (r->print[song] = malloc(B * (SL_SECS / SLICES_BLOCK + 1))));
        int blocks = 0;
        for (uint32_t i = 0; i < SL_SECS * 8000; i += 2000) {
            for (uint32_t k = 0; k < 2000; k++) piece[k] = sl_sample(song + 1, i + k);
            const int16_t *q = piece; size_t left = 2000;
            while (slices_put(s, &q, &left, r->print[song] + B * (size_t)blocks)) blocks++;
        }
        while (slices_end(s, r->print[song] + B * (size_t)blocks)) blocks++;
        slices_destroy(s);
        CHECK(blocks == SL_SECS / SLICES_BLOCK);
        r->blocks = blocks;
    }
    r->made_us = esp_timer_get_time() - t0;
    /* 10 s of the first song from a place between two of its samples, under hiss half as loud as it */
    slices_heard_t *h = slices_heard_create(plan);
    CHECK(h);
    for (uint32_t i = 0; i < SL_HEARD * 8000; i += 2000) {
        for (uint32_t k = 0; k < 2000; k++) piece[k] = (int16_t)(sl_sample(1, SL_FROM + i + k) + (int)(sl_mix(99, i + k) % 8001) - 4000);
        slices_heard_put(h, piece, 2000);
    }
    t0 = esp_timer_get_time();
    for (int song = 0; song < 2; song++) r->fit[song] = slices_fit(h, r->print[song], r->blocks, song ? NULL : &r->at);
    r->fit_us = esp_timer_get_time() - t0;
    slices_heard_destroy(h);
    /* a scan: the narrow slice of both songs, their blocks in layers, front to back, signs laid on signs */
    {
        slices_plan_t thin;
        CHECK(slices_plan_make(&thin, SLICES_SCAN_WIDTH, 1));
        const size_t T = slices_record(thin);
        enum { ROWS_MOST = 2 * (SL_SECS / SLICES_BLOCK + 1) };
        struct { int song, block, hz; } row[ROWS_MOST], swap;
        uint8_t *recs = malloc(T * ROWS_MOST);
        int rows = 0;
        CHECK(recs);
        for (uint32_t song = 0; song < 2; song++) {
            slices_t *s = slices_create(thin, 0, 0);
            CHECK(s);
            int b = 0;
            for (uint32_t i = 0; i < SL_SECS * 8000; i += 2000) {
                for (uint32_t k = 0; k < 2000; k++) piece[k] = sl_sample(song + 1, i + k);
                const int16_t *q = piece; size_t left = 2000;
                while (slices_put(s, &q, &left, recs + T * (size_t)rows)) { row[rows] = (typeof(row[0])){ (int)song, b++, slices_hz(recs + T * (size_t)rows) }; rows++; }
            }
            while (slices_end(s, recs + T * (size_t)rows)) { row[rows] = (typeof(row[0])){ (int)song, b++, slices_hz(recs + T * (size_t)rows) }; rows++; }
            slices_destroy(s);
        }
        int order[ROWS_MOST];
        for (int i = 0; i < rows; i++) order[i] = i;
        for (int i = 1; i < rows; i++) for (int j = i; j > 0 && row[order[j - 1]].block > row[order[j]].block; j--) { const int o = order[j]; order[j] = order[j - 1]; order[j - 1] = o; }
        (void)swap;
        slices_scan_t *sc = slices_scan_create(thin, 2);
        CHECK(sc);
        slices_scan_start(sc);
        for (uint32_t i = 0; i < (SL_HEARD + 1) * 8000; i += 2000) {
            for (uint32_t k = 0; k < 2000; k++) piece[k] = (int16_t)(sl_sample(1, SL_FROM + i + k) + (int)(sl_mix(99, i + k) % 8001) - 4000);
            slices_scan_heard(sc, piece, 2000);
        }
        CHECK(slices_scan_part(sc));
        t0 = esp_timer_get_time();
        for (int i = 0; i < rows; i++) slices_scan_block(sc, (uint32_t)row[order[i]].song, row[order[i]].block, recs + T * (size_t)order[i]);
        r->scan_us = esp_timer_get_time() - t0;
        slices_hit_t hit[SLICES_BEST];
        CHECK(slices_scan_best(sc, hit, NULL, NULL) == 2);
        r->scan_song = hit[0].song; r->scan_at = hit[0].at; r->scan_like = hit[0].like;
        slices_scan_destroy(sc);
        free(recs);
    }
    xTaskNotifyGive(r->back);
    vTaskDelete(NULL);
}
static void slices(void)
{
    static sl_run_t run[2];
    slices_plan_t plan;
    CHECK(slices_plan(&plan, SLICES_CONFIRM_WIDTH, 90));
    for (int core = 0; core < 2; core++) {
        run[core].core = core; run[core].back = xTaskGetCurrentTaskHandle();
        CHECK(xTaskCreatePinnedToCore(sl_task, "slices", 16384, &run[core], 5, NULL, core) == pdPASS);
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
        printf("slices on core %d, adding up with %s: 2 prints of %d s made in %lld ms, 10 s found in them in %lld ms; like its own song %.1f, now at %ld, like the other %.1f\n",
               core, run[core].sums == 2 ? "SIMD" : "plain C", SL_SECS, (long long)(run[core].made_us / 1000), (long long)(run[core].fit_us / 1000),
               (double)run[core].fit[0], run[core].at, (double)run[core].fit[1]);
        CHECK(run[core].fit[0] > 1.5f * run[core].fit[1] && labs(run[core].at - SL_FROM - SL_HEARD * 8000) <= 2 * plan.every);
        /* the scan heard a second more */
        printf("slices on core %d: a scan of %d s of thin prints with signs in %lld ms; like its own song %.1f, now at %ld\n", core, 2 * SL_SECS, (long long)(run[core].scan_us / 1000), (double)run[core].scan_like, run[core].scan_at);
        CHECK(run[core].scan_song == 0 && labs(run[core].scan_at - SL_FROM - (SL_HEARD + 1) * 8000) <= 2 * 400);
    }
    CHECK(run[0].sums == 0 && run[1].sums == 2);             /* the SIMD is used, and gave what plain C gives when it was tried */
    for (int song = 0; song < 2; song++) {
        CHECK(!memcmp(run[0].print[song], run[1].print[song], slices_record(plan) * (size_t)run[0].blocks));
        CHECK(run[0].fit[song] == run[1].fit[song]);
        free(run[0].print[song]); free(run[1].print[song]);
    }
    CHECK(run[0].at == run[1].at && run[0].scan_at == run[1].scan_at && run[0].scan_like == run[1].scan_like);
    puts("slices: ok");
}

#ifdef WITH_DECODER
/* play/aac_room.h. bass.aac: 2 s of AAC+ v2 at 32 kbit/s, a tone of 60 Hz at 0.93 of full scale with a faint one of 9 kHz (made with the Mac's
 * afconvert). Without the room a third of what the chip maker's decoder gave wasn't in it */
static void bass(void)
{
    extern const uint8_t from[] asm("_binary_bass_aac_start"), to[] asm("_binary_bass_aac_end");
    esp_aac_dec_cfg_t c = { .sample_rate = 24000, .channel = 1, .bits_per_sample = 16, .no_adts_header = true, .aac_plus_enable = true };
    void *h;
    static int16_t pcm[4096] __attribute__((aligned(16)));
    CHECK(esp_aac_dec_open(&c, sizeof c, &h) == ESP_AUDIO_ERR_OK);
    const double w = 2 * M_PI * 60 / 48000;
    double s = 0, k = 0, all = 0;                            /* of 8000 samples, 10 whole waves, from the 48000th on */
    float gain = 1;
    uint32_t at = 0, n = 0;
    for (const uint8_t *p = from; p + 7 < to;) {
        const uint32_t len = (uint32_t)(p[3] & 3) << 11 | (uint32_t)p[4] << 3 | p[5] >> 5, head = p[1] & 1 ? 7 : 9;
        esp_audio_dec_in_raw_t in = { .buffer = (uint8_t *)(uintptr_t)p + head, .len = len - head };
        esp_audio_dec_out_frame_t out = { .buffer = (uint8_t *)pcm, .len = sizeof pcm };
        esp_audio_dec_info_t i = { 0 };
        aac_room_begin();
        CHECK(esp_aac_dec_decode(h, &in, &out, &i) == ESP_AUDIO_ERR_OK && i.sample_rate == 48000 && i.channel == 2);
        CHECK(aac_room_half());                              /* else the library no longer has these steps: see aac_room.h */
        aac_room_fill(pcm, out.decoded_size / 4, 2, &gain);
        for (uint32_t f = 0; f < out.decoded_size / 4; f++, at++) if (at >= 48000 && n < 8000) {
            const double v = pcm[2 * f] / 32768.0;
            s += v * sin(w * n); k += v * cos(w * n); all += v * v; n++;
        }
        p += len;
    }
    esp_aac_dec_close(h);
    s *= 2.0 / n; k *= 2.0 / n;
    const double tone = sqrt(s * s + k * k), rest = sqrt(fmax(0, all / n - tone * tone / 2));
    printf("loud bass in AAC+: a tone like it was, %.3f, and %.3f of something else\n", tone, rest);
    CHECK(n == 8000 && tone > .88 && tone < .98 && rest < .04);
    /* louder than fits: turned down around it, nothing cut off, and back to all of it later */
    gain = 1;
    int top = 0, last = 0;
    for (int b = 0; b < 12; b++) {
        for (int f = 0; f < 2048; f++) pcm[2 * f] = pcm[2 * f + 1] = (int16_t)((b == 1 ? 22000 : 8000) * sin(w * (f + 2048 * b)));
        aac_room_fill(pcm, 2048, 2, &gain);
        last = 0;
        for (int f = 0; f < 2048; f++) { const int v = abs(pcm[2 * f]); if (v > last) last = v; }
        if (last > top) top = last;
    }
    CHECK(top <= 32000 && top > 31000 && gain == 1 && last > 15900 && last <= 16000);
    puts("aac room: ok");
}

/* two of Espressif's SBC decoders at a time, as while a phone is recorded and heard (audio/monitor.c and rec/recorder.c): each gives what
 * it gives alone, taking turns with the other in one task, and in two tasks on two cores */
typedef struct { uint8_t *sbc; size_t len; int16_t *alone; size_t n; bool same; SemaphoreHandle_t done; } sbc_song_t;
static size_t sbc_step(void *h, const sbc_song_t *s, size_t *at, int16_t *pcm)      /* one packet of five frames */
{
    esp_audio_dec_in_raw_t in = { .buffer = s->sbc + *at, .len = s->len / 40 };
    size_t n = 0;
    while (in.len) {
        esp_audio_dec_out_frame_t out = { .buffer = (uint8_t *)(pcm + n), .len = 8192 - n * 2 };
        esp_audio_dec_info_t i = { 0 };
        CHECK(esp_sbc_dec_decode(h, &in, &out, &i) == ESP_AUDIO_ERR_OK && in.consumed && in.consumed <= in.len && i.channel == 2 && i.sample_rate == 44100);
        n += out.decoded_size / 2;
        in.buffer += in.consumed;
        in.len -= in.consumed;
    }
    *at += s->len / 40;
    return n;
}
static void *sbc_open(void)
{
    esp_sbc_dec_cfg_t c = ESP_SBC_DEC_CONFIG_DEFAULT();
    void *h = NULL;
    CHECK(esp_sbc_dec_open(&c, sizeof c, &h) == ESP_AUDIO_ERR_OK && h);
    return h;
}
static void sbc_task(void *arg)
{
    sbc_song_t *s = arg;
    int16_t *pcm = malloc(8192);
    CHECK(pcm);
    s->same = true;
    for (int again = 0; again < 5; again++) {
        void *h = sbc_open();
        for (size_t at = 0, from = 0; at < s->len; ) { const size_t n = sbc_step(h, s, &at, pcm); s->same = s->same && !memcmp(pcm, s->alone + from, n * 2); from += n; }
        esp_sbc_dec_close(h);
    }
    free(pcm);
    xSemaphoreGive(s->done);
    vTaskDelete(NULL);
}
static void two_sbc(void)
{
    sbc_song_t s[2] = { 0 };
    int16_t *pcm = malloc(8192);
    CHECK(pcm);
    for (int k = 0; k < 2; k++) {
        esp_sbc_enc_config_t c = ESP_SBC_STD_ENC_CONFIG_DEFAULT();
        c.sample_rate = 44100; c.ch_mode = ESP_SBC_CH_MODE_JOINT_STEREO; c.bitpool = k ? 35 : 53;
        void *e = NULL;
        CHECK(esp_sbc_enc_open(&c, sizeof c, &e) == ESP_AUDIO_ERR_OK);
        CHECK((s[k].sbc = malloc(200 * 128)) && (s[k].alone = malloc(200 * 128 * 4)) && (s[k].done = xSemaphoreCreateBinary()));
        for (int f = 0; f < 200; f++) {
            for (int i = 0; i < 128; i++) { const float t = (float)(f * 128 + i) / 44100; pcm[2 * i] = (int16_t)(9000 * sinf(6.2832f * (k ? 1234.f : 440.f) * t)); pcm[2 * i + 1] = (int16_t)(7000 * sinf(6.2832f * (k ? 90.f : 5000.f) * t)); }
            esp_audio_enc_in_frame_t in = { .buffer = (uint8_t *)pcm, .len = 512 };
            esp_audio_enc_out_frame_t out = { .buffer = s[k].sbc + s[k].len, .len = 200 * 128 - s[k].len };
            CHECK(esp_sbc_enc_process(e, &in, &out) == ESP_AUDIO_ERR_OK && out.encoded_bytes);
            s[k].len += out.encoded_bytes;
        }
        esp_sbc_enc_close(e);
        CHECK(s[k].len % 200 == 0);
        void *h = sbc_open();
        for (size_t at = 0; at < s[k].len; ) { const size_t n = sbc_step(h, &s[k], &at, pcm); memcpy(s[k].alone + s[k].n, pcm, n * 2); s[k].n += n; }
        esp_sbc_dec_close(h);
        int loud = 0;
        for (size_t i = 0; i < s[k].n; i++) if (abs(s[k].alone[i]) > loud) loud = abs(s[k].alone[i]);
        CHECK(s[k].n == 200 * 256 && loud > 8000 && loud < 10000);
    }
    void *a = sbc_open();
    const size_t free_was = heap_caps_get_free_size(MALLOC_CAP_DEFAULT);
    void *b = sbc_open();
    size_t at[2] = { 0 }, from[2] = { 0 };
    for (int p = 0; p < 80; p++) {
        const size_t n = sbc_step(p & 1 ? b : a, &s[p & 1], &at[p & 1], pcm);
        CHECK(!memcmp(pcm, s[p & 1].alone + from[p & 1], n * 2));
        from[p & 1] += n;
    }
    printf("sbc: a second decoder takes %u bytes of memory\n", (unsigned)(free_was - heap_caps_get_free_size(MALLOC_CAP_DEFAULT)));
    esp_sbc_dec_close(a); esp_sbc_dec_close(b);
    for (int k = 0; k < 2; k++) CHECK(xTaskCreatePinnedToCore(sbc_task, "sbc", 8192, &s[k], 5, NULL, k) == pdPASS);
    for (int k = 0; k < 2; k++) CHECK(xSemaphoreTake(s[k].done, pdMS_TO_TICKS(60000)) && s[k].same);
    for (int k = 0; k < 2; k++) { free(s[k].sbc); free(s[k].alone); vSemaphoreDelete(s[k].done); }
    free(pcm);
    puts("two sbc decoders at a time: ok");
}
#endif

/* FatFs makes a file larger when somebody goes to before its beginning */
static void torn_lines(void)
{
    static const char *const how[] = { "ab+", "r+b", "rb" };
    for (int i = 0; i < 3; i++) for (int k = 0; k < 3; k++) {
        const char *is[] = { "", "one\n", "one\ntw" };
        FILE *f = fopen(D "/torn", "wb"); CHECK(f); fputs(is[k], f); fclose(f);
        CHECK((f = fopen(D "/torn", how[i])));
        const int c = last_of(f);
        CHECK(c == (k == 0 ? EOF : k == 1 ? '\n' : 'w') && ftell(f) == (long)strlen(is[k]));
        fclose(f);
        struct stat st; CHECK(stat(D "/torn", &st) == 0 && st.st_size == (long)strlen(is[k]));
    }
    FILE *f = fopen(D "/torn", "wb"); fclose(f);             /* why there is last_of: without it */
    f = fopen(D "/torn", "ab+"); const int r = fseek(f, -1, SEEK_END); fclose(f);
    struct stat st; CHECK(stat(D "/torn", &st) == 0);
    printf("torn: going back from the beginning of an empty file says %d, and it has %lu bytes\n", r, (unsigned long)st.st_size);
    remove(D "/torn");
}

void app_main(void)
{
    wl_handle_t wl;
    const esp_vfs_fat_mount_config_t cfg = { .format_if_mount_failed = true, .max_files = 8, .allocation_unit_size = 4096 };
    CHECK(esp_vfs_fat_spiflash_mount_rw_wl(D, "storage", &cfg, &wl) == ESP_OK);
    const size_t before = heap_caps_get_free_size(MALLOC_CAP_DEFAULT);
    torn_lines();
    songid();
    streamdb();
    soundscapes();
    audioprints();
    slices();
#ifdef WITH_DECODER
    bass();
    two_sbc();
#endif
    vTaskDelay(pdMS_TO_TICKS(200));                          /* the two tasks that ran it are cleared away by the idle task */
    const size_t after = heap_caps_get_free_size(MALLOC_CAP_DEFAULT);
    printf("memory: %u bytes free before, %u after\n", (unsigned)before, (unsigned)after);
    CHECK(after + 4096 > before);                            /* nothing was kept */
    puts("EMULATOR TESTS OK");
    fflush(stdout);
}
