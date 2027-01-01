/* What others have, in the library's tables: lists that grow, change, are torn off, damaged or begun anew, devices that leave, songs that are here as
 * well, power cuts at any moment and tables that are damaged. After each look everything is held against what the lists say. Each start of the deck
 * is a process of its own */
#define main decks_main
#include "test_decks.c"
#undef main
#include <errno.h>

#define DEVS   4
#define TRACKS 1500
#define OWN    24
#define ONLY   1300                       /* from here on a song is of one device and never of another */
#define CARD   TD_ROOT "/index.bin"
typedef struct { uint8_t has, ver; uint16_t year; } song_t;
static struct { song_t s[DEVS][TRACKS]; char own[OWN][SONG_ID_TEXT]; bool here[OWN]; bool damaged; } *m;       /* both processes see it */
static const char *const k_dev[DEVS] = { "phone-aaaa", "mac-bbbb", "board-cccc", "tablet-dddd" };
static uint32_t s_rnd = 1;
static uint32_t any(uint32_t n) { s_rnd = s_rnd * 1664525 + 1013904223; return (s_rnd >> 8) % n; }
static bool may(int d, int i) { return i < ONLY || i % DEVS == d; }
static const char *track_of(int i)           /* the first ones are songs that this deck may have itself */
{
    static char t[SONG_ID_TEXT];
    if (i < OWN) return m->own[i];
    song_id_t id; char title[20];
    snprintf(title, sizeof title, "T%d", i);
    song_id_of(&id, title, "Band", "Set", "", 5000);
    song_id_text(&id, t);
    return t;
}
static void says(FILE *f, int d, int i)
{
    const song_t *s = &m->s[d][i];
    if (!s->has) { fprintf(f, "-\t%s\n", track_of(i)); return; }
    fprintf(f, "%s\t%016llx\t%u\t%u\tflac\t%u\tTitle %d.%u\tBand %d\tAlbum %d\tGenre %u\n", track_of(i), 0x1000000ull * (unsigned)(d + 1) + (unsigned)i, 5000u + (unsigned)i, 1000u + s->ver, 1u + (unsigned)i % 20, i, s->ver, i % 37, i / 20, s->ver % 3u);
    if (s->year) fprintf(f, "#y\t%u\n", s->year);
}
static void dir_of(int d, char p[200], const char *file) { snprintf(p, 200, TD_ROOT "/Sync/%s%s", k_dev[d], file); }
static FILE *list_of(int d, const char *how) { char p[200]; dir_of(d, p, ""); mkdir(TD_ROOT "/Sync", 0775); mkdir(p, 0775); dir_of(d, p, "/have.tsv"); FILE *f = fopen(p, how); CHECK(f); return f; }
static void change(int d, int n)
{
    FILE *f = list_of(d, "ab");
    for (int k = 0; k < n; k++) {
        const int i = (int)any(any(3) ? TRACKS : OWN * 2);
        if (!may(d, i)) continue;
        song_t *s = &m->s[d][i];
        const uint32_t what = any(10);
        if (what < 3 && s->has) s->has = 0; else { s->has = 1; if (what < 6) s->ver++; s->year = any(2) ? (uint16_t)(1980 + any(40)) : 0; }
        says(f, d, i);
    }
    fclose(f);
}
static void anew(int d, int of) { FILE *f = list_of(d, "wb"); for (int i = 0; i < TRACKS; i++) { song_t *s = &m->s[d][i]; if (of && may(d, i) && any((uint32_t)of) == 0) s->has = !s->has; if (s->has) says(f, d, i); } fclose(f); }

