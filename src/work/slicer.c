#include "work/slicer.h"
#include "lib/library.h"
#include "lib/slicebook.h"
#include "rec/recorder.h"
#include "server/decks.h"
#include "work/render.h"
#include "work/listener.h"
#include "lib/sounds.h"
#include "esp_log.h"
#include "esp_timer.h"
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static const char *TAG = "slicer";
/* next: library ids before this one are done. left: some of them are the listener's (listener_will); arrivals: as of when they were gone through. If
 * another device has listened to one of them meanwhile, it is this one's after all */
static struct { bool tried, open, tidied, left; uint32_t next, made, arrivals; } p;

/* The prints before the slices, 11 KB a song, and the slices' own file before lib/slicebook.h: nobody reads them any more */
static void old_ones(void)
{
    static const char *const names[] = { "Tables/prints.tbl", "Tables/prints.tbl.tmp", "Tables/list.tbl", "Tables/list.tbl.tmp", "Tables/rough.tbl", "Tables/thin.tbl", "slices.bin" };
    char path[220];
    for (size_t i = 0; i < sizeof names / sizeof *names; i++) { snprintf(path, sizeof path, "%s/%s", TD_ROOT, names[i]); if (!remove(path)) ESP_LOGI(TAG, "%s is gone: nothing needs it any more", names[i]); }
}
static bool opened(void)
{
    if (!p.tried) { p.tried = true; p.open = slicebook_open(TD_ROOT); if (!p.open) ESP_LOGE(TAG, "no slices: out of memory, or the card can't be written to"); else old_ones(); }
    return p.open;
}
static void wanted(void *ctx, const uint64_t *file, uint32_t n, bool *yes)
{
    (void)ctx;
    uint32_t *id = malloc(n * sizeof *id);
    if (id) library_of_files(file, n, id);
    for (uint32_t i = 0; i < n; i++) yes[i] = !id || id[i] != LIB_NONE;      /* not known: it stays */
    free(id);
}
/* Only once everything is known: this runs before the first scan, and before the lists of the other decks are read */
static void tidy(bool whole, bool (*on)(void *), void *ctx)
{
    if (p.tidied || !whole || !decks_ready()) return;
    book_tidy(slicebook(), wanted, on, ctx);
    p.tidied = true;
}

#ifdef TD_NO_PRINTS                                          /* makes none: it keeps those of others, and passes them on (server/decks.c) */
bool slicer_count(uint32_t *done, uint32_t *all) { *done = *all = 0; return false; }
bool slicer_work(bool (*on)(void *), void *ctx)
{
    lib_status_t st;
    library_status(&st);
    if (!st.scanning && opened()) tidy(st.whole, on, ctx);
    return false;
}
#else
#define LONG SLICES_LONGEST
static _Atomic uint32_t s_done, s_ready;                     /* ready: of those that are being made together, the finished ones */
bool slicer_count(uint32_t *done, uint32_t *all) { *done = s_done + s_ready; *all = library_files_between(0, LIB_NONE); if (*done > *all) *done = *all; return *all != 0; }

/* Songs made at once, each by a task of its own: the workbench's task waits for them, and goes on asking whether it may */
#ifndef TD_APP                                               /* a board: one, by the workbench's task itself */
#define HANDS 1
#else
#include <pthread.h>
#ifdef __APPLE__
#include <pthread/qos.h>
#include <TargetConditionals.h>
#if TARGET_OS_IPHONE
bool ios_on_screen(void);                                    /* ios/import.m */
#endif
#endif
#include <unistd.h>
#define HANDS 8
#endif
typedef struct { char path[LIB_PATH_MAX]; uint64_t file; uint32_t ms, id; uint8_t *a; int n; rn_result_t e; _Atomic bool done; bool busy;
#ifdef TD_APP
    bool runs; pthread_t task;
#endif
} hand_t;
#define AT_ONCE 64
static hand_t s_hand[HANDS];
static _Atomic bool s_stop;
static _Atomic uint32_t s_made, s_ms, s_at_once;
#ifndef TD_APP
typedef struct { bool (*on)(void *); void *ctx; } on_t;
static bool tick(void *ctx, uint32_t permille) { (void)permille; const on_t *o = ctx; return o->on(o->ctx); }
#endif
static bool hand_tick(void *ctx, uint32_t permille) { (void)ctx; (void)permille; return !s_stop; }
static void *hand_run(void *arg) { hand_t *h = arg; h->e = render_slices(h->path, h->a, LONG, &h->n, hand_tick, NULL); h->done = true; return NULL; }
#ifdef TD_APP
static bool hand_start(hand_t *h)
{
    /* at the workbench's own rank a phone keeps them to its small cores. While the app is on the screen they get a rank that
     * lends them the fast ones as well; out of sight it is work in the background, as on a computer */
    pthread_attr_t at;
    pthread_attr_init(&at);
    pthread_attr_setstacksize(&at, 1 << 20);
#ifdef __APPLE__
#if TARGET_OS_IPHONE
    pthread_attr_set_qos_class_np(&at, ios_on_screen() ? QOS_CLASS_USER_INITIATED : QOS_CLASS_UTILITY, 0);
#else
    pthread_attr_set_qos_class_np(&at, QOS_CLASS_UTILITY, 0);
#endif
#endif
    h->runs = !pthread_create(&h->task, &at, hand_run, h);
    pthread_attr_destroy(&at);
    return h->runs;
}
#endif
static int hands(void)
{
#ifndef TD_APP
    return 1;
#else
    const long n = sysconf(_SC_NPROCESSORS_ONLN);            /* all of them: the screen and the music go before these */
    return n < 1 ? 1 : n > HANDS ? HANDS : (int)n;
#endif
}
bool slicer_speed(uint32_t *songs, uint32_t *ms, int percent[4])
{
    uint64_t us[3];
    render_slices_took(us);
    *songs = s_made; *ms = s_ms; percent[3] = (int)s_at_once;
    if (!*songs || !us[0]) return false;
    percent[1] = (int)(us[1] * 100 / us[0]); percent[2] = (int)(us[2] * 100 / us[0]); percent[0] = 100 - percent[1] - percent[2];
    return true;
}

