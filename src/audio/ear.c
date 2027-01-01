#ifdef TD_NO_EAR                             /* the boards (src/CMakeLists.txt): nothing listens to the room, and there is no ear button */
#include "audio/ear.h"
bool      ear_init(void) { return true; }
bool      ear_listening(void) { return false; }
void      ear_ask(bool on) { (void)on; }
ear_now_t ear_asked(void) { return EAR_OFF; }
bool      ear_left(uint32_t *files, int *sure) { (void)files; (void)sure; return false; }
#else
/* The ear, as ear.h says.
 *
 *     microphones ─ mono at 8 kHz, a ring of some seconds ─▶ this task: slices_find. While no song is on, a scan of all narrow slices
 *                                                        every 5 s, layer by layer; the songs it names are confirmed with what
 *                                                        comes next and with their wide ones. A song that is on is followed.
 *
 * The slices are in lib/slicebook.h, also those of songs that only other decks have. The narrow ones are read into memory when the listening
 * begins, the wide ones from the file when a song is to be confirmed. Of most songs of others there are no wide ones: such a song is listened to a
 * little longer. Songs that have none yet can't be heard. */
#include "audio/ear.h"
#include "app/app_events.h"
#include "app/app_state.h"
#include "app/disk.h"
#include "app/power.h"
#include "audio/mic.h"
#include "audio/spk_out.h"
#include "audioprints/slices.h"
#include "lib/history.h"
#include "lib/library.h"
#include "lib/slicebook.h"
#include "rec/recorder.h"
#include "soundkit/resample.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/task.h"
#include <unistd.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const char *TAG = "ear";

#if defined(ESP_PLATFORM) && !defined(TD_APP)
/* A deck scans the narrow prints where they are, on the card, and keeps none of them in memory: a library's would not fit.
 * A scan wants them in layers (every song's first block, then every second one), and the book has them song by song, so
 * they are laid out once more that way in a file of their own, which is read front to back, never sought in. The apps
 * have the memory and keep them there. */
#define ON_DISK 1
#define LAYERS TD_ROOT "/slices.lay"
#define LAYERS_MARK "TDL2"
#define LAYERS_ROOM (1024 * 1024)           /* of memory while the file is made, a few layers at a time */
#endif
#define RING   (SLICES_RATE * 10)       /* of sound between the microphone and the search, which is 40 ms behind on a chip; 160 KB */
#define EVERY  (5 * SLICES_RATE)            /* between the beginnings of two scans */
#define BLOCKS 4000                         /* of a scan between two looks at the microphones' sound */
#define MOVED  (SLICES_RATE * 3 / 10)       /* the song is elsewhere than was told */

/* the microphones' task */
static struct { rs_t *rs; int16_t mono[480], low[160]; } m;
static int16_t *s_ring;
static _Atomic uint64_t s_wr;
static _Atomic uint32_t s_when;
static _Atomic bool s_sound, s_on;
static _Atomic ear_now_t s_asked;
void ear_ask(bool on) { s_asked = on ? EAR_ON : EAR_OFF; }
ear_now_t ear_asked(void) { return s_asked; }
static _Atomic uint32_t s_left;
static _Atomic int s_sure;
#define LEFT_IS 0x80000000u
bool ear_left(uint32_t *files, int *sure)
{
    const uint32_t v = s_left;
    *files = v & ~LEFT_IS;
    *sure = *files ? 0 : s_sure;
    return v & LEFT_IS;
}
static void ask_ends(ear_now_t how) { ear_now_t was = EAR_ON; atomic_compare_exchange_strong(&s_asked, &was, how); }

static void on_sound(const int16_t *pcm, size_t frames)      /* 48 kHz stereo */
{
    while (frames) {
        const size_t k = frames < 480 ? frames : 480;
        bool any = false;
        for (size_t i = 0; i < k; i++) { m.mono[i] = (int16_t)((pcm[2 * i] + pcm[2 * i + 1]) / 2); any |= m.mono[i] != 0; }
        if (any) s_sound = true;
        const size_t n = rs_process(m.rs, m.mono, k, m.low, 160);
        const uint64_t w = s_wr;
        for (size_t i = 0; i < n; i++) s_ring[(w + i) % RING] = m.low[i];
        s_wr = w + n;
        pcm += 2 * k;
        frames -= k;
    }
    s_when = (uint32_t)(esp_timer_get_time() / 1000);
}

