#ifndef TD_NO_PRINTS
#include "work/borrowed.h"
#include "lib/library.h"
#include "lib/prints.h"
#include "rec/recorder.h"
#include "server/decks.h"
#include "work/hearing.h"
#include "work/render.h"
#ifdef TD_SLICES
#include "work/slicer.h"
#endif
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

static bool song(uint32_t id, uint64_t *file, uint32_t *ms) { return library_lent_next(id, file, ms) == id && *file; }

bool borrowed_lacks(uint32_t id, borrowed_t *b)
{
    uint64_t file;
    uint32_t ms;
    *b = (borrowed_t){ 0 };
    if (!song(id, &file, &ms)) return false;
    b->print = prints_find(file, ms) == PRINTS_NONE;
#ifdef TD_SLICES
    b->slices = !slicer_has(file);
#endif
    return b->print || b->slices;
}

/* One that can't be read has none, and that is written down, too: it isn't tried again */
static bool final(rn_result_t e) { return e == RN_OK || e == RN_ERR_CODEC || e == RN_ERR_KIND; }

bool borrowed_make(const char *path, borrowed_t *b, bool (*on)(void *), void *ctx)
{
    on_t o = { on, ctx };
    if (b->print) {
        const rn_result_t e = (b->steps = big(PRINTS_LONG * PRINT_STEP)) ? render_print(path, b->steps, PRINTS_LONG, &b->n, tick, &o) : RN_ERR_MEM;
        b->print = final(e);
        if (e != RN_OK) b->n = 0;
        if (e == RN_STOPPED) { b->slices = false; return false; }
    }
#ifdef TD_SLICES
    if (b->slices) {
        uint16_t narrow, wide;
        slicer_sizes(&narrow, &wide);
        b->narrow = big((size_t)SLICER_LONG * narrow);
        b->wide = big((size_t)SLICER_LONG * wide);
        const rn_result_t e = b->narrow && b->wide ? render_slices(path, b->narrow, b->wide, SLICER_LONG, &b->blocks, tick, &o) : RN_ERR_MEM;
        b->slices = final(e);
        if (e != RN_OK) b->blocks = 0;
        if (e == RN_STOPPED) return false;
    }
#endif
    return true;
}

void borrowed_keep(uint32_t id, borrowed_t *b)
{
    uint64_t file;
    uint32_t ms;
    if (song(id, &file, &ms)) {
        /* another deck may have sent it meanwhile */
        if (b->print && prints_find(file, ms) == PRINTS_NONE && !prints_add(file, ms, 0, b->steps, (uint16_t)b->n)) ESP_LOGW(TAG, "%u: the print wasn't kept", (unsigned)id);
#ifdef TD_SLICES
        if (b->slices && !slicer_has(file) && !slicer_add(file, ms, b->narrow, b->wide, (uint32_t)b->blocks)) ESP_LOGW(TAG, "%u: the slices weren't kept", (unsigned)id);
#endif
    }
    heap_caps_free(b->steps);
    heap_caps_free(b->narrow);
    heap_caps_free(b->wide);
    *b = (borrowed_t){ 0 };
}

/* Each device begins somewhere else, and they meet: what one has made comes to the others with the prints */
static void begin(const lib_status_t *st)
{
    uint64_t file;
    uint32_t n = 0, ms, id;
    for (uint32_t from = 0; (id = library_lent_next(from, &file, &ms)) != LIB_NONE; from = id + 1) n++;
    w.next = 0;
    for (uint32_t skip = n ? esp_random() % n : 0; skip && (id = library_lent_next(w.next, &file, &ms)) != LIB_NONE; skip--) w.next = id + 1;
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
        uint64_t file;
        uint32_t ms, id = library_lent_next(w.next, &file, &ms);
        if (id == LIB_NONE && (id = library_lent_next(0, &file, &ms)) == LIB_NONE) { w.left = 0; break; }
        borrowed_t b;
        w.next = id + 1;
        w.left--;
        if (!decks_here(id) || !borrowed_lacks(id, &b)) continue;
        char path[DECKS_PATH];
        asks_t a = { { on, ctx }, false };
        mkdir(DIR, 0775);
        if (decks_borrow(id, DIR "/print", path, go_on, &a)) {
            borrowed_make(path, &b, go_on, &a);
            remove(path);
            borrowed_keep(id, &b);
            w.made++;
        }
        if (a.stopped) { w.next = id; w.left++; }            /* begun again later */
        return true;
    }
    if (w.made) { prints_keep(); ESP_LOGI(TAG, "prints made of %u songs of other decks", (unsigned)w.made); w.made = 0; }
    return false;
}
#else
typedef int borrowed_not_built;
#endif
