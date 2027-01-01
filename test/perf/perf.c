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
static char s_root[600], s_mock[700];
static int s_failed;

/* A guess at a real board's clock: the processor's time as counted, and the card as others measured it on boards like this one, for none has been
 * measured here: every command costs about a millisecond, however little it asks for, and the bytes then come at up to 20 MB a second, which is
 * what four lines at 40 MHz can do. See README.md for where that is from. -DPERF_CARD_ASK_US=... and -DPERF_CARD_KBS=... to assume otherwise */
#ifndef PERF_CARD_ASK_US
#define PERF_CARD_ASK_US 1000
#endif
#ifndef PERF_CARD_KBS
#define PERF_CARD_KBS 20000
#endif

static void row(const char *what, const char *pass, uint32_t results, const perf_t *p)
{
    char cpu[24] = "-";
    if (p->cpu_us >= 0) snprintf(cpu, sizeof cpu, "%.1f", (double)p->cpu_us / 1000);
    char chip[24] = "-";
    if (p->chip >= 0) snprintf(chip, sizeof chip, "%.0f", (double)p->chip / 1024);
    char cyc[24] = "-";
    if (p->cycles >= 0) snprintf(cyc, sizeof cyc, "%.1f", (double)p->cycles / 1e6);
    char est[24] = "-";
    if (p->cycles >= 0) snprintf(est, sizeof est, "%.1f", (double)p->cpu_us / 1000 + (double)p->asks * PERF_CARD_ASK_US / 1000 + (double)(p->read + p->written) / 1024 * 1000 / PERF_CARD_KBS);
    char asks[24] = "-";
    if (p->asks >= 0) snprintf(asks, sizeof asks, "%" PRId64, p->asks);
    printf("%-58s %-6s %7u %9s %9.1f %9s %9s %9.0f %9.0f %9.0f %9s %9.0f %9.0f %9s\n", what, pass, (unsigned)results, est, (double)p->wall_us / 1000, cpu, cyc, (double)p->peak / 1024, (double)p->kept / 1024,
           (double)p->held / 1024, chip, (double)p->read / 1024, (double)p->written / 1024, asks);
    if (s_csv) fprintf(s_csv, "\"%s\",%s,%u,%s,%.1f,%s,%" PRId64 ",%" PRId64 ",%" PRId64 ",%" PRId64 ",%s,%" PRIu64 ",%" PRIu64 ",%s\n", what, pass, (unsigned)results, p->cycles >= 0 ? est : "", (double)p->wall_us / 1000, p->cpu_us >= 0 ? cpu : "", p->cycles,
                       p->peak, p->kept, p->held, p->chip >= 0 ? chip : "", p->read, p->written, p->asks >= 0 ? asks : "");
    fflush(stdout);
}
static void head(void)
{
    printf("%-58s %-6s %7s %9s %9s %9s %9s %9s %9s %9s %9s %9s %9s %9s\n", "", "", "results", "board ms", "clock ms", "ms", "Mcycles", "peak KB", "kept KB", "in use KB", "chip KB", "read KB", "wrote KB", "commands");
    if (s_csv) fputs("step,pass,results,board_ms_guess,clock_ms,ms,cycles,peak_bytes,kept_bytes,in_use_bytes,chip_kb,read_bytes,written_bytes,commands\n", s_csv);
}
#ifdef PERF_ONLY                                              /* only the questions with this word in their names: the others find nothing, and that is no failure */
#define IN_QUOTES(x)  IN_QUOTES_(x)
#define IN_QUOTES_(x) #x
#define NEED(c, what) ((void)(c))
#else
#define NEED(c, what) do { if (!(c)) { printf("FAIL: %s\n", what); s_failed++; } } while (0)
#endif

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
#ifdef PERF_ONLY
    if (!strstr(what, IN_QUOTES(PERF_ONLY))) return 0;
#endif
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
    char line[400];
    FILE *f = fopen(s_mock, "r");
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

#ifdef ESP_PLATFORM
#include "app/disk.h"
#include "esp_timer.h"
/* The look at the card takes long: how far it is, every 2000 files */
static void looked(void)
{
    static uint32_t n;
    disk_sum_t d;
    if (++n % 2000) return;
    disk_sum(&d);
    printf("  ... %u files looked at, %.0f s, %.0f KB read, %.0f KB written\n", (unsigned)n, (double)esp_timer_get_time() / 1e6, (double)d.read / 1024, (double)d.written / 1024);
}
#endif

