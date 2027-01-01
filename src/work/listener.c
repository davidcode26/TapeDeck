#include "work/listener.h"
#include "lib/device.h"
#include "lib/fits.h"
#include "lib/library.h"
#include "lib/sounds.h"
#include "soundcategories/tags.h"
#include "rec/recorder.h"
#include "server/decks.h"
#include "work/borrowed.h"
#include "work/hearing.h"
#include "work/render.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/task.h"
#include <dirent.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

static const char *TAG = "listener";
#define MANY     500                                         /* so many new songs, and the tables take them in already */
#define LOOK_US  (10 * 60 * 1000000ll)                       /* what others send is looked at so often at most */

#define BORROWED TD_ROOT "/.heard"                           /* files of songs that another deck has, only while they are listened to */
#define STACK    (16 * 1024)
#ifndef WAIT_MS
#define WAIT_MS  20
#endif

#ifdef TD_HEAR_ALL                                           /* for a night of it: as if nobody had heard any song of the card, over and over; nothing is written down */
#define AROUND true
static bool heard_one(void) { static uint32_t n; if (++n % 10 == 0) ESP_LOGI(TAG, "heard %u songs", (unsigned)n); return true; }
#define sounds_has(...) false
#define sounds_add(...) heard_one()
#define library_lent_next(from, file, ms) ((void)(file), (void)(ms), LIB_NONE)
#else
#define AROUND false
#endif

typedef struct { uint64_t turn; uint32_t id; bool known; } todo_t;
typedef struct { uint32_t files, added, removed, lent; } lib_t;      /* another one, and the library has changed, or what other decks of the group have */
static struct {
    bool      begun, broken;
    todo_t   *todo;                                          /* the songs still to be listened to; those before at are done, or worked on */
    uint32_t  n, at;
    bool      listed, missed;                                /* missed: some couldn't be had, but perhaps later */
    lib_t     of;                                            /* what that list was made of */
    uint32_t  there;
    int64_t   made;
    bool      filled;
    lib_t     with;                                          /* and the tables; count: with so many records */
    uint32_t  count;
    int64_t   tabled;                                        /* when that was */
    uint32_t  arrivals;
    uint64_t  others;
    int64_t   looked;
    uint32_t  heard;
    int64_t   since;
} l;
static _Atomic uint32_t s_done, s_all;
static _Atomic uint32_t s_each;                              /* ms from one song that is done to the next, of late; 0: too few yet */
static struct { int64_t at; uint32_t n, sum; } s_pace;       /* at: when the last one was done, or the work began; 0: it rests */
static _Atomic bool s_listens, s_tabled;

/* Several songs at a time, each with a task of its own. All else is the workbench's: it hands out the songs, and writes down what they sound like */
typedef enum { FREE, BUSY, DONE } state_t;
typedef enum { KEEP, LATER, NO_MODEL } end_t;                /* KEEP: also that there is nothing to be heard. LATER: it may go better another time */
typedef struct {
    _Atomic int state;
    borrowed_t prints;                                       /* of a song that another deck has */
    TaskHandle_t task;
    uint32_t id;
    uint64_t song;
    const songparts_model_t *m;
    bool     first;                                          /* it plays */
    end_t    end;
    uint8_t *rec;
    size_t   size;
} ear_t;
static ear_t s_ear[HEARING_MOST];
static _Atomic int s_borrows;
#define OPENED 4
static _Atomic uint32_t s_want = LIB_NONE, s_firsts, s_asked[OPENED + LISTENER_ASKED];        /* asked: and 1; 0: none. The first few are those that were opened */

