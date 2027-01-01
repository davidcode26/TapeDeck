#ifdef TD_RADIO_FIND                         /* see src/CMakeLists.txt */
#include "radio/browse.h"
#include "app/psram.h"
#include "netkit/net_hold.h"
#include "net/net_wifi.h"
#include "radio/fetch.h"
#include "rec/recorder.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>

static const char *TAG = "browse";

#define DIR_LISTS TD_ROOT "/Radio"
#define STACK    (16 * 1024)
#define WAIT_US  (25 * 1000000ll)            /* for the Wi-Fi */
#define SHOW_US  (2 * 1000000ll)             /* so often what has come is shown while more comes */
#define AGAIN_MS 15000                       /* after so long it is tried again */
#define KEEP_S   (30 * 86400ll)

typedef enum { ST_FINE, ST_ASKING, ST_NO_ANSWER, ST_OFFLINE, ST_NO_ROOM, ST_CUT } st_t;
typedef struct { area_t *a; int n; bool open; area_t is; } level_t;      /* is: the open one */
typedef struct { enum { FROM_NOTHING, FROM_WORLD, FROM_COUNTRY, FROM_GENRE, FROM_NAME } what; char v[BROWSE_NAME]; } from_t;     /* the list that is in memory */

static SemaphoreHandle_t s_lock;             /* all of these */
static bool     s_on;
static sl_by_t  s_by[BROWSE_LEVELS];
static int      s_nby;
static char     s_name[BROWSE_NAME];         /* "": any */
static sl_where_t s_in;                      /* only there */
static int      s_want = -1, s_nvals = -1;   /* the values of this filter are wanted, and are these */
static area_t  *s_vals;
static level_t  s_lv[BROWSE_LEVELS];
static uint32_t *s_leaf, s_leaves;
static atomic_uint s_gen;                    /* goes up with everything that is tapped */
static st_t     s_st;
static sl_t     s_l IN_PSRAM;                /* filled by the task without the lock, replaced with it */
static from_t   s_from;
static atomic_bool s_whole;

static atomic_uint   s_changes;
static TaskHandle_t  s_task;
static atomic_bool   s_net, s_no_net;
/* the task's own */
static area_t   *s_areas[2];                 /* all countries, all kinds of music */
static int       s_nareas[2];

static void lock(void)   { xSemaphoreTake(s_lock, portMAX_DELAY); }
static void unlock(void) { xSemaphoreGive(s_lock); }
static void news(void)   { atomic_fetch_add(&s_changes, 1); }

static bool same_area(const area_t *a, const area_t *b) { return a->code[0] || b->code[0] ? !strcmp(a->code, b->code) : !strcasecmp(a->name, b->name); }

