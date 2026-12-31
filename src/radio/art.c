#include "radio/art.h"
#ifdef TD_NO_COVER_FIND                     /* the boards look for none (src/CMakeLists.txt): the secure connection takes more of the chip's own memory than there is to spare */
#include <string.h>
void art_find(uint32_t id, const char *album, const char *artist) { (void)id; (void)album; (void)artist; }
void art_stop(void) {}
void art_status(art_status_t *out) { memset(out, 0, sizeof *out); }
bool art_picture(int i, uint16_t *px, char *title, char *about, size_t cap) { (void)i; (void)px; (void)title; (void)about; (void)cap; return false; }
bool art_put(int i, const char *to) { (void)i; (void)to; return false; }
bool art_save(int i, const char *song, bool alone) { (void)i; (void)song; (void)alone; return false; }
#else
#include "app/psram.h"
#include "lib/library.h"
#include "radio/fetch.h"
#include "app/app_events.h"
#include "musicweb/art_find.h"
#include "musicweb/lyrics_find.h"
#include "netkit/net_hold.h"
#include "net/net_wifi.h"
#include "rec/rec_files.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const char *TAG = "art";

#define STACK   (12 * 1024)
#define WAIT_US (25 * 1000000ll)            /* for the Wi-Fi */
#define JPEG    (400 * 1024)                /* 500 pixels are 20 to 70 KB */
#define TRIES   15                          /* MusicBrainz is often too busy: on a bad day it takes one question in ten */
#ifndef BUSY_MS
#define BUSY_MS 2000                        /* it wants no more than one question a second */
#endif

typedef struct { uint8_t *jpeg; size_t len; uint16_t *px; char title[128], about[32]; } pic_t;

static SemaphoreHandle_t s_lock;            /* everything down to s_pic */
static uint32_t     s_id;
static af_want_t    s_want;
static bool         s_todo, s_sure;
static art_state_t  s_state;
static int          s_n;
static pic_t        s_pic[ART_PICS] IN_PSRAM;

static TaskHandle_t s_task;
static atomic_bool  s_net, s_no_net;
static atomic_uint  s_asked;                /* goes up with every question, and to stop */

static void lock(void)   { xSemaphoreTake(s_lock, portMAX_DELAY); }
static void unlock(void) { xSemaphoreGive(s_lock); }
static void drop(pic_t *p) { heap_caps_free(p->jpeg); heap_caps_free(p->px); memset(p, 0, sizeof *p); }

static void on_net(bool available, void *arg)
{
    (void)arg;
    s_net = available;
    s_no_net = !available;
    xTaskNotifyGive(s_task);
}
static bool go_on(void *arg) { return *(const uint32_t *)arg == s_asked; }

typedef struct { uint8_t *b; size_t n; bool full; } body_t;
static void on_json(void *ctx, const uint8_t *d, size_t n) { af_feed(ctx, (const char *)d, n); }
static void on_jpeg(void *ctx, const uint8_t *d, size_t n)
{
    body_t *b = ctx;
    if (b->full || n > JPEG - b->n) { b->full = true; return; }
    memcpy(b->b + b->n, d, n);
    b->n += n;
}

/* a server that is busy is asked again */
static fetch_t get(air_t *a, const char *url, const air_to_t *to, uint32_t *asked, void (*again)(void *ctx))
{
    fetch_t r = FETCH_STOPPED;
    for (int i = 0; i < TRIES && go_on(asked); i++) {
        if (again) again(to->ctx);
        r = fetch(a, url, to, false, go_on, asked);
        if (r != FETCH_REFUSED || (a->status != 503 && a->status != 429)) break;
        for (int ms = 0; ms < BUSY_MS && go_on(asked); ms += 100) vTaskDelay(pdMS_TO_TICKS(100));
    }
    return go_on(asked) ? r : FETCH_STOPPED;
}
static void empty(void *ctx) { body_t *b = ctx; b->n = 0; b->full = false; }
static void afresh(void *ctx) { af_t *f = ctx; const af_want_t w = f->want; af_begin(f, &w); }

