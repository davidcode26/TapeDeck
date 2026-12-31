/* The ear with the third kind of print (audioprints/slices.h), where TD_SLICES is set: in place of ear.c, and as ear.h says.
 *
 *     microphones ─ mono at 8 kHz, a ring of a minute ─▶ this task: slices_find. While no song is on, a scan of all narrow prints
 *                                                        every 5 s, layer by layer; the songs it names are confirmed with what
 *                                                        comes next and with their wide prints. A song that is on is followed.
 *
 * The prints are those work/slicer.c makes, slices.bin: the narrow ones are read into memory when the listening begins, the wide
 * ones from the file when a song is to be confirmed. Songs whose prints aren't made yet can't be heard. */
#if defined(TD_SLICES) && !defined(TD_NO_EAR)
#include "audio/ear.h"
#include "app/app_events.h"
#include "app/app_state.h"
#include "app/disk.h"
#include "app/power.h"
#include "audio/mic.h"
#include "audio/spk_out.h"
#include "audioprints/slices.h"
#include "work/slicer.h"
#include "lib/history.h"
#include "lib/library.h"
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

#define PATH   TD_ROOT "/slices.bin"
#if defined(ESP_PLATFORM) && !defined(__APPLE__)
/* A deck scans the narrow prints where they are, on the card, and keeps none of them in memory: a library's would not fit.
 * A scan wants them in layers (every song's first block, then every second one), and slices.bin has them song by song, so
 * they are laid out once more that way in a file of their own, which is read front to back, never sought in. The apps
 * have the memory and keep them there. */
#define ON_DISK 1
#define LAYERS TD_ROOT "/slices.lay"
#define LAYERS_MARK "TDL1"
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

/* the prints */
typedef struct { uint64_t file; uint32_t ms, n; uint8_t *narrow; long narrow_at, wide; } song_t;     /* narrow: in memory, or NULL and in the file at narrow_at */
static struct { song_t *song; uint32_t songs, layers; uint16_t narrow, wide; FILE *lay; char *lay_buf; long lay_from; uint8_t rec[64]; } lib;

static void lib_close(void)
{
    for (uint32_t i = 0; i < lib.songs; i++) free(lib.song[i].narrow);
    free(lib.song);
    if (lib.lay) fclose(lib.lay);
    free(lib.lay_buf);
    memset(&lib, 0, sizeof lib);
}
/* The file is open for a moment at a time: on a card it can't be while the workbench writes a song's prints to it, nor
 * could the workbench write while it is open here */
static FILE *lib_file(void)
{
    FILE *f = NULL;
    for (int tries = 0; tries < 30 && !(f = fopen(PATH, "rb")); tries++) usleep(100000);
    return f;
}
#ifdef ON_DISK
/* The file of layers, made anew when slices.bin has other songs than it was made from; f: slices.bin, open. It begins with
 * LAYERS_MARK, the size of a record, how many songs, and where the last of them ends in slices.bin. */