bool listener_count(uint32_t *done, uint32_t *all)
{
    *all = s_all;
    *done = s_done;
    if (*done > *all) *done = *all;
    return s_listens && *all;
}
#define PACE 8                                               /* songs: of fewer nothing is said, and a new one counts as much as one of so many */
uint32_t listener_eta(void) { const uint32_t all = s_all, done = s_done; return s_listens && all > done ? (uint32_t)((uint64_t)(all - done) * s_each / 1000) : 0; }
static void paced(uint32_t songs)                            /* so many are done now */
{
    const int64_t now = esp_timer_get_time();
    for (const uint32_t ms = (uint32_t)((now - s_pace.at) / 1000 / songs); songs--;) {
        if (s_pace.n < PACE) { s_pace.sum += ms; s_pace.n++; } else s_pace.sum += ms - s_pace.sum / PACE;
    }
    s_pace.at = now;
    if (s_pace.n == PACE) s_each = s_pace.sum / PACE ? s_pace.sum / PACE : 1;
}
static bool same(lib_t a, lib_t b) { return a.files == b.files && a.added == b.added && a.removed == b.removed && a.lent == b.lent; }
/* How many songs other decks of the group have: they are in the tables of what fits, too */
static uint32_t lent_songs(void)
{
    uint32_t n = 0, ms;
    uint64_t file;
    for (uint32_t id = 0; (id = library_lent_next(id, &file, &ms)) != LIB_NONE; id++) n++;
    return n;
}
static int  busy(void) { int n = 0; for (int i = 0; i < HEARING_MOST; i++) n += s_ear[i].state != FREE; return n; }
static void count(void) { s_done = s_all - (l.n - l.at) - (uint32_t)busy(); }

/* Each song has the devices that listen in an order of its own, which all of them work out alike from the IDs of the song and of the devices. A device
 * first does the songs that have it in front, then those that have it second, and so on. So what a slow one, or one that isn't there, leaves is shared
 * out among the others as well. They begin with those that it reaches last, so hardly any song is listened to twice */
static uint64_t mix(uint64_t x) { x = (x ^ x >> 30) * 0xbf58476d1ce4e5b9u; x = (x ^ x >> 27) * 0x94d049bb133111ebu; return x ^ x >> 31; }
static uint64_t turn(uint64_t song, const uint64_t *who, int n, int me)
{
    const uint64_t mine = mix(song ^ who[me]);
    uint64_t most = 0, before = 0;
    for (int i = 0; i < n; i++) { const uint64_t m = mix(song ^ who[i]); if (m > most) most = m; before += m > mine; }
    return before << 56 | (before ? most : ~most) >> 8;
}
static int by_turn(const void *a, const void *b) { const uint64_t x = ((const todo_t *)a)->turn, y = ((const todo_t *)b)->turn; return x != y ? (x > y) - (x < y) : (((const todo_t *)a)->id > ((const todo_t *)b)->id) - (((const todo_t *)a)->id < ((const todo_t *)b)->id); }

/* What is still to be listened to: the songs of the card, and those of a deck that is there now. A song that is on both is taken from the card, whose
 * IDs are smaller. false: no memory, or stopped */
static bool list(lib_t now, bool (*on)(void *), void *ctx)
{
    uint32_t cap = now.files + 1024, n = 0, id, ms;
    todo_t *todo = malloc(cap * sizeof *todo);
    uint64_t file, who[SOUNDS_DEVICES];
    int me = 0;
    const int devices = sounds_devices(who, &me);
    bool missed = false;
    l.there = decks_there();
    for (int lent = 0; lent < 2; lent++)
        for (uint32_t from = 0; todo && (id = lent ? library_lent_next(from, &file, &ms) : library_next_file(from, &file, &ms)) != LIB_NONE; from = id + 1) {
            if (n % 256 == 0 && !on(ctx)) { free(todo); return false; }
            const uint64_t song = library_song_key(id);
            if (!song) continue;
            const bool known = sounds_has(song, TAG_MODEL, NULL);
            if (lent && !known && !decks_here(id)) { missed = true; continue; }
            if (n == cap) {
                todo_t *more = realloc(todo, (cap *= 2) * sizeof *todo);
                if (!more) { free(todo); return false; }
                todo = more;
            }
            todo[n++] = (todo_t){ turn(song, who, devices, me), id, known };
        }
    if (!todo) return false;
    qsort(todo, n, sizeof *todo, by_turn);
    uint32_t all = 0, left = 0;
    uint64_t before = 0;
    for (uint32_t i = 0; i < n; i++) {
        const todo_t t = todo[i];
        const bool again = i && t.turn == before;            /* the same song in another file */
        before = t.turn;
        if (again) continue;
        all++;
        if (!t.known) todo[left++] = t;
    }
    free(l.todo);
    l.todo = todo;
    l.n = left;
    l.at = 0;
    l.of = now;
    l.made = esp_timer_get_time();
    l.missed = missed;
    l.listed = true;
    s_all = all;
    count();
    s_listens = true;
    return true;
}

