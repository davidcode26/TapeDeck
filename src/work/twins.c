#include "work/twins.h"
#include "lib/library.h"
#include "lib/slicebook.h"
#include "rec/recorder.h"
#include "audioprints/slices.h"
#include "esp_log.h"
#include <ctype.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef TD_NO_PRINTS
bool twins_work(bool (*on)(void *), void *ctx) { (void)on; (void)ctx; return false; }
bool twins_count(uint32_t *done, uint32_t *all) { *done = *all = 0; return false; }
void twins_rest(void) { }
#else
static const char *TAG = "twins";

#define APART_MS 11000                                       /* copies are as long to that */
#define MAGIC    0x324E5754u                                 /* "TWN2": bump when what counts as a copy changes; all are compared again then */
#define AT_ONCE  256                                         /* between two looks whether there is a message */

/* What a song is compared by first: a byte for each of its blocks, p.line + at. Of all that were looked at, and only while there is something to do */
typedef struct { uint64_t file; uint32_t ms, at; uint16_t n; } line_t;
static struct {
    bool     tried, tidied, told, left;                      /* told: the library knows of all pairs. left: songs without slices were passed over */
    _Atomic(book_t *) book;                                  /* a song's piece: the file ID of which it is a copy; none: there is no such */
    uint32_t next, slices;                                   /* library ids before this one are done; how many songs had slices when they were gone through */
    line_t  *song;
    uint8_t *line;
    uint32_t songs, song_room, bytes, line_room, from;       /* from: library ids before this one are in there, if they were looked at */
    uint8_t *own, *other;                                    /* slices of two songs, the narrow ones */
    uint32_t looked, linked;
} p;
static slices_plan_t s_plan;

static _Atomic uint32_t s_done, s_all;
static void count(void) { const uint32_t n = library_files_between(0, p.next); s_done = n; s_all = n + library_files_between(p.next, LIB_NONE); }
bool twins_count(uint32_t *done, uint32_t *all)
{
    *all = s_all;
    *done = s_done;
    if (*done > *all) *done = *all;                          /* read in the middle of a change */
    return *all != 0;
}
void twins_rest(void) { if (p.book) book_rest(p.book); }

static bool grown(void **at, uint32_t *room, uint32_t want, size_t size)
{
    if (want <= *room) return true;
    const uint32_t n = want + want / 2 + 1024;
    void *b = realloc(*at, n * size);
    if (!b) return false;
    *at = b;
    *room = n;
    return true;
}
static uint32_t has_slices(void) { return book_count(slicebook()); }
/* its slices in b; 0: there are none */
static int slices_of(uint64_t file, uint32_t ms, uint8_t *b)
{
    book_song_t is;
    const uint32_t i = book_find(slicebook(), file, ms);
    return i != BOOK_NONE && book_get(slicebook(), i, &is) && is.n && book_read(slicebook(), i, 0, is.n, b, true) == is.n ? (int)is.n : 0;
}
static bool remember(uint64_t file, uint32_t ms, const uint8_t *narrow, int n)
{
    if (!n) return true;
    if (!grown((void **)&p.song, &p.song_room, p.songs + 1, sizeof *p.song) || !grown((void **)&p.line, &p.line_room, p.bytes + (uint32_t)n, 1)) return false;
    slices_outline(s_plan, narrow, n, p.line + p.bytes);
    p.song[p.songs++] = (line_t){ file, ms, p.bytes, (uint16_t)n };
    p.bytes += (uint32_t)n;
    return true;
}

/* A title that says it is another version than the other's: then more of them has to be the same. A mix may have most of its song */
static uint32_t versions(uint64_t file)
{
    static const char *const words[] = { "remix", "mix", "instrumental", "karaoke", "acoustic", "live", "edit", "demo", "version", "dub", "unplugged" };
    char t[LIB_TITLE_MAX];
    const uint32_t id = library_of_file(file);
    uint32_t has = 0;
    if (id == LIB_NONE) return 0;
    library_title(id, t);
    for (const char *c = t; *c; ) {
        while (*c && !isalpha((unsigned char)*c)) c++;
        size_t n = 0;
        while (isalpha((unsigned char)c[n])) n++;
        for (size_t w = 0; w < sizeof words / sizeof *words; w++) if (strlen(words[w]) == n && n && !strncasecmp(c, words[w], n)) has |= 1u << w;
        c += n;
    }
    return has;
}
#define SAME_THOUGH 0.95f