/* the slices. narrow: in memory, or NULL and only in the book */
typedef struct { uint64_t file; uint32_t ms, n; const uint8_t *narrow; } song_t;
static struct { song_t *song; uint8_t *all; uint32_t songs, layers; FILE *lay; char *lay_buf; long lay_from; uint8_t rec[SLICE_NARROW]; } lib;

static void lib_close(void)
{
    free(lib.all);
    free(lib.song);
    if (lib.lay) fclose(lib.lay);
    free(lib.lay_buf);
    memset(&lib, 0, sizeof lib);
}
/* As many of a song's blocks as there are; -1: there is nothing of it. Found anew each time: when a book is tidied, its songs get other numbers */
static int blocks_of(slices_kind_t kind, const song_t *s, uint32_t first, uint32_t n, uint8_t *out)
{
    book_t *b = slicebook(kind);
    const uint32_t at = book_find(b, s->file, s->ms);
    return at == BOOK_NONE ? -1 : n ? (int)book_read(b, at, first, n, out, false) : 0;
}
#ifdef ON_DISK
/* The file of layers, made anew when the book has other songs than it was made from. It begins with LAYERS_MARK, how many songs, how many blocks they have, and
 * a sum over which songs they are. */
static bool layers_open(void)
{
    uint32_t head[3] = { lib.songs, 0, 2166136261u }, has[3];
    for (uint32_t i = 0; i < lib.songs; i++) { head[1] += lib.song[i].n; head[2] = (head[2] ^ (uint32_t)(lib.song[i].file ^ lib.song[i].file >> 32)) * 16777619u; }
    char magic[4];
    FILE *l = fopen(LAYERS, "rb");
    if (l && (fread(magic, 4, 1, l) != 1 || memcmp(magic, LAYERS_MARK, 4) || fread(has, sizeof has, 1, l) != 1 || memcmp(has, head, sizeof head))) { fclose(l); l = NULL; }
    if (!l) {
        const int64_t t0 = esp_timer_get_time();
        const size_t row = (size_t)lib.songs * SLICE_NARROW;                /* one layer of all songs */
        const uint32_t deep = row >= LAYERS_ROOM ? 1 : (uint32_t)(LAYERS_ROOM / row);
        uint8_t *b = heap_caps_malloc(row * deep, MALLOC_CAP_SPIRAM);
        bool ok = b && (l = fopen(LAYERS, "wb")) && fwrite(LAYERS_MARK, 4, 1, l) == 1 && fwrite(head, sizeof head, 1, l) == 1;
        for (uint32_t from = 0; ok && from < lib.layers; from += deep) {
            for (uint32_t i = 0; ok && i < lib.songs; i++) {
                const song_t *s = &lib.song[i];
                if (s->n <= from) continue;
                const uint32_t n = s->n - from < deep ? s->n - from : deep;
                ok = blocks_of(SLICES_NARROW, s, from, n, b + (size_t)i * deep * SLICE_NARROW) == (int)n;
            }
            for (uint32_t k = 0; ok && k < deep && from + k < lib.layers; k++)
                for (uint32_t i = 0; ok && i < lib.songs; i++)
                    if (lib.song[i].n > from + k) ok = fwrite(b + ((size_t)i * deep + k) * SLICE_NARROW, SLICE_NARROW, 1, l) == 1;
        }
        free(b);
        if (l) ok = !fclose(l) && ok;
        l = ok ? fopen(LAYERS, "rb") : NULL;
        if (!l) { ESP_LOGE(TAG, "%s can't be made", LAYERS); remove(LAYERS); return false; }
        ESP_LOGI(TAG, "the slices in layers for scanning: made in %u ms", (unsigned)((esp_timer_get_time() - t0) / 1000));
    }
    lib.lay = l;
    lib.lay_from = 4 + (long)sizeof head;
    if ((lib.lay_buf = heap_caps_malloc(16 * 1024, MALLOC_CAP_SPIRAM))) setvbuf(l, lib.lay_buf, _IOFBF, 16 * 1024);
    return true;
}
#endif
static bool lib_open(void)
{
    book_t *b = slicebook(SLICES_NARROW);
    const uint32_t all = b && slicebook(SLICES_WIDE) ? book_count(b) : 0;
    const int64_t began = esp_timer_get_time(); (void)began;
    size_t blocks = 0;
    if (!all || !(lib.song = heap_caps_malloc(all * sizeof *lib.song, MALLOC_CAP_SPIRAM))) return false;
    for (uint32_t i = 0; i < all; i++) {
        book_song_t s;
        if (!book_get(b, i, &s) || !s.n || library_of_file(s.file) == LIB_NONE) continue;
        lib.song[lib.songs++] = (song_t){ .file = s.file, .ms = s.ms, .n = s.n };
        blocks += s.n;
        if (s.n > lib.layers) lib.layers = s.n;
    }
    if (!lib.songs) return false;
#ifdef ON_DISK
    const bool ok = layers_open();
#else
    bool ok = (lib.all = malloc(blocks * SLICE_NARROW)) != NULL;
    uint8_t *to = lib.all;
    for (uint32_t i = 0; ok && i < lib.songs; i++) {
        song_t *s = &lib.song[i];
        /* one that can't be read is never found: 0 is a block without a slice */
        if (blocks_of(SLICES_NARROW, s, 0, s->n, to) != (int)s->n) memset(to, 0, (size_t)s->n * SLICE_NARROW);
        s->narrow = to;
        to += (size_t)s->n * SLICE_NARROW;
    }
#endif
    ESP_LOGI(TAG, "%u songs have slices to listen for, %u KB, the longest of %u blocks; after %u ms", (unsigned)lib.songs, (unsigned)(blocks * SLICE_NARROW / 1024), (unsigned)lib.layers, (unsigned)((esp_timer_get_time() - began) / 1000));
    return ok;
}
static int read_narrow(void *arg, uint32_t song, int first, int n, uint8_t *out)
{
    (void)arg;
    if (song >= lib.songs || first < 0 || n <= 0 || (uint32_t)first >= lib.song[song].n) return 0;
    const song_t *s = &lib.song[song];
    const int got = (uint32_t)(first + n) > s->n ? (int)s->n - first : n;
    if (!s->narrow) return blocks_of(SLICES_NARROW, s, (uint32_t)first, (uint32_t)got, out);
    memcpy(out, s->narrow + (size_t)first * SLICE_NARROW, (size_t)got * SLICE_NARROW);
    return got;
}
/* -1: there are none of that song */
static int read_wide(void *arg, uint32_t song, int first, int n, uint8_t *out)
{
    (void)arg;
    return song >= lib.songs ? -1 : blocks_of(SLICES_WIDE, &lib.song[song], (uint32_t)(first < 0 ? 0 : first), first < 0 || n <= 0 ? 0 : (uint32_t)n, out);
}
static bool kin(void *arg, uint32_t a, uint32_t b) { (void)arg; return a == b || (a < lib.songs && b < lib.songs && library_one_song(lib.song[a].file, lib.song[b].file)); }

