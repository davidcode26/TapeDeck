/* Where the songs are is only in index.bin:  test_paths DIR [songs]
 * Read by several at once while the index grows and is replaced; cut off, damaged, gone or not writable: a path is right, or there is none.
 * With a number of songs: how much memory they take, and how long things last. */
#include "lib/library.c"
#include <malloc/malloc.h>

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #x); exit(1); } } while (0)
static uint32_t rnd32(void) { static uint32_t s = 2463534242u; s ^= s << 13; s ^= s >> 17; return s ^= s << 5; }
static double ms(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (double)t.tv_sec * 1e3 + (double)t.tv_nsec / 1e6; }
static size_t heap(void) { malloc_statistics_t s; malloc_zone_statistics(NULL, &s); return s.size_in_use; }

static char dir[300], lib[300], idx[300];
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
static uint32_t number(uint32_t id) { const char *t = strstr(E(id)->title, "Song "); CHECK(t); return (uint32_t)atoi(t + 5); }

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
        entry_t e = { .title = title, .artist = artist, .album = album, .genre = "Rock", .place = "", .size = 9000000 + k, .duration_ms = 200000 + k, .track_no = (uint16_t)(k % 11 + 1), .format = MF_MP3, .from = FROM_IMPORTED, .file = k + 1, .origin = 1 };
        song_id_of(&e.track, title, artist, album, "", e.duration_ms);
        const size_t len = put_rec(b, &e, is_at(k, p), &at);
        fwrite(b, 1, len, f);
    }
    CHECK(fclose(f) == 0);
    free(b);
    const size_t h0 = heap();
    double t = ms();
    init_tables(lib, idx);
    CHECK(s_count == n && !in_memory());
    printf("%u songs: %.0f ms to load, %.0f bytes of memory a song", (unsigned)n, ms() - t, (double)(heap() - h0) / n);
    t = ms(); for (int i = 0; i < 2000; i++) { const uint32_t id = rnd32() % n; library_path(id, p); CHECK(*p); } printf("; any path %.3f ms", (ms() - t) / 2000);
    t = ms(); for (uint32_t i = 0; i < n; i++) CHECK(library_find(is_at(i, p)) == i); printf("; finding all %.0f ms", ms() - t);
    t = ms(); s_rewrite = true; flush_index(); CHECK(!s_rewrite); printf("; index written anew %.0f ms\n", ms() - t);
    for (int i = 0; i < 2000; i++) { const uint32_t id = rnd32() % n; char q[LIB_PATH_MAX]; CHECK(!strcmp(library_path(id, p), is_at(number(id), q))); }
}

int main(int argc, char **argv)
{
    CHECK(argc >= 2);
    snprintf(dir, sizeof dir, "%s", argv[1]); snprintf(lib, sizeof lib, "%s/Library", dir); snprintf(idx, sizeof idx, "%s/index.bin", dir);
    mkdir(lib, 0700);
    if (argc > 2) { many((uint32_t)atoi(argv[2])); return 0; }
    char p[LIB_PATH_MAX], q[300];
    for (uint32_t k = 0; k < 450; k++) song(k);

    /* without an index they are all in memory */
    CHECK(library_init_at(lib, NULL) == 0 && good(0) == 450 && in_memory() == 450);
    /* the index is written while it scans: from then on they are on the card. And after a new start */
    CHECK(library_init_at(lib, idx) == 0 && good(0) == 450 && !in_memory());
    CHECK(library_init_at(lib, idx) == 0 && good(0) == 450 && !in_memory() && library_probe_count() == 0);
    /* one more is appended; one goes, and all have another place */
    song(450); CHECK(library_add(is_at(450, p)) != LIB_NONE && good(0) == 451 && !in_memory());
    const uint32_t gone = library_find(is_at(7, p));
    CHECK(library_remove(p) && good(0) == 450 && !library_has(gone) && library_is_at(gone, p) && library_find(p) == LIB_NONE);
    CHECK(library_add(p) != LIB_NONE && good(0) == 451);
    CHECK(library_label(is_at(9, p), "Another Song 9", "Cellar", false) && good(0) == 451);
    CHECK(library_init_at(lib, idx) == 0 && good(0) == 451 && library_probe_count() == 0);

    /* four read while it grows and is replaced all the time */
    pthread_t t[4];
    for (uintptr_t i = 0; i < 4; i++) CHECK(!pthread_create(&t[i], NULL, reader, (void *)(i + 1)));
    for (uint32_t i = 0; i < 150; i++) {
        const uint32_t k = rnd32() % 451;
        CHECK(library_remove(is_at(k, p)) && library_add(p) != LIB_NONE);
        if (i % 10 == 0) { song(451 + i); CHECK(library_add(is_at(451 + i, p)) != LIB_NONE); }
    }
    s_stop = true;
    for (int i = 0; i < 4; i++) pthread_join(t[i], NULL);
    CHECK(s_reads > 1000 && good(0) == 466 && !in_memory());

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
