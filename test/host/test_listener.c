/* The workbench listens to the songs (work/listener.c): each once, only when the model may work, stopped at any moment, with songs that can't be read, new
 * ones and a model that fails; and the tables follow. The model and the reading of files are pretended */
#include "lib/fits.h"
#include "lib/library.h"
#include "lib/sounds.h"
#include "soundcategories/tags.h"
#include "songparts/record.h"
#include "server/decks.h"
#include "lib/slicebook.h"
#include "work/borrowed.h"
#include "work/hearing.h"
#include "work/listener.h"
#include "work/render.h"
#include "fake.h"
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>
#define OK(c) do { if (!(c)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); exit(1); } } while (0)

static int s_songs; static _Atomic int s_read, s_now_read, s_most, s_opened, s_ready = 1, s_works = 1; static int s_left = -1; static uint32_t s_added;
static bool s_scanning;
/* another deck's songs: ids from LENT on, the same songs as the numbers S_FROM and so on would have here */
enum { LENT = 1000000 };
static int s_lent, s_from; static _Atomic int s_here, s_borrowed, s_borrowing, s_borrow_most, s_wont;
uint32_t library_lent_next(uint32_t from, uint64_t *file, uint32_t *ms) { if (from < LENT) from = LENT; if (from >= LENT + (uint32_t)s_lent) return LIB_NONE; *file = 500000 + from; *ms = 60000; return from; }
uint32_t library_lent_after(uint32_t from) { uint64_t file; uint32_t ms; return library_lent_next(from, &file, &ms); }
uint32_t library_lent_count(void) { return (uint32_t)s_lent; }
bool     library_lent(uint32_t id) { return id >= LENT; }
static uint32_t s_scape = LIB_NONE;
bool     library_scape(uint32_t id) { return id == s_scape; }
bool     decks_here(uint32_t id) { return library_lent(id) && s_here; }
static bool s_makes; bool decks_makes(uint32_t id) { OK(library_lent(id)); return s_makes; }
uint32_t decks_there(void) { return (uint32_t)s_here; }
static bool s_known = true;
bool     decks_ready(void) { return s_known; }
bool decks_borrow(uint32_t id, const char *to, char path[DECKS_PATH], bool (*on)(void *), void *arg)
{
    const int n = ++s_borrowing; if (n > s_borrow_most) s_borrow_most = n;
    usleep(300);
    bool ok = s_here && !s_wont && on(arg);
    if (ok) { snprintf(path, DECKS_PATH, "%s.%u", to, (unsigned)(id - LENT) + (unsigned)s_from); FILE *f = fopen(path, "wb"); OK(f); fclose(f); s_borrowed++; }
    s_borrowing--;
    return ok;
}
/* whoever is woken wakes all: each looks whether there is something for it */
static pthread_mutex_t s_nm = PTHREAD_MUTEX_INITIALIZER; static pthread_cond_t s_nc = PTHREAD_COND_INITIALIZER; static int s_notes;
void xTaskNotifyGive(TaskHandle_t t) { (void)t; pthread_mutex_lock(&s_nm); s_notes++; pthread_cond_broadcast(&s_nc); pthread_mutex_unlock(&s_nm); }
uint32_t ulTaskNotifyTake(int clear, TickType_t w)
{
    static _Thread_local int seen; (void)clear; (void)w;
    pthread_mutex_lock(&s_nm); while (seen == s_notes) pthread_cond_wait(&s_nc, &s_nm); seen = s_notes; pthread_mutex_unlock(&s_nm);
    return 1;
}
static int s_lacks = -1;                     /* of a group: every seventh isn't on this device */
uint32_t library_next_file(uint32_t from, uint64_t *file, uint32_t *ms) { while (s_lacks >= 0 && from % 7 == (uint32_t)s_lacks) from++; if (from >= (uint32_t)s_songs) return LIB_NONE; *file = 1000 + from; *ms = 60000; return from; }
uint32_t library_files_between(uint32_t a, uint32_t b) { const uint32_t n = (uint32_t)s_songs; return (b < n ? b : n) - (a < n ? a : n); }
uint64_t library_song_key(uint32_t id) { if (id >= LENT) id = id - LENT + (uint32_t)s_from; return (1000 + (uint64_t)id) * 0x9e3779b97f4a7c15u; }
uint64_t library_song_now(uint64_t key) { return key; }
uint32_t library_of_file(uint64_t file) { return file >= 1000 && file < 1000 + (uint64_t)s_songs ? (uint32_t)(file - 1000) : LIB_NONE; }
void library_of_files(const uint64_t *f, uint32_t n, uint32_t *id) { for (uint32_t i = 0; i < n; i++) id[i] = library_of_file(f[i]); }
const char *library_text(uint32_t id, lib_text_t what) { (void)id; (void)what; return ""; }
const char *library_path(uint32_t id, char *out) { snprintf(out, 256, "%u", (unsigned)id); return out; }
void library_status(lib_status_t *st) { *st = (lib_status_t){ .whole = true, .scanning = s_scanning, .added = s_added }; }
/* every tenth can't be read */
static _Atomic int s_sliced, s_along;
static rn_result_t slices_of(int song, uint8_t *narrow, uint8_t *wide, int cap, int *n)
{
    OK(cap == SLICES_LONGEST);
    if (song % 10 == 9) return RN_ERR_CODEC;
    memset(narrow, song, 12 * SLICE_NARROW); memset(wide, song, 12 * SLICE_WIDE); *n = 12;
    return RN_OK;
}
rn_result_t render_slices(const char *in, uint8_t *narrow, uint8_t *wide, int cap, int *n, rn_tick_t tick, void *ctx)
{
    OK(access(in, R_OK) == 0);
    for (int i = 0; i < 5; i++) if (!tick(ctx, 0)) return RN_STOPPED;
    s_sliced++;
    return slices_of(atoi(strrchr(in, '.') + 1), narrow, wide, cap, n);
}
rn_result_t render_sound(const char *in, songparts_t **out, rn_slices_t *slices, rn_tick_t tick, void *ctx)
{
    *out = NULL;
    for (int i = 0; i < 20; i++) if (!tick(ctx, 0)) return RN_STOPPED;
    const int n = ++s_now_read; if (n > s_most) s_most = n;
    const char *name = strrchr(in, '.');                     /* a borrowed one: its number is behind the point, and the file is there */
    usleep(name ? 2000 : 100);                               /* and it takes longer than fetching it */
    if (name) OK(access(in, R_OK) == 0);
    s_now_read--; s_read++;
    if (s_works && atoi(name ? name + 1 : in) % 10 == 9) return RN_ERR_CODEC;      /* with a model that fails all can be read: which song is first goes by the device's ID, and that is a new one each time */
    if (slices) { s_along++; slices_of(atoi(name ? name + 1 : in), slices->narrow, slices->wide, slices->cap, &slices->n); }      /* of the same sound */
    *out = malloc(1);
    return RN_OK;
}
void songparts_destroy(songparts_t *s) { free(s); }
uint8_t *songparts_describe(songparts_t *s, const songparts_model_t *m, size_t *size)
{
    (void)s;
    float x[SONGPARTS_SOUND] = { 0 }; float v[2];
    for (int i = 0; i < 5; i++) if (!m->hear(m->arg, x, v)) return NULL;
    for (int i = 0; i < SONGPARTS_SOUND; i++) x[i] = TAG_WAY[TAG_RULE[tags_find("Mood/Sad")].way][i];
    const songparts_part_t p = { .to = 60 };
    return songparts_record_make(m->version, &p, (int[]){ 0 }, 1, x, 1, size);
}
static bool hear(void *arg, const float *s, float *v) { (void)arg; (void)s; v[0] = 1; return s_works; }
bool hearing_there(void) { return true; }
static _Atomic int s_may = 1; bool hearing_may(void) { return s_may; }
bool hearing_ready(void) { return s_ready && s_may; }
const songparts_model_t *hearing_open(void) { static const songparts_model_t m = { .hear = hear, .dim = 2, .version = TAG_MODEL }; s_opened = 1; return &m; }
void hearing_close(void) { OK(!s_now_read); s_opened = 0; }
static int s_at_once = 1; int hearing_at_once(void) { return s_at_once; }
static _Atomic int64_t s_now; int64_t esp_timer_get_time(void) { return s_now += 1000; }
static bool on(void *ctx) { (void)ctx; return s_left < 0 || s_left-- > 0; }
static bool never(void *ctx) { (void)ctx; return false; }
static int go(void) { int n = 0; while (listener_work(on, NULL)) OK(++n < 100000); return n; }
static uint32_t sad(void) { const int t = tags_find("Mood/Sad"); uint32_t n; free(fits_find(&t, 1, &n)); return n; }