static uint32_t file_song(const char *track) { const uint32_t id = library_find_track(track); return id; }
static void look_and_compare(bool all)
{
    if (m->damaged) {                        /* it finds out when it reads there, and may be short until the next look */
        uint32_t id;
        for (int k = 0; k < 2; k++) for (int by = LIB_BY_ARTIST; by <= LIB_BY_ORIGIN; by++) { lib_all_t *a = library_by((lib_by_t)by); while (library_all_next(a, &id)) { uint64_t file; uint32_t ms; if (!k && library_lent_next(id, &file, &ms) == id) library_of_file(file); } library_all_free(a); }
        for (int i = 0; i < TRACKS; i++) { char path[200]; library_find_track(track_of(i)); snprintf(path, sizeof path, LIB_LENT "%s", track_of(i)); library_find(path); }
        library_count();
        m->damaged = false;
    }
    decks_look(NULL, 0, PASS, false, on);
    int place[DEVS] = { 0 };
    for (int d = 0; d < DEVS; d++) for (uint32_t p = 1; p <= LIB_DECKS; p++) { char n[LIB_DECK_NAME]; if (library_deck(p, n) && !strcmp(n, k_dev[d])) { CHECK(!place[d]); place[d] = (int)p; } }
    uint32_t n = 0, lent = 0, has = 0;
    lib_track_t t;
    for (int i = 0; i < TRACKS; i++) {
        uint32_t want = 0;
        for (int d = 0; d < DEVS; d++) if (m->s[d][i].has) { CHECK(place[d]); want |= 1u << place[d]; }
        const bool own = i < OWN && m->here[i];
        const uint32_t id = file_song(track_of(i));
        if (!want && !own) { CHECK(id == LIB_NONE); continue; }
        CHECK(id != LIB_NONE && library_get(id, &t));
        if (own) { CHECK(!library_served(id) && library_on(id) == (want | 1)); n++; has |= want; continue; }
        CHECK(library_lent(id) && library_served(id) && library_on(id) == want);
        n++; lent++; has |= want;
        const uint32_t by = library_served_by(id);
        int d = 0;
        while (d < DEVS && place[d] != (int)by) d++;
        CHECK(d < DEVS && m->s[d][i].has);
        /* one that it has from a device that had it no more is called what that one called it */
        char title[40];
        snprintf(title, sizeof title, "Title %d.%u", i, m->s[d][i].ver);
        if (i >= ONLY) CHECK(!strcmp(t.title, title) && t.size == 1000u + m->s[d][i].ver && t.year == m->s[d][i].year);
        CHECK(!strncmp(t.title, "Title ", 6) && atoi(t.title + 6) == i && t.duration_ms == 5000u + (unsigned)i && t.mtime == by);
        uint64_t file; uint32_t ms;
        CHECK(library_lent_next(id, &file, &ms) == id && ms == t.duration_ms && (file & 0xffffff) == (unsigned)i && library_of_file(file) == id);
        char path[200], track[SONG_ID_TEXT];
        CHECK(library_track(id, track) && !strcmp(track, track_of(i)));
        snprintf(path, sizeof path, LIB_LENT "%s", track);
        CHECK(!strcmp(t.path, path) && library_find(path) == id);
    }
    CHECK(library_count() == n && library_lent_count() == lent && library_decks() == has);
    if (!all) return;
    /* every list has each of them once, and in its order */
    static uint8_t seen[LIB_SERVER_IDS];
    for (int by = LIB_BY_ARTIST; by <= LIB_BY_ORIGIN; by++) {
        if (by == LIB_BY_PLAYS) continue;
        lib_all_t *a = library_by((lib_by_t)by);
        uint32_t id, k = 0, last = LIB_NONE;
        memset(seen, 0, sizeof seen);
        while (library_all_next(a, &id)) { CHECK(library_has(id) && !seen[id]); seen[id] = 1; k++; if (by == LIB_BY_ARTIST && last != LIB_NONE) CHECK(library_order(last, id) < 0); last = id; }
        library_all_free(a);
        CHECK(k == n);
    }
    uint32_t *ids, own = library_card_songs(&ids), mine = 0;
    for (int i = 0; i < OWN; i++) mine += m->here[i];
    CHECK(own == mine);
    for (uint32_t i = 0; i < own; i++) CHECK(!library_served(ids[i]));
    free(ids);
}
static void open_deck(void) { CHECK(rf_mkdirs(TD_LIB_DIR) == 0 && library_init_at(TD_LIB_DIR, CARD) == 0); }
static void own_path(char p[200], int i) { snprintf(p, 200, TD_LIB_DIR "/Me/Mine/Own %02d.wav", i); }
static void own_song_here(int i, bool is)
{
    char p[200], title[20];
    own_path(p, i);
    snprintf(title, sizeof title, "Own %02d", i);
    if (is) { song_file("Me", "Mine", title, 1); CHECK(library_add(p) != LIB_NONE); } else { CHECK(library_remove(p)); remove(p); }
    m->here[i] = is;
}
static int run(void (*fn)(int), int arg, int kill_after_us)
{
    fflush(NULL);
    const pid_t p = fork();
    CHECK(p >= 0);                            /* kill(-1) would be everybody */
    if (!p) { fn(arg); fflush(NULL); _exit(0); }
    if (kill_after_us) { usleep((useconds_t)kill_after_us); kill(p, SIGKILL); }
    int st; waitpid(p, &st, 0);
    if (!kill_after_us) CHECK(WIFEXITED(st) && !WEXITSTATUS(st));
    return WIFSIGNALED(st);
}
static void first(int arg)                   /* which IDs the songs get that it may have itself */
{
    (void)arg;
    open_deck();
    for (int i = 0; i < OWN; i++) own_song_here(i, true);
    for (int i = 0; i < OWN; i++) { char p[200]; own_path(p, i); CHECK(library_track(library_find(p), m->own[i])); }
    for (int i = 0; i < OWN; i += 2) own_song_here(i, false);
}
static void day(int seed)
{
    s_rnd = (uint32_t)seed * 7919 + 1;
    open_deck();
    look_and_compare(true);
    for (int k = 0; k < 3; k++) {
        const uint32_t what = any(5);
        if (what < 3) for (int c = 0; c < 1 + (int)any(3); c++) { const int i = (int)any(OWN); own_song_here(i, !m->here[i]); }
        if (what == 3) CHECK(library_scan(NULL) == 0);
        if (what != 4) { const uint32_t n = library_count(); CHECK(n); }
        change((int)any(DEVS), 1 + (int)any(any(4) ? 20 : 700));
        look_and_compare(k == 2);
    }
}
static void short_day(int arg) { (void)arg; open_deck(); decks_look(NULL, 0, PASS, false, on); library_scan(NULL); }
static void left(int arg) { (void)arg; open_deck(); CHECK(library_lent_count()); CHECK(decks_forget()); CHECK(!library_lent_count() && !library_decks()); uint32_t n = 0; for (int i = 0; i < OWN; i++) n += m->here[i]; CHECK(library_count() == n); }
static void none_left(int arg) { (void)arg; open_deck(); CHECK(!library_lent_count()); decks_look(NULL, 0, PASS, false, on); CHECK(!library_lent_count()); }
static void grown(int arg) { (void)arg; open_deck(); look_and_compare(true); struct stat st; CHECK(stat(TD_ROOT "/Tables/songs.tbl", &st) == 0 && st.st_size < 2000000); }

