/*
 * How long the search screen's questions take, and how much memory and card they use, over a made-up library the size of a large real one
 * (tools/mocklib):   perf FOLDER [RESULTS.csv]
 *
 * The questions are those of a real list of saved filters, with the mock library's names in place of the real ones: sound groups and their albums, an
 * artist's albums, compilations found by words of their name, a genre, a category by sound, two at once, what sounds like a song or an artist, the
 * parts of a song, what is typed into Track, the order for playing, and a tap on a song. The same file runs on a computer and on a board or in its
 * emulator; perf.h says what is counted.
 *
 * Every question is asked twice: the first time it reads what it needs from the card, the second time much of that is at hand.
 */
#include "perf.h"
#include "audiofiles/media_read.h"
#include "lib/finder.h"
#include "lib/fits.h"
#include "lib/library.h"
#include "lib/sounds.h"
#include "play/media_scape.h"
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static finder_t *s_f;
static FILE *s_csv;
static char s_root[600];
static int s_failed;

static void row(const char *what, const char *pass, uint32_t results, const perf_t *p)
{
    char cpu[24] = "-";
    if (p->cpu_us >= 0) snprintf(cpu, sizeof cpu, "%.1f", (double)p->cpu_us / 1000);
    printf("%-58s %-6s %7u %9.1f %9s %9.0f %9.0f %9.0f %9.0f\n", what, pass, (unsigned)results, (double)p->wall_us / 1000, cpu, (double)p->peak / 1024, (double)p->kept / 1024,
           (double)p->read / 1024, (double)p->written / 1024);
    if (s_csv) fprintf(s_csv, "\"%s\",%s,%u,%.1f,%s,%" PRId64 ",%" PRId64 ",%" PRIu64 ",%" PRIu64 "\n", what, pass, (unsigned)results, (double)p->wall_us / 1000, p->cpu_us >= 0 ? cpu : "",
                       p->peak, p->kept, p->read, p->written);
    fflush(stdout);
}
static void head(void)
{
    printf("%-58s %-6s %7s %9s %9s %9s %9s %9s %9s\n", "", "", "results", "ms", "cpu ms", "peak KB", "kept KB", "read KB", "wrote KB");
    if (s_csv) fputs("step,pass,results,ms,cpu_ms,peak_bytes,kept_bytes,read_bytes,written_bytes\n", s_csv);
}
#define NEED(c, what) do { if (!(c)) { printf("FAIL: %s\n", what); s_failed++; } } while (0)

/* ---- terms */
static find_term_t term(find_kind_t k, const char *text) { return (find_term_t){ .kind = (uint8_t)k, .text = text ? strdup(text) : NULL }; }
static char *words(const char *w) { static char b[200]; snprintf(b, sizeof b, "%c%s", FIND_WORDS, w); return b; }

/* A question, asked twice. Each returns how many it found */
typedef uint32_t (*ask_t)(const find_term_t *t, int n, find_kind_t by);
static uint32_t ask_songs(const find_term_t *t, int n, find_kind_t by) { (void)by; uint32_t c = 0; uint32_t *ids = finder_songs(s_f, t, n, &c); const bool ok = ids != NULL; free(ids); return ok ? c : UINT32_MAX; }
static uint32_t ask_heads(const find_term_t *t, int n, find_kind_t by) { uint32_t c = 0; find_head_t *h = finder_heads(s_f, t, n, by, &c); const bool ok = h != NULL; finder_heads_free(h, c); return ok ? c : UINT32_MAX; }
static uint32_t ask_order(const find_term_t *t, int n, find_kind_t by) { (void)by; uint32_t c = 0; uint32_t *ids = finder_order(s_f, t, n, false, &c); const bool ok = ids != NULL; free(ids); return ok ? c : UINT32_MAX; }
static uint32_t ask_about(const find_term_t *t, int n, find_kind_t by) { (void)by; uint32_t c = 0; find_term_t *a = finder_about(s_f, LIB_NONE, t, n, &c); if (a) { finder_drop(a, (int)c); free(a); } return c; }
static uint32_t twice(const char *what, ask_t ask, const find_term_t *t, int n, find_kind_t by)
{
    uint32_t got = 0;
    for (int pass = 0; pass < 2; pass++) {
        perf_t p;
        perf_begin();
        got = ask(t, n, by);
        perf_end(&p);
        row(what, pass ? "again" : "first", got == UINT32_MAX ? 0 : got, &p);
    }
    NEED(got != UINT32_MAX, what);
    return got == UINT32_MAX ? 0 : got;
}