/* ---- one song, in a task of its own ---- */
static bool tick(void *ctx, uint32_t permille) { (void)ctx; (void)permille; return true; }
static bool go_on(void *arg) { return ((ear_t *)arg)->first ? hearing_may() : hearing_ready(); }
static bool borrow(ear_t *e, char path[DECKS_PATH])
{
    char to[DECKS_PATH];
    snprintf(to, sizeof to, BORROWED "/%d", (int)(e - s_ear));
    while (atomic_fetch_add(&s_borrows, 1) >= DECKS_BORROW) { atomic_fetch_sub(&s_borrows, 1); vTaskDelay(pdMS_TO_TICKS(WAIT_MS)); }
    const bool ok = decks_borrow(e->id, to, path, go_on, e);
    atomic_fetch_sub(&s_borrows, 1);
    return ok;
}
static bool always(void *ctx) { (void)ctx; return true; }
static void listen(ear_t *e)
{
    char path[LIB_PATH_MAX];
    const bool lent = library_lent(e->id);
    e->rec = NULL;
    e->size = 0;
    e->end = LATER;
    if (lent ? !borrow(e, path) : !*library_path(e->id, path)) { e->prints.print = e->prints.slices = false; return; }
    songparts_t *s = NULL;
    const rn_result_t rc = render_sound(path, &s, tick, NULL);
    if (lent) { borrowed_make(path, &e->prints, always, NULL); remove(path); }
    if (rc == RN_OK) e->rec = songparts_describe(s, e->m, &e->size);
    songparts_destroy(s);
    if (rc == RN_OK) e->end = e->rec ? KEEP : NO_MODEL;
    else if (rc == RN_ERR_CODEC || rc == RN_ERR_KIND) e->end = KEEP;
}
static void ear_task(void *arg)
{
    ear_t *e = arg;
    for (;;) {
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
        if (e->state != BUSY) continue;
        listen(e);
        e->state = DONE;
    }
}

/* ---- the workbench's part ---- */
static void give_up(void) { l.broken = true; s_listens = false; }
static void collect(void)                                    /* sounds are open */
{
    uint32_t kept = 0;
    for (int i = 0; i < HEARING_MOST; i++) {
        ear_t *e = &s_ear[i];
        if (e->state != DONE) continue;
        if (e->end == NO_MODEL && !l.broken) { ESP_LOGE(TAG, "the model doesn't work; not again before the next start"); give_up(); }
        else if (e->end == LATER) l.missed = true;
        else if (e->end == KEEP) {
            if (sounds_add(e->song, 0, TAG_MODEL, e->rec, e->size)) l.heard++, kept++;
            else ESP_LOGW(TAG, "%u: what it sounds like wasn't kept", (unsigned)e->id);
        }
        borrowed_keep(e->id, &e->prints);
        if (e->first) s_firsts++;
        e->first = false;
        free(e->rec);
        e->rec = NULL;
        e->state = FREE;
    }
    if (kept && s_pace.at) paced(kept);
    if (!busy()) s_pace.at = 0;                              /* what comes before the next one begins isn't its time */
    count();
}
/* false: no memory for its task */
static bool start(ear_t *e, uint32_t id, uint64_t song, bool first)
{
    if (!e->task && xTaskCreatePinnedToCoreWithCaps(ear_task, "ear_song", STACK, e, 1, &e->task, 1, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) != pdPASS) { e->task = NULL; return false; }
    if (!l.since) l.since = esp_timer_get_time();
    if (!s_pace.at) s_pace.at = esp_timer_get_time();
    e->id = id;
    e->song = song;
    e->first = first;
    borrowed_lacks(id, &e->prints);
    e->state = BUSY;
    xTaskNotifyGive(e->task);
    return true;
}
/* false: enough for now, there may be a message */
static bool hand_out(void)
{
    const int most = hearing_at_once();
    int looked = 0;
    for (int i = 0; i < most && i < HEARING_MOST; i++) {
        ear_t *e = &s_ear[i];
        for (; e->state == FREE && l.at < l.n; l.at++) {
            const uint32_t id = l.todo[l.at].id;
            const uint64_t song = library_song_key(id);
            bool skip = !song || sounds_has(song, TAG_MODEL, NULL);              /* it is gone, or somebody else has listened to it */
            for (int k = 0; k < HEARING_MOST; k++) skip |= s_ear[k].state != FREE && s_ear[k].song == song;
            if (!skip && library_lent(id) && !decks_here(id)) skip = l.missed = true;
            if (skip) { if (++looked == 1024) { count(); return false; } continue; }
            if (!(e->m = hearing_open())) { give_up(); return true; }
            if (!start(e, id, song, false)) return true;
        }
    }
    count();
    return true;
}