static bool layers_open(FILE *f)
{
    const uint32_t head[3] = { lib.narrow, lib.songs, (uint32_t)(lib.song[lib.songs - 1].wide + (long)lib.song[lib.songs - 1].n * lib.wide) };
    uint32_t has[3];
    char magic[4];
    FILE *l = fopen(LAYERS, "rb");
    if (l && (fread(magic, 4, 1, l) != 1 || memcmp(magic, LAYERS_MARK, 4) || fread(has, sizeof has, 1, l) != 1 || memcmp(has, head, sizeof head))) { fclose(l); l = NULL; }
    if (!l) {
        const int64_t t0 = esp_timer_get_time();
        const size_t row = (size_t)lib.songs * lib.narrow;                  /* one layer of all songs */
        const uint32_t deep = row >= LAYERS_ROOM ? 1 : (uint32_t)(LAYERS_ROOM / row);
        uint8_t *b = heap_caps_malloc(row * deep, MALLOC_CAP_SPIRAM);
        bool ok = b && (l = fopen(LAYERS, "wb")) && fwrite(LAYERS_MARK, 4, 1, l) == 1 && fwrite(head, sizeof head, 1, l) == 1;
        for (uint32_t from = 0; ok && from < lib.layers; from += deep) {
            for (uint32_t i = 0; ok && i < lib.songs; i++) {
                const song_t *s = &lib.song[i];
                if (s->n <= from) continue;
                const uint32_t n = s->n - from < deep ? s->n - from : deep;
                ok = !fseek(f, s->narrow_at + (long)from * lib.narrow, SEEK_SET) && fread(b + (size_t)i * deep * lib.narrow, lib.narrow, n, f) == n;
            }
            for (uint32_t k = 0; ok && k < deep && from + k < lib.layers; k++)
                for (uint32_t i = 0; ok && i < lib.songs; i++)
                    if (lib.song[i].n > from + k) ok = fwrite(b + ((size_t)i * deep + k) * lib.narrow, lib.narrow, 1, l) == 1;
        }
        free(b);
        if (l) ok = !fclose(l) && ok;
        l = ok ? fopen(LAYERS, "rb") : NULL;
        if (!l) { ESP_LOGE(TAG, "%s can't be made", LAYERS); remove(LAYERS); return false; }
        ESP_LOGI(TAG, "the prints in layers for scanning: made in %u ms", (unsigned)((esp_timer_get_time() - t0) / 1000));
    }
    lib.lay = l;
    lib.lay_from = 4 + (long)sizeof head;
    if ((lib.lay_buf = heap_caps_malloc(16 * 1024, MALLOC_CAP_SPIRAM))) setvbuf(l, lib.lay_buf, _IOFBF, 16 * 1024);
    return true;
}
#endif
static bool lib_open(slices_plan_t narrow, slices_plan_t wide)
{
    char magic[4];
    uint16_t size[2];
    uint32_t cap = 0;
    lib.narrow = (uint16_t)slices_record(narrow);
    lib.wide = (uint16_t)slices_record(wide);
    FILE *f = lib_file();
    if (!f || fread(magic, 4, 1, f) != 1 || memcmp(magic, SLICER_MARK, 4) || fread(size, 2, 2, f) != 2 || size[0] != lib.narrow || size[1] != lib.wide) { if (f) fclose(f); return false; }
    for (;;) {
        song_t s = { 0 };
        if (fread(&s.file, 8, 1, f) != 1 || fread(&s.ms, 4, 1, f) != 1 || fread(&s.n, 4, 1, f) != 1 || s.n > 720) break;
        const bool want = s.n && library_of_file(s.file) != LIB_NONE;
        if (want) {
            if (lib.songs == cap) { song_t *b = realloc(lib.song, sizeof *b * (cap = cap ? cap * 2 : 4096)); if (!b) break; lib.song = b; }
            s.narrow_at = ftell(f);
#ifdef ON_DISK
            if (fseek(f, (long)s.n * lib.narrow, SEEK_CUR)) break;
#else
            if (!(s.narrow = malloc((size_t)s.n * lib.narrow))) break;
            if (fread(s.narrow, lib.narrow, s.n, f) != s.n) { free(s.narrow); break; }
#endif
            s.wide = ftell(f);
        } else if (fseek(f, (long)s.n * lib.narrow, SEEK_CUR)) break;
        /* the end of a song that is being written isn't there yet */
        uint8_t last;
        if (s.n && (fseek(f, (long)s.n * lib.wide - 1, SEEK_CUR) || fread(&last, 1, 1, f) != 1)) { if (want) free(s.narrow); break; }
        if (!want) continue;
        lib.song[lib.songs++] = s;
        if (s.n > lib.layers) lib.layers = s.n;
    }
    ESP_LOGI(TAG, "%u songs have prints to listen for, the longest of %u blocks", (unsigned)lib.songs, (unsigned)lib.layers);
#ifdef ON_DISK
    const bool laid = lib.songs && lib.narrow <= sizeof lib.rec && layers_open(f);
    fclose(f);
    return laid;
#else
    fclose(f);
    return lib.songs != 0;
#endif
}
static int read_narrow(void *arg, uint32_t song, int first, int n, uint8_t *out)
{
    (void)arg;
    if (song >= lib.songs || first < 0 || (uint32_t)first >= lib.song[song].n) return 0;
    const int got = (uint32_t)(first + n) > lib.song[song].n ? (int)lib.song[song].n - first : n;
    if (lib.song[song].narrow) { memcpy(out, lib.song[song].narrow + (size_t)first * lib.narrow, (size_t)got * lib.narrow); return got; }
    FILE *f = lib_file();
    const int read = f && !fseek(f, lib.song[song].narrow_at + (long)first * lib.narrow, SEEK_SET) ? (int)fread(out, lib.narrow, (size_t)got, f) : 0;
    if (f) fclose(f);
    return read;
}
static int read_wide(void *arg, uint32_t song, int first, int n, uint8_t *out)
{
    (void)arg;
    if (song >= lib.songs || first < 0 || (uint32_t)first >= lib.song[song].n) return 0;
    const int got = (uint32_t)(first + n) > lib.song[song].n ? (int)lib.song[song].n - first : n;
    FILE *f = lib_file();
    const int read = f && !fseek(f, lib.song[song].wide + (long)first * lib.wide, SEEK_SET) ? (int)fread(out, lib.wide, (size_t)got, f) : 0;
    if (f) fclose(f);
    return read;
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
            e.song = hit.song;
            e.first = e.fed;
            lib_track_t *t = malloc(sizeof *t);
            if (t && song_of(lib.song[e.song].file, t)) show(t->id);
            free(t);
            ESP_LOGI(TAG, "a song of the library, %ld s into it, after %ld s of listening", hit.at / SLICES_RATE, (long)(e.fed / SLICES_RATE));
        }
        const int64_t shift = (int64_t)hit.at - e.fed;
        if (!e.placed || llabs(shift - e.shift) > MOVED) {
            const td_nearby_at_t at = { library_of_file(lib.song[e.song].file), (uint32_t)(hit.at > 0 ? hit.at / (SLICES_RATE / 1000) : 0) + mic_late_ms(), e.when };
            if (at.id != LIB_NONE) { td_post(TD_EVT_NEARBY_AT, &at, sizeof at); e.placed = true; e.shift = shift; }
        }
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
            const uint8_t *rec = lib.song[e.next].narrow ? lib.song[e.next].narrow + (size_t)e.layer * lib.narrow : lib.rec;
            /* from the card: the next one of the file; one that can't be read ends the scan with what it has */
            if (rec == lib.rec && (!lib.lay || fread(lib.rec, lib.narrow, 1, lib.lay) != 1)) { e.layer = lib.layers; e.next = 0; break; }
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
    if (!slices_plan_make(&narrow, 20, 1) || !slices_plan_make(&wide, 160, 1) || !lib_open(narrow, wide)) { stop(); return EAR_NO_PRINTS; }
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
#else
typedef int ear_slices_not_built;
#endif