/* The first heading of a kind among what the terms let through that has at least so many songs, as a term of its own */
static bool heading(const find_term_t *t, int n, find_kind_t by, uint32_t least, find_term_t *out, uint32_t *song)
{
    uint32_t c = 0;
    bool ok = false;
    find_head_t *h = finder_heads(s_f, t, n, by, &c);
    for (uint32_t i = 0; h && i < c && !ok; i++) if (h[i].term.text && !h[i].term.other && h[i].songs >= least) { ok = finder_copy(out, &h[i].term); if (song) *song = h[i].song; }
    finder_heads_free(h, c);
    return ok;
}

static bool mock(const char *key, char *out, size_t cap)
{
    char path[700], line[400];
    snprintf(path, sizeof path, "%s/../mock.txt", s_root);
    FILE *f = fopen(path, "r");
    const size_t k = strlen(key);
    bool ok = false;
    while (f && !ok && fgets(line, sizeof line, f)) if (!strncmp(line, key, k) && line[k] == '=') { line[strcspn(line, "\r\n")] = 0; snprintf(out, cap, "%s", line + k + 1); ok = true; }
    if (f) fclose(f);
    return ok;
}
static bool always(void *ctx) { (void)ctx; return true; }
static long size_of(const char *name)
{
    char p[700];
    snprintf(p, sizeof p, "%s/%s", s_root, name);
    FILE *f = fopen(p, "rb");
    if (!f) return -1;
    fseek(f, 0, SEEK_END);
    const long n = ftell(f);
    fclose(f);
    return n;
}

