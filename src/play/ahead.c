#include "play/ahead.h"
#include <pthread.h>
#include <stdlib.h>
#include <string.h>
#ifdef ESP_PLATFORM
#include "esp_heap_caps.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/task.h"
#define BIG(n) heap_caps_malloc(n, MALLOC_CAP_SPIRAM)
#else
#define BIG(n) malloc(n)
#endif

#define ROOM  (256u * 1024)                  /* six seconds of the densest MP3, two of FLAC */
#define BEHIND (16u * 1024)                  /* kept of what was given: readers go back a little */
#define FIRST  4096u                         /* after a jump, which a file's beginning has several of; then twice as much each time */
#define MOST   (32u * 1024)

typedef struct ahead {
    struct ahead *next;
    bf_t    *f;                              /* only the task touches it, while it is on the list */
    uint64_t size, lo, hi;                   /* ring has the file from lo to hi */
    uint32_t turn, step;                     /* turn: another one after a jump: what is being read then is for nobody */
    bool     busy, bad;                      /* bad: no more can be read from hi on */
    uint8_t *ring;
    uint64_t (*have)(void *ctx);             /* it is still coming */
    void    *ctx;
} ahead_t;

static pthread_mutex_t s_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t  s_more = PTHREAD_COND_INITIALIZER, s_came = PTHREAD_COND_INITIALIZER;
static ahead_t        *s_files;              /* the song that plays, and the one after it while that is opened */
static bool            s_runs;
static _Atomic uint64_t s_at;                /* ahead_at */

/* As far as it can be read now. Lost: to the end, where it turns out that there is nothing */
static uint64_t end_of(const ahead_t *a)
{
    const uint64_t n = a->have ? a->have(a->ctx) : a->size;
    return n < a->size ? n : a->size;
}
static uint32_t room(const ahead_t *a) { return a->hi >= end_of(a) || a->bad ? 0 : ROOM - (uint32_t)(a->hi - a->lo); }

static void *work(void *arg)
{
    (void)arg;
    pthread_mutex_lock(&s_lock);
    for (;;) {
        ahead_t *a = NULL;                   /* the one that has the least */
        for (ahead_t *x = s_files; x; x = x->next) if (room(x) >= x->step && (!a || x->hi - x->lo < a->hi - a->lo)) a = x;
        if (!a) { pthread_cond_wait(&s_more, &s_lock); continue; }
        const uint64_t at = a->hi, end = end_of(a);           /* it only grows */
        const uint32_t turn = a->turn, from = (uint32_t)(at % ROOM);
        uint32_t n = a->step;
        if (n > ROOM - from) n = ROOM - from;
        if (n > end - at) n = (uint32_t)(end - at);
        a->busy = true;
        pthread_mutex_unlock(&s_lock);
        bf_seek(a->f, at);
        const uint32_t got = (uint32_t)bf_read(a->f, a->ring + from, n);
        pthread_mutex_lock(&s_lock);
        a->busy = false;
        if (turn == a->turn) {
            a->hi += got;
            if (got < n) a->bad = true;
            if (a->step < MOST) a->step *= 2;
        }
        pthread_cond_broadcast(&s_came);
    }
    return NULL;
}

static size_t take(void *ctx, uint64_t at, void *b, size_t n)
{
    ahead_t *a = ctx;
    size_t done = 0;
    pthread_mutex_lock(&s_lock);
    while (done < n && at < a->size) {
        if (at < a->lo || at > a->hi) {      /* a jump: from there on */
            while (a->busy) pthread_cond_wait(&s_came, &s_lock);       /* it writes where the new bytes go */
            a->lo = a->hi = at;
            a->turn++;
            a->step = FIRST;
            a->bad = false;
        }
        if (at == a->hi) {
            if (a->bad) { a->bad = false; break; }                      /* asked for once more the next time */
            pthread_cond_signal(&s_more);
            pthread_cond_wait(&s_came, &s_lock);
            continue;
        }
        size_t k = (size_t)(a->hi - at);
        const uint32_t from = (uint32_t)(at % ROOM);
        if (k > n - done) k = n - done;
        if (k > ROOM - from) k = ROOM - from;
        memcpy((uint8_t *)b + done, a->ring + from, k);
        done += k;
        at += k;
        if (at > a->lo + BEHIND) a->lo = at - BEHIND;
    }
    if (a->have) s_at = at;
    if (room(a) >= a->step) pthread_cond_signal(&s_more);
    pthread_mutex_unlock(&s_lock);
    return done;
}
static uint64_t size_of(void *ctx) { return ((ahead_t *)ctx)->size; }
static void done_with(void *ctx)
{
    ahead_t *a = ctx;
    pthread_mutex_lock(&s_lock);
    while (a->busy) pthread_cond_wait(&s_came, &s_lock);
    for (ahead_t **p = &s_files; *p; p = &(*p)->next) if (*p == a) { *p = a->next; break; }
    pthread_mutex_unlock(&s_lock);
    bf_close(a->f);
    free(a->ring);
    free(a);
}

#ifdef ESP_PLATFORM
static void task(void *arg) { work(arg); }
static bool begin(void) { return xTaskCreatePinnedToCoreWithCaps(task, "ahead", 6144, NULL, 8, NULL, 0, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) == pdPASS; }
#else
static bool begin(void) { pthread_t t; if (pthread_create(&t, NULL, work, NULL)) return false; pthread_detach(t); return true; }
#endif

/* f, read ahead. NULL: no memory for it */
static bf_t *put(bf_t *f, uint64_t (*have)(void *ctx), void *ctx)
{
    const bf_source_t of = { .read = take, .size = size_of, .close = done_with, .near = !have };
    bf_t *b = NULL;
    ahead_t *a = calloc(1, sizeof *a);
    if (!a) return NULL;
    *a = (ahead_t){ .f = f, .size = bf_size(f), .step = FIRST, .ring = BIG(ROOM), .have = have, .ctx = ctx };
    pthread_mutex_lock(&s_lock);
    if (a->ring && !s_runs) s_runs = begin();
    if (a->ring && s_runs && (b = bf_from(&of, a))) { a->next = s_files; s_files = a; if (have) s_at = 0; }
    pthread_mutex_unlock(&s_lock);
    if (!b) { free(a->ring); free(a); }
    return b;
}
bf_t *ahead_open(const char *path)
{
    bf_t *f = bf_open(path, BF_READ), *b = f ? put(f, NULL, NULL) : NULL;
    return b ? b : f;
}
bf_t *ahead_early(const bf_source_t *of, void *ctx, uint64_t (*have)(void *ctx))
{
    bf_t *f = bf_from(of, ctx), *b = f ? put(f, have, ctx) : NULL;
    if (!b) { if (f) bf_close(f); else of->close(ctx); }
    return b;
}
void ahead_more(void)
{
    pthread_mutex_lock(&s_lock);
    pthread_cond_signal(&s_more);
    pthread_mutex_unlock(&s_lock);
}
uint64_t ahead_at(void) { return s_at; }