/* ---- with the lock ---- */
static void empty_from(int l)                /* the same is open, and nothing is known of what is in it */
{
    for (; l < BROWSE_LEVELS; l++) { free(s_lv[l].a); s_lv[l].a = NULL; s_lv[l].n = 0; }
    free(s_leaf);
    s_leaf = NULL;
    s_leaves = 0;
}
static void close_from(int l)                /* what is under level l - 1 */
{
    for (; l < BROWSE_LEVELS; l++) { free(s_lv[l].a); s_lv[l] = (level_t){ 0 }; }
    free(s_leaf);
    s_leaf = NULL;
    s_leaves = 0;
}
static void where(sl_where_t *w, int levels)
{
    *w = s_in;
    for (int l = 0; l < levels; l++) {
        const area_t *a = &s_lv[l].is;
        if (s_by[l] == SL_COUNTRY) memcpy(w->code, a->code, sizeof w->code);
        else snprintf(s_by[l] == SL_STATE ? w->state : w->genre, sizeof w->state, "%s", a->name);
    }
}
static from_t wanted(void)
{
    from_t f = { FROM_NOTHING, "" };
    if (!s_on) return f;
    if (s_name[0]) { f.what = FROM_NAME; memcpy(f.v, s_name, sizeof f.v); }
    else if (s_in.code[0]) { f.what = FROM_COUNTRY; memcpy(f.v, s_in.code, sizeof s_in.code); }
    else if (s_in.genre[0]) { f.what = FROM_GENRE; memcpy(f.v, s_in.genre, sizeof f.v); }
    else if (!s_nby) f.what = FROM_WORLD;
    else if (s_lv[0].open) { f.what = s_by[0] == SL_COUNTRY ? FROM_COUNTRY : FROM_GENRE; snprintf(f.v, sizeof f.v, "%s", f.what == FROM_COUNTRY ? s_lv[0].is.code : s_lv[0].is.name); }
    return f;
}
static bool one_list(void) { return s_name[0] || s_in.code[0] || s_in.genre[0]; }       /* there is one before anything is opened: the outermost headings are made of it, too */
static bool same_from(const from_t *a, const from_t *b) { return a->what == b->what && !strcmp(a->v, b->v); }
static int open_at(int l) { const level_t *v = &s_lv[l]; for (int i = 0; v->open && i < v->n; i++) if (same_area(&v->a[i], &v->is)) return i; return -1; }
static uint32_t under(int l)                 /* rows under the open heading of level l; l -1: all */
{
    if (l + 1 >= s_nby) return s_leaves;
    return (uint32_t)s_lv[l + 1].n + (open_at(l + 1) >= 0 ? under(l + 1) : 0);       /* what is to be open may not be there yet */
}
static int find_row(uint32_t row, uint32_t *i)              /* its level, -1: a station; -2: none */
{
    for (int l = 0; l < s_nby; l++) {
        const int at = open_at(l);
        if (at < 0 || row <= (uint32_t)at) { *i = row; return row < (uint32_t)s_lv[l].n ? l : -2; }
        const uint32_t in = under(l);
        if (row > (uint32_t)at + in) { *i = row - in; return *i < (uint32_t)s_lv[l].n ? l : -2; }
        row -= (uint32_t)at + 1;
    }
    *i = row;
    return row < s_leaves ? -1 : -2;
}

/* ---- the task ---- */
static void on_net(bool available, void *arg)
{
    (void)arg;
    s_net = available;
    s_no_net = !available;
    xTaskNotifyGive(s_task);
}

static void name_countries(area_t *a, int n)
{
    for (int i = 0; i < n; i++) for (int k = 0; k < s_nareas[SL_COUNTRY]; k++) if (!strcmp(a[i].code, s_areas[0][k].code)) { memcpy(a[i].name, s_areas[0][k].name, sizeof a[i].name); break; }
}

static uint32_t s_done;                      /* the s_gen that is shown */
static void compute(void)                    /* the headings and stations of what is open, out of what is there */
{
    for (;;) {
        level_t lv[BROWSE_LEVELS] = { 0 };
        uint32_t *leaf = NULL, leaves = 0;
        lock();
        const uint32_t gen = s_gen;
        const int nby = s_nby;
        const from_t f = wanted();
        const bool mine = same_from(&f, &s_from);
        const bool one = one_list();
        const int want = s_want;
        area_t *val = NULL;
        int vals = -1;
        sl_where_t in = s_in;
        if (want == SL_COUNTRY) in.code[0] = in.state[0] = 0; else if (want == SL_STATE) in.state[0] = 0; else in.genre[0] = 0;
        const bool of_list = want == SL_STATE || s_name[0] || (want == SL_COUNTRY ? s_in.genre[0] && !s_in.code[0] : s_in.code[0] != 0);
        sl_by_t by[BROWSE_LEVELS];
        sl_where_t w[BROWSE_LEVELS + 1];
        int open = 0;
        memcpy(by, s_by, sizeof by);
        while (open < nby && s_lv[open].open) open++;
        for (int l = 0; l <= open; l++) where(&w[l], l);
        const bool on = s_on;
        unlock();
        if (on && want >= 0) {
            const int k = want == SL_COUNTRY ? 0 : 1;
            if (of_list && mine && f.what && atomic_load(&s_l.n) && (val = heap_caps_malloc(SL_GROUPS * sizeof *val, MALLOC_CAP_SPIRAM))) {
                vals = sl_groups(&s_l, &in, (sl_by_t)want, val, SL_GROUPS);
                if (want == SL_COUNTRY) name_countries(val, vals);
            } else if (!of_list && s_nareas[k] && (val = heap_caps_malloc((size_t)s_nareas[k] * sizeof *val, MALLOC_CAP_SPIRAM))) { vals = s_nareas[k]; memcpy(val, s_areas[k], (size_t)vals * sizeof *val); }
        }
        if (on && nby && !one) {
            const area_t *from = s_areas[by[0] == SL_COUNTRY ? 0 : 1];
            const int n = s_nareas[by[0] == SL_COUNTRY ? 0 : 1];
            if (n && (lv[0].a = heap_caps_malloc((size_t)n * sizeof *from, MALLOC_CAP_SPIRAM))) { memcpy(lv[0].a, from, (size_t)n * sizeof *from); lv[0].n = n; }
        }
        if (on && mine && f.what) {
            for (int l = one ? 0 : 1; l < nby && l <= open; l++) {
                if (!(lv[l].a = heap_caps_malloc(SL_GROUPS * sizeof(area_t), MALLOC_CAP_SPIRAM))) break;
                lv[l].n = sl_groups(&s_l, &w[l], by[l], lv[l].a, SL_GROUPS);
                if (by[l] == SL_COUNTRY) name_countries(lv[l].a, lv[l].n);
            }
            const uint32_t all = atomic_load(&s_l.n);
            if (open == nby && all && (leaf = heap_caps_malloc(all * sizeof *leaf, MALLOC_CAP_SPIRAM))) leaves = sl_pick(&s_l, &w[nby], leaf, all);
        }
        lock();
        const bool now = gen == s_gen;
        if (now) {
            for (int l = 0; l < BROWSE_LEVELS; l++) {
                area_t *old = s_lv[l].a;
                if (l >= nby) continue;
                s_lv[l].a = lv[l].a;
                s_lv[l].n = lv[l].n;
                lv[l].a = old;
            }
            area_t *of = s_vals;
            s_vals = val;
            s_nvals = vals;
            val = of;
            uint32_t *old = s_leaf;
            s_leaf = leaf;
            s_leaves = leaves;
            leaf = old;
            s_done = gen;
        }
        unlock();
        for (int l = 0; l < BROWSE_LEVELS; l++) free(lv[l].a);
        free(leaf);
        free(val);
        if (now) break;
    }
    news();
}