int main(int argc, char **argv)
{
    setpgid(0, 0);                            /* a CHECK that fails ends the group: that is to be this test alone */
    v = mmap(NULL, sizeof *v, PROT_READ | PROT_WRITE, MAP_ANON | MAP_SHARED, -1, 0);
    m = mmap(NULL, sizeof *m, PROT_READ | PROT_WRITE, MAP_ANON | MAP_SHARED, -1, 0);
    const int days = argc > 2 ? atoi(argv[2]) : 40, from = argc > 3 ? atoi(argv[3]) : 1;
    CHECK(argc > 1 && (mkdir(argv[1], 0775) == 0 || errno == EEXIST) && chdir(argv[1]) == 0 && freopen("log", "w", stdout));
    mkdir(TD_ROOT, 0775);
    run(first, 0, 0);
    s_rnd = (uint32_t)from;
    int cuts = 0;
    for (int d = from; d < from + days; d++) {
        const int dev = (int)any(DEVS);
        char p[200];
        switch (any(8)) {
        case 0: anew(dev, 10); break;                                        /* a new edition */
        case 1: { FILE *f = list_of(dev, "ab"); fputs("\n\n#what\nnothing at all\n", f); fclose(f); change(dev, 30); } break;
        case 2: dir_of(dev, p, "/have.tsv"); remove(p); dir_of(dev, p, ""); rmdir(p); for (int i = 0; i < TRACKS; i++) m->s[dev][i].has = 0; break;      /* it has left */
        case 3: {                                                           /* a table is damaged */
            static const char *const t[] = { "lent.tbl", "tracks.tbl", "order.tbl", "paths.tbl", "titles.tbl", "files.tbl", "origins.tbl" };
            snprintf(p, sizeof p, TD_ROOT "/Tables/%s", t[any(7)]);
            FILE *f = fopen(p, "r+b");
            if (f) { fseek(f, 0, SEEK_END); const long n = ftell(f); if (n > 10) { fseek(f, (long)any((uint32_t)n), SEEK_SET); const int c = fgetc(f); fseek(f, -1, SEEK_CUR); fputc(c ^ 0x55, f); m->damaged = true; } fclose(f); }
            break; }
        default: change(dev, 1 + (int)any(any(3) ? 40 : 2500)); break;
        }
        for (int k = (int)any(4); k; k--) { change((int)any(DEVS), 1 + (int)any(600)); cuts += run(short_day, 0, 1 + (int)any(any(2) ? 4000 : 30000)); }
        run(day, d, 0);
    }
    /* a line that comes in two pieces; and the year of a song later than the song */
    { FILE *f = list_of(0, "ab"); m->s[0][100] = (song_t){ 1, 7, 0 }; fprintf(f, "%s\t%016llx\t5100\t10", track_of(100), 1ull); fclose(f); }
    m->s[0][100].has = 0; { FILE *f = list_of(0, "ab"); fputs("\n", f); says(f, 0, 100); fclose(f); } run(grown, 0, 0);
    run(left, 0, 0);
    run(none_left, 0, 0);
    fprintf(stderr, "lent songs: OK (%d days, %d power cuts)\n", days, cuts);
    return 0;
}