/* The file of which this is a copy, and they are one song from now on; 0: there is none */
static uint64_t find_twin(uint64_t file, uint32_t ms, int n)
{
    static uint8_t line[SLICES_LONGEST];
    slices_outline(s_plan, p.own, n, line);
    const slices_song_t a = { p.own, n, SLICE_NARROW };
    for (uint32_t i = 0; i < p.songs; i++) {
        const line_t *q = &p.song[i];
        if (q->file == file || q->ms > ms + APART_MS || ms > q->ms + APART_MS || slices_outlines(line, n, p.line + q->at, q->n) < SLICES_MAYBE) continue;
        const int m = slices_of(q->file, q->ms, p.other);
        if (!m) continue;
        const float same = slices_same(&a, &(slices_song_t){ p.other, m, SLICE_NARROW });
        if (same >= SLICES_SAME && (same >= SAME_THOUGH || versions(file) == versions(q->file)) && library_same(q->file, file)) return q->file;
    }
    return 0;
}

static void wanted(void *ctx, const uint64_t *file, uint32_t n, bool *yes)
{
    (void)ctx;
    uint32_t *id = malloc(n * sizeof *id);
    if (id) library_of_files(file, n, id);
    for (uint32_t i = 0; i < n; i++) yes[i] = !id || (id[i] != LIB_NONE && !library_served(id[i]));
    free(id);
}
static void close_up(void)                                   /* nothing to do: nothing stays in memory */
{
    if (p.looked) {
        book_keep(p.book);
        library_keep();
        ESP_LOGI(TAG, "%u songs compared, %u copies found", (unsigned)p.looked, (unsigned)p.linked);
    }
    free(p.song); free(p.line);
    p.song = NULL; p.line = NULL;
    p.songs = p.song_room = p.bytes = p.line_room = p.from = p.looked = p.linked = 0;
    free(p.own); free(p.other);
    p.own = p.other = NULL;
}
static bool opened(void)
{
    if (p.tried) return p.book != NULL;
    if (!slicebook()) return false;      /* the slicer opens it */
    p.tried = true;
    char path[220];
    snprintf(path, sizeof path, "%s/Tables/twins", TD_ROOT);
    if (!slices_plan_make(&s_plan, SLICES_SCAN_WIDTH, 1) || !(p.book = book_open(path, MAGIC, sizeof(uint64_t), 1))) ESP_LOGE(TAG, "no copies are looked for: out of memory, or the card can't be written to");
    return p.book != NULL;
}

bool twins_work(bool (*on)(void *), void *ctx)
{
    lib_status_t st;
    uint64_t file, twin;
    uint32_t ms, id;
    library_status(&st);
    if (st.scanning || !opened()) return false;

    /* the next one that wasn't compared */
    for (int k = 0; (id = library_next_file(p.next, &file, &ms)) != LIB_NONE; k++) {
        if (k == AT_ONCE) return true;
        const uint32_t i = book_find(p.book, file, ms);
        book_song_t is;
        if (i == BOOK_NONE && slicebook_has(file, ms)) break;
        if (i == BOOK_NONE) p.left = true;
        /* the library's index was made anew, or the power went before it was written */
        else if (!p.told && book_get(p.book, i, &is) && is.n && book_read(p.book, i, 0, 1, (uint8_t *)&twin, true) == 1) library_same(twin, file);
        p.next = id + 1;
    }
    count();
    if (id == LIB_NONE) {
        close_up();
        p.told = true;
        if (!p.tidied && st.whole) { book_tidy(p.book, wanted, on, ctx); p.tidied = true; }
        const uint32_t now = has_slices();
        if (p.left && now != p.slices) { p.left = false; p.next = 0; }
        p.slices = now;
        return false;
    }
    if (!p.own) p.own = malloc(SLICES_LONGEST * SLICE_NARROW);
    if (!p.other) p.other = malloc(SLICES_LONGEST * SLICE_NARROW);
    if (!p.own || !p.other) { close_up(); return false; }
    /* first those that were */
    for (uint32_t k = 0, of, its; (of = library_next_file(p.from, &twin, &its)) != LIB_NONE; k++) {
        if (k % 32 == 31 && !on(ctx)) return true;
        if (book_find(p.book, twin, its) != BOOK_NONE && !remember(twin, its, p.other, slices_of(twin, its, p.other))) { close_up(); return false; }
        p.from = of + 1;
    }
    for (int k = 0; k < 16 && id != LIB_NONE && on(ctx); k++) {
        const int n = slices_of(file, ms, p.own);
        twin = n ? find_twin(file, ms, n) : 0;
        if (!book_add(p.book, file, ms, (const uint8_t *)&twin, twin != 0) || !remember(file, ms, p.own, n)) { ESP_LOGE(TAG, "that a song was compared wasn't kept"); close_up(); return false; }
        p.looked++;
        p.linked += twin != 0;
        p.next = id + 1;
        id = library_next_file(p.next, &file, &ms);
        if (id != LIB_NONE && (book_find(p.book, file, ms) != BOOK_NONE || !slicebook_has(file, ms))) break;      /* passed over above */
    }
    count();
    return true;
}
#endif