/* hands a picture over. 0: it is no use; -1: nobody wants it any more */
static int keep(const af_hit_t *h, const body_t *b, uint16_t *s, uint16_t *l, uint32_t *asked)
{
    if (!thumb_make(b->b, b->n, s, l)) { ESP_LOGI(TAG, "a picture the deck can't show"); return 0; }
    pic_t p = { .jpeg = heap_caps_malloc(b->n, MALLOC_CAP_SPIRAM), .len = b->n, .px = heap_caps_malloc(THUMB_L * THUMB_L * 2, MALLOC_CAP_SPIRAM) };
    if (!p.jpeg || !p.px) { drop(&p); return 0; }
    memcpy(p.jpeg, b->b, b->n);
    memcpy(p.px, l, THUMB_L * THUMB_L * 2);
    snprintf(p.title, sizeof p.title, "%s", h->title);
    snprintf(p.about, sizeof p.about, "%s%s%s", h->year, h->year[0] && h->kind[0] ? "  •  " : "", h->kind);
    lock();
    const bool mine = go_on(asked) && s_n < ART_PICS;
    if (mine) s_pic[s_n++] = p;
    unlock();
    if (mine) td_post(TD_EVT_ART, NULL, 0); else drop(&p);
    return mine ? 1 : -1;
}

static art_state_t look(air_t *a, af_t *f, body_t *b, const af_want_t *w, uint32_t *asked, bool *sure)
{
    static char url[AIR_URL] IN_PSRAM;               /* this task's */
    uint16_t *s = heap_caps_malloc(THUMB_S * THUMB_S * 2, MALLOC_CAP_SPIRAM), *l = heap_caps_malloc(THUMB_L * THUMB_L * 2, MALLOC_CAP_SPIRAM);
    art_state_t st = ART_DONE;
    int hits = 0, had = 0;
    if (!s || !l) st = ART_FAILED;
    for (int ask = 0; st == ART_DONE && ask < AF_ASKS && !hits; ask++) {
        if (ask) vTaskDelay(pdMS_TO_TICKS(BUSY_MS));
        if (!af_url(url, sizeof url, w, ask)) continue;
        af_begin(f, w);
        const air_to_t to = { .ctx = f, .body = on_json };
        const fetch_t r = get(a, url, &to, asked, afresh);
        hits = r == FETCH_OK ? af_done(f) : -1;
        ESP_LOGI(TAG, "question %d: %d, %d, %d albums", ask, r, r == FETCH_REFUSED ? a->status : 0, hits);
        if (hits < 0) st = r == FETCH_REFUSED && (a->status == 503 || a->status == 429) ? ART_CROWDED : ART_FAILED;
    }
    int level = AF_LIKE;
    bool missed = false;
    for (int i = 0; st == ART_DONE && i < hits && had < ART_PICS && go_on(asked); i++) {
        const af_hit_t *h = &f->hit[i];
        if (had && level < AF_LIKE && h->level > level) break;                    /* the album itself is there: nothing that is only like it */
        if (!af_cover_url(url, sizeof url, h)) continue;
        const air_to_t to = { .ctx = b, .body = on_jpeg, .file = true };
        const fetch_t r = get(a, url, &to, asked, empty);
        if (r == FETCH_REFUSED && a->status == 404) continue;                     /* it has no picture of that one */
        if (r != FETCH_OK) { missed = true; ESP_LOGW(TAG, "no picture: %d, %d", r, r == FETCH_REFUSED ? a->status : 0); continue; }
        if (b->full) continue;
        const int k = keep(h, b, s, l, asked);
        if (k < 0) break;
        if (k) { if (!had) level = h->level; had++; }
    }
    if (st == ART_DONE && !had && missed) st = ART_FAILED;
    *sure = had == 1 && !missed && level < AF_LIKE && w->artist[0];
    heap_caps_free(s);
    heap_caps_free(l);
    return st;
}

