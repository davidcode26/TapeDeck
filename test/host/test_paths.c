/* Where the songs are is only in index.bin, their titles there and in Tables/titles.tbl:  test_paths DIR [songs]
 * Read by several at once while the index grows and is replaced; cut off, damaged, gone, older than the other or not writable: a path or title is right, or there is none.
 * With a number of songs: how much memory they take, and how long things last. */
#include "lib/library.c"
#include <malloc/malloc.h>
#include <sys/wait.h>

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #x); exit(1); } } while (0)
static uint32_t rnd32(void) { static uint32_t s = 2463534242u; s ^= s << 13; s ^= s >> 17; return s ^= s << 5; }
static double ms(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (double)t.tv_sec * 1e3 + (double)t.tv_nsec / 1e6; }
static size_t heap(void) { malloc_statistics_t s; malloc_zone_statistics(NULL, &s); return s.size_in_use; }

static char dir[300], lib[300], idx[300], tbl[300];
/* what the path of song k is; its title says k */
static const char *is_at(uint32_t k, char *p) { snprintf(p, LIB_PATH_MAX, "%s/Artist %02u/Album of %u, with a long name/%02u Song %u.wav", lib, k / 97, k / 11, k % 11, k); return p; }
static void folder(const char *path) { char p[300]; for (const char *s = strchr(path + strlen(lib) + 1, '/'); s; s = strchr(s + 1, '/')) { snprintf(p, sizeof p, "%.*s", (int)(s - path), path); mkdir(p, 0700); } }
static void song(uint32_t k)
{
    char p[LIB_PATH_MAX];
    folder(is_at(k, p));
    uint8_t w[44 + 800] = "RIFF\0\0\0\0WAVEfmt \20\0\0\0\1\0\1\0\100\37\0\0\200\76\0\0\2\0\20\0data";
    w[4] = (uint8_t)((36 + 800) & 255); w[5] = (36 + 800) >> 8; w[40] = (uint8_t)(800 & 255); w[41] = 800 >> 8;
    FILE *f = fopen(p, "wb"); CHECK(f && fwrite(w, 1, sizeof w, f) == sizeof w && fclose(f) == 0);
}
static uint32_t number(uint32_t id) { char b[LIB_TITLE_MAX]; const char *t = strstr(title_of(id, b), "Song "); CHECK(t); return (uint32_t)atoi(t + 5); }

/* All titles are there, right, and in their order; those from the table say what the index says. Returns how many the table has */
static uint32_t titled(void)
{
    char a[LIB_TITLE_MAX], b[LIB_TITLE_MAX] = "";
    uint32_t in = 0;
    more_t m;
    library_reading(true);
    for (uint32_t i = 0; i < s_count; i++) {
        const uint32_t id = s_titles[i];
        CHECK(more_of(id, &m) && *title_of(id, a) && !strcmp(a, m.title));
        CHECK(!i || cmp_str(b, a) <= 0);
        memcpy(b, a, sizeof b);
        in += E(id)->name != 0;
        CHECK(place(s_titles, id, cmp_titles) == i);
    }
    library_reading(false);
    return in;
}

/* all that live have their path; returns how many. none: how many there may be without one */
static uint32_t good(uint32_t none)
{
    char p[LIB_PATH_MAX], q[LIB_PATH_MAX];
    uint32_t n = 0, no = 0;
    for (uint32_t i = 0; i < s_slots; i++) {
        if (E(i)->flags & F_DEAD) continue;
        n++;
        library_path(i, p);
        if (!*p) { no++; continue; }
        CHECK(!strcmp(p, is_at(number(i), q)) && library_find(q) == i && library_is_at(i, q));
        CHECK(!strncmp(p, library_text(i, LIB_FOLDER), strlen(library_text(i, LIB_FOLDER))) && strrchr(p, '/') == p + strlen(library_text(i, LIB_FOLDER)));
    }
    CHECK(no <= none);
    return n;
}
static uint32_t in_memory(void) { uint32_t n = 0; for (uint32_t i = 0; i < s_slots; i++) n += !(E(i)->flags & (F_CARD | F_DEAD)); return n; }