/* Three devices listen at the same time, and what they have written is passed on now and then: hardly anything is listened to twice */
enum { DEVS = 3, GROUP = 1400 };
static void device(int d, int in, int out)
{
    alarm(120);                                              /* the test has failed elsewhere, and nobody writes any more */
    char p[40];
    snprintf(p, sizeof p, "dev-%d", d); OK(!mkdir(p, 0775) && !chdir(p)); mkdir(TD_ROOT, 0775); mkdir(TD_ROOT "/Tables", 0775);
    FILE *f = fopen(TD_ROOT "/device.txt", "wb"); OK(f); fprintf(f, "dev-%d\n", d); fclose(f);
    s_songs = GROUP; s_lacks = d;
    for (char c; read(in, &c, 1) == 1 && c;) {
        const int until = s_read + 10 + 8 * d;               /* one is faster than another. In a real library even less is done between two exchanges */
        s_now += 11 * 60 * 1000000ll; sounds_arrived();
        while (s_read < until && listener_work(on, NULL)) {}
        while (s_now_read) usleep(100);
        const int k = s_read; OK(write(out, &k, sizeof k) == sizeof k);
    }
    s_now += 11 * 60 * 1000000ll; sounds_arrived(); const int was = s_read; go();
    OK(s_read == was && fits_count() == sad() && fits_count() > GROUP * 6 / 7 * 9 / 10 - 5);        /* all of them are in its tables, whoever listened */
    exit(0);
}
static void group(void)
{
    int in[DEVS][2], out[DEVS][2], read_[DEVS] = { 0 }, sum = 0, before = -1, rounds = 0;
    pid_t pid[DEVS];
    for (int d = 0; d < DEVS; d++) { OK(!pipe(in[d]) && !pipe(out[d])); OK((pid[d] = fork()) >= 0); if (!pid[d]) device(d, in[d][0], out[d][1]); }
    for (; sum != before; rounds++) {
        before = sum; sum = 0;
        for (int d = 0; d < DEVS; d++) OK(write(in[d][1], "g", 1) == 1);
        for (int d = 0; d < DEVS; d++) { OK(read(out[d][0], &read_[d], sizeof *read_) == sizeof *read_); sum += read_[d]; }
        for (int a = 0; a < DEVS; a++) for (int b = 0; b < DEVS; b++) if (a != b) {
            char c[300]; snprintf(c, sizeof c, "mkdir -p dev-%d/%s/Sync/dev-%d && cp dev-%d/%s/Sync/dev-%d/sounds.rec dev-%d/%s/Sync/dev-%d/", b, TD_ROOT, a, a, TD_ROOT, a, b, TD_ROOT, a); OK(!system(c));
        }
    }
    int failed = 0; for (int i = 9; i < GROUP; i += 10) for (int d = 0; d < DEVS; d++) failed += i % 7 != d;        /* what one can't read, another one tries as well */
    const int twice = sum - failed - (GROUP - GROUP / 10);
    printf("three devices: %d + %d + %d songs in %d rounds, %d of %d listened to twice\n", read_[0], read_[1], read_[2], rounds, twice, GROUP);
    OK(twice >= 0 && twice < GROUP / 20);
    for (int d = 0; d < DEVS; d++) { int st; OK(write(in[d][1], "", 1) == 1); OK(waitpid(pid[d], &st, 0) == pid[d] && !st); }
}

