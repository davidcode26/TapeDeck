#include "lib/history.h"
#include "app/psram.h"
#include "lib/device.h"
#include "lib/library.h"
#include "songid/song_id.h"
#include <dirent.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#ifdef ESP_PLATFORM
#include "esp_timer.h"
static time_t   now(void)    { return time(NULL); }
static uint32_t uptime(void) { return (uint32_t)(esp_timer_get_time() / 1000000); }
#else
time_t   hist_test_now;
uint32_t hist_test_up;
static time_t   now(void)    { return hist_test_now; }
static uint32_t uptime(void) { return hist_test_up; }
#endif

#define EPOCH_2025 1735689600               /* before this the clock was never set */
#define FIELDS     8                        /* and since there are IDs: what it came with, track ID, file ID, ms */
#define COLS       (FIELDS + 4)

static pthread_mutex_t s_lock = PTHREAD_MUTEX_INITIALIZER;
static char     s_root[128], s_dir[190];      /* the TapeDeck folder; this device's own in Sync/, the only one that is written to */
static bool     s_on = true;
static long     s_boot_at;                  /* undated.tsv: what's after this is from this session */
static _Atomic uint32_t s_gen, s_own;
static _Atomic hist_played_fn s_told;
static _Atomic hist_ids_fn s_ids;
static struct {
    bool     on;
    char     title[128], artist[128], album[128], path[256];
    uint32_t dur, pos, heard, up;           /* ms; up: uptime in s when it began */
} s_play IN_PSRAM;

int hist_days_in(int y, int m)
{
    static const uint8_t d[] = { 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };
    return m == 2 && ((y % 4 == 0 && y % 100) || y % 400 == 0) ? 29 : d[m - 1];
}

int hist_weekday(int y, int m, int d)
{
    static const uint8_t t[] = { 0, 3, 2, 5, 0, 3, 5, 1, 4, 6, 2, 4 };
    if (m < 3) y--;
    return (y + y / 4 - y / 100 + y / 400 + t[m - 1] + d) % 7;
}

uint32_t history_generation(void) { return s_gen; }
void history_came(void) { s_gen++; }
uint32_t history_own(void) { return s_own; }

static void name_in(char *out, size_t n, const char *dir, int y, int m)
{
    if (y) snprintf(out, n, "%s/%04d-%02d.tsv", dir, y, m);
    else snprintf(out, n, "%s/undated.tsv", dir);
}
static void file_name(char *out, size_t n, int y, int m) { name_in(out, n, s_dir, y, m); }

/* Every folder with history in it: History/, from before there were several devices, and each device's in Sync/. fn returns whether
 * to go on; so does this. */
static bool each_dir(bool (*fn)(const char *dir, void *arg), void *arg)
{
    char p[256];
    if (!s_dir[0]) return true;
    snprintf(p, sizeof p, "%s/History", s_root);
    if (!fn(p, arg)) return false;
    snprintf(p, sizeof p, "%s/Sync", s_root);
    DIR *d = opendir(p);
    struct dirent *e;
    bool on = true;
    while (on && d && (e = readdir(d)))
        if (e->d_name[0] != '.' && (size_t)snprintf(p, sizeof p, "%s/Sync/%s", s_root, e->d_name) < sizeof p) on = fn(p, arg);
    if (d) closedir(d);
    return on;
}

/* local time as a number that only has to grow; undated entries come before all of these */
static uint32_t order_of(int y, int m, int d, uint32_t at)
{
    return y < 2000 ? 1 : (uint32_t)(((y - 2000) * 12 + m - 1) * 31 + d - 1) * 86400u + at + 2;
}

/* ---- writing --------------------------------------------------------------------------------- */
static char *put_field(char *w, const char *s)
{
    *w++ = '\t';
    for (; *s; s++) *w++ = (uint8_t)*s < ' ' ? ' ' : *s;
    return w;
}

/* for appending; a line torn off by a power cut is closed first, so it can't swallow the next one */
static FILE *open_end(int y, int m)
{
    char p[256];
    file_name(p, sizeof p, y, m);
    FILE *f = fopen(p, "r+b");
    if (!f) return fopen(p, "wb");
    if (fseek(f, -1, SEEK_END) == 0) {
        int c = fgetc(f);
        fseek(f, 0, SEEK_END);
        if (c != '\n') fputc('\n', f);
    }
    return f;
}

static bool finish(FILE *f)
{
    bool ok = fflush(f) == 0 && fsync(fileno(f)) == 0;
    return fclose(f) == 0 && ok;
}

/* rest: everything after the time, with its leading tab */
static bool write_line(time_t t, uint32_t up, const char *rest)
{
    struct tm tm = { 0 };
    bool dated = t >= EPOCH_2025 && localtime_r(&t, &tm);
    FILE *f = dated ? open_end(tm.tm_year + 1900, tm.tm_mon + 1) : open_end(0, 0);
    if (!f) return false;
    if (dated) fprintf(f, "%04d-%02d-%02d\t%02d:%02d:%02d%s\n", tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday,
                       tm.tm_hour, tm.tm_min, tm.tm_sec, rest);
    else fprintf(f, "@\t%u%s\n", (unsigned)up, rest);
    return finish(f);
}