static _Atomic bool s_stop;
static _Atomic uint32_t s_reads;
static void *reader(void *arg)
{
    uint32_t s = (uint32_t)(uintptr_t)arg;
    char p[LIB_PATH_MAX], q[LIB_PATH_MAX];
    static _Thread_local lib_track_t t;
    while (!s_stop) {
        const uint32_t id = rnd(&s) % (s_slots + 1);
        if (!library_get(id, &t)) continue;
        /* only a song that has just gone has none */
        if (*t.path) CHECK(!strcmp(t.path, is_at((uint32_t)atoi(strstr(t.title, "Song ") + 5), q))); else CHECK(!library_has(id));
        if (*library_path(id, p)) CHECK(strstr(p, ".wav"));
        if (*library_title(id, q)) CHECK(strstr(q, "Song ")); else CHECK(!library_has(id));
        s_reads++;
    }
    return NULL;
}

/* an index of n songs, as a card with so many has one */
static void many(uint32_t n)
{
    FILE *f = fopen(idx, "wb");
    const uint32_t hdr[2] = { INDEX_MAGIC, INDEX_VERSION };
    uint8_t *b = malloc(REC_MAX);
    char p[LIB_PATH_MAX], title[64], artist[64], album[64];
    uint32_t at;
    CHECK(f && b);
    fwrite(hdr, 1, sizeof hdr, f);
    for (uint32_t k = 0; k < n; k++) {
        snprintf(title, sizeof title, "%02u Song %u", k % 11, k); snprintf(artist, sizeof artist, "Artist %02u", k / 97); snprintf(album, sizeof album, "Album of %u, with a long name", k / 11);
        const shared_t of = { .artist = artist, .album = album, .genre = "Rock", .place = "", .sample_rate = 44100, .channels = 2, .format = MF_MP3, .from = FROM_IMPORTED };
        entry_t e = { .of = &of, .duration_ms = 200000 + k, .track_no = (uint16_t)(k % 11 + 1), .file = k + 1 };
        more_t m = { .size = 9000000 + k, .origin = 1 };
        snprintf(m.title, sizeof m.title, "%s", title); is_at(k, m.path);
        song_id_of(&m.track, title, artist, album, "", e.duration_ms);
        const size_t len = put_rec(b, &e, &m, &at);
        fwrite(b, 1, len, f);
    }
    CHECK(fclose(f) == 0);
    free(b);
    const size_t h0 = heap();
    double t = ms();
    init_tables(lib, idx);
    CHECK(s_count == n && !in_memory());
    printf("%u songs: %.0f ms to load and sort", (unsigned)n, ms() - t);
    t = ms(); flush_index(); s_rewrite = false; flush_index(); CHECK(titled() == n); printf("; titles written and read %.0f ms", ms() - t);
    free_all();
    t = ms(); init_tables(lib, idx); find_twins(); CHECK(s_count == n && !in_memory());
    printf("; to load with them %.0f ms, %.0f bytes of memory a song", ms() - t, (double)(heap() - h0) / n);
    char q0[LIB_TITLE_MAX];
    t = ms(); library_reading(true); for (uint32_t i = 0; i < n; i++) CHECK(*library_title(s_titles[i], q0)); library_reading(false); printf("; all titles in order %.0f ms", ms() - t);
    t = ms(); for (int i = 0; i < 2000; i++) CHECK(*library_title(s_titles[rnd32() % n], q0)); printf("; any title %.3f ms", (ms() - t) / 2000);
    t = ms(); for (int i = 0; i < 200; i++) { const uint32_t id = rnd32() % n; library_title(id, q0); CHECK(library_find_song(library_text(id, LIB_ARTIST), q0) == id); } printf("; by its names %.3f ms", (ms() - t) / 200);
    for (int by = LIB_BY_ARTIST; by <= LIB_BY_PLAYS; by++) { lib_shelf_t s; t = ms(); CHECK(library_shelf((lib_by_t)by, NULL, 0, &s)); printf("; list %d %.0f ms", by, ms() - t); library_shelf_free(&s); }
    printf("\n  ");
    t = ms(); for (int i = 0; i < 2000; i++) { const uint32_t id = rnd32() % n; library_path(id, p); CHECK(*p); } printf("; any path %.3f ms", (ms() - t) / 2000);
    t = ms(); for (uint32_t i = 0; i < n; i++) CHECK(library_find(is_at(i, p)) == i); printf("; finding all %.0f ms", ms() - t);
    t = ms(); s_rewrite = true; flush_index(); CHECK(!s_rewrite); printf("; index written anew %.0f ms\n", ms() - t);
    for (int i = 0; i < 2000; i++) { const uint32_t id = rnd32() % n; char q[LIB_PATH_MAX]; CHECK(!strcmp(library_path(id, p), is_at(number(id), q))); }
}

