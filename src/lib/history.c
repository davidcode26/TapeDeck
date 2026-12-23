#include "lib/history.h"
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
#define FIELDS     8

static pthread_mutex_t s_lock = PTHREAD_MUTEX_INITIALIZER;
static char     s_root[128], s_dir[160];
static bool     s_on = true;
static long     s_boot_at;                  /* undated.tsv: what's after this is from this session */
static _Atomic uint32_t s_gen;
static _Atomic hist_played_fn s_told;
static struct {
    bool     on;
    char     title[128], artist[128], album[128], path[256];
    uint32_t dur, pos, heard, up;           /* ms; up: uptime in s when it began */
} s_play;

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

static void file_name(char *out, size_t n, int y, int m)
{
    if (y) snprintf(out, n, "%s/%04d-%02d.tsv", s_dir, y, m);
    else snprintf(out, n, "%s/undated.tsv", s_dir);
}

/* local time as a number that only has to grow; undated entries come before all of these */
static uint32_t order_of(int y, int m, int d, uint32_t at)
{
    return y < 2000 ? 1 : (uint32_t)(((y - 2000) * 12 + m - 1) * 31 + d - 1) * 86400u + at + 2;
}

/* ---- writing --------------------------------------------------------------------------------- */
static void put_field(FILE *f, const char *s)
{
    fputc('\t', f);
    for (; *s; s++) fputc((uint8_t)*s < ' ' ? ' ' : *s, f);
}

/* for appending; a line torn off by a power cut is closed first, so it can't swallow the next one */
static FILE *open_end(int y, int m)
{
    char p[200];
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

static void add(int kind, uint32_t up, uint32_t secs, const char *title, const char *artist, const char *album, const char *path, const char *of)
{
    char *rest = NULL;
    size_t len;
    FILE *b = open_memstream(&rest, &len);
    if (!b) return;
    size_t r = strlen(s_root);
    if (!strncmp(path, s_root, r) && path[r] == '/') path += r + 1;
    fprintf(b, "\t%s\t%u", kind == HIST_RECORDED ? "recorded" : kind == HIST_HEARD ? "played" : kind == HIST_ADDED ? "added" : "played+recorded", (unsigned)secs);
    put_field(b, title);
    put_field(b, artist);
    put_field(b, album);
    put_field(b, path);
    if (kind == HIST_ADDED) put_field(b, of);
    if (fclose(b) == 0 && rest) {
        time_t t = now();
        if (t >= EPOCH_2025) t -= uptime() - up;
        write_line(t, up, rest);
        s_gen++;
    }
    free(rest);
}

/* long enough to count as heard */
static bool enough(uint32_t heard, uint32_t dur) { return heard && heard >= (dur && dur / 2 < 30000 ? dur / 2 : 30000); }

static void tell(const char *path, uint32_t up)
{
    hist_played_fn told = s_told;
    if (!told) return;
    time_t t = now();
    struct tm tm;
    bool dated = t >= EPOCH_2025;
    if (dated) { t -= uptime() - up; dated = localtime_r(&t, &tm) != NULL; }
    told(path, dated ? order_of(tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday, (uint32_t)(tm.tm_hour * 3600 + tm.tm_min * 60 + tm.tm_sec)) : 0);
}

/* ---- what is playing --------------------------------------------------------------------------- */
static void play_end(void)
{
    if (!s_play.on) return;
    s_play.on = false;
    if (!s_on || !s_dir[0] || !enough(s_play.heard, s_play.dur)) return;
    if (s_play.dur && s_play.heard + 3000 > s_play.dur && s_play.heard < s_play.dur) s_play.heard = s_play.dur;
    add(HIST_HEARD, s_play.up, (s_play.heard + 500) / 1000, s_play.title, s_play.artist, s_play.album, s_play.path, NULL);
    tell(s_play.path, s_play.up);
}

void history_on_played(hist_played_fn fn) { s_told = fn; }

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
        add(kind, began, kind & HIST_HEARD ? (heard + 500) / 1000 : s, title, artist, album, path, NULL);
        if (kind & HIST_HEARD && path[0]) tell(path, began);
    }
    pthread_mutex_unlock(&s_lock);
}