static void add(int kind, uint32_t up, uint32_t secs, const char *title, const char *artist, const char *album, const char *path, const char *of, uint32_t dur)
{
    char track[SONG_ID_TEXT] = "", file[FILE_ID_TEXT] = "";
    const hist_ids_fn ids = s_ids;
    if (ids && *path) ids(path, track, file);
    size_t r = strlen(s_root);
    if (!strncmp(path, s_root, r) && path[r] == '/') path += r + 1;
    /* Not with open_memstream: ESP-IDF's (6.1) writes the 0 at the end behind its buffer when the text just fills it, at 128, 192,
     * 288... characters, and the deck crashed at some later malloc or free. */
    const char *const texts[] = { title, artist, album, path, of, track, file };
    size_t most = 64;                       /* the kind, both numbers, their tabs and the 0 */
    for (size_t i = 0; i < sizeof texts / sizeof *texts; i++) most += 1 + strlen(texts[i]);
    char *rest = malloc(most);
    if (!rest) return;
    char *w = rest + snprintf(rest, most, "\t%s\t%u", kind == HIST_RECORDED ? "recorded" : kind == HIST_HEARD ? "played" : kind == HIST_ADDED ? "added" : "played+recorded", (unsigned)secs);
    for (size_t i = 0; i < sizeof texts / sizeof *texts; i++) w = put_field(w, texts[i]);
    snprintf(w, most - (size_t)(w - rest), "\t%u", (unsigned)dur);
    time_t t = now();
    if (t >= EPOCH_2025) t -= uptime() - up;
    write_line(t, up, rest);
    s_own++, s_gen++;
    free(rest);
}

/* long enough to count as heard */
static bool enough(uint32_t heard, uint32_t dur) { return heard && heard >= (dur && dur / 2 < 30000 ? dur / 2 : 30000); }

static void tell(const char *path, const char *artist, const char *title, uint32_t up)
{
    hist_played_fn told = s_told;
    const hist_ids_fn ids = s_ids;
    char track[SONG_ID_TEXT] = "", file[FILE_ID_TEXT];
    if (!told) return;
    if (ids && *path) ids(path, track, file);
    time_t t = now();
    struct tm tm;
    bool dated = t >= EPOCH_2025;
    if (dated) { t -= uptime() - up; dated = localtime_r(&t, &tm) != NULL; }
    told(path, track, artist, title, dated ? order_of(tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday, (uint32_t)(tm.tm_hour * 3600 + tm.tm_min * 60 + tm.tm_sec)) : 0);
}

/* ---- what is playing --------------------------------------------------------------------------- */
static void play_end(void)
{
    if (!s_play.on) return;
    s_play.on = false;
    if (!s_on || !s_dir[0] || !enough(s_play.heard, s_play.dur)) return;
    if (s_play.dur && s_play.heard + 3000 > s_play.dur && s_play.heard < s_play.dur) s_play.heard = s_play.dur;
    add(HIST_HEARD, s_play.up, (s_play.heard + 500) / 1000, s_play.title, s_play.artist, s_play.album, s_play.path, "", s_play.dur);
    tell(s_play.path, s_play.artist, s_play.title, s_play.up);
}

void history_on_played(hist_played_fn fn) { s_told = fn; }
void history_ids(hist_ids_fn fn) { s_ids = fn; }

void history_play_start(const char *title, const char *artist, const char *album, const char *path, uint32_t dur)
{
    pthread_mutex_lock(&s_lock);
    /* the player reopens a song in the middle when the speaker's codec changes: still one listen */
    if (!s_play.on || strcmp(path, s_play.path) || s_play.pos + 5000 > s_play.dur) {
        play_end();
        memset(&s_play, 0, sizeof s_play);
        s_play.on = true;
        s_play.up = uptime();
        s_play.dur = dur;
        snprintf(s_play.title, sizeof s_play.title, "%s", title);
        snprintf(s_play.artist, sizeof s_play.artist, "%s", artist);
        snprintf(s_play.album, sizeof s_play.album, "%s", album);
        snprintf(s_play.path, sizeof s_play.path, "%s", path);
    }
    pthread_mutex_unlock(&s_lock);
}

void history_play_pos(uint32_t ms)
{
    pthread_mutex_lock(&s_lock);
    if (ms > s_play.pos && ms - s_play.pos <= 3000) s_play.heard += ms - s_play.pos;    /* more is a seek */
    s_play.pos = ms;
    pthread_mutex_unlock(&s_lock);
}

void history_play_moved(uint32_t ms)
{
    pthread_mutex_lock(&s_lock);
    s_play.pos = ms;
    pthread_mutex_unlock(&s_lock);
}

void history_play_end(void)
{
    pthread_mutex_lock(&s_lock);
    play_end();
    pthread_mutex_unlock(&s_lock);
}

void history_recorded(const char *title, const char *artist, const char *album, const char *path, uint32_t dur, uint32_t heard)
{
    pthread_mutex_lock(&s_lock);
    const uint32_t s = (dur + 500) / 1000, up = uptime(), began = up > s ? up - s : 0;
    if (heard > dur) heard = dur;
    const int kind = (path[0] ? HIST_RECORDED : 0) | (enough(heard, dur) ? HIST_HEARD : 0);
    if (s_on && s_dir[0] && kind) {
        add(kind, began, kind & HIST_HEARD ? (heard + 500) / 1000 : s, title, artist, album, path, "", dur);
        if (kind & HIST_HEARD && path[0]) tell(path, artist, title, began);
    }
    pthread_mutex_unlock(&s_lock);
}

void history_nearby(const char *title, const char *artist, const char *album, const char *path, uint32_t dur, uint32_t heard, uint32_t ago)
{
    pthread_mutex_lock(&s_lock);
    const uint32_t up = uptime(), began = up > ago ? up - ago : 0;
    if (s_on && s_dir[0] && enough(heard, dur)) {
        add(HIST_HEARD, began, (heard + 500) / 1000, title, artist, album, path, "nearby", dur);
        /* lost and found again: one listening, as find_echoes has it */
        static char was[sizeof s_play.path];
        static uint32_t first;
        if (strcmp(path, was) || began < first || began - first >= dur / 1000) {
            snprintf(was, sizeof was, "%s", path);
            first = began;
            tell(path, artist, title, began);
        }
    }
    pthread_mutex_unlock(&s_lock);
}