/* ---- a scan takes new songs in by the batch ---- */
static uint32_t s_ticks, s_cut;
static void cut(void) { if (++s_ticks == s_cut) _exit(0); }                 /* the power goes */
static void busy(void)                                                      /* while it reads: some are renamed, removed and added */
{
    char p[LIB_PATH_MAX], t[40];
    const uint32_t k = s_ticks % 400;
    if (++s_ticks % 23 == 0 && library_has(library_find(is_at(k, p)))) { snprintf(t, sizeof t, "%u Song %u", s_ticks % 7, k); CHECK(library_label(p, t, "", false)); }
    if (s_ticks % 41 == 0) library_remove(is_at((k * 7) % 400, p));
    if (s_ticks % 53 == 0) CHECK(library_add(is_at((k * 11) % 400, p)) != LIB_NONE);
}
static _Atomic uint32_t s_heard;
static void hear(const lib_track_t *t) { CHECK(*t->title && *t->path && library_has(t->id)); s_heard++; }
/* each song is once in each list, in its order, and is known by its track */
static void once(uint32_t n)
{
    char track[SONG_ID_TEXT], file[FILE_ID_TEXT], p[LIB_PATH_MAX];
    CHECK(s_count == n && !s_nbatch);
    uint8_t *seen = calloc(s_slots, 1); CHECK(seen);
    for (uint32_t i = 0; i < n; i++) { seen[s_sorted[i]] |= 1; seen[s_titles[i]] |= 2; CHECK(!i || cmp_ids(s_sorted[i - 1], s_sorted[i]) < 0); }
    for (uint32_t i = 0; i < s_slots; i++) {
        CHECK(seen[i] == (E(i)->flags & F_DEAD ? 0 : 3));
        if (!seen[i]) continue;
        library_ids(library_path(i, p), track, file);
        CHECK(E(i)->file && *track && library_find_track(track) != LIB_NONE);
    }
    free(seen);
}