bool slicer_work(bool (*on_fn)(void *), void *ctx)
{
    lib_status_t st;
    uint64_t file;
    uint32_t ms, id;
    library_status(&st);
    if (st.scanning) return false;
    if (!opened()) return false;
    for (int k = 0; (id = library_next_file(p.next, &file, &ms)) != LIB_NONE; k++) {
        if (k == 256) return true;
        if (!slicebook_has(file, ms)) { if (!listener_will(id)) break; p.left = true; }
        p.next = id + 1;
    }
    s_done = library_files_between(0, id == LIB_NONE ? id : p.next);
    if (id == LIB_NONE) {
        slicebook_keep();
        if (p.made) { ESP_LOGI(TAG, "all done: %u songs made now, %u in all", (unsigned)p.made, (unsigned)book_count(slicebook())); p.made = 0; }
        tidy(st.whole, on_fn, ctx);
        const uint32_t came = sounds_arrivals();
        if (p.left && came != p.arrivals) { p.left = false; p.next = 0; }
        p.arrivals = came;
        return false;
    }
    /* That one, and the next ones that have none: as many at once as there are cores, and each that is done makes room for the next one. Not in
     * groups that wait for the slowest: a phone has fast cores and slow ones. AT_ONCE of them, then the workbench looks around */
    const int most = hands();
    const int64_t t0 = esp_timer_get_time();
    uint32_t from = id, begun = 0, looked = 0, wrote = 0, first_bad = LIB_NONE;      /* all before `from` is done, but for first_bad and those after it */
    int runs = 0;
    bool kept = true, more = true;
    s_stop = false;
#ifndef TD_APP
    on_t on = { on_fn, ctx };
#else
    s_at_once = 0;
#endif
    for (;;) {
        for (int i = 0; i < most && more && !s_stop; i++) {
            hand_t *h = &s_hand[i];
            if (h->busy) continue;
            for (; (more = begun < AT_ONCE && looked < 8 * AT_ONCE && (id = library_next_file(from, &file, &ms)) != LIB_NONE); from = id + 1, looked++)
                if (!slicebook_has(file, ms) && !listener_will(id)) break;
            if (!more) break;
            if (!h->a) h->a = malloc(LONG * SLICE_NARROW);
            if (!h->a || !*library_path(id, h->path)) { more = false; break; }
            from = id + 1;
            h->file = file; h->ms = ms; h->id = id; h->n = 0; h->done = false;
            begun++;
#ifndef TD_APP
            (void)hand_run;
            h->e = render_slices(h->path, h->a, LONG, &h->n, tick, &on);
            h->done = true;
#else
            if (!hand_start(h)) { h->e = RN_ERR_MEM; h->runs = false; h->done = true; }
#endif
            h->busy = true;
            runs++;
        }
#ifdef TD_APP
        if ((uint32_t)runs > s_at_once) s_at_once = (uint32_t)runs;
#endif
        if (!runs) break;
        bool any = false;
        for (int i = 0; i < most; i++) {
            hand_t *h = &s_hand[i];
            if (!h->busy || !h->done) continue;
#ifdef TD_APP
            if (h->runs) pthread_join(h->task, NULL);
#endif
            any = true;
            h->busy = false;
            runs--;
            const bool never = h->e == RN_ERR_CODEC || h->e == RN_ERR_KIND;      /* it can't be listened to, and that is written down, too */
            if (kept && (h->e == RN_OK || never)) kept = slicebook_add(h->file, h->ms, h->a, never ? 0 : (uint32_t)h->n);
            if (!kept || (h->e != RN_OK && !never)) {        /* it may go better later */
                if (h->id < first_bad) first_bad = h->id;
                if (!kept && !s_stop) { ESP_LOGE(TAG, "%s: the slices weren't kept", h->path); s_stop = true; }
                continue;
            }
            s_ready = ++wrote;
            if (++p.made % 50 == 0) ESP_LOGI(TAG, "%u songs made now, %u in all; at library id %u", (unsigned)p.made, (unsigned)book_count(slicebook()), (unsigned)h->id);
        }
        if (!on_fn(ctx)) s_stop = true;                      /* they leave their songs, which are begun again later */
#ifdef TD_APP
        if (!any) usleep(20000);
#else
        (void)any;
#endif
    }
    p.next = first_bad == LIB_NONE ? from : first_bad;
    if (first_bad != LIB_NONE && !wrote && !s_stop) p.next = first_bad + 1;      /* not over and over again: after the next start */
    s_ready = 0;
    s_done = library_files_between(0, p.next);
    if (wrote) { s_made += wrote; s_ms += (uint32_t)((esp_timer_get_time() - t0) / 1000); }
    return kept && begun;
}
#endif