void history_added(const char *title, const char *artist, const char *album, const char *path, uint32_t dur, const char *of)
{
    pthread_mutex_lock(&s_lock);
    if (s_on && s_dir[0]) add(HIST_ADDED, uptime(), (dur + 500) / 1000, title, artist, album, path, of, dur);
    pthread_mutex_unlock(&s_lock);
}

/* ---- housekeeping ---------------------------------------------------------------------------------- */
void history_init(const char *root)
{
    snprintf(s_root, sizeof s_root, "%s", root);
    if (!device_dir(root, s_dir, sizeof s_dir)) { s_dir[0] = 0; return; }      /* the card can't be written to */
    char p[256];
    struct stat st;
    file_name(p, sizeof p, 0, 0);
    s_boot_at = stat(p, &st) == 0 ? (long)st.st_size : 0;
}

void history_enable(bool on) { s_on = on; }

void history_clock_was_set(void)
{
    pthread_mutex_lock(&s_lock);
    char p[256], line[1400];
    file_name(p, sizeof p, 0, 0);
    FILE *f = now() >= EPOCH_2025 && s_dir[0] ? fopen(p, "rb") : NULL;
    if (f) {
        bool ok = fseek(f, s_boot_at, SEEK_SET) == 0;
        while (ok && fgets(line, sizeof line, f)) {
            char *rest;
            size_t n = strlen(line);
            if (strncmp(line, "@\t", 2) || line[n - 1] != '\n') continue;
            line[n - 1] = 0;
            uint32_t up = (uint32_t)strtoul(line + 2, &rest, 10);
            ok = write_line(now() - (time_t)(uptime() - up), up, rest);
        }
        fclose(f);
        if (ok && s_boot_at) ok = truncate(p, s_boot_at) == 0;
        else if (ok) remove(p);
        s_own++, s_gen++;
    }
    pthread_mutex_unlock(&s_lock);
}

static bool month_of(const char *name, int *y, int *m)
{
    int end = 0;
    return sscanf(name, "%4d-%2d.tsv%n", y, m, &end) == 2 && end == 11 && !name[11] && *y >= 2000 && *m >= 1 && *m <= 12;
}

static bool clear_dir(const char *dir, void *all)
{
    bool ok = true, again = true;
    while (ok && again) {                       /* deleting while listing may skip some: list again */
        again = false;
        DIR *d = opendir(dir);
        struct dirent *e;
        while (d && (e = readdir(d))) {
            int y = 0, m = 0;
            if (!month_of(e->d_name, &y, &m) && strcmp(e->d_name, "undated.tsv")) continue;
            char p[300];
            name_in(p, sizeof p, dir, e->d_name[0] == 'u' ? 0 : y, m);
            if (remove(p) != 0) ok = false;
            else again = true;
        }
        if (d) closedir(d);
    }
    if (!ok) *(bool *)all = false;
    return true;
}

/* The other devices of the group have copies of what this one wrote: its folder's next edition tells them to throw those away
 * (net/share.h). Written first: a power cut may leave old lines, which are then sent again, but never copies nobody erases */
static bool next_edition(void)
{
    char p[256], tmp[270], b[16] = "";
    if (!s_dir[0]) return true;
    snprintf(p, sizeof p, "%s/edition.txt", s_dir);
    snprintf(tmp, sizeof tmp, "%s.tmp", p);
    FILE *f = fopen(p, "rb");
    if (f) { if (!fgets(b, sizeof b, f)) b[0] = 0; fclose(f); }
    if (!(f = fopen(tmp, "wb"))) return false;
    fprintf(f, "%u\n", (unsigned)strtoul(b, NULL, 10) + 1);
    if (finish(f) && rename(tmp, p) == 0) return true;
    remove(p);                                  /* FAT doesn't replace a file */
    return rename(tmp, p) == 0;
}

bool history_clear(void)
{
    pthread_mutex_lock(&s_lock);
    bool ok = next_edition();
    each_dir(clear_dir, &ok);
    s_boot_at = 0;
    s_play.on = false;                          /* the song playing now included */
    s_own++, s_gen++;
    pthread_mutex_unlock(&s_lock);
    return ok;
}

typedef struct { int lo, hi; } span_t;
static bool span_dir(const char *dir, void *arg)
{
    span_t *s = arg;
    int y, m;
    DIR *d = opendir(dir);
    struct dirent *e;
    while (d && (e = readdir(d))) {
        if (!month_of(e->d_name, &y, &m)) continue;
        const int v = y * 12 + m - 1;
        if (v < s->lo) s->lo = v;
        if (v > s->hi) s->hi = v;
    }
    if (d) closedir(d);
    return true;
}

bool history_range(int *y0, int *m0, int *y1, int *m1)
{
    span_t s = { 99999 * 12, 0 };
    each_dir(span_dir, &s);
    if (!s.hi) return false;
    *y0 = s.lo / 12; *m0 = s.lo % 12 + 1;
    *y1 = s.hi / 12; *m1 = s.hi % 12 + 1;
    return true;
}

static bool none_loose(const char *dir, void *arg)
{
    (void)arg;
    char p[300];
    struct stat st;
    name_in(p, sizeof p, dir, 0, 0);
    return stat(p, &st) != 0 || st.st_size == 0;
}
bool history_has_undated(void) { return !each_dir(none_loose, NULL); }

/* ---- reading ---------------------------------------------------------------------------------------- */
void history_month_free(hist_month_t *m)
{
    free(m->text);
    free(m->e);
    free(m->list);
    memset(m, 0, sizeof *m);
}