/* Songs of another deck, several at a time */
static void lending(void)
{
    OK(slicebook_open(TD_ROOT)); book_t *narrow = slicebook(SLICES_NARROW), *wide = slicebook(SLICES_WIDE);
    uint32_t done, all; int was = s_read, had = 1300;
    s_songs = had; s_at_once = 6; s_from = 1200; s_lent = 600; s_most = 0;           /* 100 of its songs are here as well */
    s_here = 0; s_added++; s_works = 1; go(); OK(s_read == was && listener_count(&done, &all) && done == all);      /* it is away: they don't count */
    s_here = 1; go(); OK(s_read == was + 500 && s_borrowed == 500 && listener_count(&done, &all) && done == 1800 && all == 1800);
    printf("lent songs: up to %d at a time, %d fetched at a time\n", s_most, s_borrow_most);
    OK(s_most > 2 && s_borrow_most <= DECKS_BORROW && sounds_open(TD_ROOT) && sounds_count() == 1800); sounds_close();
    OK(rmdir(TD_ROOT "/.heard") == 0 && !mkdir(TD_ROOT "/.heard", 0775));              /* nothing is left of the files */
    /* they don't come: not again at once, but later. And it goes away in the middle */
    s_lent = 700; s_wont = 1; s_here = 3; was = s_read; go(); go(); OK(s_read == was); s_wont = 0; go(); OK(s_read == was); s_now += 11 * 60 * 1000000ll;
    while (s_read < was + 30) OK(listener_work(on, NULL)); s_here = 0; go(); OK(s_read < was + 50 && listener_count(&done, &all) && done == all && all < 1900); s_here = 1; go(); OK(s_read == was + 100);
    /* unplugged in the middle: those at hand are finished, and no more are begun */
    s_lent = 900; s_here = 3; was = s_read; while (s_read < was + 30) OK(listener_work(on, NULL)); s_ready = 0; go(); OK(s_read < was + 50 && !s_opened); s_ready = 1; go(); s_now += 11 * 60 * 1000000ll; go(); OK(s_read == was + 200);      /* one that was broken off comes later */
    /* the slices of all that was fetched were made of the same file; of the rest, which somebody else has listened to, they are fetched for them */
    { uint32_t without = 0; for (uint32_t i = 0; i < (uint32_t)s_lent; i++) without += !slicebook_has(500000 + LENT + i, 60000);
      OK(without >= 100 && book_count(narrow) == (uint32_t)s_lent - without && !s_sliced && s_along); const int b = s_borrowed, r = s_along, l = s_read;
      s_makes = true; for (int k = 0; k < 100; k++) borrowed_work(on, NULL); OK(s_borrowed == b); s_makes = false; s_now += 11 * 60 * 1000000ll;      /* whoever has them makes them, and they come from there */
      s_ready = 0; OK(!borrowed_work(on, NULL)); s_ready = 1; s_here = 0; OK(!borrowed_work(on, NULL)); s_here = 1;
      for (int k = 0; k < 30; k++) { s_left = k % 12; borrowed_work(on, NULL); } s_left = -1;                             /* a message comes, at any moment */
      int n = 0; while (borrowed_work(on, NULL)) OK(++n < 5000);
      printf("slices made with the listening: %d, by themselves: %u\n", r, (unsigned)without);
      OK(book_count(narrow) == (uint32_t)s_lent && book_count(wide) == (uint32_t)s_lent && s_borrowed >= b + (int)without && s_read == l);
      book_song_t p; OK(book_get(narrow, book_find(narrow, 500000 + LENT + 9, 60000), &p) && !p.n && book_get(wide, book_find(wide, 500000 + LENT + 10, 60000), &p) && p.n == 12);      /* one that can't be read has none, for good */
      const int all_b = s_borrowed; while (borrowed_work(on, NULL)) OK(++n < 5000); s_now += 11 * 60 * 1000000ll; while (borrowed_work(on, NULL)) OK(++n < 5000); OK(s_borrowed == all_b);
      OK(rmdir(TD_ROOT "/.heard") == 0 && !mkdir(TD_ROOT "/.heard", 0775)); }
    s_lent = s_here = 0; s_at_once = 1;
}