void history_added(const char *title, const char *artist, const char *album, const char *path, uint32_t dur, const char *of)
{
    pthread_mutex_lock(&s_lock);
    if (s_on && s_dir[0]) add(HIST_ADDED, uptime(), (dur + 500) / 1000, title, artist, album, path, of);
    pthread_mutex_unlock(&s_lock);
}

/* ---- housekeeping ---------------------------------------------------------------------------------- */
void history_init(const char *root)
{
    snprintf(s_root, sizeof s_root, "%s", root);
    snprintf(s_dir, sizeof s_dir, "%s/History", root);
    mkdir(s_dir, 0775);
    char p[200];
    struct stat st;
    file_name(p, sizeof p, 0, 0);
    s_boot_at = stat(p, &st) == 0 ? (long)st.st_size : 0;
}

void history_enable(bool on) { s_on = on; }

void history_clock_was_set(void)
{
    pthread_mutex_lock(&s_lock);
    char p[200], line[1200];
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
        s_gen++;
    }
    pthread_mutex_unlock(&s_lock);
}

static bool month_of(const char *name, int *y, int *m)
{
    int end = 0;
    return sscanf(name, "%4d-%2d.tsv%n", y, m, &end) == 2 && end == 11 && !name[11] && *y >= 2000 && *m >= 1 && *m <= 12;
}

bool history_clear(void)
{
    pthread_mutex_lock(&s_lock);
    bool ok = true, again = true;
    while (ok && again) {                       /* deleting while listing may skip some: list again */
        again = false;
        DIR *d = opendir(s_dir);
        struct dirent *e;
        while (d && (e = readdir(d))) {
            int y, m;
            if (!month_of(e->d_name, &y, &m) && strcmp(e->d_name, "undated.tsv")) continue;
            char p[200];
            if (e->d_name[0] == 'u') file_name(p, sizeof p, 0, 0);
            else file_name(p, sizeof p, y, m);
            if (remove(p) != 0) ok = false;
            else again = true;
        }
        if (d) closedir(d);
    }
    s_boot_at = 0;
    s_play.on = false;                          /* the song playing now included */
    s_gen++;
    pthread_mutex_unlock(&s_lock);
    return ok;
}

bool history_range(int *y0, int *m0, int *y1, int *m1)
{
    int lo = 99999 * 12, hi = 0, y, m;
    DIR *d = s_dir[0] ? opendir(s_dir) : NULL;
    struct dirent *e;
    while (d && (e = readdir(d))) {
        if (!month_of(e->d_name, &y, &m)) continue;
        int v = y * 12 + m - 1;
        if (v < lo) lo = v;
        if (v > hi) hi = v;
    }
    if (d) closedir(d);
    if (!hi) return false;
    *y0 = lo / 12; *m0 = lo % 12 + 1;
    *y1 = hi / 12; *m1 = hi % 12 + 1;
    return true;
}

bool history_has_undated(void)
{
    char p[200];
    struct stat st;
    file_name(p, sizeof p, 0, 0);
    return s_dir[0] && stat(p, &st) == 0 && st.st_size > 0;
}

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
        m->list[k++] = e->text;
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
    if (new != (line != NULL) || (new && strchr(line, '\t'))) return false;
    e->songs = 1;
    e->list = 0;
    e->fresh = false;
    e->kind = new ? HIST_ADDED : f[2][0] == 'r' ? HIST_RECORDED : strchr(f[2], '+') ? HIST_HEARD | HIST_RECORDED : HIST_HEARD;
    e->from = new ? NEW : e->kind & HIST_RECORDED ? TAPE : f[7][0] ? SONG : AIR;
    e->secs = (uint32_t)strtoul(f[3], NULL, 10);
    e->text = (uint32_t)(f[4] - m->text);
    return true;
}