/* the ear's own task */
static struct {
    slices_find_t *f;
    uint64_t rd;                            /* samples taken out of the ring; */
    int64_t  fed, asked, scanned;           /* given to the search; when it was asked last; when the last scan began */
    uint32_t when;                          /* the newest of them came then */
    bool     scanning;
    uint32_t layer, next;
    bool     on, have, placed;
    uint32_t song;
    int64_t  first, shift;                  /* when it was named; where it was told to be, less `fed` */
    int64_t  mark[SLICES_PLACES]; int marks;        /* the places that were told, less `fed` */
} e;

static bool song_of(uint64_t file, lib_track_t *t)
{
    uint32_t *ids, id = library_of_file(file);
    if (id == LIB_NONE) return false;
    if (library_files(id, &ids)) id = ids[0];
    free(ids);
    return library_get(id, t);
}
static void show(uint32_t id)
{
    static uint32_t shown = LIB_NONE;
    if (id != shown) { shown = id; td_post(TD_EVT_NEARBY, &id, sizeof id); }
}
static void write_down(bool gone)
{
    if (!e.have) return;
    e.have = false;
    int64_t heard = e.fed - e.first - (gone ? (int64_t)SLICES_GONE_SECONDS * SLICES_RATE : 0);
    if (heard < 0) heard = 0;
    const uint32_t ms = (uint32_t)(heard / (SLICES_RATE / 1000)), len = lib.song[e.song].ms;
    lib_track_t *t = malloc(sizeof *t);
    if (t && song_of(lib.song[e.song].file, t))
        history_nearby(t->title, t->artist, t->album, t->path, t->duration_ms, len && ms > len ? len : ms, (uint32_t)((e.fed - e.first) / SLICES_RATE));
    free(t);
}

