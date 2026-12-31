#include "work/printer.h"
#include "lib/library.h"
#include "lib/prints.h"
#include "rec/recorder.h"
#include "server/decks.h"
#include "work/render.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>

static const char *TAG = "printer";

#define APART_MS 11000                                       /* copies are as long to that, or print_same couldn't tell */

static struct {
    bool     tried, open, tidied;
    uint32_t next;                                           /* library ids before this one are done */
    uint32_t made, linked;
    uint8_t *steps, *other;
} p;

static _Atomic uint32_t s_done, s_all;
#ifndef TD_NO_PRINTS
static void count(void) { const uint32_t n = library_files_between(0, p.next); s_done = n; s_all = n + library_files_between(p.next, LIB_NONE); }
#endif
bool printer_count(uint32_t *done, uint32_t *all)
{
    *all = s_all;
    *done = s_done;
    if (*done > *all) *done = *all;                          /* read in the middle of a change */
    return *all != 0;
}

#ifndef TD_NO_PRINTS
typedef struct { bool (*on)(void *); void *ctx; } on_t;
static bool tick(void *ctx, uint32_t permille) { (void)permille; const on_t *o = ctx; return o->on(o->ctx); }

/* The file of which this is a copy, and they are one song from now on; 0: there is none */
static uint64_t find_twin(uint64_t file, uint32_t ms, int n, on_t *on, bool *stopped)
{
    uint8_t whole[PRINT_STEP];
    print_info_t q;
    print_whole(p.steps, n, whole);
    for (uint32_t i = 0, all = prints_count(); i < all; i++) {
        if (i % 1024 == 0 && !tick(on, 0)) { *stopped = true; return 0; }
        if (!prints_get(i, &q) || q.file == file || !q.steps || q.ms > ms + APART_MS || ms > q.ms + APART_MS || print_alike(whole, q.whole) < PRINT_ALIKE) continue;
        if (!tick(on, 0)) { *stopped = true; return 0; }
        if (prints_read(i, 0, q.steps, p.other, true) != q.steps || print_same(p.steps, n, p.other, q.steps) < PRINT_SAME) continue;
        if (library_same(q.file, file)) return q.file;
    }
    return 0;
}

static void close_up(void)                                   /* nothing to do: only what the search needs stays in memory */
{
    prints_keep();
    library_keep();
    heap_caps_free(p.steps);
    heap_caps_free(p.other);
    p.steps = p.other = NULL;
    if (p.made) ESP_LOGI(TAG, "%u prints made, %u copies found; %u in all", (unsigned)p.made, (unsigned)p.linked, (unsigned)prints_count());
    p.made = p.linked = 0;
}

#endif
static bool wanted(void *ctx, uint64_t file) { (void)ctx; return library_of_file(file) != LIB_NONE; }

bool printer_work(bool (*on_fn)(void *), void *ctx)
{
    lib_status_t st;
    library_status(&st);
    if (st.scanning) return false;
    if (!p.tried) { p.tried = true; p.open = prints_open(TD_ROOT); if (!p.open) ESP_LOGE(TAG, "no prints: out of memory, or the card can't be written to"); }
    if (!p.open) return false;
#ifdef TD_NO_PRINTS                         /* makes none: it only keeps those of other decks, to pass them on (server/decks.c) */
    if (!p.tidied && st.whole && decks_ready()) { prints_tidy(wanted, on_fn, ctx); p.tidied = true; }
    return false;
#else
    on_t on = { on_fn, ctx };
    char path[LIB_PATH_MAX];
    uint64_t file;
    uint32_t ms, id;
    for (int k = 0; (id = library_next_file(p.next, &file, &ms)) != LIB_NONE; k++) {
        if (k == 256) return true;                           /* there may be a message */
        const uint32_t i = prints_find(file, ms);
        print_info_t q;
        if (i == PRINTS_NONE) break;
        /* the index was made anew, or the power went before it was written */
        if (prints_get(i, &q) && q.twin) library_same(q.twin, file);
        p.next = id + 1;
    }
    if (id == LIB_NONE) {
        count();
        close_up();
        /* only once everything is known: this runs before the first scan, and before the lists of the other decks are read */
        if (!p.tidied && st.whole && decks_ready()) { prints_tidy(wanted, on_fn, ctx); p.tidied = true; }
        return false;
    }

    if (!*library_path(id, path)) return false;              /* the card can't be read: later */
    count();
    if (!p.steps) p.steps = heap_caps_malloc(PRINTS_LONG * PRINT_STEP, MALLOC_CAP_SPIRAM);
    if (!p.other) p.other = heap_caps_malloc(PRINTS_LONG * PRINT_STEP, MALLOC_CAP_SPIRAM);
    if (!p.steps || !p.other) return false;
    int n = 0;
    const rn_result_t e = render_print(path, p.steps, PRINTS_LONG, &n, tick, &on);
    if (e == RN_STOPPED) return true;
    bool stopped = false;
    uint64_t twin = 0;
    if (e == RN_OK) twin = find_twin(file, ms, n, &on, &stopped);
    if (stopped) return true;                                /* a pity, but rare */
    if (e == RN_OK || e == RN_ERR_CODEC || e == RN_ERR_KIND) {      /* anything else may go better after the next start */
        if (prints_add(file, ms, twin, p.steps, (uint16_t)n)) { p.made++; p.linked += twin != 0; }
        else ESP_LOGW(TAG, "%s: the print wasn't kept", path);
    }
    p.next = id + 1;
    return true;
#endif
}
