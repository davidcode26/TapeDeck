#include "work/listener.h"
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
#include <stdlib.h>

static const char *TAG = "listener";
#define MANY 500                                             /* so many new songs, and the tables take them in already */

static struct {
    bool     begun, filled, broken;
    uint32_t next;                                           /* library ids before this one are done */
    uint32_t files, added, removed;                          /* of the library, as the tables know it */
    uint32_t heard, fresh;
    int64_t  spent;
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
static void count(void) { const uint32_t n = library_files_between(0, l.next); s_done = n; s_all = n + library_files_between(l.next, LIB_NONE); s_listens = true; }

typedef struct { bool (*on)(void *); void *ctx; const songparts_model_t *m; bool stopped; } ear_t;
static bool tick(void *ctx, uint32_t permille) { (void)permille; const ear_t *e = ctx; return e->on(e->ctx); }
static bool hear(void *arg, const float *spectrum, float *vector)
{
    ear_t *e = arg;
    if (!e->on(e->ctx)) { e->stopped = true; return false; }
    return e->m->hear(e->m->arg, spectrum, vector);
}

static void give_up(void) { l.broken = true; s_listens = false; }
/* false: leave it for now */
static bool listen(uint32_t id, uint64_t file, uint32_t ms, ear_t *e)
{
    char path[256];
    if (!*library_path(id, path) || !(e->m = hearing_open())) { if (*path) give_up(); return false; }
    const int64_t t = esp_timer_get_time();
    songparts_t *s = NULL;
    const rn_result_t rc = render_sound(path, &s, tick, e);
    if (rc == RN_STOPPED) return true;
    uint8_t *rec = NULL;
    size_t size = 0;
    if (rc == RN_OK) {
        songparts_model_t m = *e->m;
        m.hear = hear;
        m.arg = e;
        rec = songparts_describe(s, &m, &size);
    }
    songparts_destroy(s);
    if (e->stopped) return true;
    if (rc == RN_OK && !rec) { ESP_LOGE(TAG, "the model doesn't work; not again before the next start"); give_up(); return false; }
    if (rec || rc == RN_ERR_CODEC || rc == RN_ERR_KIND) {    /* anything else may go better after the next start */
        if (sounds_add(file, ms, TAG_MODEL, rec, size)) { l.heard++; l.fresh++; l.spent += esp_timer_get_time() - t; }
        else ESP_LOGW(TAG, "%s: what it sounds like wasn't kept", path);
    }
    free(rec);
    l.next = id + 1;
    count();
    return true;
}

static void close_up(void)
{
    hearing_close();
    sounds_close();
    if (l.heard) ESP_LOGI(TAG, "%u songs listened to, %u ms each", (unsigned)l.heard, (unsigned)(l.spent / 1000 / l.heard));
    l.heard = 0;
    l.spent = 0;
}

bool listener_work(bool (*on)(void *), void *ctx)
{
    ear_t e = { .on = on, .ctx = ctx };
    lib_status_t st;
    library_status(&st);
    if (st.scanning) return false;
    if (!l.begun) { fits_init(TD_ROOT); l.begun = true; }

    const uint32_t files = library_files_between(0, LIB_NONE);
    const bool ready = !l.broken && hearing_ready();
    uint32_t id = LIB_NONE, ms;
    uint64_t file;
    const bool changed = files != l.files || st.added != l.added || st.removed != l.removed;
    if (ready && library_files_between(l.next, LIB_NONE)) {
        if (!sounds_open(TD_ROOT)) return false;
        for (int k = 0; (id = library_next_file(l.next, &file, &ms)) != LIB_NONE && sounds_has(file, ms, TAG_MODEL, NULL); k++) {
            if (k == 1024) return true;                      /* there may be a message */
            l.next = id + 1;
        }
        count();
        if (id != LIB_NONE && l.fresh < MANY && listen(id, file, ms, &e)) return true;
    }
    if (l.filled && !l.fresh && !changed) { close_up(); return false; }

    if (!sounds_open(TD_ROOT)) return false;
    const int64_t t = esp_timer_get_time();
    (void)t;                                                 /* where nothing is logged */
    const bool any = sounds_count() != 0;
    const bool ok = !any || fits_update(on, ctx);
    if (!ok && !on(ctx)) return true;                        /* begun again later */
    if (!ok) ESP_LOGW(TAG, "the tables of what fits couldn't be filled");
    else if (any) ESP_LOGI(TAG, "%u songs in the tables of what fits, after %d ms", (unsigned)fits_count(), (int)((esp_timer_get_time() - t) / 1000));
    l.filled = true;
    l.fresh = 0;
    l.files = files;
    l.added = st.added;
    l.removed = st.removed;
    if (id != LIB_NONE && ready && !l.broken) return true;   /* on with the next one */
    close_up();
    return false;
}