bool history_month(int year, int month, hist_month_t *m)
{
    memset(m, 0, sizeof *m);
    m->year = year;
    m->month = month;
    if (!s_dir[0]) return true;
    pthread_mutex_lock(&s_lock);
    char p[200];
    file_name(p, sizeof p, year, month);
    FILE *f = fopen(p, "rb");
    bool ok = true;
    if (f) {
        fseek(f, 0, SEEK_END);
        long size = ftell(f);
        fseek(f, 0, SEEK_SET);
        ok = size >= 0 && (m->text = malloc((size_t)size + 1));
        size_t got = ok ? fread(m->text, 1, (size_t)size, f) : 0;
        fclose(f);
        uint32_t lines = 0;
        for (size_t i = 0; i < got; i++) lines += m->text[i] == '\n';
        ok = ok && (m->e = malloc((lines ? lines : 1) * sizeof *m->e));
        char *s = m->text, *nl;
        while (ok && (nl = memchr(s, '\n', got - (size_t)(s - m->text)))) {
            *nl = 0;
            hist_entry_t e;
            if (parse(m, s, &e)) {
                /* nearly always the latest; earlier only if the clock was put back */
                uint32_t i = m->n++;
                for (; i && year && (m->e[i - 1].day > e.day || (m->e[i - 1].day == e.day && m->e[i - 1].at > e.at)); i--) m->e[i] = m->e[i - 1];
                m->e[i] = e;
            }
            s = nl + 1;
        }
    }
    pthread_mutex_unlock(&s_lock);
    if (ok) { join(m); ok = find_fresh(m) && gather(m); }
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

static void played_in(int y, int m, hist_played_fn fn, char *line, size_t cap)
{
    char p[200], full[400];
    pthread_mutex_lock(&s_lock);                 /* one month at a time, so whoever logs a song isn't kept long */
    file_name(p, sizeof p, y, m);
    FILE *f = fopen(p, "rb");
    if (f) setvbuf(f, NULL, _IOFBF, 8192);
    while (f && fgets(line, (int)cap, f)) {
        char *c[FIELDS], *s = line;
        int n = 0, yy, mo, d, h, mi, sec;
        size_t len = strlen(line);
        if (line[len - 1] != '\n') continue;     /* torn off */
        line[len - 1] = 0;
        while (s && n < FIELDS) {
            c[n++] = s;
            if ((s = strchr(s, '\t'))) *s++ = 0;
        }
        if (n < FIELDS || strncmp(c[2], "played", 6)) continue;
        uint32_t order = 1;
        if (y) {
            if (sscanf(c[0], "%d-%d-%d", &yy, &mo, &d) != 3 || sscanf(c[1], "%d:%d:%d", &h, &mi, &sec) != 3 ||
                yy != y || mo != m || d < 1 || d > 31) continue;
            order = order_of(y, m, d, (uint32_t)(h * 3600 + mi * 60 + sec));
        }
        snprintf(full, sizeof full, "%s/%s", s_root, c[7]);
        fn(full, order);
    }
    if (f) fclose(f);
    pthread_mutex_unlock(&s_lock);
}

void history_played_all(hist_played_fn fn, void (*tick)(void))
{
    int y, m, y1, m1;
    char *line = s_dir[0] ? malloc(1200) : NULL;
    if (!line) return;
    played_in(0, 0, fn, line, 1200);
    if (history_range(&y, &m, &y1, &m1))
        for (; y * 12 + m <= y1 * 12 + m1; m == 12 ? (y++, m = 1) : m++) {
            if (tick) tick();
            played_in(y, m, fn, line, 1200);
        }
    free(line);
}

static const char *field(const hist_month_t *m, uint32_t text, hist_field_t f)
{
    const char *s = m->text + text;
    while (f--) s += strlen(s) + 1;
    return s;
}

const char *history_text(const hist_month_t *m, uint32_t i, hist_field_t f) { return field(m, m->e[i].text, f); }

void history_song_path(const hist_month_t *m, uint32_t i, uint32_t song, char *out, size_t n)
{
    const hist_entry_t *e = &m->e[i];
    snprintf(out, n, "%s/%s", s_root, field(m, e->kind == HIST_ADDED ? m->list[e->list + song] : e->text, HIST_PATH));
}

bool history_same_artist(const hist_month_t *m, uint32_t i)
{
    const hist_entry_t *e = &m->e[i];
    for (uint32_t k = 1; k < e->songs; k++) if (strcmp(field(m, m->list[e->list + k], HIST_ARTIST), history_text(m, i, HIST_ARTIST))) return false;
    return true;
}

void history_full_path(const hist_month_t *m, uint32_t i, char *out, size_t n)
{
    snprintf(out, n, "%s/%s", s_root, history_text(m, i, HIST_PATH));
}