/* Until only one place in the song is left: all where it may be, whenever there are others. Then that one, for whoever goes along with it */
static void tell_where(long best)
{
    long at[SLICES_PLACES], heard;
    bool settled;
    const int n = slices_find_places(e.f, at, &heard, &settled);
    if (settled) {
        e.marks = 0;
        const int64_t shift = (int64_t)best - e.fed;
        if (e.placed && llabs(shift - e.shift) <= MOVED) return;
        const td_nearby_at_t is = { library_of_file(lib.song[e.song].file), (uint32_t)(best > 0 ? best / (SLICES_RATE / 1000) : 0) + mic_late_ms(), e.when };
        if (is.id == LIB_NONE) return;
        ESP_LOGI(TAG, "it is %u s into it", (unsigned)(is.ms / 1000));
        td_post(TD_EVT_NEARBY_AT, &is, sizeof is);
        e.placed = true;
        e.shift = shift;
        return;
    }
    bool other = n != e.marks;
    for (int i = 0; i < n && !other; i++) {
        other = true;
        for (int k = 0; k < n && other; k++) other = llabs((int64_t)at[i] - e.fed - e.mark[k]) > MOVED;
    }
    if (!other || !n) return;
    td_nearby_places_t p = { .when = e.when, .heard_ms = (uint32_t)(heard / (SLICES_RATE / 1000)) };
    for (int i = 0; i < n && p.n < TD_PLACES; i++) p.ms[p.n++] = (uint32_t)(at[i] > 0 ? at[i] / (SLICES_RATE / 1000) : 0) + mic_late_ms();
    for (int i = 0; i < n; i++) e.mark[i] = (int64_t)at[i] - e.fed;
    e.marks = n;
    e.placed = false;
    ESP_LOGI(TAG, "it may be at %d places in it, the best one %u s into it", n, (unsigned)(p.ms[0] / 1000));
    td_post(TD_EVT_NEARBY_PLACES, &p, sizeof p);
}
static void second(void)
{
    slices_hit_t hit;
    const int now = slices_find_now(e.f, read_narrow, read_wide, NULL, kin, NULL, &hit);
    s_sure = hit.worth <= 0 ? 0 : hit.worth >= 0.99f ? 99 : (int)(hit.worth * 100);
    if (now == SLICES_ON && hit.song < lib.songs) {
        if (!e.on || e.song != hit.song) {
            write_down(false);
            e.on = e.have = true;
            e.placed = false;
            e.marks = 0;
            e.song = hit.song;
            e.first = e.fed;
            lib_track_t *t = malloc(sizeof *t);
            if (t && song_of(lib.song[e.song].file, t)) show(t->id);
            free(t);
            ESP_LOGI(TAG, "a song of the library, %ld s into it, after %ld s of listening", hit.at / SLICES_RATE, (long)(e.fed / SLICES_RATE));
        }
        tell_where(hit.at);
        return;
    }
    if (e.on) { e.on = false; write_down(now == SLICES_OFF); show(LIB_NONE); }
    if (!e.scanning && e.fed - e.scanned >= EVERY && slices_find_part(e.f)) {
        e.scanning = true;
        e.scanned = e.fed;
        e.layer = e.next = 0;
    }
}

/* a piece of the scan that fits between two looks at the sound. Front to back: every song's first block, then every second one */
static void scan_on(void)
{
    slices_scan_t *sc = slices_find_scan(e.f);
    if (lib.lay && !e.layer && !e.next) fseek(lib.lay, lib.lay_from, SEEK_SET);
    for (int k = 0; k < BLOCKS && e.layer < lib.layers; ) {
        for (; e.next < lib.songs && k < BLOCKS; e.next++) {
            if (e.layer >= lib.song[e.next].n) continue;
            const uint8_t *rec = lib.song[e.next].narrow ? lib.song[e.next].narrow + (size_t)e.layer * SLICE_NARROW : lib.rec;
            /* from the card: the next one of the file; one that can't be read ends the scan with what it has */
            if (rec == lib.rec && (!lib.lay || fread(lib.rec, SLICE_NARROW, 1, lib.lay) != 1)) { e.layer = lib.layers; e.next = 0; break; }
            slices_scan_block(sc, e.next, (int)e.layer, rec);
            k++;
        }
        if (e.layer >= lib.layers) break;
        if (e.next == lib.songs) { e.next = 0; e.layer++; }
    }
    if (e.layer >= lib.layers) { slices_find_all(e.f); e.scanning = false; }
}

static void stop(void)
{
    mic_ear(NULL);
    s_on = false;
    s_left = 0;
    if (lib.songs) write_down(false);
    show(LIB_NONE);
    slices_find_destroy(e.f);
    if (m.rs) rs_destroy(m.rs);
    m.rs = NULL;
    heap_caps_free(s_ring);
    s_ring = NULL;
    lib_close();
    memset(&e, 0, sizeof e);
    power_work(false);
}