int main(int argc, char **argv)
{
    CHECK(argc >= 2);
    snprintf(dir, sizeof dir, "%s", argv[1]); snprintf(lib, sizeof lib, "%s/Library", dir); snprintf(idx, sizeof idx, "%s/index.bin", dir); snprintf(tbl, sizeof tbl, "%s/Tables/titles.tbl", dir);
    mkdir(lib, 0700);
    if (argc > 2) { many((uint32_t)atoi(argv[2])); return 0; }
    char p[LIB_PATH_MAX], q[300];
    for (uint32_t k = 0; k < 450; k++) song(k);

    /* the power goes in the middle of the first scan, again and again: the next start goes on, and in the end all are there */
    for (uint32_t i = 0; i < 24; i++) {
        s_cut = 1 + rnd32() % 440;
        const pid_t child = fork(); CHECK(child >= 0);
        if (!child) { init_tables(lib, idx); library_scan(cut); _exit(0); }
        int how; CHECK(waitpid(child, &how, 0) == child && WIFEXITED(how) && !WEXITSTATUS(how));
        if (i % 6 == 5) { CHECK(library_init_at(lib, idx) == 0 && good(0) == 450 && titled() == 450); once(450); free_all(); unlink(idx); if (i % 12 == 5) unlink(tbl); }
    }
    snprintf(q, sizeof q, "%s/songs.tsv", dir); unlink(q);

    /* without an index they are all in memory */
    CHECK(library_init_at(lib, NULL) == 0 && good(0) == 450 && in_memory() == 450);
    /* the index is written while it scans: from then on they are on the card. And after a new start */
    CHECK(library_init_at(lib, idx) == 0 && good(0) == 450 && !in_memory());
    CHECK(library_init_at(lib, idx) == 0 && good(0) == 450 && !in_memory() && library_probe_count() == 0);
    CHECK(titled() == 450);
    /* one more is appended; one goes, and all have another place */
    song(450); CHECK(library_add(is_at(450, p)) != LIB_NONE && good(0) == 451 && !in_memory());
    const uint32_t gone = library_find(is_at(7, p));
    CHECK(library_remove(p) && good(0) == 450 && !library_has(gone) && library_is_at(gone, p) && library_find(p) == LIB_NONE);
    CHECK(library_add(p) != LIB_NONE && good(0) == 451);
    CHECK(library_label(is_at(9, p), "Another Song 9", "Cellar", false) && good(0) == 451);
    char old[8 << 10], one[LIB_TITLE_MAX];         /* nothing is rewritten for one: the table is that of 450 still */
    CHECK(titled() < 451 && !strcmp(library_title(library_find(is_at(9, p)), one), "Another Song 9"));
    CHECK(library_init_at(lib, idx) == 0 && good(0) == 451 && library_probe_count() == 0 && titled() > 400);
    CHECK(library_find_song("Artist 01", "Another Song 9") == library_find_song("Artist 00", "Another Song 9") || library_find_song("Artist 00", "Another Song 9") != LIB_NONE);

    /* the table is gone, cut off, damaged, or older than the index: the titles are right all the same, while the deck is on and after a start */
    for (int i = 0; i < 80; i++) {
        struct stat st;
        CHECK(!stat(tbl, &st));
        FILE *f = fopen(tbl, "rb"); CHECK(f);
        char *was = malloc((size_t)st.st_size); CHECK(was && fread(was, 1, (size_t)st.st_size, f) == (size_t)st.st_size && !fclose(f));
        if (i % 4 == 0) CHECK(!truncate(tbl, (off_t)(rnd32() % (uint32_t)st.st_size)));
        else if (i % 4 == 1) CHECK(!unlink(tbl));
        else if (i % 4 == 2) { CHECK(f = fopen(tbl, "r+b")); for (int b = 0; b < 1 + i / 8; b++) { fseek(f, (long)(rnd32() % (uint32_t)st.st_size), SEEK_SET); fputc((int)rnd32(), f); } fclose(f); }
        else {                                              /* the power goes after the index and before the table */
            for (uint32_t k = 100; k < 130; k++) { snprintf(old, sizeof old, "%u Song %u", rnd32() % 100, k); CHECK(library_label(is_at(k, p), old, "", false)); }
            CHECK(f = fopen(tbl, "wb")); CHECK(fwrite(was, 1, (size_t)st.st_size, f) == (size_t)st.st_size && !fclose(f));
        }
        free(was);
        if (i % 4 != 3) CHECK(titled() > 0);
        CHECK(library_init_at(lib, idx) == 0 && good(0) == 451);
        titled();
        s_unlisted = UINT32_MAX; flush_index(); CHECK(titled() == 451);      /* and a whole one is made again */
    }

    /* a scan of all of them, while four read and it is worked with */
    pthread_t t[4];
    free_all(); unlink(idx); unlink(tbl); init_tables(lib, idx);
    for (uintptr_t i = 0; i < 4; i++) CHECK(!pthread_create(&t[i], NULL, reader, (void *)(i + 1)));
    s_ticks = 0; CHECK(library_scan(busy) == 0);
    s_stop = true;
    for (int i = 0; i < 4; i++) pthread_join(t[i], NULL);
    s_stop = false;
    CHECK(library_scan(NULL) == 0 && good(0) == 451); titled(); once(451);        /* what was removed from the list has its file still */
    /* and what comes to a library that is there already is told of, each once */
    library_on_new(hear);
    for (uint32_t k = 700; k < 950; k++) song(k);
    CHECK(library_scan(NULL) == 0 && good(0) == 701 && s_heard == 250 && titled() == 701); once(701);
    for (uint32_t k = 700; k < 950; k++) unlink(is_at(k, p));
    CHECK(library_scan(NULL) == 0 && good(0) == 451 && s_heard == 250); once(451);
    library_on_new(NULL);
    s_reads = 0;

    /* four read while it grows and is replaced all the time */
    for (uintptr_t i = 0; i < 4; i++) CHECK(!pthread_create(&t[i], NULL, reader, (void *)(i + 1)));
    for (uint32_t i = 0; i < 150; i++) {
        const uint32_t k = rnd32() % 451;
        CHECK(library_remove(is_at(k, p)) && library_add(p) != LIB_NONE);
        if (i % 10 == 0) { song(451 + i); CHECK(library_add(is_at(451 + i, p)) != LIB_NONE); }
    }
    s_stop = true;
    for (int i = 0; i < 4; i++) pthread_join(t[i], NULL);
    CHECK(s_reads > 1000 && good(0) == 466 && !in_memory() && titled());

    /* the index is damaged while the deck is on: some have no path, but none has a wrong one. The next start puts it right */
    for (int i = 0; i < 60; i++) {
        struct stat st;
        CHECK(!stat(idx, &st));
        if (i % 3 == 0) CHECK(!truncate(idx, (off_t)(rnd32() % (uint32_t)st.st_size)));
        else if (i % 3 == 1) CHECK(!unlink(idx));
        else {
            FILE *f = fopen(idx, "r+b"); CHECK(f);
            for (int b = 0; b < 200; b++) { fseek(f, (long)(8 + rnd32() % (uint32_t)(st.st_size - 8)), SEEK_SET); fputc((int)rnd32(), f); }
            fclose(f);
        }
        CHECK(good(UINT32_MAX) == 466);
        const uint32_t k = rnd32() % 451;                       /* it wants to be written anew, and can't: what is there stays */
        library_remove(is_at(k, p));
        CHECK(good(UINT32_MAX) == 465);
        snprintf(q, sizeof q, "%s.tmp", idx); CHECK(access(q, F_OK));
        CHECK(library_init_at(lib, idx) == 0);
        /* a wrong byte in a name that still reads is nobody's loss of a path */
        CHECK(s_count == 466);
        for (uint32_t j = 0; j < s_slots; j++) if (alive(j)) { CHECK(*library_path(j, p) && !access(p, F_OK)); }
        unlink(idx); CHECK(library_init_at(lib, idx) == 0 && good(0) == 466);
    }
    /* it can't be written: they stay in memory until it can */
    CHECK(!unlink(idx) && !mkdir(idx, 0700) && snprintf(q, sizeof q, "%s/full", idx) && !mkdir(q, 0700));
    CHECK(library_init_at(lib, idx) == 0 && good(0) == 466 && in_memory() == 466);
    CHECK(!rmdir(q) && !rmdir(idx)); CHECK(library_remove(is_at(3, p)) && good(0) == 465 && !in_memory());

    free_all();
    printf("paths: OK (%u read meanwhile)\n", (unsigned)s_reads);
    return 0;
}