typedef struct { web_json_t j; union { sl_found_t f; st_areas_t a; }; bool list; from_t from; int64_t shown; } ask_t;
static bool go_on(void *arg)
{
    const ask_t *q = arg;
    lock();
    const from_t f = wanted();
    const bool y = s_on && (!q->list || same_from(&f, &q->from));
    unlock();
    return y;
}
static void on_body(void *ctx, const uint8_t *d, size_t n)
{
    ask_t *q = ctx;
    web_json_feed(&q->j, (const char *)d, n);
    if (!q->list) return;
    const int64_t now = esp_timer_get_time();
    if (s_done == s_gen && now - q->shown < SHOW_US) return;
    q->shown = now;
    compute();
}

static void state(st_t s) { lock(); s_st = s; unlock(); news(); }

/* one question to its end */
static st_t ask(ask_t *q, const char *url)
{
    state(ST_ASKING);
    s_net = s_no_net = false;
    net_hold_t *net = net_acquire(on_net, NULL);
#ifdef TD_NET                                /* the apps can't switch it off; it may not have begun yet, when the page with the stations is the first */
    const bool can = true;
#else
    const bool can = net_on();
#endif
    for (const int64_t t0 = esp_timer_get_time(); net && !s_net && !s_no_net && can && esp_timer_get_time() - t0 < WAIT_US;) ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(500));
    air_t *a = s_net ? heap_caps_malloc(sizeof *a, MALLOC_CAP_SPIRAM) : NULL;
    st_t st = s_net ? ST_NO_ROOM : ST_OFFLINE;
    if (a) {
        const air_to_t to = { .ctx = q, .body = on_body, .file = true };             /* a file: it may be of any size, and has to be whole */
        const fetch_t r = fetch(a, url, &to, false, go_on, q);
        st = r == FETCH_OK && !q->j.bad && !q->j.depth ? ST_FINE : r == FETCH_NO_MEMORY ? ST_NO_ROOM : ST_NO_ANSWER;
        if (st) ESP_LOGW(TAG, "%s: %d", url, r);
    }
    heap_caps_free(a);
    net_release(net);
    return st;
}