static void close_up(void)
{
    hearing_close();
    sounds_close();
    if (l.heard) ESP_LOGI(TAG, "%u songs listened to, %u ms each", (unsigned)l.heard, (unsigned)((esp_timer_get_time() - l.since) / 1000 / l.heard));
    l.heard = 0;
    l.since = 0;
}

static void begin(void)
{
    char p[200];
    if (device_dir(TD_ROOT, p, sizeof p - 12)) { strcat(p, "/sounds.bin"); remove(p); }       /* of the first day, 2026-12-26: under IDs that no other device knows */
    mkdir(BORROWED, 0775);
    for (bool any = true; any;) {                            /* of the last time; one by one, as a folder that changes while it is read may leave some out */
        DIR *d = opendir(BORROWED);
        p[0] = 0;
        for (struct dirent *e; d && !p[0] && (e = readdir(d));) if (strcmp(e->d_name, ".") && strcmp(e->d_name, "..")) snprintf(p, sizeof p, BORROWED "/%.60s", e->d_name);
        if (d) closedir(d);
        any = p[0] && remove(p) == 0;
    }
    l.begun = true;
}

void listener_want(uint32_t id) { s_want = id; }
uint32_t listener_firsts(void) { return s_firsts; }
bool listener_ask(const uint32_t *id, uint32_t n)
{
    for (uint32_t i = 0; i < LISTENER_ASKED; i++) s_asked[OPENED + i] = i < n ? id[i] + 1 : 0;
    return hearing_may();
}
uint32_t listener_left(void)
{
    uint32_t n = 0;
    for (int i = 0; i < LISTENER_ASKED; i++) n += s_asked[OPENED + i] != 0;
    for (int i = 0; i < HEARING_MOST; i++) n += s_ear[i].state != FREE && s_ear[i].first;
    return n;
}
bool listener_open(uint32_t id)
{
    int at = 0;
    while (at < OPENED - 1 && s_asked[at] && s_asked[at] != id + 1) at++;
    for (; at; at--) s_asked[at] = s_asked[at - 1];
    s_asked[0] = id + 1;
    return hearing_may();
}
bool listener_waits(uint32_t id)
{
    for (int i = 0; i < OPENED; i++) if (s_asked[i] == id + 1) return true;
    const uint64_t song = library_song_key(id);
    for (int i = 0; i < HEARING_MOST; i++) if (s_ear[i].state != FREE && s_ear[i].first && s_ear[i].song == song) return true;
    return false;
}
/* the next one of them: what plays, then those that were asked for. LIB_NONE: there is none */
static uint32_t next_first(int *at)
{
    const uint32_t id = s_want;
    *at = -1;
    if (id != LIB_NONE) return id;
    for (int i = 0; i < OPENED + LISTENER_ASKED; i++) { const uint32_t a = s_asked[i]; if (a) { *at = i; return a - 1; } }
    return LIB_NONE;
}
bool listener_first(bool (*on)(void *), void *ctx)
{
    int at;
    ear_t *mine = NULL;
    for (int i = 0; i < HEARING_MOST; i++) if (s_ear[i].state != FREE && s_ear[i].first) mine = &s_ear[i];
    if (!mine && (next_first(&at) == LIB_NONE || l.broken || !hearing_may())) return false;
    lib_status_t st;
    library_status(&st);
    if (st.scanning) return false;
    if (!l.begun) begin();
    if (!sounds_open(TD_ROOT)) return false;
    collect();
    if (mine && mine->state == FREE) mine = NULL;
    while (!mine) {
        uint32_t id = next_first(&at);
        if (id == LIB_NONE) return false;
        const uint64_t song = library_song_key(id);
        const bool skip = !song || library_scape(id) || sounds_has(song, TAG_MODEL, NULL) || (library_lent(id) && !decks_here(id));
        for (int i = 0; !skip && i < HEARING_MOST; i++) if (s_ear[i].state != FREE && s_ear[i].song == song) mine = &s_ear[i];
        for (int i = 0; !skip && !mine && i < HEARING_MOST; i++) {               /* beside those that are being listened to, if need be */
            if (s_ear[i].state != FREE) continue;
            if (!(s_ear[i].m = hearing_open())) { give_up(); return false; }
            if (start(&s_ear[i], id, song, true)) mine = &s_ear[i];
        }
        if (!skip && !mine) return false;                    /* no room: again when one is done */
        if (mine) mine->first = true;
        uint32_t was = at < 0 ? id : id + 1;                 /* once: what can't be read now has its turn with the others */
        if (at < 0) atomic_compare_exchange_strong(&s_want, &was, LIB_NONE); else atomic_compare_exchange_strong(&s_asked[at], &was, 0);
        if (skip && at >= 0 && at < OPENED) s_firsts++;      /* there is nothing to wait for */
    }
    for (int i = 0; i < 1000 / WAIT_MS && mine->state == BUSY && on(ctx); i++) vTaskDelay(pdMS_TO_TICKS(WAIT_MS));
    collect();
    return true;
}

