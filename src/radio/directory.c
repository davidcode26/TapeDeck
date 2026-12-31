#ifndef TD_NO_RADIO                         /* see the header */
#include "radio/directory.h"
#include "app/psram.h"
#include "webtext/webtext.h"
#include "radio/fetch.h"
#include "app/app_events.h"
#include "netkit/net_hold.h"
#include "net/net_wifi.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "nvs.h"
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>

static const char *TAG = "stations";

#define STACK (12 * 1024)
#define WAIT_US (25 * 1000000ll)             /* for the Wi-Fi */

static SemaphoreHandle_t s_lock;             /* everything down to s_path */
static dir_where_t   s_where;
static station_t    *s_found, *s_work;       /* shown, and being filled */
static area_t       *s_area[DIR_KINDS], *s_area_work;
static int           s_n[DIR_KINDS];
static dir_state_t   s_state[DIR_KINDS];
static bool          s_todo[DIR_KINDS];
static char          s_click[40];
static station_t    *s_saved, *s_copy;
static int           s_saved_n;
static char          s_path[80];

static TaskHandle_t  s_task;
static atomic_bool   s_net, s_no_net;
static atomic_uint   s_asked[DIR_KINDS];     /* goes up with every question */

static void lock(void)   { xSemaphoreTake(s_lock, portMAX_DELAY); }
static void unlock(void) { xSemaphoreGive(s_lock); }

static void on_net(bool available, void *arg)
{
    (void)arg;
    s_net = available;
    s_no_net = !available;
    xTaskNotifyGive(s_task);
}

#define CLICK_US (10 * 1000000ll)            /* it needn't arrive, and others wait */
typedef struct { int what; uint32_t asked; int64_t until; web_json_t j; } job_t;
static bool go_on(void *arg) { const job_t *j = arg; return j->what < 0 ? esp_timer_get_time() < j->until : j->asked == s_asked[j->what]; }
static void on_body(void *ctx, const uint8_t *d, size_t n) { web_json_feed(&((job_t *)ctx)->j, (const char *)d, n); }

/* one question to its end; FETCH_OK: the answer is in the work space */
static fetch_t ask(air_t *a, job_t *j, const dir_where_t *w, int *n)
{
    static char url[600] IN_PSRAM;                    /* this task's */
    const air_to_t to = { .ctx = j, .body = on_body };
    fetch_t r;
    if (j->what == DIR_STATIONS) {
        st_found_t *f = heap_caps_calloc(1, sizeof *f, MALLOC_CAP_SPIRAM);
        if (!f) return FETCH_NO_MEMORY;
        f->s = s_work;
        f->max = ST_FOUND;
        r = FETCH_REFUSED;
        for (int tag = 0; tag < (w->q.text[0] ? 2 : 1); tag++) {        /* words: in names first, then kinds of music */
            web_json_begin(&j->j, st_found_pair, f);
            if (!st_url_search(url, sizeof url, &w->q, tag)) break;
            r = fetch(a, url, &to, false, go_on, j);
            if (r == FETCH_OK && j->j.bad) r = FETCH_REFUSED;
            if (r != FETCH_OK) break;
        }
        *n = f->n;
        heap_caps_free(f);
        return r;
    }
    st_areas_t as = { .a = s_area_work, .max = ST_AREAS };
    web_json_begin(&j->j, st_areas_pair, &as);
    if (!(j->what == DIR_COUNTRIES ? st_url_countries(url, sizeof url) : st_url_states(url, sizeof url, w->country))) return FETCH_REFUSED;
    r = fetch(a, url, &to, false, go_on, j);
    if (r == FETCH_OK && j->j.bad) r = FETCH_REFUSED;
    st_areas_sort(&as);
    *n = as.n;
    return r;
}

static void nothing(void *c, const char *k, const char *v) { (void)c; (void)k; (void)v; }