static void art_task(void *arg)
{
    (void)arg;
    static af_want_t want;                  /* this task's */
    for (;;) {
        lock();
        const bool todo = s_todo;
        uint32_t asked = s_asked;
        want = s_want;
        s_todo = false;
        unlock();
        if (!todo) { ulTaskNotifyTake(pdTRUE, portMAX_DELAY); continue; }

        s_net = s_no_net = false;
        net_hold_t *net = net_acquire(on_net, NULL);
        for (const int64_t t0 = esp_timer_get_time(); net && !s_net && !s_no_net && net_on() && esp_timer_get_time() - t0 < WAIT_US;) ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(500));
        const bool online = s_net;
        air_t *a = online ? heap_caps_malloc(sizeof *a, MALLOC_CAP_SPIRAM) : NULL;
        af_t *f = a ? heap_caps_malloc(sizeof *f, MALLOC_CAP_SPIRAM) : NULL;
        body_t b = { .b = f ? heap_caps_malloc(JPEG, MALLOC_CAP_SPIRAM) : NULL };
        bool sure = false;
        const art_state_t st = !online ? ART_NO_WIFI : b.b ? look(a, f, &b, &want, &asked, &sure) : ART_FAILED;
        net_release(net);
        heap_caps_free(b.b);
        heap_caps_free(f);
        heap_caps_free(a);
        lock();
        const bool mine = go_on(&asked);
        if (mine) { s_state = st; s_sure = sure; }
        unlock();
        if (mine) td_post(TD_EVT_ART, NULL, 0);
    }
}

/* ---- from the outside: the controller only ---- */
static void forget(void)                    /* locked */
{
    s_asked++;
    s_todo = false;
    s_state = ART_IDLE;
    for (int i = 0; i < s_n; i++) drop(&s_pic[i]);
    s_n = 0;
}

void art_find(uint32_t id, const char *album, const char *artist)
{
    if (!s_lock) s_lock = xSemaphoreCreateMutex();
    if (!s_lock) return;
    lock();
    forget();
    s_id = id;
    snprintf(s_want.album, sizeof s_want.album, "%s", album);
    snprintf(s_want.artist, sizeof s_want.artist, "%s", artist);
    s_todo = true;
    s_state = ART_BUSY;
    unlock();
    if (!s_task && xTaskCreatePinnedToCoreWithCaps(art_task, "art", STACK, NULL, 3, &s_task, 0, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) != pdPASS) {
        s_task = NULL;
        lock();
        s_todo = false;
        s_state = ART_FAILED;
        unlock();
        td_post(TD_EVT_ART, NULL, 0);
        return;
    }
    xTaskNotifyGive(s_task);
}

void art_stop(void)
{
    if (!s_lock) return;
    lock();
    forget();
    unlock();
}

void art_status(art_status_t *out)
{
    *out = (art_status_t){ .state = ART_IDLE };
    if (!s_lock) return;
    lock();
    *out = (art_status_t){ s_state, s_id, s_n, s_state == ART_DONE && s_sure };
    unlock();
}

bool art_picture(int i, uint16_t *px, char *title, char *about, size_t cap)
{
    if (!s_lock) return false;
    lock();
    const bool there = i >= 0 && i < s_n;
    if (there) {
        if (px) memcpy(px, s_pic[i].px, THUMB_L * THUMB_L * 2);
        snprintf(title, cap, "%s", s_pic[i].title);
        snprintf(about, cap, "%s", s_pic[i].about);
    }
    unlock();
    return there;
}

bool art_put(int i, const char *to)
{
    char tmp[304];
    if (!s_lock || rf_exists(to)) return false;
    snprintf(tmp, sizeof tmp, "%s.tmp", to);
    lock();                                 /* whole or not at all, also when the power goes */
    const bool ok = i >= 0 && i < s_n && rf_write_file(tmp, s_pic[i].jpeg, s_pic[i].len) == 0 && rename(tmp, to) == 0;
    unlock();
    if (!ok) remove(tmp);
    return ok;
}
bool art_save(int i, const char *song, bool alone)
{
    char to[LIB_BESIDE];
    const char *slash = strrchr(song, '/');
    if (!s_lock || !slash || !rf_exists(song)) return false;
    const int n = alone ? lf_path(to, sizeof to, song, ".jpg") : snprintf(to, sizeof to, "%.*s/cover.jpg", (int)(slash - song), song);
    return n > 0 && (size_t)n < sizeof to && art_put(i, to);
}
#endif