enum { SONG, AIR, TAPE, NEW, GONE };         /* hist_entry_t.from: played from a file, on the radio, recorded, added; GONE: is in another entry */
#define SLACK 60                            /* s; the recorder and the loudspeaker don't agree to the second */
#define AT_ONCE 15
#define LOOK_BACK 1000

/* s that a and b have in common; negative: how far apart they are */
static int32_t shared(const hist_entry_t *a, const hist_entry_t *b)
{
    const int32_t a0 = (int32_t)(a->day * 86400u + a->at), b0 = (int32_t)(b->day * 86400u + b->at);
    const int32_t a1 = a0 + (int32_t)a->secs, b1 = b0 + (int32_t)b->secs;
    return (a1 < b1 ? a1 : b1) - (a0 > b0 ? a0 : b0);
}

/* The recording of what was on the radio: by its title. A station that doesn't say what it plays is written down under
 * its own name, and its recordings under the date, or a number without a clock. */
static bool same_song(const hist_month_t *m, uint32_t air, uint32_t tape)
{
    const char *a = history_text(m, air, HIST_TITLE), *t = history_text(m, tape, HIST_TITLE);
    if (!strcmp(a, t)) return true;
    return !history_text(m, air, HIST_ARTIST)[0] && !strcmp(a, history_text(m, air, HIST_ALBUM)) && ((strlen(t) >= 19 && t[4] == '-' && t[7] == '-') || !strncmp(t, "Track ", 6));
}

/* One entry of the two the radio leaves when it is taped. The listening keeps its time, the recording its file. A tape
 * with more on it than that song stays an entry; only its hours don't count twice. */
static void join(hist_month_t *m)
{
    for (uint32_t i = 0; i < m->n; i++) {
        hist_entry_t *e = &m->e[i];
        if (e->from == SONG || e->from == NEW) continue;
        for (uint32_t j = i; j-- && i - j <= LOOK_BACK;) {
            hist_entry_t *o = &m->e[j];
            if (o->from == NEW || ((o->from == AIR) == (e->from == AIR) && o->from != SONG)) continue;
            const int32_t both = shared(e, o);
            if (both < -SLACK) break;
            if (o->from == SONG) continue;
            const uint32_t air = e->from == AIR ? i : j, tape = e->from == AIR ? j : i;
            hist_entry_t *a = &m->e[air], *t = &m->e[tape];
            if (t->from == GONE) continue;
            if (a->kind == HIST_HEARD && same_song(m, air, tape)) {
                a->kind = HIST_HEARD | HIST_RECORDED;
                a->text = t->text;
                a->ids = t->ids;
                t->from = GONE;
            } else if (both > AT_ONCE) t->kind = HIST_RECORDED;
        }
    }
}

const char *history_added_of(const hist_month_t *m, uint32_t i)
{
    if (m->e[i].kind != HIST_ADDED) return "";
    const char *p = history_text(m, i, HIST_PATH);
    return p + strlen(p) + 1;
}

/* ---- the same music, heard by one device and played by another ---- */
#define LONGEST (3 * 3600)                  /* s; a song that began earlier than that is over */
typedef struct {
    uint64_t track;                         /* 0: no ID */
    uint32_t title, start, secs, dev;       /* title: its hash, 0: none */
    uint32_t len, more;                     /* s: how long the song is; what those behind it that go on with it (again) have */
    uint32_t file, pos;                     /* whatever finds it again */
    bool     nearby, old, out, was_out;     /* old: read before; out: another's, or again; was_out: that could be seen then */
    bool     again;                         /* the same device had lost the song, and found it again */
} heard_at_t;

static uint32_t dev_of(const char *dir) { const char *p = strrchr(dir, '/'); uint32_t h = 2166136261u; for (p = p ? p + 1 : dir; *p; p++) h = (h ^ (uint8_t)*p) * 16777619u; return h; }
static heard_at_t heard_at(const char *track, const char *title, uint32_t start, uint32_t secs, const char *ms, uint32_t dev, bool nearby)
{
    heard_at_t a = { .start = start, .secs = secs, .len = (uint32_t)strtoul(ms, NULL, 10) / 1000, .dev = dev, .nearby = nearby };
    if (track[0]) { a.track = 14695981039346656037u; for (; *track; track++) a.track = (a.track ^ (uint8_t)*track) * 1099511628211u; }
    if (title[0]) { a.title = 2166136261u; for (; *title; title++) a.title = (a.title ^ (uint8_t)(*title >= 'A' && *title <= 'Z' ? *title + 32 : *title)) * 16777619u; }
    return a;
}
static int by_start(const void *a, const void *b)
{
    const heard_at_t *x = a, *y = b;
    if (x->start != y->start) return x->start < y->start ? -1 : 1;
    if (x->dev != y->dev) return x->dev < y->dev ? -1 : 1;
    return (x->pos > y->pos) - (x->pos < y->pos);
}
static bool one_song(const heard_at_t *e, const heard_at_t *o) { return (e->track && e->track == o->track) || (e->title && e->title == o->title); }      /* another file of it may have another ID */
/* e is what o was, too. Of two that only heard it one has to stay, always the same one */
static bool is_echo(const heard_at_t *e, const heard_at_t *o)
{
    if (o->dev == e->dev || (o->nearby && o->dev > e->dev)) return false;
    if (!one_song(e, o)) return false;
    return (int64_t)o->start <= (int64_t)e->start + e->secs + SLACK && (int64_t)e->start <= (int64_t)o->start + o->secs + SLACK;
}
static void find_echoes(heard_at_t *a, uint32_t n)
{
    qsort(a, n, sizeof *a, by_start);
    for (uint32_t i = 0; i < n; i++) {
        heard_at_t *e = &a[i];
        if (!e->nearby) continue;
        for (uint32_t j = i; j-- && e->start - a[j].start <= LONGEST;) if (is_echo(e, &a[j])) { e->out = true; e->was_out |= a[j].old; }
        for (uint32_t j = i + 1; j < n && a[j].start - e->start <= e->secs + SLACK; j++) if (is_echo(e, &a[j])) { e->out = true; e->was_out |= a[j].old; }
    }
    for (uint32_t i = 0; i < n; i++) {                  /* what goes on with a song goes where its beginning went */
        heard_at_t *e = &a[i];
        if (!e->nearby) continue;
        for (uint32_t j = i; j-- && e->start - a[j].start <= LONGEST;) {
            heard_at_t *o = &a[j];
            if (o->dev != e->dev || !o->nearby || o->again || e->start - o->start >= o->len || !one_song(e, o)) continue;
            if (!e->out) o->more += e->secs;
            e->again = e->out = true;
            e->was_out |= o->old;
            break;
        }
    }
}

