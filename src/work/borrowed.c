#ifndef TD_NO_PRINTS
#include "work/borrowed.h"
#include "lib/library.h"
#include "lib/slicebook.h"
#include "rec/recorder.h"
#include "server/decks.h"
#include "work/hearing.h"
#include "work/render.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_random.h"
#include "esp_timer.h"
#include <stdio.h>
#include <stdlib.h>
#include <sys/stat.h>

static const char *TAG = "borrowed";
#define DIR      TD_ROOT "/.heard"
#define AGAIN_US (10 * 60 * 1000000ll)                       /* what didn't come is asked for again */

static struct { uint32_t next, left, there, added, removed, made; int64_t since; bool begun; } w;

typedef struct { bool (*on)(void *); void *ctx; } on_t;
static bool tick(void *ctx, uint32_t permille) { (void)permille; const on_t *o = ctx; return o->on(o->ctx); }
typedef struct { on_t on; bool stopped; } asks_t;
static bool go_on(void *ctx) { asks_t *a = ctx; if (!a->stopped) a->stopped = !hearing_ready() || !a->on.on(a->on.ctx); return !a->stopped; }
static uint8_t *big(size_t n) { return heap_caps_malloc(n, MALLOC_CAP_SPIRAM); }

static bool song(uint32_t id, uint64_t *file, uint32_t *ms) { return (library_lent(id) ? library_lent_next(id, file, ms) : library_next_file(id, file, ms)) == id && *file; }

bool borrowed_lacks(uint32_t id, borrowed_t *b)
{
    uint64_t file;
    uint32_t ms;
    *b = (borrowed_t){ 0 };
    return b->wanted = slicebook(SLICES_NARROW) && song(id, &file, &ms) && !slicebook_has(file, ms);
}

static bool room(borrowed_t *b)
{
    if (b->wanted) b->wanted = (b->narrow = big(SLICES_LONGEST * SLICE_NARROW)) && (b->wide = big(SLICES_LONGEST * SLICE_WIDE));
    return b->wanted;
}
/* one that can't be listened to has none, and that is written down, too: it isn't tried again */
static void made(borrowed_t *b, rn_result_t e, int blocks) { b->wanted = e == RN_OK || e == RN_ERR_CODEC || e == RN_ERR_KIND; b->blocks = e == RN_OK ? blocks : 0; }

rn_result_t borrowed_sound(const char *path, songparts_t **out, borrowed_t *b, rn_tick_t on, void *ctx)
{
    rn_slices_t s = { .cap = SLICES_LONGEST };
    if (!room(b)) return render_sound(path, out, NULL, on, ctx);
    s.narrow = b->narrow;
    s.wide = b->wide;
    const rn_result_t e = render_sound(path, out, &s, on, ctx);
    made(b, e, s.n);
    return e;
}

void borrowed_keep(uint32_t id, borrowed_t *b)
{
    uint64_t file;
    uint32_t ms;
    /* another deck may have sent them meanwhile */
    if (b->wanted && song(id, &file, &ms) && !slicebook_has(file, ms) && !slicebook_add(file, ms, b->narrow, b->wide, (uint32_t)b->blocks)) ESP_LOGW(TAG, "%u: the slices weren't kept", (unsigned)id);
    heap_caps_free(b->narrow);
    heap_caps_free(b->wide);
    *b = (borrowed_t){ 0 };
}

/* Each device begins somewhere else, and they meet: what one has made comes to the others with the slices */
static void begin(const lib_status_t *st)
{
    const uint32_t n = library_lent_count();
    uint32_t id;
    w.next = 0;
    for (uint32_t skip = n ? esp_random() % n : 0; skip && (id = library_lent_after(w.next)) != LIB_NONE; skip--) w.next = id + 1;
    w.left = n;
    w.there = decks_there();
    w.added = st->added;
    w.removed = st->removed;
    w.since = esp_timer_get_time();
    w.begun = true;
}

bool borrowed_work(bool (*on)(void *), void *ctx)
{
    lib_status_t st;
    library_status(&st);
    if (st.scanning || !decks_there() || !hearing_ready()) return false;
    if (!w.begun || w.there != decks_there() || w.added != st.added || w.removed != st.removed || esp_timer_get_time() - w.since > AGAIN_US) begin(&st);
    for (int k = 0; w.left; k++) {
        if (k == 256) return true;                           /* there may be a message */
        uint32_t id = library_lent_after(w.next);
        if (id == LIB_NONE && (id = library_lent_after(0)) == LIB_NONE) { w.left = 0; break; }
        borrowed_t b;
        w.next = id + 1;
        w.left--;
        if (!decks_here(id) || decks_makes(id) || !borrowed_lacks(id, &b)) continue;
        char path[DECKS_PATH];
        asks_t a = { { on, ctx }, false };
        mkdir(DIR, 0775);
        if (decks_borrow(id, DIR "/slices", path, go_on, &a)) {
            int n = 0;
            on_t o = { go_on, &a };
            if (room(&b)) { const rn_result_t e = render_slices(path, b.narrow, b.wide, SLICES_LONGEST, &n, tick, &o); made(&b, e, n); }
            remove(path);
            borrowed_keep(id, &b);
            w.made++;
        }
        if (a.stopped) { w.next = id; w.left++; }            /* begun again later */
        return true;
    }
    if (w.made) { slicebook_keep(); ESP_LOGI(TAG, "slices made of %u songs of other decks", (unsigned)w.made); w.made = 0; }
    return false;
}
#else
typedef int borrowed_not_built;
#endif