int main(void)
{
    fits_init(TD_ROOT);
    group();
    uint32_t done, all;
    mkdir(TD_ROOT, 0775); mkdir(TD_ROOT "/Tables", 0775);
    s_songs = 60; s_scanning = true; OK(!listener_work(on, NULL) && !listener_count(&done, &all)); s_scanning = false;
    s_known = false; OK(!listener_tables(on, NULL) && !listener_work(on, NULL) && !listener_tabled() && !listener_count(&done, &all)); s_known = true;      /* the other decks' songs aren't there yet */
    /* the tables come before the prints: whatever waits, on battery too, once, and again when much is new */
    s_ready = 0; OK(!listener_tabled() && !listener_tables(on, NULL) && listener_tabled() && !s_read); s_ready = 1;
    s_ready = 0; OK(!go() && !s_read && !listener_count(&done, &all));                 /* on battery */
    s_ready = 1;
    /* a message comes: as often as it likes, nothing is lost and nothing counted twice */
    for (int k = 0; k < 40; k++) { s_left = k; listener_work(on, NULL); } s_left = -1;
    go(); OK(listener_count(&done, &all) && done == 60 && all == 60 && s_read >= 60 && !s_opened && fits_count() == 54 && sad() == 54);
    const int was = s_read; go(); go(); OK(s_read == was);                             /* each once */
    s_songs = 70; s_added = 10; s_ready = 0; go(); OK(s_read == was && fits_count() == 54); s_ready = 1; go(); OK(s_read == was + 10 && fits_count() == 63 && sad() == 63);
    /* how long the rest takes: nothing is said of a few songs, then as the last ones went; not when all are done, and the time on battery doesn't count */
    { s_songs = 100; s_added++; OK(!listener_eta()); const int from = s_read; while (s_read < from + 20) listener_work(on, NULL);
      const uint32_t eta = listener_eta(); OK(eta < 3600); s_ready = 0; go(); s_now += 5 * 3600 * 1000000ll; s_ready = 1; while (s_read < from + 24) listener_work(on, NULL); OK(listener_eta() <= eta + 60);
      go(); OK(listener_count(&done, &all) && done == all && !listener_eta()); s_songs = 70; s_added++; go(); }
    /* the song that plays: at once, though a hundred others wait, and on battery too; each once, and not if it is too hot */
    { const int before = s_read, had = s_songs; const uint32_t firsts = listener_firsts(); s_songs = 170; s_added = 20; s_ready = 0;
      listener_want(155); int n = 0; while (listener_first(on, NULL)) OK(++n < 1000);
      OK(s_read == before + 1 && listener_firsts() == firsts + 1 && sounds_open(TD_ROOT) && sounds_has(library_song_key(155), TAG_MODEL, NULL)); sounds_close();
      listener_want(155); OK(!listener_first(on, NULL) && s_read == before + 1);
      s_may = 0; listener_want(156); OK(!listener_first(on, NULL) && s_read == before + 1); s_may = 1; while (listener_first(on, NULL)) OK(++n < 1000); OK(s_read == before + 2);
      listener_want(159); while (listener_first(on, NULL)) OK(++n < 1000); OK(s_read == before + 3 && !listener_first(on, NULL));      /* it can't be read: once */
      /* those that something is to be compared with come after it, and then all is as it was */
      listener_ask((uint32_t[]){ 160, 161, 5 }, 3); listener_want(162); OK(listener_left() == 3); listener_first(on, NULL); listener_first(on, NULL);
      while (listener_first(on, NULL)) OK(++n < 1000); OK(s_read == before + 6 && !listener_left() && sounds_open(TD_ROOT) && sounds_has(library_song_key(161), TAG_MODEL, NULL)); sounds_close();
      /* a soundscape is none, whoever asks */
      s_scape = 180; listener_want(180); while (listener_first(on, NULL)) OK(++n < 1000); listener_open(180); while (listener_first(on, NULL)) OK(++n < 1000); OK(s_read == before + 6 && !listener_waits(180)); sounds_close();
      /* a song whose parts somebody wants to see comes before those */
      listener_ask((uint32_t[]){ 170 }, 1); listener_open(171); OK(listener_waits(171) && !listener_waits(170) && listener_left() == 1); listener_first(on, NULL);
      while (listener_waits(171) && listener_first(on, NULL)) OK(++n < 1000); OK(s_read == before + 7 && !listener_waits(171)); while (listener_first(on, NULL)) OK(++n < 1000);
      OK(s_read == before + 8 && !listener_left()); sounds_close();
      s_songs = had; s_added = 10; s_ready = 1; }
    { const char *const grid = TD_ROOT "/Tables/fits.grid"; s_now += 11 * 60 * 1000000ll; s_added++; remove(grid); OK(!sad()); OK(listener_tables(never, NULL) && !sad()); const int before = s_read;
      OK(!listener_tables(on, NULL) && sad() == fits_count() && sad() > 60 && s_read == before && !s_opened); remove(grid); OK(!listener_tables(on, NULL) && !sad()); s_now += 11 * 60 * 1000000ll; s_added++; OK(!listener_tables(on, NULL) && sad()); }
    s_songs = 1300; s_added = 21; go(); OK(s_read == was + 1240 && fits_count() == 1170 && sounds_open(TD_ROOT) && sounds_count() == 1300); sounds_close();
    lending();
    /* the model fails: it is left alone, and the song isn't written down as one without a sound */
    s_songs = 2200; s_works = 0; const int then = s_read; go(); go(); OK(s_read == then + 1 && !listener_count(&done, &all) && sounds_open(TD_ROOT) && !sounds_has(library_song_key(2199), TAG_MODEL, NULL));
    printf("listener: OK\n"); return 0;
}