/* false: out of memory */
static bool drop_echoes(hist_month_t *m)
{
    uint32_t near = 0, k = 0;
    for (uint32_t i = 0; i < m->n; i++) near += (m->e[i].kind & HIST_NEARBY) != 0;
    if (!near || !m->year) return true;
    heard_at_t *a = malloc(m->n * sizeof *a);
    if (!a) return false;
    for (uint32_t i = 0; i < m->n; i++) {
        const hist_entry_t *e = &m->e[i];
        if (!(e->kind & HIST_HEARD)) continue;
        a[k] = heard_at(history_text(m, i, HIST_TRACK), history_text(m, i, HIST_TITLE), e->day * 86400u + e->at, e->secs, history_text(m, i, HIST_MS), e->dev, e->kind & HIST_NEARBY);
        a[k++].pos = i;
    }
    find_echoes(a, k);
    for (uint32_t i = 0; i < k; i++) if (a[i].out) m->e[a[i].pos].from = GONE; else m->e[a[i].pos].secs += a[i].more;
    free(a);
    return true;
}

/* What came with the same album or playlist, on one day and one after another, is one entry. false: out of memory */
static bool gather(hist_month_t *m)
{
    uint32_t news = 0, k = 0, lead = UINT32_MAX;
    for (uint32_t i = 0; i < m->n; i++) news += m->e[i].kind == HIST_ADDED;
    if (!news) return true;
    if (!(m->list = malloc(news * sizeof *m->list))) return false;
    for (uint32_t i = 0; i < m->n; i++) {
        hist_entry_t *e = &m->e[i];
        if (e->kind != HIST_ADDED) continue;
        m->list[k++] = e->text * 2 + e->ids;
        const char *of = history_added_of(m, i);
        if (of[0] && lead != UINT32_MAX && m->e[lead].day == e->day && !strcmp(of, history_added_of(m, lead))) {
            m->e[lead].songs++;
            m->e[lead].secs += e->secs;
            e->from = GONE;
        } else {
            lead = i;
            e->list = k - 1;
        }
    }
    return true;
}

typedef struct { uint32_t hash, i; } new_t;
static uint32_t hash_of(const hist_month_t *m, uint32_t i)
{
    uint32_t h = 2166136261u ^ m->e[i].day;
    for (const char *p = history_text(m, i, HIST_PATH); *p; p++) h = (h ^ (uint8_t)*p) * 16777619u;
    return h;
}
static int by_hash(const void *a, const void *b) { const uint32_t x = ((const new_t *)a)->hash, y = ((const new_t *)b)->hash; return (x > y) - (x < y); }

/* The songs played on the day they came. Both can be thousands, so not each with each. false: out of memory */
static bool find_fresh(hist_month_t *m)
{
    uint32_t news = 0, k = 0;
    for (uint32_t i = 0; i < m->n; i++) news += m->e[i].kind == HIST_ADDED;
    if (!news) return true;
    new_t *s = malloc(news * sizeof *s);
    if (!s) return false;
    for (uint32_t i = 0; i < m->n; i++) if (m->e[i].kind == HIST_ADDED) s[k++] = (new_t){ hash_of(m, i), i };
    qsort(s, news, sizeof *s, by_hash);
    for (uint32_t i = 0; i < m->n; i++) {
        hist_entry_t *e = &m->e[i];
        if (e->from != SONG) continue;
        const uint32_t h = hash_of(m, i);
        uint32_t lo = 0, hi = news;
        while (lo < hi) { const uint32_t mid = (lo + hi) / 2; if (s[mid].hash < h) lo = mid + 1; else hi = mid; }
        for (; lo < news && s[lo].hash == h && !e->fresh; lo++)
            e->fresh = m->e[s[lo].i].day == e->day && !strcmp(history_text(m, s[lo].i, HIST_PATH), history_text(m, i, HIST_PATH));
    }
    free(s);
    return true;
}

static void tidy(hist_month_t *m)
{
    uint32_t n = 0;
    for (uint32_t i = 0; i < m->n; i++) if (m->e[i].from != GONE) m->e[n++] = m->e[i];
    m->n = n;
}