/* What others heard is read again, now and then */
static void others(void)
{
    const int64_t t = esp_timer_get_time();
    const uint32_t came = sounds_arrivals();
    if (came == l.arrivals || (l.looked && t - l.looked <= LOOK_US)) return;
    const uint64_t of = sounds_others(TD_ROOT);
    l.arrivals = came;
    l.looked = t;
    if (of != l.others) { l.others = of; sounds_close(); l.listed = l.filled = false; }
}
/* The tables of what fits, up to date; sounds are open. false: stopped, begun again later */
static bool fill(lib_t now, bool (*on)(void *), void *ctx)
{
    const int64_t t = esp_timer_get_time();
    const bool any = sounds_count() != 0;
    const bool ok = !any || fits_update(on, ctx);
    if (!ok && !on(ctx)) return false;
    if (!ok) ESP_LOGW(TAG, "the tables of what fits couldn't be filled");
    else if (any) ESP_LOGI(TAG, "%u songs in the tables of what fits, after %d ms", (unsigned)fits_count(), (int)((esp_timer_get_time() - t) / 1000));
    l.filled = true;
    l.with = now;
    l.count = sounds_count();
    l.tabled = t;
    s_tabled = true;
    return true;
}
bool listener_tabled(void) { return s_tabled; }
bool listener_tables(bool (*on)(void *), void *ctx)
{
    lib_status_t st;
    library_status(&st);
    /* Until the other decks' songs are in the library their rows would be thrown out of fits.grid, and all 8 MB of it written again a moment later, at each start */
    if (st.scanning || !decks_ready()) return false;
    if (!l.begun) begin();
    others();
    const lib_t now = { library_files_between(0, LIB_NONE), st.added, st.removed, lent_songs() };
    if (l.filled && sounds_count() < l.count + MANY && (same(l.with, now) || esp_timer_get_time() - l.tabled <= LOOK_US)) return false;
    if (!sounds_open(TD_ROOT)) return false;
    if (!fill(now, on, ctx)) return true;
    if (!busy()) close_up();                                 /* the prints may take hours now */
    return false;
}

bool listener_work(bool (*on)(void *), void *ctx)
{
    lib_status_t st;
    library_status(&st);
    if (st.scanning || !decks_ready()) return false;
    if (!l.begun) begin();

    const lib_t now = { library_files_between(0, LIB_NONE), st.added, st.removed, lent_songs() };
    const bool ready = !l.broken && hearing_ready();
    others();
    if (l.listed && l.at == l.n && (AROUND || !same(l.of, now) || l.there != decks_there() || (l.missed && esp_timer_get_time() - l.made > LOOK_US))) l.listed = false;
    const bool more = ready && (!l.listed || l.at < l.n);
    if (!more && !busy() && l.filled && same(l.with, now) && (!l.heard || sounds_count() == l.count)) { close_up(); return false; }

    if (!sounds_open(TD_ROOT)) return false;
    collect();
    if (more && !l.broken) {
        if (!l.listed && !list(now, on, ctx)) return !on(ctx);
        if (sounds_count() < l.count + MANY && !hand_out()) return true;
    }
    for (int i = 0; busy(); i++) {                           /* until one is done, or there is a message; the songs go on meanwhile */
        bool done = i == 1000 / WAIT_MS || !on(ctx);
        for (int k = 0; k < HEARING_MOST; k++) done |= s_ear[k].state == DONE;
        if (done) break;
        vTaskDelay(pdMS_TO_TICKS(WAIT_MS));
    }
    if (busy() && sounds_count() < l.count + MANY) return true;

    if (!fill(now, on, ctx)) return true;
    if (busy() || (ready && !l.broken && l.listed && l.at < l.n)) return true;               /* on with the next ones */
    close_up();
    return false;
}