/* music: NULL on a deck, which knows where its library is */
static int run(const char *music, const char *root, const char *mock_txt, const char *csv)
{
    char index[700], name[200];
    perf_t p;
    snprintf(s_root, sizeof s_root, "%s", root);
    snprintf(s_mock, sizeof s_mock, "%s", mock_txt);
    snprintf(index, sizeof index, "%s/index.bin", s_root);
    s_csv = csv ? fopen(csv, "w") : NULL;
    printf("Tape Deck's search, on %s\n\n", perf_where());
    head();

    /* ---- getting ready, as after switching on */
    media_scape_init();
    perf_begin();
#ifdef ESP_PLATFORM
    (void)music;
    bool lib = library_init() == 0;
    perf_end(&p);
    row("open the library", "once", library_count(), &p);
#else
    const bool lib = library_init_at(music, index) == 0;
    perf_end(&p);
    row("open the library, and look whether the card changed", "once", library_count(), &p);
#endif
    NEED(lib && library_count() > 100, "the library");
#ifdef PERF_ONLY_SCAN                                         /* no questions: only what perf_scan_card() does, which needs no more than the library */
    printf(s_failed ? "\nPERF FAILED: %d\n" : "\nPERF OK\n", s_failed);
    return s_failed != 0;
#endif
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
    /* play on the whole list: thousands of headings, which are not to be a search each */
    t[0] = term(FK_ADDED, NULL); t[1] = term(FK_ALBUM, NULL);
    twice("Newest first, by album: the order for playing", ask_order, t, 2, 0);
    t[1] = term(FK_ARTIST, NULL); t[2] = term(FK_ALBUM, NULL);
    twice("Newest first, by artist and album: the order for playing", ask_order, t, 3, 0);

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
    for (size_t i = 0; i < sizeof FILES / sizeof *FILES; i++) { const long b = size_of(FILES[i]); if (b >= 0) { printf("  %-24s %8.1f KB\n", FILES[i], (double)b / 1024); sum += b; if (s_csv) fprintf(s_csv, "\"on the card: %s\",size,,,,,,,,,%ld,\n", FILES[i], b); } }
    printf("  %-24s %8.1f KB\n", "together", (double)sum / 1024);
    if (s_csv) fclose(s_csv);
    printf(s_failed ? "\nPERF FAILED: %d\n" : "\nPERF OK\n", s_failed);
    return s_failed != 0;
}

#ifndef ESP_PLATFORM
int perf_run(const char *folder, const char *csv)
{
    char card[700];
    snprintf(card, sizeof card, "%s/sdcard", folder);
    card_at(card);                                           /* tools/mocklib/card_paths.h: the folder is the card */
    return run("/sdcard/TapeDeck/Library", "/sdcard/TapeDeck", "/sdcard/mock.txt", csv);
}
#endif

#ifdef ESP_PLATFORM
#include "rec/recorder.h"
int perf_run_card(void) { return run(NULL, TD_ROOT, "/sdcard/mock.txt", NULL); }
/* After the questions, since it takes very long in the emulator: what a deck does after switching on */
/* A file opened where a listing found it, and by its path: in the folder with the most names, where a path's last name is looked for among
 * thousands. 200 songs spread through it, the first 4 KB read of each; both ways must read the same */