/* splits one line in place; false if it isn't a whole entry of this month */
static bool parse(hist_month_t *m, char *line, hist_entry_t *e)
{
    char *f[FIELDS];
    for (int i = 0; i < FIELDS; i++) {
        f[i] = line;
        line = strchr(line, '\t');
        if (!line && i < FIELDS - 1) return false;
        if (line) *line++ = 0;
    }
    if (m->year) {
        int y, mo, d, h, mi, s;
        if (sscanf(f[0], "%d-%d-%d", &y, &mo, &d) != 3 || sscanf(f[1], "%d:%d:%d", &h, &mi, &s) != 3 ||
            y != m->year || mo != m->month || d < 1 || d > 31) return false;
        e->day = (uint8_t)d;
        e->at = (uint32_t)(h * 3600 + mi * 60 + s);
    } else {
        e->day = 1;
        e->at = (uint32_t)strtoul(f[1], NULL, 10);
    }
    const bool new = f[2][0] == 'a';
    int more = line != NULL;                    /* the fields that are left */
    for (const char *p = line; p && *p; p++) more += *p == '\t';
    e->ids = more >= 4;
    if (!e->ids && more != new) return false;                                              /* before the IDs only what was added had one more */
    for (char *p = line; p && (p = strchr(p, '\t'));) *p++ = 0;
    const bool nearby = !new && line && !strcmp(line, "nearby");
    e->songs = 1;
    e->list = 0;
    e->fresh = false;
    e->kind = new ? HIST_ADDED : f[2][0] == 'r' ? HIST_RECORDED : strchr(f[2], '+') ? HIST_HEARD | HIST_RECORDED : HIST_HEARD;
    if (nearby) e->kind |= HIST_NEARBY;
    e->from = new ? NEW : e->kind & HIST_RECORDED ? TAPE : f[7][0] ? SONG : AIR;
    e->secs = (uint32_t)strtoul(f[3], NULL, 10);
    e->text = (uint32_t)(f[4] - m->text);
    return true;
}

static int by_time(const void *pa, const void *pb)
{
    const hist_entry_t *a = pa, *b = pb;
    if (a->day != b->day) return a->day < b->day ? -1 : 1;
    if (a->at != b->at) return a->at < b->at ? -1 : 1;
    return a->list < b->list ? -1 : a->list > b->list;
}

/* a file's text behind what there is; false: out of memory */
#define FOLDERS 64                          /* more devices than that: the rest pass for one */
typedef struct { hist_month_t *m; size_t len; int n; struct { size_t end; uint32_t dev; } of[FOLDERS]; } text_t;
static bool month_dir(const char *dir, void *arg)
{
    text_t *t = arg;
    char p[300];
    name_in(p, sizeof p, dir, t->m->year, t->m->month);
    FILE *f = fopen(p, "rb");
    if (!f) return true;
    fseek(f, 0, SEEK_END);
    const long size = ftell(f);
    fseek(f, 0, SEEK_SET);
    char *b = size >= 0 ? realloc(t->m->text, t->len + (size_t)size + 1) : NULL;
    if (b) {
        t->m->text = b;
        t->len += fread(b + t->len, 1, (size_t)size, f);
        while (t->len && b[t->len - 1] != '\n') t->len--;          /* a line torn off would swallow the next file's first */
        if (t->n < FOLDERS) t->of[t->n++].dev = dev_of(dir);
        t->of[t->n - 1].end = t->len;
    }
    fclose(f);
    return b != NULL;
}

bool history_month(int year, int month, hist_month_t *m)
{
    memset(m, 0, sizeof *m);
    m->year = year;
    m->month = month;
    if (!s_dir[0]) return true;
    text_t t = { .m = m };
    pthread_mutex_lock(&s_lock);
    bool ok = each_dir(month_dir, &t);
    pthread_mutex_unlock(&s_lock);
    if (ok && t.len) {
        uint32_t lines = 0;
        for (size_t i = 0; i < t.len; i++) lines += m->text[i] == '\n';
        ok = (m->e = malloc((lines ? lines : 1) * sizeof *m->e)) != NULL;
        char *s = m->text, *nl;
        int of = 0;
        while (ok && (nl = memchr(s, '\n', t.len - (size_t)(s - m->text)))) {
            *nl = 0;
            hist_entry_t e;
            while (of < t.n - 1 && (size_t)(s - m->text) >= t.of[of].end) of++;
            if (parse(m, s, &e)) { e.dev = t.of[of].dev; m->e[m->n++] = e; }
            s = nl + 1;
        }
        /* Nearly in order already, or a few such stretches, one from each device. The same moment: as written */
        for (uint32_t i = 0; i < m->n; i++) m->e[i].list = i;
        if (year && ok && m->n > 1) qsort(m->e, m->n, sizeof *m->e, by_time);
        for (uint32_t i = 0; i < m->n; i++) m->e[i].list = 0;
    }
    if (ok && (ok = drop_echoes(m))) { tidy(m); join(m); ok = find_fresh(m) && gather(m); }
    if (!ok) { history_month_free(m); return false; }
    tidy(m);
    for (uint32_t i = 0; i < m->n; i++) {
        const hist_entry_t *e = &m->e[i];
        if (e->kind & HIST_HEARD) m->heard[e->day] += e->secs;
        if (e->kind & HIST_RECORDED) m->recorded[e->day]++;
        if (e->kind & HIST_ADDED) m->added[e->day] += e->songs;
    }
    for (uint32_t d = 0, i = 0; d < 33; d++) {
        while (i < m->n && m->e[i].day < d) i++;
        m->first[d] = i;
    }
    return true;
}

#define LINE_CAP 1400
/* The songs heard in a file, from a line's beginning on. Returns where the last whole line ends: a torn one is read when it has been
 * closed. c: the columns; at: where it begins. Not beyond stop. */
