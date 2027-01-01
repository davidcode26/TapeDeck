/* Where the songs are is only in Tables/songs.tbl and the notes beside it, their titles there and in Tables/titles.tbl:  test_paths DIR [songs]
 * Read by several at once while the table grows and is replaced; cut off, damaged, gone, older than the other or not writable: a path or title is right, or there is none.
 * And index.bin, which was there before the table, is taken over.
 * With a number of songs: how much memory they take, and how long things last. */
#include "lib/library.c"
#include "songs_files.h"
#include "heap.h"
#ifdef __APPLE__
#define MTIME_NS(s) ((s).st_mtimespec.tv_nsec)
#else
#define MTIME_NS(s) ((s).st_mtim.tv_nsec)
#endif
#include <sys/wait.h>

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #x); exit(1); } } while (0)
static uint32_t rnd32(void) { static uint32_t s = 2463534242u; s ^= s << 13; s ^= s >> 17; return s ^= s << 5; }
static double ms(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (double)t.tv_sec * 1e3 + (double)t.tv_nsec / 1e6; }
static size_t heap(void) { return heap_in_use(); }

static char dir[300], lib[300], idx[300], tbl[300], stbl[300], notes[300];
/* what the path of song k is; its title says k */
static const char *is_at(uint32_t k, char *p) { snprintf(p, LIB_PATH_MAX, "%s/Artist %02u/Album of %u, with a long name/%02u Song %u.wav", lib, k / 97, k / 11, k % 11, k); return p; }
static void folder(const char *path) { char p[600]; for (const char *s = strchr(path + strlen(lib) + 1, '/'); s; s = strchr(s + 1, '/')) { snprintf(p, sizeof p, "%.*s", (int)(s - path), path); mkdir(p, 0700); } }
static void song(uint32_t k)
{
    char p[LIB_PATH_MAX];
    folder(is_at(k, p));
    uint8_t w[44 + 800] = "RIFF\0\0\0\0WAVEfmt \20\0\0\0\1\0\1\0\100\37\0\0\200\76\0\0\2\0\20\0data";
    w[4] = (uint8_t)((36 + 800) & 255); w[5] = (36 + 800) >> 8; w[40] = (uint8_t)(800 & 255); w[41] = 800 >> 8;
    FILE *f = fopen(p, "wb"); CHECK(f && fwrite(w, 1, sizeof w, f) == sizeof w && fclose(f) == 0);
}
/* a song whose path is len long, in folders of its own. p: len + 1 */
static void long_song(char *p, size_t len)
{
    size_t n = (size_t)snprintf(p, len + 1, "%s/Long", lib);
    CHECK(n + 130 < len);                                    /* few and long folders: more than 8 in each other are not looked at, however short the card's path is */
    while (len - n > 120) { p[n++] = '/'; memset(p + n, 'a' + (int)(n % 20), 80); n += 80; }
    p[n++] = '/';
    memset(p + n, 's', len - n);
    memcpy(p + len - 4, ".wav", 5);
    folder(p);
    uint8_t w[44 + 800] = "RIFF\0\0\0\0WAVEfmt \20\0\0\0\1\0\1\0\100\37\0\0\200\76\0\0\2\0\20\0data";
    w[4] = (uint8_t)((36 + 800) & 255); w[5] = (36 + 800) >> 8; w[40] = (uint8_t)(800 & 255); w[41] = 800 >> 8;
    FILE *f = fopen(p, "wb"); CHECK(f && fwrite(w, 1, sizeof w, f) == sizeof w && fclose(f) == 0);
}
static uint32_t number(uint32_t id) { char b[LIB_TITLE_MAX]; const char *t = strstr(title_of(id, b), "Song "); CHECK(t); return (uint32_t)atoi(t + 5); }