static bool fresh(int64_t when)              /* or as good as that, while no newer one can be had */
{
    const int64_t now = time(NULL);
    const bool new_ = now - when < KEEP_S && when - now < KEEP_S;
#ifdef TD_NET                                /* the apps: the network comes on when it is asked for */
    return new_;
#else
    bool own;
    return new_ || !net_is_on(&own) || own;
#endif
}

static st_t need_areas(int k)                /* all countries, or all kinds of music. They stay in memory: 10 KB */
{
    static const char *const path[2] = { DIR_LISTS "/countries.tsv", DIR_LISTS "/genres.tsv" };
    if (s_nareas[k]) return ST_FINE;
    if (!s_areas[k] && !(s_areas[k] = heap_caps_calloc(ST_AREAS, sizeof(area_t), MALLOC_CAP_SPIRAM))) return ST_NO_ROOM;
    int64_t when = 0;
    int n = sl_load_areas(path[k], s_areas[k], ST_AREAS, &when);
    st_t st = ST_FINE;
    if (!n || !fresh(when)) {
        char url[200];
        ask_t *q = heap_caps_calloc(1, sizeof *q, MALLOC_CAP_SPIRAM);
        area_t *a = q ? heap_caps_calloc(ST_AREAS, sizeof *a, MALLOC_CAP_SPIRAM) : NULL;
        if (!a) { free(q); return n ? ST_FINE : ST_NO_ROOM; }
        q->a = (st_areas_t){ .a = a, .max = ST_AREAS };
        web_json_begin(&q->j, st_areas_pair, &q->a);
        if (k) sl_url_genres(url, sizeof url); else sl_url_countries(url, sizeof url);
        st = ask(q, url);
        if (!st && q->a.n) {
            free(s_areas[k]);
            s_areas[k] = a;
            a = NULL;
            n = q->a.n;
            if (!sl_save_areas(path[k], s_areas[k], n, time(NULL))) ESP_LOGW(TAG, "%s can't be written", path[k]);
        } else if (!st) st = ST_NO_ANSWER;
        free(a);
        free(q);
    }
    s_nareas[k] = n;                         /* an old one is better than none */
    return n ? ST_FINE : st;
}

static void path_of(const from_t *f, char *out, size_t cap)
{
    if (f->what == FROM_NAME) { snprintf(out, cap, "a name"); return; }
    if (f->what == FROM_WORLD) { snprintf(out, cap, DIR_LISTS "/popular.tsv"); return; }
    if (f->what == FROM_COUNTRY) { snprintf(out, cap, DIR_LISTS "/in-%.2s.tsv", f->v); return; }
    char b[49];
    uint32_t h = 5381;
    size_t n = 0;
    for (const char *p = f->v; *p; p++) { const int c = tolower((unsigned char)*p); h = h * 33 ^ (unsigned)c; b[n++] = isalnum(c) && c < 128 ? (char)c : '-'; }
    b[n] = 0;
    snprintf(out, cap, DIR_LISTS "/genre-%s-%04x.tsv", b, (unsigned)(h & 0xFFFF));
}

static bool anew(const from_t *f)            /* an empty list for this one */
{
    lock();
    empty_from(s_nby && !one_list() ? 1 : 0);
    sl_free(&s_l);
    s_whole = false;
    const bool ok = !f->what || sl_begin(&s_l);
    s_from = ok ? *f : (from_t){ 0 };
    unlock();
    return ok;
}
static st_t need_list(const from_t *f)
{
    char path[140], url[300];
    int64_t when = 0;
    if (!anew(f)) return ST_NO_ROOM;
    if (!f->what) return ST_FINE;
    path_of(f, path, sizeof path);
    const bool keep = f->what != FROM_NAME, there = keep && sl_load(path, &s_l, &when);
    if (there && fresh(when)) { s_whole = true; return ST_FINE; }
    if (!anew(f)) return ST_NO_ROOM;
    ask_t *q = heap_caps_calloc(1, sizeof *q, MALLOC_CAP_SPIRAM);
    if (!q) return ST_NO_ROOM;
    q->list = true;
    q->from = *f;
    q->f.l = &s_l;
    web_json_begin(&q->j, sl_found_pair, &q->f);
    if (f->what == FROM_WORLD) sl_url_popular(url, sizeof url); else if (f->what == FROM_COUNTRY) sl_url_country(url, sizeof url, f->v); else if (!keep) sl_url_name(url, sizeof url, f->v); else sl_url_genre(url, sizeof url, f->v);
    compute();
    st_t st = ask(q, url);
    const bool still = go_on(q);
    free(q);
    if (!still) return ST_FINE;
    const uint32_t n = atomic_load(&s_l.n);
    ESP_LOGI(TAG, "%s: %u stations: %d", path, (unsigned)n, st);
    if (!st) {
        s_whole = true;
        if (keep && !sl_save(path, &s_l, time(NULL))) ESP_LOGW(TAG, "%s can't be written", path);
    } else if (there) {                      /* the old one, then */
        if (!anew(f)) return ST_NO_ROOM;
        s_whole = sl_load(path, &s_l, NULL);
        if (s_whole) st = ST_FINE;
    } else if (n) st = ST_CUT;
    return st;
}