static void one(air_t *a, job_t *j, const dir_where_t *w)
{
    int n = 0;
    const fetch_t r = ask(a, j, w, &n);
    ESP_LOGI(TAG, "list %d: %d, %d entries", j->what, r, n);
    lock();
    if (go_on(j)) {
        if (r == FETCH_OK && j->what == DIR_STATIONS) { station_t *t = s_found; s_found = s_work; s_work = t; }
        else if (r == FETCH_OK) { area_t *t = s_area[j->what]; s_area[j->what] = s_area_work; s_area_work = t; }
        s_n[j->what] = r == FETCH_OK ? n : 0;
        s_state[j->what] = r == FETCH_OK ? DIR_IDLE : DIR_FAILED;
    }
    unlock();
    td_post(TD_EVT_STATIONS, NULL, 0);
}

static bool any(void)
{
    lock();
    bool a = s_click[0];
    for (int i = 0; i < DIR_KINDS; i++) a = a || s_todo[i];
    unlock();
    return a;
}

static void dir_task(void *arg)
{
    (void)arg;
    for (;;) {
        if (!any()) { ulTaskNotifyTake(pdTRUE, portMAX_DELAY); continue; }
        s_net = s_no_net = false;
        net_hold_t *net = net_acquire(on_net, NULL);
        for (const int64_t t0 = esp_timer_get_time(); net && !s_net && !s_no_net && net_on() && esp_timer_get_time() - t0 < WAIT_US;) ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(500));
        air_t *a = s_net ? heap_caps_malloc(sizeof *a, MALLOC_CAP_SPIRAM) : NULL;
        job_t *j = a ? heap_caps_calloc(1, sizeof *j, MALLOC_CAP_SPIRAM) : NULL;
        while (any()) {
            dir_where_t w;
            char click[40] = "";
            int what = -1;
            uint32_t asked = 0;
            lock();
            w = s_where;
            for (int i = 0; i < DIR_KINDS && what < 0; i++) if (s_todo[i]) { what = i; asked = s_asked[i]; s_todo[i] = false; if (!j) { s_state[i] = s_net ? DIR_FAILED : DIR_NO_WIFI; s_n[i] = 0; } }
            if (what < 0) { strlcpy(click, s_click, sizeof click); s_click[0] = 0; }
            unlock();
            if (!j) { td_post(TD_EVT_STATIONS, NULL, 0); continue; }
            j->what = what;
            j->asked = asked;
            j->until = esp_timer_get_time() + CLICK_US;
            if (what >= 0) { one(a, j, &w); continue; }
            char url[128];
            web_json_begin(&j->j, nothing, NULL);
            const air_to_t to = { .ctx = j, .body = on_body };
            if (st_url_click(url, sizeof url, click)) fetch(a, url, &to, false, go_on, j);
        }
        heap_caps_free(j);
        heap_caps_free(a);
        net_release(net);
    }
}

static bool ready(void)
{
    if (s_task) return true;
    if (!s_lock) return false;
    const uint32_t ps = MALLOC_CAP_SPIRAM;
    (void)ps;                                /* the apps take their stacks from anywhere */
#ifndef TD_RADIO_FIND                        /* there radio/browse.c looks for stations: this one only says what is listened to */
    if (!s_found) s_found = heap_caps_calloc(ST_FOUND, sizeof *s_found, ps);
    if (!s_work) s_work = heap_caps_calloc(ST_FOUND, sizeof *s_work, ps);
    if (!s_area_work) s_area_work = heap_caps_calloc(ST_AREAS, sizeof *s_area_work, ps);
    for (int i = DIR_COUNTRIES; i <= DIR_STATES; i++) if (!s_area[i]) s_area[i] = heap_caps_calloc(ST_AREAS, sizeof **s_area, ps);
    if (!s_found || !s_work || !s_area_work || !s_area[DIR_COUNTRIES] || !s_area[DIR_STATES]) return false;
#endif
    return xTaskCreatePinnedToCoreWithCaps(dir_task, "stations", STACK, NULL, 3, &s_task, 0, ps | MALLOC_CAP_8BIT) == pdPASS;
}

/* ---- from the outside ---- */
void dir_ask(dir_list_t what)
{
    const bool ok = ready();
    if (!s_lock) return;
    lock();
    s_todo[what] = ok;
    s_asked[what]++;
    s_state[what] = ok ? DIR_BUSY : DIR_FAILED;
    unlock();
    if (ok) xTaskNotifyGive(s_task);
    td_post(TD_EVT_STATIONS, NULL, 0);
}