typedef void (*heard_fn)(void *arg, char *const c[COLS], uint32_t order, uint32_t at);
static uint32_t lines_of(const char *p, int y, int m, uint32_t from, uint32_t stop, char *line, heard_fn fn, void *arg)
{
    FILE *f = fopen(p, "rb");
    uint32_t pos = from, to = from;
    if (!f) return from;
    setvbuf(f, NULL, _IOFBF, 8192);
    if (from && fseek(f, (long)from, SEEK_SET)) { fclose(f); return from; }
    while (pos < stop && fgets(line, LINE_CAP, f)) {
        const uint32_t at = pos;
        char *c[COLS], *s = line;
        int n = 0, yy, mo, d, h, mi, sec;
        const size_t len = strlen(s);
        if (!len || s[len - 1] != '\n') { pos = (uint32_t)ftell(f); continue; }       /* torn off, or zeros from a power cut */
        to = pos += (uint32_t)len;
        s[len - 1] = 0;
        while (s && n < COLS) {
            c[n++] = s;
            if ((s = strchr(s, '\t'))) *s++ = 0;
        }
        if (n < FIELDS || strncmp(c[2], "played", 6)) continue;
        while (n < COLS) c[n++] = "";                                             /* from before there were IDs */
        uint32_t order = 1;
        if (y) {
            if (sscanf(c[0], "%d-%d-%d", &yy, &mo, &d) != 3 || sscanf(c[1], "%d:%d:%d", &h, &mi, &sec) != 3 ||
                yy != y || mo != m || d < 1 || d > 31) continue;
            order = order_of(yy, mo, d, (uint32_t)(h * 3600 + mi * 60 + sec));
        }
        fn(arg, c, order, at);
    }
    fclose(f);
    return to;
}

static void full_of(char out[400], const char *path) { if (path[0]) snprintf(out, 400, "%s/%s", s_root, path); else out[0] = 0; }

/* ---- a month's echoes, for those who read line by line ---- */
struct hist_echo {
    heard_at_t *a;                          /* in the end only those that are out, by file and place */
    uint32_t    n, cap, nf;
    bool        bad;
    struct { uint32_t dev, from, to, first, last; bool back; } f[FOLDERS];         /* a[first] up to a[last]; back: some were counted before */
};
typedef struct { hist_echo_t *x; int y, m; hist_from_fn from; void *arg; char *line; } echo_dir_t;

static void echo_line(void *arg, char *const c[COLS], uint32_t order, uint32_t at)
{
    hist_echo_t *x = arg;
    if (x->n == x->cap && !x->bad) {
        const uint32_t cap = x->cap ? x->cap * 2 : 256;
        heard_at_t *a = realloc(x->a, cap * sizeof *a);
        if (a) { x->a = a; x->cap = cap; } else x->bad = true;
    }
    if (x->bad) return;
    const uint32_t f = x->nf;
    heard_at_t *a = &x->a[x->n++];
    *a = heard_at(c[9], c[4], order, (uint32_t)strtoul(c[3], NULL, 10), c[11], x->f[f].dev, !strcmp(c[8], "nearby"));
    a->file = f;
    a->pos = at;
    a->old = at < x->f[f].from;
}
static bool echo_dir(const char *dir, void *arg)
{
    const echo_dir_t *d = arg;
    hist_echo_t *x = d->x;
    char p[300];
    struct stat st;
    name_in(p, sizeof p, dir, d->y, d->m);
    if (stat(p, &st)) return true;
    const uint32_t from = d->from ? d->from(d->arg, p) : 0;
    if (from == UINT32_MAX) return true;
    if (x->nf == FOLDERS) return !(x->bad = true);
    x->f[x->nf].dev = dev_of(dir);
    x->f[x->nf].from = from;
    x->f[x->nf].to = lines_of(p, d->y, d->m, 0, UINT32_MAX, d->line, echo_line, x);
    x->nf++;
    return !x->bad;
}
static int by_place(const void *a, const void *b)
{
    const heard_at_t *x = a, *y = b;
    return x->file != y->file ? (x->file < y->file ? -1 : 1) : (x->pos > y->pos) - (x->pos < y->pos);
}
static hist_echo_t *echoes(int y, int m, hist_from_fn from, void *arg, char *line)      /* lock held */
{
    hist_echo_t *x = calloc(1, sizeof *x);
    if (!x) return NULL;
    echo_dir_t d = { x, y, m, from, arg, line };
    each_dir(echo_dir, &d);
    if (x->bad) { history_echoes_free(x); return NULL; }
    if (x->n) find_echoes(x->a, x->n);
    uint32_t k = 0;
    for (uint32_t i = 0; i < x->n; i++) if (x->a[i].out && !(x->a[i].old && x->a[i].was_out)) x->a[k++] = x->a[i];      /* the others are settled */
    x->n = k;
    if (k) qsort(x->a, k, sizeof *x->a, by_place);
    for (uint32_t f = 0, i = 0; f < x->nf; f++) {
        x->f[f].first = i;
        for (; i < k && x->a[i].file == f; i++) x->f[f].back |= x->a[i].old;
        x->f[f].last = i;
    }
    return x;
}
void history_echoes_free(hist_echo_t *x) { if (x) free(x->a); free(x); }
hist_echo_t *history_echoes(int year, int month, hist_from_fn from, void *arg)
{
    char *line = malloc(LINE_CAP);
    if (!line) return NULL;
    pthread_mutex_lock(&s_lock);
    hist_echo_t *x = echoes(year, month, from, arg, line);
    pthread_mutex_unlock(&s_lock);
    free(line);
    return x;
}
static int echo_file(const hist_echo_t *x, uint32_t dev) { for (uint32_t i = 0; i < x->nf; i++) if (x->f[i].dev == dev) return (int)i; return -1; }
/* the lines come in order, so i only moves on */
static bool echo_at(const hist_echo_t *x, int f, uint32_t *i, uint32_t at)
{
    while (*i < x->f[f].last && x->a[*i].pos < at) ++*i;
    return *i < x->f[f].last && x->a[*i].pos == at;
}

