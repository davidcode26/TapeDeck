/* See lines.h */
#include "lib/lines.h"
#include "app/psram.h"
#include "board/board.h"
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static _Atomic uint32_t s_gen;
uint32_t lines_generation(void) { return s_gen; }

static void fetch(uint32_t id, line_t *o)
{
    memset(o, 0, sizeof *o);
    o->id = id;
    lib_track_t *t = malloc(sizeof *t);
    if (t && library_get(id, t)) {
        o->duration_ms = t->duration_ms;
        o->track_no = t->track_no;
        o->format = t->format;
        snprintf(o->title, sizeof o->title, "%s", t->title);
        snprintf(o->path, sizeof o->path, "%s", t->path);
    }
    free(t);
}
static lines_all_t count(void)
{
    lines_all_t a = { .count = library_count(), .decks = library_decks() };
    a.ms = library_ms();
    return a;
}

/* LINES_TASK: a test wants it as it is on a board */
#if (defined(ESP_PLATFORM) && !defined(TD_APP)) || defined(LINES_TASK)
#include "esp_heap_caps.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#define LINES 64                                             /* twice what is on the screen */
#define JOBS  8
static struct { line_t is; uint32_t used; bool there, old; } s_line[LINES] IN_PSRAM;
static uint32_t s_want[LINES], s_wants, s_clock, s_news;             /* the newest is the last one */
static struct { void (*fn)(void *); void *arg; } s_job[JOBS];
static int s_jobs;
static bool s_recount, s_weigh;
static struct { uint64_t total, left; bool is, known; } s_space;
static lines_all_t s_all;
static SemaphoreHandle_t s_lock, s_go;                       /* s_lock: never held while the card is asked */
#define LOCK()   xSemaphoreTake(s_lock, portMAX_DELAY)
#define UNLOCK() xSemaphoreGive(s_lock)

static void want(uint32_t id)                                /* lock held */
{
    for (uint32_t i = 0; i < s_wants; i++) if (s_want[i] == id) { memmove(s_want + i, s_want + i + 1, (--s_wants - i) * sizeof *s_want); break; }
    if (s_wants == LINES) memmove(s_want, s_want + 1, --s_wants * sizeof *s_want);          /* the oldest has scrolled away */
    s_want[s_wants++] = id;
}
static int at(uint32_t id) { for (int i = 0; i < LINES; i++) if (s_line[i].there && s_line[i].is.id == id) return i; return -1; }
static bool put(const line_t *l, uint32_t news)              /* lock held. false: it is as it was. news: s_news before it was read */
{
    int k = at(l->id);
    const bool same = k >= 0 && !memcmp(&s_line[k].is, l, sizeof *l);
    if (k < 0) for (int i = k = 0; i < LINES; i++) { if (!s_line[i].there) { k = i; break; } if (s_line[i].used < s_line[k].used) k = i; }
    if (!same) { s_line[k].is = *l; s_line[k].used = ++s_clock; }
    s_line[k].there = true;
    s_line[k].old = news != s_news;
    return !same;
}
static void worker(void *arg)
{
    static line_t l IN_PSRAM;
    (void)arg;
    for (;;) {
        xSemaphoreTake(s_go, portMAX_DELAY);
        for (bool more = true; more;) {
            LOCK();
            void (*fn)(void *) = s_jobs ? s_job[0].fn : NULL;
            void *of = s_jobs ? s_job[0].arg : NULL;
            if (fn) memmove(s_job, s_job + 1, (size_t)--s_jobs * sizeof *s_job);
            const uint32_t id = !fn && s_wants ? s_want[--s_wants] : LIB_NONE;
            const uint32_t news = s_news;
            const bool all = !fn && id == LIB_NONE && s_recount;      /* last: it may go through all the songs */
            const bool weigh = !fn && id == LIB_NONE && !all && s_weigh;
            if (all) s_recount = false;
            if (weigh) s_weigh = false;
            UNLOCK();
            more = fn || id != LIB_NONE || all || weigh;
            if (fn) fn(of);
            else if (id != LIB_NONE) {
                fetch(id, &l);
                LOCK();
                const bool other = put(&l, news);
                UNLOCK();
                if (other) s_gen++;
            } else if (all) {
                const lines_all_t a = count();
                LOCK();
                const bool other = a.count != s_all.count || a.decks != s_all.decks || a.ms != s_all.ms;
                s_all = a;
                UNLOCK();
                if (other) s_gen++;
            } else if (weigh) {
                uint64_t total = 0, left = 0;
                const bool is = board_sd_space(&total, &left);
                LOCK();
                s_space.total = total; s_space.left = left; s_space.is = is; s_space.known = true;
                UNLOCK();
            }
        }
    }
}
void lines_init(void)
{
    if (s_go) return;
    s_lock = xSemaphoreCreateMutex();
    s_go = xSemaphoreCreateBinary();
    /* before the search and the covers: a name takes a read or two */
    if (!s_lock || !s_go || xTaskCreatePinnedToCoreWithCaps(worker, "lines", 8192, NULL, 3, NULL, 0, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) != pdPASS) abort();
    lines_changed();
}
bool lines_get(uint32_t id, line_t *out)
{
    LOCK();
    const int k = at(id);
    if (k >= 0) { *out = s_line[k].is; s_line[k].used = ++s_clock; }
    const bool ask = id != LIB_NONE && (k < 0 || s_line[k].old);
    if (ask) want(id);
    UNLOCK();
    if (k < 0) { memset(out, 0, sizeof *out); out->id = id; out->format = library_format(id); }
    if (ask) xSemaphoreGive(s_go);
    return !ask;
}
void lines_all(lines_all_t *out) { LOCK(); *out = s_all; UNLOCK(); }
void lines_changed(void)
{
    LOCK();
    for (int i = 0; i < LINES; i++) s_line[i].old = true;
    s_recount = true;
    s_news++;
    UNLOCK();
    xSemaphoreGive(s_go);
}
bool lines_do(void (*fn)(void *), void *arg)
{
    LOCK();
    const bool ok = s_jobs < JOBS;
    if (ok) { s_job[s_jobs].fn = fn; s_job[s_jobs++].arg = arg; }
    UNLOCK();
    xSemaphoreGive(s_go);
    return ok;
}
bool lines_space(uint64_t *total, uint64_t *left, bool *known)
{
    lines_init();                                            /* the deck's own screen is made first, and asks */
    LOCK();
    *total = s_space.total; *left = s_space.left; *known = s_space.known;
    const bool is = s_space.is;
    s_weigh = true;
    UNLOCK();
    xSemaphoreGive(s_go);
    return is;
}
#else
bool lines_space(uint64_t *total, uint64_t *left, bool *known) { *known = true; return board_sd_space(total, left); }
void lines_init(void) { }
bool lines_get(uint32_t id, line_t *out) { fetch(id, out); return true; }
void lines_all(lines_all_t *out) { *out = count(); }
void lines_changed(void) { }
bool lines_do(void (*fn)(void *), void *arg) { fn(arg); return true; }
#endif