dir_state_t dir_state(dir_list_t what) { return s_state[what]; }
int         dir_count(dir_list_t what) { return s_n[what]; }

bool dir_station(int i, station_t *out)
{
    if (!s_lock) return false;
    lock();
    const bool ok = i >= 0 && i < s_n[DIR_STATIONS];
    if (ok) *out = s_found[i];
    unlock();
    return ok;
}

bool dir_area(dir_list_t what, int i, area_t *out)
{
    if (!s_lock) return false;
    lock();
    const bool ok = i >= 0 && i < s_n[what];
    if (ok) *out = s_area[what][i];
    unlock();
    return ok;
}

void dir_where(dir_where_t *out)
{
    if (!s_lock) { memset(out, 0, sizeof *out); return; }
    lock();
    *out = s_where;
    unlock();
}

void dir_set_where(const dir_where_t *w)
{
    if (!s_lock) return;
    lock();
    const bool moved = strcmp(w->q.code, s_where.q.code) || strcmp(w->q.state, s_where.q.state);
    s_where = *w;
    unlock();
    nvs_handle_t h;
    if (!moved || nvs_open("radio", NVS_READWRITE, &h) != ESP_OK) return;
    dir_where_t keep = *w;
    memset(keep.q.text, 0, sizeof keep.q.text);
    nvs_set_blob(h, "where", &keep, sizeof keep);
    nvs_commit(h);
    nvs_close(h);
}

void dir_listening(const station_t *s)
{
    if (!s->id[0] || !ready()) return;
    lock();
    strlcpy(s_click, s->id, sizeof s_click);
    unlock();
    xTaskNotifyGive(s_task);
}

/* ---- saved: changed by the controller only ---- */
void saved_init(const char *path)
{
    s_lock = xSemaphoreCreateMutex();
    s_saved = heap_caps_calloc(ST_SAVED, sizeof *s_saved, MALLOC_CAP_SPIRAM);
    s_copy = heap_caps_calloc(ST_SAVED, sizeof *s_copy, MALLOC_CAP_SPIRAM);
    strlcpy(s_path, path, sizeof s_path);
    if (s_saved && s_copy) s_saved_n = stations_load(path, s_saved, ST_SAVED);
    nvs_handle_t h;
    size_t n = sizeof s_where;
    if (nvs_open("radio", NVS_READONLY, &h) == ESP_OK) {
        if (nvs_get_blob(h, "where", &s_where, &n) != ESP_OK || n != sizeof s_where) memset(&s_where, 0, sizeof s_where);
        nvs_close(h);
    }
}

int saved_count(void) { return s_saved_n; }

bool saved_get(int i, station_t *out)
{
    if (!s_lock) return false;
    lock();
    const bool ok = i >= 0 && i < s_saved_n;
    if (ok) *out = s_saved[i];
    unlock();
    return ok;
}

int saved_find(const station_t *s)
{
    if (!s_lock) return -1;
    int at = -1;
    lock();
    for (int i = 0; i < s_saved_n && at < 0; i++) if (station_same(&s_saved[i], s)) at = i;
    unlock();
    return at;
}

saved_t saved_toggle(const station_t *s)
{
    if (!s_lock || !s_saved || !s_copy) return SAVED_ERROR;
    const int at = saved_find(s);
    int n = s_saved_n;
    if (at < 0 && n == ST_SAVED) return SAVED_FULL;
    memcpy(s_copy, s_saved, (size_t)n * sizeof *s);
    if (at < 0) s_copy[n++] = *s;
    else memmove(s_copy + at, s_copy + at + 1, (size_t)(--n - at) * sizeof *s);
    if (!stations_save(s_path, s_copy, n)) return SAVED_ERROR;           /* outside the lock: the screen doesn't wait for the card */
    lock();
    station_t *t = s_saved;
    s_saved = s_copy;
    s_copy = t;
    s_saved_n = n;
    unlock();
    return at < 0 ? SAVED_IN : SAVED_OUT;
}
#endif