static void browse_task(void *arg)
{
    (void)arg;
    mkdir(DIR_LISTS, 0775);
    for (uint32_t tried = 0;;) {
        lock();
        const uint32_t gen = s_gen;
        const from_t f = wanted();
        const bool on = s_on, other = !same_from(&f, &s_from) || (f.what && !s_whole);
        bool need[2] = { false, false };
        for (int l = 0; l < s_nby; l++) if (s_by[l] == SL_COUNTRY) need[0] = true; else if (!l && !one_list()) need[1] = true;
        if (s_want == SL_COUNTRY) need[0] = true; else if (s_want == SL_GENRE && !s_name[0] && !s_in.code[0]) need[1] = true;
        const bool idle = tried && gen == tried && (!s_st || s_st == ST_CUT);
        unlock();
        if (idle) { ulTaskNotifyTake(pdTRUE, portMAX_DELAY); if (gen == s_gen) continue; }
        if (gen != s_gen) { tried = 0; continue; }
        st_t st = ST_FINE;
        for (int k = 0; k < 2 && on && !st; k++) if (need[k]) st = need_areas(k);
        compute();
        if (!st && other) st = need_list(&f);
        compute();
        lock();
        const bool current = gen == s_gen;
        if (current) s_st = st;
        unlock();
        news();
        if (!current) continue;
        tried = gen;
        if (st && st != ST_CUT) ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(AGAIN_MS));
    }
}

