#include "work/listener.h"
#include "lib/device.h"
#include "lib/fits.h"
#include "lib/library.h"
#include "lib/sounds.h"
#include "lib/tags.h"
#include "rec/recorder.h"
#include "work/hearing.h"
#include "work/render.h"
#include "esp_log.h"
#include "esp_timer.h"
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const char *TAG = "listener";
#define MANY     500                                         /* so many new songs, and the tables take them in already */
#define LOOK_US  (10 * 60 * 1000000ll)                       /* what others send is looked at so often at most */

typedef struct { uint64_t turn; uint32_t id; } todo_t;
typedef struct { uint32_t files, added, removed; } lib_t;    /* another one, and the library has changed */
static struct {
    bool      begun, broken;
    todo_t   *todo;                                          /* the songs still to be listened to; those before at are done */
    uint32_t  n, at;
    bool      listed;
    lib_t     of;                                            /* what that list was made of */
    bool      filled;
    lib_t     with;                                          /* and the tables; count: with so many records */
    uint32_t  count;
    uint32_t  arrivals;
    uint64_t  others;
    int64_t   looked;
    uint32_t  heard;
    int64_t   spent;
} l;
static _Atomic uint32_t s_done, s_all;
static _Atomic bool s_listens;

bool listener_count(uint32_t *done, uint32_t *all)
{
    *all = s_all;
    *done = s_done;
    if (*done > *all) *done = *all;
    return s_listens && *all;
}
static bool same(lib_t a, lib_t b) { return a.files == b.files && a.added == b.added && a.removed == b.removed; }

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
static int by_turn(const void *a, const void *b) { const uint64_t x = ((const todo_t *)a)->turn, y = ((const todo_t *)b)->turn; return (x > y) - (x < y); }

/* What is still to be listened to. false: no memory, or stopped */
static bool list(lib_t now, bool (*on)(void *), void *ctx)
{
    todo_t *todo = malloc((now.files + 1) * sizeof *todo);
    uint32_t n = 0, all = 0, id, ms;
    uint64_t file, who[SOUNDS_DEVICES];
    int me = 0;
    const int devices = sounds_devices(who, &me);
    if (!todo) return false;
    for (uint32_t from = 0; n < now.files && (id = library_next_file(from, &file, &ms)) != LIB_NONE; from = id + 1) {
        const uint64_t song = library_song_key(id);
        if (++all % 256 == 0 && !on(ctx)) { free(todo); return false; }
        if (song && !sounds_has(song, TAG_MODEL, NULL)) todo[n++] = (todo_t){ turn(song, who, devices, me), id };
    }
    qsort(todo, n, sizeof *todo, by_turn);
    free(l.todo);
    l.todo = todo;
    l.n = n;
    l.at = 0;
    l.of = now;
    l.listed = true;
    s_all = all;
    s_done = all - n;
    s_listens = true;
    return true;
}
static void next(void) { l.at++; s_done = s_all - (l.n - l.at); }

typedef struct { bool (*on)(void *); void *ctx; const songparts_model_t *m; bool stopped; } ear_t;
static bool tick(void *ctx, uint32_t permille) { (void)permille; const ear_t *e = ctx; return e->on(e->ctx); }
static bool hear(void *arg, const float *spectrum, float *vector)
{
    ear_t *e = arg;
    if (!e->on(e->ctx)) { e->stopped = true; return false; }
    return e->m->hear(e->m->arg, spectrum, vector);
}