typedef struct { int y, m; hist_played_fn fn; char *line; const hist_echo_t *x; int f; uint32_t i; } plays_t;
static void tell_line(void *arg, char *const c[COLS], uint32_t order, uint32_t at)
{
    plays_t *a = arg;
    if (a->f >= 0 && echo_at(a->x, a->f, &a->i, at)) return;
    char full[400];
    full_of(full, c[7]);
    a->fn(full, c[9], c[5], c[4], order);
}
static bool plays_dir(const char *dir, void *arg)
{
    plays_t *a = arg;
    char p[300];
    name_in(p, sizeof p, dir, a->y, a->m);
    a->f = a->x ? echo_file(a->x, dev_of(dir)) : -1;
    a->i = a->f >= 0 ? a->x->f[a->f].first : 0;
    lines_of(p, a->y, a->m, 0, UINT32_MAX, a->line, tell_line, arg);
    return true;
}

static void played_in(int y, int m, hist_played_fn fn, char *line)
{
    pthread_mutex_lock(&s_lock);                 /* one month at a time, so whoever logs a song isn't kept long */
    hist_echo_t *x = y ? echoes(y, m, NULL, NULL, line) : NULL;
    plays_t a = { .y = y, .m = m, .fn = fn, .line = line, .x = x };
    each_dir(plays_dir, &a);
    pthread_mutex_unlock(&s_lock);
    history_echoes_free(x);
}

void history_played_all(hist_played_fn fn, void (*tick)(void))
{
    int y, m, y1, m1;
    char *line = s_dir[0] ? malloc(LINE_CAP) : NULL;
    if (!line) return;
    played_in(0, 0, fn, line);
    if (history_range(&y, &m, &y1, &m1))
        for (; y * 12 + m <= y1 * 12 + m1; m == 12 ? (y++, m = 1) : m++) {
            if (tick) tick();
            played_in(y, m, fn, line);
        }
    free(line);
}

typedef struct { hist_file_fn fn; void *arg; } files_t;
static bool files_dir(const char *dir, void *arg)
{
    const files_t *a = arg;
    int y, m;
    char p[300];
    struct stat st;
    bool on = true;
    DIR *d = opendir(dir);
    struct dirent *e;
    while (on && d && (e = readdir(d))) {
        const bool loose = !strcmp(e->d_name, "undated.tsv");
        if (loose) y = m = 0;
        else if (!month_of(e->d_name, &y, &m)) continue;
        name_in(p, sizeof p, dir, y, m);
        if (stat(p, &st) == 0) on = a->fn(a->arg, p, y, m, (uint32_t)st.st_size);
    }
    if (d) closedir(d);
    return on;
}

bool history_files(hist_file_fn fn, void *arg)
{
    files_t a = { fn, arg };
    return each_dir(files_dir, &a);
}

typedef struct { hist_heard_fn fn; void *arg; const hist_echo_t *x; int f; uint32_t i; bool back; } heard_t;
static void heard_line(void *arg, char *const c[COLS], uint32_t order, uint32_t at)
{
    heard_t *a = arg;
    if (!c[7][0]) return;                                               /* the radio isn't in the library */
    const bool out = a->x && echo_at(a->x, a->f, &a->i, at);
    if (out == a->back) a->fn(a->arg, c[7], c[9], c[5], c[4], a->back ? 1 : order, a->back ? -1 : 1);       /* 1: no moment, or it would pass for the same line again */
}

uint32_t history_heard(const char *file, int year, int month, const hist_echo_t *x, uint32_t from, hist_heard_fn fn, void *arg)
{
    char dir[300];
    snprintf(dir, sizeof dir, "%s", file);
    char *end = strrchr(dir, '/');
    if (end) *end = 0;
    heard_t a = { .fn = fn, .arg = arg, .x = x };
    uint32_t stop = UINT32_MAX;
    if (x) {
        if ((a.f = echo_file(x, dev_of(dir))) < 0) return from;         /* it wasn't there a moment ago: next time */
        a.i = x->f[a.f].first;
        stop = x->f[a.f].to;                                            /* what came since then hasn't been looked at */
    }
    char *line = malloc(LINE_CAP);
    if (!line) return UINT32_MAX;
    pthread_mutex_lock(&s_lock);
    if (x && x->f[a.f].back) { a.back = true; lines_of(file, year, month, 0, from, line, heard_line, &a); a.back = false; }
    const uint32_t to = lines_of(file, year, month, from, stop, line, heard_line, &a);
    pthread_mutex_unlock(&s_lock);
    free(line);
    return to;
}

static const char *field(const hist_month_t *m, uint32_t text, hist_field_t f)
{
    const char *s = m->text + text;
    while (f--) s += strlen(s) + 1;
    return s;
}

const char *history_text(const hist_month_t *m, uint32_t i, hist_field_t f) { return f > HIST_PATH && !m->e[i].ids ? "" : field(m, m->e[i].text, f); }

void history_song_path(const hist_month_t *m, uint32_t i, uint32_t song, char *out, size_t n)
{
    snprintf(out, n, "%s/%s", s_root, history_song_text(m, i, song, HIST_PATH));
}

const char *history_song_text(const hist_month_t *m, uint32_t i, uint32_t song, hist_field_t f)
{
    const hist_entry_t *e = &m->e[i];
    if (e->kind != HIST_ADDED) return history_text(m, i, f);
    const uint32_t at = m->list[e->list + song];
    return f > HIST_PATH && !(at & 1) ? "" : field(m, at / 2, f);
}

bool history_same_artist(const hist_month_t *m, uint32_t i)
{
    const hist_entry_t *e = &m->e[i];
    for (uint32_t k = 1; k < e->songs; k++) if (!library_same_name(history_song_text(m, i, k, HIST_ARTIST), history_text(m, i, HIST_ARTIST))) return false;
    return true;
}

void history_full_path(const hist_month_t *m, uint32_t i, char *out, size_t n)
{
    snprintf(out, n, "%s/%s", s_root, history_text(m, i, HIST_PATH));
}