#include "ff.h"
#define OPENED 200
static bool by_handle(void)
{
    typedef struct { FF_SPOT at; char name[160]; } one_t;
    char big[200] = "Collection/Albums", dir[300], p[500];
    mock("big_folder", big, sizeof big);
    one_t *o = malloc(OPENED * sizeof *o);
    static FILINFO fi;
    static uint8_t buf[4096];
    FF_DIR d;
    FF_SPOT top, at;
    perf_t t;
    uint32_t names = 0, n = 0, sum[2] = { 0, 0 }, opened[2] = { 0, 0 };
    bool ok = o != NULL;
    snprintf(dir, sizeof dir, "0:/TapeDeck/Library/%s", big);
    perf_begin();
    ok = ok && f_spot(dir, &top) == FR_OK && f_opendir_spot(&d, "0:", &top) == FR_OK;
    if (ok) {
        while (f_readdir_spot(&d, &fi, &at) == FR_OK && fi.fname[0]) {
            const char *ext = strrchr(fi.fname, '.');
            names++;
            if ((fi.fattrib & AM_DIR) || !ext || (strcmp(ext, ".mp3") && strcmp(ext, ".flac")) || strlen(fi.fname) >= sizeof o->name) continue;
            if (n < OPENED) { o[n].at = at; snprintf(o[n].name, sizeof o->name, "%s", fi.fname); n++; }
            else if (names % 7 == 0) { one_t *x = &o[names / 7 % OPENED]; x->at = at; snprintf(x->name, sizeof x->name, "%s", fi.fname); }     /* from all through it */
        }
        f_closedir(&d);
    }
    perf_end(&t);
    row("The folder with the most names: listed, with a handle for each", "once", names, &t);
    for (int way = 0; ok && way < 2; way++) {
        perf_begin();
        for (uint32_t i = 0; i < n; i++) {
            if (way) ff_spot_path(p, sizeof p, "/sdcard", &o[i].at, strrchr(o[i].name, '.'));
            else snprintf(p, sizeof p, "/sdcard/TapeDeck/Library/%s/%s", big, o[i].name);
            FILE *f = fopen(p, "rb");
            if (!f) continue;
            const size_t got = fread(buf, 1, sizeof buf, f);
            for (size_t k = 0; k < got; k++) sum[way] = sum[way] * 31 + buf[k];
            fclose(f);
            opened[way]++;
        }
        perf_end(&t);
        row(way ? "  songs in it opened by their handles, 4 KB read of each" : "  songs in it opened by their paths, 4 KB read of each", "once", opened[way], &t);
    }
    ok = ok && n > 0 && opened[0] == n && opened[1] == n && sum[0] == sum[1];
    if (!ok) printf("FAIL: files opened by their handles (%u names, %u chosen, %u and %u opened)\n", (unsigned)names, (unsigned)n, (unsigned)opened[0], (unsigned)opened[1]);
    free(o);
    return ok;
}

/* Something else writes into the library's folder while the card is looked through: a file that is no song, when 10,000 files have been
 * looked at. What was listed of that folder is no longer to be trusted, so the look has to begin anew, once, and still find every song */
#define WROTE "/sdcard/TapeDeck/Library/perf wrote this.txt"
static uint32_t s_until;
static void looked_and_writes(void)
{
    looked();
    if (!s_until || --s_until) return;
    FILE *f = fopen(WROTE, "wb");
    if (f) { fputs("written while the card was looked through\n", f); fclose(f); }
    printf("  ... a file written into the library's folder: %s\n", f ? "done" : "FAILED");
}
void perf_scan_card(void)
{
    perf_t p;
    lib_status_t st;
    const bool handles = by_handle();
    bool same = true;
    for (int look = 0; look < 2; look++) {                    /* the first writes down what it found, in its order; from then on a look goes by that */
        perf_begin();
        same = library_scan(looked) == 0 && same;
        perf_end(&p);
        library_status(&st);
        row(look ? "  once more, by what the last look wrote down" : "look whether the card changed, with no list of the last look", "once", library_count(), &p);
        printf("  %s; began anew %u times; %u songs read, %u removed, %u unreadable; %u by the last look\n", st.whole ? "the whole card" : "NOT THE WHOLE CARD", (unsigned)st.again, (unsigned)st.added, (unsigned)st.removed, (unsigned)st.unreadable, (unsigned)st.same);
        same = same && st.whole && !st.again && !st.added && !st.removed && (!look || st.same == library_count());
    }
    const uint32_t songs = library_count();
    s_until = 10000;
    perf_begin();
    bool anew = library_scan(looked_and_writes) == 0;
    perf_end(&p);
    library_status(&st);
    row("the same, while a file is written into the library's folder", "once", library_count(), &p);
    printf("  %s; began anew %u times; %u songs read, %u removed; %u songs now, %u before\n", st.whole ? "the whole card" : "NOT THE WHOLE CARD", (unsigned)st.again, (unsigned)st.added, (unsigned)st.removed, (unsigned)library_count(), (unsigned)songs);
    anew = anew && st.whole && st.again == 1 && !st.added && !st.removed && library_count() == songs && !s_until;
    remove(WROTE);
    printf(same && anew && handles ? "SCAN OK\n" : "SCAN FAILED\n");
}
#else
int main(int argc, char **argv)
{
    if (argc < 2) { fprintf(stderr, "perf FOLDER [RESULTS.csv]      (a folder that tools/mocklib/make.sh made)\n"); return 2; }
    return perf_run(argv[1], argc > 2 ? argv[2] : NULL);
}
#endif