int perf_run(const char *folder, const char *csv)
{
    char music[600], index[700], name[200];
    perf_t p;
    snprintf(music, sizeof music, "%s/Music", folder);
    snprintf(s_root, sizeof s_root, "%s/TapeDeck", folder);
    snprintf(index, sizeof index, "%s/index.bin", s_root);
    s_csv = csv ? fopen(csv, "w") : NULL;
    printf("Tape Deck's search, on %s\n\n", perf_where());
    head();

    /* ---- getting ready, as after switching on */
    media_scape_init();
    perf_begin();
    const bool lib = library_init_at(music, index) == 0;
    perf_end(&p);
    row("open the library, and look whether the card changed", "once", library_count(), &p);
    NEED(lib && library_count() > 100, "the library");
    perf_begin();
    const bool snd = sounds_open(s_root);
    fits_init(s_root);
    const bool tbl = snd && fits_update(always, NULL);
    perf_end(&p);
    row("open the records of how songs sound, and their tables", "once", sounds_count(), &p);
    NEED(tbl, "the tables");
    perf_begin();
    s_f = finder_open(s_root);
    perf_end(&p);
    row("open the search", "once", s_f ? finder_heard(s_f) : 0, &p);
    if (!s_f) { printf("FAIL: no search\n"); return 1; }
    const uint32_t all = finder_songs_all(s_f);

    /* ---- the saved filters */
    find_term_t t[FIND_TERMS];
    find_term_t one = { 0 }, two = { 0 };
    uint32_t song = LIB_NONE, n;

    twice("Sound groups", ask_heads, NULL, 0, FK_GROUP);
    if (heading(NULL, 0, FK_GROUP, 200, &one, &song)) {
        twice("  a sound group: its albums", ask_heads, &one, 1, FK_ALBUM);
        twice("  a sound group: its songs", ask_songs, &one, 1, 0);
        twice("  a sound group: the order for playing", ask_order, &one, 1, 0);
    } else NEED(false, "a sound group with 200 songs");

    twice("Release years", ask_heads, NULL, 0, FK_YEAR);
    twice("Decades by sound", ask_heads, NULL, 0, FK_DECADE);
    twice("Every album", ask_heads, NULL, 0, FK_ALBUM);
    twice("Every artist", ask_heads, NULL, 0, FK_ARTIST);

    if (mock("artist_many", name, sizeof name)) {
        t[0] = term(FK_ARTIST, name);
        n = twice("An artist with many albums: the albums", ask_heads, t, 1, FK_ALBUM);
        NEED(n >= 20, "the artist's albums");
        twice("  the artist's songs", ask_songs, t, 1, 0);
        twice("  what is heard in most of them", ask_about, t, 1, 0);
        if (finder_near(&two, &t[0])) { twice("  what sounds like the artist", ask_songs, &two, 1, 0); finder_drop(&two, 1); }
        finder_drop(t, 1);
    }
    if (mock("album_words", name, sizeof name)) {
        t[0] = term(FK_ALBUM, words(name));
        n = twice("Albums with words in their name: by decade", ask_heads, t, 1, FK_DECADE);
        n = twice("  the albums", ask_heads, t, 1, FK_ALBUM);
        NEED(n >= 20, "the series of compilations");
        twice("  their songs", ask_songs, t, 1, 0);
        finder_drop(t, 1);
    }
    if (mock("genre", name, sizeof name)) {
        t[0] = term(FK_GENRE, name);
        twice("A genre: its albums", ask_heads, t, 1, FK_ALBUM);
        twice("  its songs", ask_songs, t, 1, 0);
        finder_drop(t, 1);
    }
    t[0] = term(FK_FORMAT, "Soundscape");
    n = twice("Soundscapes", ask_songs, t, 1, 0);
    NEED(n == 4, "the four soundscapes");
    finder_drop(t, 1);

    /* ---- by sound */
    t[0] = term(FK_MOOD, "Sad");
    n = twice("Mood: Sad", ask_songs, t, 1, 0);
    NEED(n > all / 100, "sad songs");
    twice("  by artist", ask_heads, t, 1, FK_ARTIST);
    twice("  its finer moods", ask_heads, t, 1, FK_MOOD);
    t[1] = term(FK_INSTRUMENT, "Piano");
    twice("Mood: Sad, Instrument: Piano", ask_songs, t, 2, 0);
    t[2] = term(FK_VOICE, "Woman");
    twice("Mood: Sad, Instrument: Piano, Voice: Woman", ask_songs, t, 3, 0);
    finder_drop(t, 3);
    t[0] = term(FK_STYLE, "Electronic/Downtempo");
    twice("Style: Downtempo: its albums", ask_heads, t, 1, FK_ALBUM);
    finder_drop(t, 1);
    { char or[80]; snprintf(or, sizeof or, "Calm%cDreamy", FIND_OR); t[0] = term(FK_MOOD, or); }
    t[1] = term(FK_STYLE, "Rock"); t[1].other = true;
    twice("Mood: Calm or Dreamy, Style: not Rock", ask_songs, t, 2, 0);
    finder_drop(t, 2);
    twice("Instruments", ask_heads, NULL, 0, FK_INSTRUMENT);
    twice("Styles", ask_heads, NULL, 0, FK_STYLE);

    /* ---- like something, and a song's parts */
    if (song != LIB_NONE && finder_like(&two, song, -1)) {
        twice("What sounds like a song", ask_songs, &two, 1, 0);
        for (int pass = 0; pass < 2; pass++) {
            int parts = 0; bool asked;
            perf_begin();
            find_part_t *q = finder_parts(s_f, song, &one, 1, &parts, &asked);
            perf_end(&p);
            free(q);
            row("The parts of a song, and which of them fit", pass ? "again" : "first", (uint32_t)parts, &p);
        }
        for (int pass = 0; pass < 2; pass++) {
            uint32_t c = 0;
            perf_begin();
            find_term_t *a = finder_about(s_f, song, NULL, 0, &c);
            perf_end(&p);
            if (a) { finder_drop(a, (int)c); free(a); }
            row("What is heard in a song", pass ? "again" : "first", c, &p);
        }
        finder_drop(&two, 1);
    }

    /* ---- typing */
    static const char *const TYPED[] = { "t", "th", "the", "the n", "night" };
    for (size_t i = 0; i < sizeof TYPED / sizeof *TYPED; i++) {
        char what[80];
        uint32_t c = 0;
        snprintf(what, sizeof what, "Track, typed: \"%s\"", TYPED[i]);
        perf_begin();
        find_value_t *v = finder_values(s_f, NULL, 0, FK_TITLE, TYPED[i], &c);
        perf_end(&p);
        finder_values_free(v, c);
        row(what, "first", c, &p);
    }
    t[0] = term(FK_PATH, "sess");
    twice("Path, typed: \"sess\"", ask_songs, t, 1, 0);
    finder_drop(t, 1);
    for (int kind = 0; kind < 2; kind++) {
        uint32_t c = 0;
        perf_begin();
        find_value_t *v = finder_values(s_f, NULL, 0, kind ? FK_ALBUM : FK_ARTIST, "the", &c);
        perf_end(&p);
        finder_values_free(v, c);
        row(kind ? "Album, typed: \"the\"" : "Artist, typed: \"the\"", "first", c, &p);
    }

    /* ---- a tap on a song: what it is, and the first second of its sound */
    if (mock("playable", name, sizeof name)) {
        uint32_t c = 0;
        find_value_t *v = finder_values(s_f, NULL, 0, FK_TITLE, name, &c);
        const uint32_t id = c ? v[0].song : LIB_NONE;
        finder_values_free(v, c);
        NEED(id != LIB_NONE, "the song to tap");
        for (int pass = 0; pass < 2 && id != LIB_NONE; pass++) {
            static lib_track_t tr;
            static media_info_t mi;
            static uint8_t pcm[16384];
            uint32_t frames = 0;
            perf_begin();
            const bool got = library_get(id, &tr);
            media_reader_t *r = got ? mr_open(tr.path, &mi) : NULL;
            for (size_t len = 0; r && frames < mi.sample_rate; ) { uint32_t s = 0; if (mr_read(r, pcm, sizeof pcm, &len, &s) != 1 || !s) break; frames += s; }
            if (r) mr_close(r);
            perf_end(&p);
            row("Tap a song: its tags, and the first second of sound", pass ? "again" : "first", frames, &p);
            NEED(frames > 0, "the first second of sound");
        }
    }
    finder_drop(&one, 1);

    perf_begin();
    finder_close(s_f);
    perf_end(&p);
    row("close the search", "once", 0, &p);

    /* ---- what it takes on the card */
    static const char *const FILES[] = { "index.bin", "Tables/songs.tbl", "Tables/files.tbl", "Tables/paths.tbl", "Tables/titles.tbl", "Tables/albums.tbl", "Tables/order.tbl", "Tables/fits.grid", "Tables/tracks.tbl", "Tables/genres.tbl", "Sync/mock/sounds.rec" };
    printf("\nOn the card, for %u songs:\n", (unsigned)all);
    long sum = 0;
    for (size_t i = 0; i < sizeof FILES / sizeof *FILES; i++) { const long b = size_of(FILES[i]); if (b >= 0) { printf("  %-24s %8.1f KB\n", FILES[i], (double)b / 1024); sum += b; if (s_csv) fprintf(s_csv, "\"on the card: %s\",size,,,,,,%ld,\n", FILES[i], b); } }
    printf("  %-24s %8.1f KB\n", "together", (double)sum / 1024);
    if (s_csv) fclose(s_csv);
    printf(s_failed ? "\nPERF FAILED: %d\n" : "\nPERF OK\n", s_failed);
    return s_failed != 0;
}

#ifndef ESP_PLATFORM
int main(int argc, char **argv)
{
    if (argc < 2) { fprintf(stderr, "perf FOLDER [RESULTS.csv]      (a folder that tools/mocklib/make.sh made)\n"); return 2; }
    return perf_run(argv[1], argc > 2 ? argv[2] : NULL);
}
#endif