/* ---- from the outside ---- */
static bool ready(void)
{
    if (!s_lock) s_lock = xSemaphoreCreateMutex();
    if (s_lock && !s_task) xTaskCreatePinnedToCoreWithCaps(browse_task, "browse", STACK, NULL, 2, &s_task, 0, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    return s_task;
}
static void set(const browse_t *b, bool on)
{
    if (!s_lock && !on) return;
    if (!s_lock) s_lock = xSemaphoreCreateMutex();
    if (!s_lock) return;
    lock();
    close_from(0);
    free(s_vals);
    s_vals = NULL;
    s_nvals = s_want = -1;
    s_nby = b->n > BROWSE_LEVELS ? BROWSE_LEVELS : b->n;
    memcpy(s_by, b->by, sizeof s_by);
    memcpy(s_name, b->name, sizeof s_name);
    s_in = b->in;
    for (int l = 0; l < b->opened && l < s_nby; l++) { s_lv[l].open = true; s_lv[l].is = b->open[l]; }
    s_on = on;
    s_st = on ? ST_ASKING : ST_FINE;
    s_gen++;
    unlock();
    news();
    if (ready()) xTaskNotifyGive(s_task);
}
void browse_by(const browse_t *b) { set(b, true); }
void browse_over(void) { static const browse_t none; set(&none, false); }
uint32_t browse_changes(void) { return atomic_load(&s_changes); }

uint32_t browse_rows(void)
{
    if (!s_lock) return 0;
    lock();
    const uint32_t n = under(-1);
    unlock();
    return n;
}
uint32_t browse_shape(uint32_t *from, uint32_t *n)
{
    *from = *n = 0;
    if (!s_lock) return 0;
    lock();
    const uint32_t all = under(-1);
    bool open = true;
    for (int l = 0; l < s_nby && open; l++) { const int at = open_at(l); open = at >= 0; *from += open ? (uint32_t)at + 1 : 0; }
    if (open) *n = s_leaves;
    unlock();
    return all;
}
bool browse_row(uint32_t row, browse_row_t *o)
{
    memset(o, 0, sizeof *o);
    if (!s_lock) return false;
    uint32_t i;
    lock();
    const int l = find_row(row, &i);
    bool ok = l != -2;
    o->level = l;
    o->deep = l >= 0 ? l : s_nby;
    if (l >= 0) { o->area = s_lv[l].a[i]; o->open = s_lv[l].open && same_area(&o->area, &s_lv[l].is); }
    else if (ok) {
        ok = sl_station(&s_l, s_leaf[i], &o->station);
        char code[3];
        if (!o->station.place[0] && sl_code(&s_l, s_leaf[i], code)) memcpy(o->station.place, code, 3);
    }
    unlock();
    return ok;
}
int32_t browse_tap(uint32_t row)
{
    if (!s_lock) return -1;
    uint32_t i;
    lock();
    const int l = find_row(row, &i);
    if (l >= 0) {
        level_t *v = &s_lv[l];
        const bool close = v->open && same_area(&v->a[i], &v->is);
        const area_t is = v->a[i];
        close_from(l + 1);
        v->open = !close;
        v->is = is;
        s_gen++;
        if (!l) s_st = close ? ST_FINE : ST_ASKING;
        for (int k = 0; k < l; k++) i += (uint32_t)open_at(k) + 1;
    }
    unlock();
    if (l < 0) return -1;
    news();
    xTaskNotifyGive(s_task);
    return (int32_t)i;
}
int browse_open(area_t open[BROWSE_LEVELS])
{
    int n = 0;
    if (!s_lock) return 0;
    lock();
    for (; n < s_nby && s_lv[n].open; n++) open[n] = s_lv[n].is;
    unlock();
    return n;
}
bool browse_only(uint32_t row, sl_where_t *in, char *country, size_t cap)
{
    if (!s_lock) return false;
    uint32_t i;
    lock();
    const int l = find_row(row, &i);
    if (l >= 0) {
        where(in, l);
        for (int k = 0; k <= l; k++) {
            const area_t *a = k == l ? &s_lv[l].a[i] : &s_lv[k].is;
            if (s_by[k] == SL_COUNTRY) { memcpy(in->code, a->code, sizeof in->code); snprintf(country, cap, "%s", a->name); }
            else snprintf(s_by[k] == SL_STATE ? in->state : in->genre, sizeof in->state, "%s", a->name);
        }
    }
    unlock();
    return l >= 0;
}
void browse_want(int by)
{
    if (!s_lock || !s_task) return;
    lock();
    free(s_vals);
    s_vals = NULL;
    s_nvals = -1;
    const bool other = s_want != by;
    s_want = by;
    if (other && by >= 0) s_gen++;
    unlock();
    if (other && by >= 0) xTaskNotifyGive(s_task);
}
int browse_values(area_t *out, int max)
{
    if (!s_lock) return -1;
    lock();
    const int n = s_nvals > max ? max : s_nvals;
    if (n > 0) memcpy(out, s_vals, (size_t)n * sizeof *out);
    unlock();
    return n;
}
#ifdef TD_NET
#define NOT_HERE "There is no internet to get the stations from"
#else
#define NOT_HERE "That isn't on the memory stick yet, and there is no internet to get it from"
#endif
void browse_say(char *out, size_t cap)
{
    *out = 0;
    if (!s_lock) return;
    lock();
    const st_t st = s_on ? s_st : ST_FINE;
    const uint32_t n = s_from.what && !s_whole ? atomic_load(&s_l.n) : 0;
    const bool nothing = s_on && !under(-1), one = one_list();
    unlock();
    if (st == ST_ASKING && n) snprintf(out, cap, "Getting the stations: %u so far", (unsigned)n);
    else if (st == ST_ASKING) snprintf(out, cap, "Asking the station directory...");
    else if (st == ST_NO_ANSWER) snprintf(out, cap, "The station directory doesn't answer. It is asked again in a moment");
    else if (st == ST_OFFLINE) snprintf(out, cap, NOT_HERE);
    else if (st == ST_NO_ROOM) snprintf(out, cap, "There isn't enough memory for this list");
    else if (st == ST_CUT) snprintf(out, cap, "The list broke off after %u stations. %s to try again", (unsigned)n, one ? "Choose it once more" : "Close and open it");
    else if (nothing) snprintf(out, cap, "Nothing found");
}
#endif