static void give_up(void) { l.broken = true; s_listens = false; }
static void listen(uint32_t id, uint64_t song, ear_t *e)
{
    char path[256];
    if (!*library_path(id, path)) { next(); return; }        /* it was deleted meanwhile */
    if (!(e->m = hearing_open())) { give_up(); return; }
    const int64_t t = esp_timer_get_time();
    songparts_t *s = NULL;
    const rn_result_t rc = render_sound(path, &s, tick, e);
    if (rc == RN_STOPPED) return;
    uint8_t *rec = NULL;
    size_t size = 0;
    if (rc == RN_OK) {
        songparts_model_t m = *e->m;
        m.hear = hear;
        m.arg = e;
        rec = songparts_describe(s, &m, &size);
    }
    songparts_destroy(s);
    if (e->stopped) { free(rec); return; }
    if (rc == RN_OK && !rec) { ESP_LOGE(TAG, "the model doesn't work; not again before the next start"); give_up(); return; }
    if (rec || rc == RN_ERR_CODEC || rc == RN_ERR_KIND) {    /* anything else may go better another time */
        if (sounds_add(song, 0, TAG_MODEL, rec, size)) { l.heard++; l.spent += esp_timer_get_time() - t; }
        else ESP_LOGW(TAG, "%s: what it sounds like wasn't kept", path);
    }
    free(rec);
    next();
}

static void close_up(void)
{
    hearing_close();
    sounds_close();
    if (l.heard) ESP_LOGI(TAG, "%u songs listened to, %u ms each", (unsigned)l.heard, (unsigned)(l.spent / 1000 / l.heard));
    l.heard = 0;
    l.spent = 0;
}

static void begin(void)
{
    char p[200];
    fits_init(TD_ROOT);
    if (device_dir(TD_ROOT, p, sizeof p - 12)) { strcat(p, "/sounds.bin"); remove(p); }       /* of the first day, 2026-12-26: under IDs that no other device knows */
    l.begun = true;
}

bool listener_work(bool (*on)(void *), void *ctx)
{
    ear_t e = { .on = on, .ctx = ctx };
    lib_status_t st;
    library_status(&st);
    if (st.scanning) return false;
    if (!l.begun) begin();

    const lib_t now = { library_files_between(0, LIB_NONE), st.added, st.removed };
    const bool ready = !l.broken && hearing_ready();
    const uint32_t came = sounds_arrivals();
    if (came != l.arrivals && (!l.looked || esp_timer_get_time() - l.looked > LOOK_US)) {
        const uint64_t others = sounds_others(TD_ROOT);
        l.arrivals = came;
        l.looked = esp_timer_get_time();
        if (others != l.others) { l.others = others; sounds_close(); l.listed = l.filled = false; }        /* read again, with theirs */
    }
    const bool more = ready && (!l.listed || l.at < l.n || !same(l.of, now));
    if (!more && l.filled && same(l.with, now) && (!l.heard || sounds_count() == l.count)) { close_up(); return false; }

    if (!sounds_open(TD_ROOT)) return false;
    if (more) {
        if ((!l.listed || l.at == l.n) && !list(now, on, ctx)) return !on(ctx);
        for (int k = 0; l.at < l.n; k++) {
            const uint64_t song = library_song_key(l.todo[l.at].id);
            if (song && !sounds_has(song, TAG_MODEL, NULL)) break;
            if (k == 1024) return true;                      /* there may be a message */
            next();                                          /* it is gone, or another file of it was listened to */
        }
        if (l.at < l.n && sounds_count() < l.count + MANY) { listen(l.todo[l.at].id, library_song_key(l.todo[l.at].id), &e); return true; }
    }

    const int64_t t = esp_timer_get_time();
    (void)t;                                                 /* where nothing is logged */
    const bool any = sounds_count() != 0;
    const bool ok = !any || fits_update(on, ctx);
    if (!ok && !on(ctx)) return true;                        /* begun again later */
    if (!ok) ESP_LOGW(TAG, "the tables of what fits couldn't be filled");
    else if (any) ESP_LOGI(TAG, "%u songs in the tables of what fits, after %d ms", (unsigned)fits_count(), (int)((esp_timer_get_time() - t) / 1000));
    l.filled = true;
    l.with = now;
    l.count = sounds_count();
    if (ready && l.listed && l.at < l.n) return true;        /* on with the next one */
    close_up();
    return false;
}