/* EAR_ON: it listens */
static ear_now_t start(void)
{
    slices_plan_t narrow, wide;
    power_work(true);                       /* waits here while the deck sleeps */
    memset(&e, 0, sizeof e);
    s_wr = 0;
    s_sound = false;
    if (!slices_plan_make(&narrow, 20, 1) || !slices_plan_make(&wide, 160, 1) || !lib_open()) { stop(); return EAR_NO_PRINTS; }
    e.f = slices_find_create(narrow, wide, lib.songs);
    m.rs = rs_create_rate(1, 48000, SLICES_RATE);
    s_ring = heap_caps_malloc(RING * sizeof *s_ring, MALLOC_CAP_SPIRAM);
    if (e.f && m.rs && s_ring) {
        slices_find_start(e.f);
        e.scanned = -EVERY;
        if (mic_ear(on_sound) == ESP_OK) { ESP_LOGI(TAG, "listening"); s_on = true; return EAR_ON; }
    }
    stop();
    return EAR_NO_SOUND;
}

static bool idles(void) { const deck_state_t s = app_state_get(); return s == DECK_STOPPED || (s == DECK_SPEAKER_PICK && !spk_out_running()); }
static bool wanted(void)
{
    if (s_asked != EAR_ON) return false;
    if (!(idles() || (app_state_get() == DECK_PAUSED && !spk_out_running())) || power_rest()) { ask_ends(EAR_OFF); return false; }
    return true;
}

static void nap(int ms) { for (; ms > 0 && s_asked != EAR_ON; ms -= 100) vTaskDelay(pdMS_TO_TICKS(100)); vTaskDelay(pdMS_TO_TICKS(100)); }
static void ear_task(void *arg)
{
    (void)arg;
    static int16_t piece[SLICES_RATE / 2];
    disk_back();
    for (;;) {
        if (!s_on) {
            nap(1000);
            if (wanted()) { const ear_now_t how = start(); if (how != EAR_ON) { ask_ends(how); nap(10000); } }
            continue;
        }
        if (!mic_ear_on() || !wanted()) { stop(); nap(3000); continue; }      /* somebody took them: he comes first */
        const uint64_t wr = s_wr;
        const uint32_t when = s_when;
        if (wr - e.rd > RING) {                                               /* the search was too slow: from the beginning */
            ESP_LOGW(TAG, "the search was too slow");
            if (e.on) { e.on = false; write_down(false); show(LIB_NONE); }
            slices_find_start(e.f);
            e.rd = wr; e.fed = e.asked = 0; e.scanned = -EVERY; e.scanning = false;
            continue;
        }
        bool any = false;
        while (e.rd < wr) {
            /* up to the next whole second, where the search is asked */
            const uint64_t to = (uint64_t)(e.fed / SLICES_RATE + 1) * SLICES_RATE - (uint64_t)e.fed;
            size_t n = wr - e.rd < sizeof piece / sizeof *piece ? (size_t)(wr - e.rd) : sizeof piece / sizeof *piece;
            if (n > to) n = (size_t)to;
            for (size_t i = 0; i < n; i++) piece[i] = s_ring[(e.rd + i) % RING];
            slices_find_heard(e.f, piece, n);
            e.rd += n;
            e.fed += (int64_t)n;
            any = true;
            if (e.fed % SLICES_RATE == 0) {
                e.when = when - (uint32_t)((wr - e.rd) / (SLICES_RATE / 1000));
                if (!s_sound && e.fed == 3 * SLICES_RATE) ask_ends(EAR_NO_SOUND);         /* nothing at all, not even hiss: the app may not use the microphone */
                second();
                if (e.scanning) break;                                        /* a piece of it before more sound */
            }
        }
        if (e.scanning) scan_on();
        s_left = LEFT_IS | (e.scanning ? (uint32_t)((uint64_t)lib.songs * (lib.layers - e.layer) / (lib.layers ? lib.layers : 1)) + 1 : 0);
        if (!any && !e.scanning) vTaskDelay(pdMS_TO_TICKS(50));
    }
}

bool ear_listening(void) { return s_on; }

bool ear_init(void)
{
    return xTaskCreatePinnedToCoreWithCaps(ear_task, "ear", 65536, NULL, 2, NULL, 1, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) == pdPASS;
}
#endif