/* All titles are there, right, and in their order; those from the table say what the index says. Returns how many the table has */
static uint32_t titled(void)
{
    char a[LIB_TITLE_MAX], b[LIB_TITLE_MAX] = "";
    uint32_t in = 0, n, *ids = malloc((COUNT() + 1) * sizeof *ids);
    more_t m;
    CHECK(ids);
    library_reading(true);
    n = all_in(BY_TITLE, ids, COUNT());
    if (n != COUNT()) { CHECK(s_lists_bad); n = all_in(BY_TITLE, ids, COUNT()); }     /* a damaged table is found while it is read: once */
    CHECK(n == COUNT());
    for (uint32_t i = 0; i < n; i++) {
        const uint32_t id = ids[i];
        CHECK(more_of(id, &m) && *title_of(id, a) && !strcmp(a, m.title));
        CHECK(!i || cmp_str(b, a) <= 0);
        memcpy(b, a, sizeof b);
        in += E(id)->name != 0;
        CHECK(listed(id) || (place(s_titles, id, cmp_titles) < s_nx && s_titles[place(s_titles, id, cmp_titles)] == id));
    }
    library_reading(false);
    free(ids);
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

/* a table of n songs, as a card with so many has one */
static void many(uint32_t n)
{
    const uint32_t head = SONGS_HEAD;
    char p[LIB_PATH_MAX], title[64], artist[64], album[64];
    snprintf(p, sizeof p, "%s/Tables", dir); mkdir(p, 0700);
    flow_out_t *o = flow_out_list(stbl, &head, sizeof head);
    flow_new_t *row = malloc(sizeof *row);
    CHECK(o && row);
    for (uint32_t k = 0; k < n; k++) {
        snprintf(title, sizeof title, "%02u Song %u", k % 11, k); snprintf(artist, sizeof artist, "Artist %02u", k / 97); snprintf(album, sizeof album, "Album of %u, with a long name", k / 11);
        const shared_t of = { .artist = artist, .album = album, .genre = "Rock", .place = "", .sample_rate = 44100, .channels = 2, .format = MF_MP3, .from = FROM_IMPORTED };
        entry_t e = { .of = &of, .track_no = (uint16_t)(k % 11 + 1) };
        more_t m = { .size = 9000000 + k, .origin = 1, .duration_ms = 200000 + k, .file = k + 1 };
        snprintf(m.title, sizeof m.title, "%s", title); is_at(k, m.path);
        song_id_of(&m.track, title, artist, album, "", m.duration_ms);
        CHECK(put_row(row, k, 0, &e, &m));
        row->r.n = k + 1;
        CHECK(flow_put(o, &row->r));
    }
    CHECK(flow_done(o, true));
    free(row);
    struct stat st; CHECK(!stat(stbl, &st));
    printf("%u songs: a table of %.1f MB; ", (unsigned)n, (double)st.st_size / 1e6);
    const size_t h0 = heap();
    double t = ms();
    init_tables(lib, idx);
    CHECK(COUNT() == n && !in_memory());
    printf("%.0f ms to load and sort", ms() - t);
    t = ms(); flush_index(); CHECK(titled() == n); printf("; titles written and read %.0f ms", ms() - t);
    free_all();
    t = ms(); init_tables(lib, idx); find_twins(); CHECK(COUNT() == n && !in_memory());
    printf("; to load with them %.0f ms, %.0f bytes of memory a song", ms() - t, (double)(heap() - h0) / n);
    char q0[LIB_TITLE_MAX];
    t = ms(); uint32_t *bt = malloc((n + 1) * sizeof *bt); CHECK(bt && all_in(BY_TITLE, bt, n) == n); library_reading(true); for (uint32_t i = 0; i < n; i++) CHECK(*library_title(bt[i], q0)); library_reading(false); printf("; all titles in order %.0f ms", ms() - t);
    t = ms(); for (int i = 0; i < 2000; i++) CHECK(*library_title(bt[rnd32() % n], q0)); free(bt); printf("; any title %.3f ms", (ms() - t) / 2000);
    t = ms(); for (int i = 0; i < 200; i++) { const uint32_t id = rnd32() % n; library_title(id, q0); CHECK(library_find_song(library_text(id, LIB_ARTIST), q0) == id); } printf("; by its names %.3f ms", (ms() - t) / 200);
    for (int by = LIB_BY_ARTIST; by <= LIB_BY_PLAYS; by++) { lib_shelf_t s; t = ms(); CHECK(library_shelf((lib_by_t)by, NULL, 0, &s)); printf("; list %d %.0f ms", by, ms() - t); library_shelf_free(&s); }
    printf("\n  ");
    t = ms(); for (int i = 0; i < 2000; i++) { const uint32_t id = rnd32() % n; library_path(id, p); CHECK(*p); } printf("; any path %.3f ms", (ms() - t) / 2000);
    t = ms(); for (uint32_t i = 0; i < n; i++) CHECK(library_find(is_at(i, p)) == i); printf("; finding all %.0f ms", ms() - t);
    t = ms(); CHECK(library_label(is_at(5, p), "5 Song 5", "Cellar", false) && in_memory() == 1 && !stat(notes, &st)); printf("; a change noted %.1f ms, %u bytes", ms() - t, (unsigned)st.st_size);
    free_all(); t = ms(); init_tables(lib, idx); CHECK(COUNT() == n && in_memory() == 1 && !strcmp(library_title(5, q0), "5 Song 5")); printf("; loaded with the note %.0f ms", ms() - t);
    t = ms(); s_rewrite = true; flush_index(); CHECK(!s_rewrite && !in_memory() && access(notes, F_OK) && !strcmp(library_title(5, q0), "5 Song 5")); printf("; table written anew %.0f ms\n", ms() - t);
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
    CHECK(COUNT() == n && !s_nbatch);
    uint8_t *seen = calloc(s_slots, 1); CHECK(seen);
    uint32_t *bo = malloc((n + 1) * sizeof *bo), *bt = malloc((n + 1) * sizeof *bt); CHECK(bo && bt && all_in(BY_ORDER, bo, n + 1) == n && all_in(BY_TITLE, bt, n + 1) == n);
    for (uint32_t i = 0; i < n; i++) { seen[bo[i]] |= 1; seen[bt[i]] |= 2; CHECK(!i || cmp_ids(bo[i - 1], bo[i]) < 0); }
    free(bo); free(bt);
    for (uint32_t i = 0; i < s_slots; i++) {
        CHECK(seen[i] == (E(i)->flags & F_DEAD ? 0 : 3));
        if (!seen[i]) continue;
        library_ids(library_path(i, p), track, file);
        CHECK(file_of(i) && *track && library_find_track(track) != LIB_NONE);
    }
    free(seen);
}

/* A shelf gone through from the tables, forwards and backwards, has the items of the shelf that is listed, each with as many songs */
static void shelves_same(void)
{
    static const lib_by_t by[] = { LIB_BY_ARTIST, LIB_BY_ALBUM, LIB_BY_GENRE, LIB_BY_SONG, LIB_BY_ORIGIN };
    for (size_t b = 0; b < sizeof by / sizeof *by; b++) {
        char x[LIB_TITLE_MAX], y[LIB_TITLE_MAX];
        lib_shelf_t sh;
        uint32_t id, first = LIB_NONE, n = 0, g = 0, songs = 0, back = 0;
        CHECK(library_shelf_shown(by[b], &sh));
        lib_all_t *a = library_by(by[b]); CHECK(a);
        while (library_all_next(a, &id)) {
            songs++;
            if (n && library_together(by[b], first, id)) { n++; continue; }
            if (n) { uint32_t k; library_shelf_songs(&sh, g, &k); if (k != n || strcmp(library_item_name(by[b], first, x), library_shelf_name(&sh, g, y))) { fprintf(stderr, "shelf %d item %u: %u %s, listed %u %s\n", (int)by[b], (unsigned)g, (unsigned)n, x, (unsigned)k, y); exit(1); } g++; }
            first = id; n = 1;
        }
        CHECK(songs == sh.n && g + (n ? 1 : 0) == sh.ng);
        const lib_at_t end = library_all_tell(a);
        while (library_all_prev(a, &id)) back++;
        CHECK(back == songs && !library_all_prev(a, &id));
        for (uint32_t k = 0; k < sh.n; k += 37) { uint32_t got; CHECK(library_all_song(a, sh.ids[k]) && library_all_next(a, &got) && got == sh.ids[k]); }
        library_all_seek(a, end); CHECK(!library_all_next(a, &id) && library_all_prev(a, &id));
        if (by[b] != LIB_BY_ORIGIN) for (char c = 'A'; c <= 'Z'; c++) {              /* a letter: the first that isn't filed before it */
            library_all_letter(a, c);
            const lib_at_t at = library_all_tell(a);
            const char l[2] = { (char)(c + 32), 0 };
            if (library_all_next(a, &id)) { library_item_name(by[b], id, x); CHECK(!*x || strcasecmp(x, l) >= 0); }
            library_all_seek(a, at);
            if (library_all_prev(a, &id)) { library_item_name(by[b], id, x); CHECK(by[b] != LIB_BY_SONG && by[b] != LIB_BY_ARTIST ? true : strcasecmp(x, l) < 0); }
        }
        library_all_free(a);
        library_shelf_free(&sh);
    }
}

int main(int argc, char **argv)
{
    CHECK(argc >= 2);
    snprintf(dir, sizeof dir, "%s", argv[1]); snprintf(lib, sizeof lib, "%s/Library", dir); snprintf(idx, sizeof idx, "%s/index.bin", dir); snprintf(tbl, sizeof tbl, "%s/Tables/titles.tbl", dir);
    snprintf(stbl, sizeof stbl, "%s/Tables/songs.tbl", dir); snprintf(notes, sizeof notes, "%s/Tables/songs.notes", dir);
    mkdir(lib, 0700);
    if (argc > 2) { many((uint32_t)atoi(argv[2])); return 0; }
    char p[LIB_PATH_MAX], q[LIB_PATH_MAX];
    for (uint32_t k = 0; k < 450; k++) song(k);

    /* the power goes in the middle of the first scan, again and again: the next start goes on, and in the end all are there */
    for (uint32_t i = 0; i < 24; i++) {
        s_cut = 1 + rnd32() % 440;
        const pid_t child = fork(); CHECK(child >= 0);
        if (!child) { init_tables(lib, idx); library_scan(cut); _exit(0); }
        int how; CHECK(waitpid(child, &how, 0) == child && WIFEXITED(how) && !WEXITSTATUS(how));
        if (i % 6 == 5) { CHECK(library_init_at(lib, idx) == 0 && good(0) == 450 && titled() == 450); once(450); free_all(); songs_forget(idx); if (i % 12 == 5) unlink(tbl); }
    }
    snprintf(q, sizeof q, "%s/songs.tsv", dir); unlink(q);

    /* without an index they are all in memory */
    CHECK(library_init_at(lib, NULL) == 0 && good(0) == 450 && in_memory() == 450);
    /* they are noted while it scans, and in the end the table is written: from then on they are on the card. And after a new start */
    CHECK(library_init_at(lib, idx) == 0 && good(0) == 450 && !in_memory());
    CHECK(library_init_at(lib, idx) == 0 && good(0) == 450 && !in_memory() && library_probe_count() == 0);
    CHECK(titled() == 450);
    shelves_same();
    /* one more is noted, and stays in memory until the table is written again; one goes */
    struct stat was; CHECK(!stat(stbl, &was) && access(notes, F_OK));
    song(450); CHECK(library_add(is_at(450, p)) != LIB_NONE && good(0) == 451 && in_memory() == 1);
    const uint32_t gone = library_find(is_at(7, p));
    CHECK(library_remove(p) && good(0) == 450 && !library_has(gone) && library_is_at(gone, p) && library_find(p) == LIB_NONE);
    CHECK(library_add(p) != LIB_NONE && good(0) == 451);
    CHECK(library_label(is_at(9, p), "Another Song 9", "Cellar", false) && good(0) == 451);
    char old[8 << 10], one[LIB_TITLE_MAX];         /* nothing is rewritten for one: the table is that of 450 still */
    CHECK(titled() < 451 && !strcmp(library_title(library_find(is_at(9, p)), one), "Another Song 9"));
    struct stat now; CHECK(!stat(stbl, &now) && MTIME_NS(now) == MTIME_NS(was) && now.st_size == was.st_size && !stat(notes, &now) && now.st_size < 2000);      /* the table wasn't touched for it */
    CHECK(library_init_at(lib, idx) == 0 && good(0) == 451 && library_probe_count() == 0 && titled() > 400 && in_memory() == 3);
    shelves_same();                               /* some from the tables, some from memory */
    CHECK(!strcmp(library_title(library_find(is_at(9, p)), one), "Another Song 9") && !library_has(gone) && library_find(is_at(7, p)) > gone);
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
        if (i % 4 != 3) titled();                           /* all songs are still there, in order: from memory, if the table can't be read */
        CHECK(library_init_at(lib, idx) == 0 && good(0) == 451);
        titled();
        CHECK(relist(NULL, 0) && titled() == 451);      /* and a whole one is made again */
    }

    /* index.bin, as it was before there was a table: its songs are taken over as they are, and it goes */
    {
        old_index_t o;
        lib_track_t s;
        more_t m;
        const uint32_t n = s_slots;
        uint64_t *song = malloc(n * sizeof *song), *file = malloc(n * sizeof *file); CHECK(song && file);
        snprintf(q, sizeof q, "%s.old", idx);
        CHECK(old_index_begin(&o, q, 5));
        for (uint32_t i = 0; i < n; i++) {
            const bool is = library_get(i, &s) && more_of(i, &m);
            song[i] = is ? E(i)->song : 0; file[i] = is ? file_of(i) : 0;
            old_index_song(&o, is ? &s : NULL, &m.track, file_of(i), m.origin);
        }
        CHECK(old_index_end(&o));
        songs_forget(idx); CHECK(!rename(q, idx));
        for (int i = 0; i < 6; i++) {                           /* the power goes while it is taken over: the next start begins again */
            s_ticks = 0; s_cut = 1 + rnd32() % 440;
            const pid_t child = fork(); CHECK(child >= 0);
            if (!child) { init_tables(lib, idx); library_scan(cut); _exit(0); }
            int how; CHECK(waitpid(child, &how, 0) == child && WIFEXITED(how) && !WEXITSTATUS(how));
            CHECK(!access(idx, F_OK));
        }
        CHECK(library_init_at(lib, idx) == 0 && good(0) == 451 && s_slots == n && library_probe_count() <= 451 && !in_memory() && titled() == 451);      /* each once at most, for its year */
        for (uint32_t i = 0; i < n; i++) CHECK(alive(i) ? E(i)->song == song[i] && file_of(i) == file[i] && more_of(i, &m) && m.origin : !song[i]);
        CHECK(access(idx, F_OK) && !access(stbl, F_OK) && access(notes, F_OK));
        CHECK(library_init_at(lib, idx) == 0 && good(0) == 451 && s_slots == n && library_probe_count() == 0 && !in_memory());
        free(song); free(file);
    }

    /* a scan of all of them, while four read and it is worked with */
    pthread_t t[4];
    free_all(); songs_forget(idx); unlink(tbl); init_tables(lib, idx);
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

    /* four read while it grows and is replaced all the time: here far more often than it would be */
    for (uintptr_t i = 0; i < 4; i++) CHECK(!pthread_create(&t[i], NULL, reader, (void *)(i + 1)));
    for (uint32_t i = 0; i < 150; i++) {
        const uint32_t k = rnd32() % 451;
        if (i % 3 == 0) s_rewrite = true;
        CHECK(library_remove(is_at(k, p)) && library_add(p) != LIB_NONE);
        if (i % 10 == 0) { song(451 + i); CHECK(library_add(is_at(451 + i, p)) != LIB_NONE); }
    }
    s_stop = true;
    for (int i = 0; i < 4; i++) pthread_join(t[i], NULL);
    CHECK(s_reads > 1000 && good(0) == 466 && in_memory() < 10 && titled());
    s_rewrite = true; flush_index(); CHECK(good(0) == 466 && !in_memory() && titled());

    /* the table or its notes are damaged while the deck is on: some have no path, but none has a wrong one. The next start puts it right */
    for (int i = 0; i < 60; i++) {
        struct stat st;
        if (i % 4 == 3) {                                       /* some notes, to be damaged */
            for (uint32_t k = 200; k < 210; k++) { snprintf(q, sizeof q, "%u Song %u", rnd32() % 100, k); CHECK(library_label(is_at(k, p), q, "", false)); }
            CHECK(!stat(notes, &st) && in_memory() >= 10);
            FILE *f = fopen(notes, "r+b"); CHECK(f);
            for (int b = 0; b < 1 + i / 8; b++) { fseek(f, (long)(rnd32() % (uint32_t)st.st_size), SEEK_SET); fputc((int)rnd32(), f); }
            fclose(f);
        }
        CHECK(!stat(stbl, &st));
        if (i % 4 == 0) CHECK(!truncate(stbl, (off_t)(rnd32() % (uint32_t)st.st_size)));
        else if (i % 4 == 1) CHECK(!unlink(stbl));
        else if (i % 4 == 2) {
            FILE *f = fopen(stbl, "r+b"); CHECK(f);
            for (int b = 0; b < 200; b++) { fseek(f, (long)(8 + rnd32() % (uint32_t)(st.st_size - 8)), SEEK_SET); fputc((int)rnd32(), f); }
            fclose(f);
        }
        CHECK(good(UINT32_MAX) == 466);
        const uint32_t k = rnd32() % 451;                       /* what is there stays, and the change is noted */
        library_remove(is_at(k, p));
        CHECK(good(UINT32_MAX) == 465);
        snprintf(q, sizeof q, "%s.tmp", stbl); CHECK(access(q, F_OK));
        CHECK(library_init_at(lib, idx) == 0);
        /* a wrong byte in a name that still reads is nobody's loss of a path */
        CHECK(COUNT() == 466);
        for (uint32_t j = 0; j < s_slots; j++) if (alive(j)) { CHECK(*library_path(j, p) && !access(p, F_OK)); }
        songs_forget(idx); CHECK(library_init_at(lib, idx) == 0 && good(0) == 466);
    }
    /* nothing can be noted: they stay in memory until it can */
    songs_forget(idx);
    CHECK(!mkdir(notes, 0700) && snprintf(q, sizeof q, "%s/full", notes) && !mkdir(q, 0700));
    CHECK(library_init_at(lib, idx) == 0 && good(0) == 466 && in_memory() == 466);
    CHECK(!rmdir(q) && !rmdir(notes)); CHECK(library_remove(is_at(3, p)) && good(0) == 465 && !in_memory());

    /* the track's number in the album's name: only if it is this song's */
    static const struct { const char *album; uint16_t track; size_t n; } al[] = { { "Night Drive track 03", 3, 11 }, { "Night Drive - Track 12", 12, 11 }, { "Night Drive track 03", 4, 20 }, { "Night Drive Sound Track 2", 2, 25 },
        { "Track 03", 3, 8 }, { "Backtrack 03", 3, 12 }, { "Night Drive 03", 3, 14 }, { "", 3, 0 }, { "Night Drive track 00", 0, 20 } };
    for (size_t i = 0; i < sizeof al / sizeof *al; i++) CHECK(album_only(al[i].album, al[i].track) == al[i].n);
    snprintf(p, sizeof p, "%s/Crew/Night Drive track 03/03 Song 9003.wav", lib); folder(p);
    CHECK(!rename(is_at(20, q), p) && library_scan(NULL) == 0);
    uint32_t id = library_find(p); CHECK(id != LIB_NONE && E(id)->track_no == 3 && !strcmp(library_text(id, LIB_ALBUM), "Night Drive"));
    const uint64_t was_song = E(id)->song, was_file = file_of(id);
    LOCK(); shared_t old_of = *E(id)->of; old_of.album = intern("Night Drive track 03"); E(id)->of = share(&old_of); touch(id); UNLOCK();       /* as it was kept before that was known */
    CHECK(!strcmp(library_text(id, LIB_ALBUM), "Night Drive track 03"));
    s_probes = 0; CHECK(library_scan(NULL) == 0 && library_probe_count() == 1);
    id = library_find(p); CHECK(id != LIB_NONE && !strcmp(library_text(id, LIB_ALBUM), "Night Drive") && E(id)->song == was_song && file_of(id) == was_file);
    CHECK(library_init_at(lib, idx) == 0 && library_probe_count() == 0 && (id = library_find(p)) != LIB_NONE && !strcmp(library_text(id, LIB_ALBUM), "Night Drive") && E(id)->song == was_song);

    /* the longest path there may be, far longer than a card's file name: the song is in the library, and its path comes back whole from the
     * table after a new start, and after another. One byte more, and it is left out and counted */
    static char fits[LIB_PATH_MAX], over[LIB_PATH_MAX + 1], back[LIB_PATH_MAX];
    _Static_assert(LIB_PATH_MAX - 1 > 26 + 266, "the longest path of a real library: 266 below /sdcard/TapeDeck/Library/");
    long_song(fits, LIB_PATH_MAX - 1); long_song(over, LIB_PATH_MAX);
    CHECK(strlen(fits) == LIB_PATH_MAX - 1 && library_scan(NULL) == 0 && s_st.too_long == 1 && library_find(over) == LIB_NONE);
    CHECK((id = library_find(fits)) != LIB_NONE && !strcmp(library_path(id, back), fits) && library_is_at(id, fits));
    CHECK(library_init_at(lib, idx) == 0); s_rewrite = true; flush_index(); CHECK(!in_memory());       /* the table written anew: its path is only there now */
    CHECK((id = library_find(fits)) != LIB_NONE);
    CHECK(!strcmp(library_path(id, back), fits) && library_find(over) == LIB_NONE);
    CHECK(library_init_at(lib, idx) == 0 && !in_memory() && library_find(fits) == id && !strcmp(library_path(id, back), fits));
    lib_track_t *lt = malloc(sizeof *lt); CHECK(lt && library_get(id, lt) && !strcmp(lt->path, fits)); free(lt);

    free_all();
    printf("paths: OK (%u read meanwhile)\n", (unsigned)s_reads);
    return 0;
}
