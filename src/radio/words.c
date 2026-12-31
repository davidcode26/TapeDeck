#include "radio/words.h"
#include "app/psram.h"
#include "lib/library.h"
/* The apps for the App Store look for none: they show what is in the song, beside it or in the group. Nor do the boards
 * (TD_NO_LYRICS_FIND, src/CMakeLists.txt): the secure connection takes more of the chip's own memory than there is to spare */
#if defined(TD_STORE) || defined(TD_NO_LYRICS_FIND)
void          words_find(const char *path, bool on_card, const lf_song_t *s, bool wait) { (void)path; (void)on_card; (void)s; (void)wait; }
void          words_no_wait(void) {}
bool          words_busy(const char *path) { (void)path; return false; }
words_state_t words_take(char *path, size_t cap, char **text) { (void)path; (void)cap; *text = NULL; return WORDS_IDLE; }
#else
#include "radio/fetch.h"
#include "app/app_events.h"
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

static const char *TAG = "lyrics";

#define STACK   (12 * 1024)
#define WAIT_US (25 * 1000000ll)             /* for the Wi-Fi */
#define PATH    LIB_BESIDE

static SemaphoreHandle_t s_lock;             /* everything down to s_text */
static char          s_path[PATH];
static bool          s_on_card, s_todo;
static lf_song_t     s_song;
static words_state_t s_state;                /* of s_path */
static char         *s_text;

static TaskHandle_t  s_task;
static atomic_bool   s_net, s_no_net, s_wait;
static atomic_uint   s_asked;                /* goes up with every question */

static void lock(void)   { xSemaphoreTake(s_lock, portMAX_DELAY); }
static void unlock(void) { xSemaphoreGive(s_lock); }

static void on_net(bool available, void *arg)
{
    (void)arg;
    s_net = available;
    s_no_net = !available;
    xTaskNotifyGive(s_task);
}

static bool go_on(void *arg) { return *(const uint32_t *)arg == s_asked; }
static void on_body(void *ctx, const uint8_t *d, size_t n) { lf_feed(ctx, (const char *)d, n); }

/* whole or not at all, also when the power goes */
static bool save(const char *song, const char *text)
{
    char to[PATH], tmp[PATH + 4];
    if (!lf_path(to, sizeof to, song, ".lrc") || !rf_exists(song) || rf_exists(to)) return false;
    snprintf(tmp, sizeof tmp, "%s.tmp", to);
    if (rf_write_file(tmp, text, strlen(text)) == 0 && rename(tmp, to) == 0) return true;
    remove(tmp);
    return false;
}

/* Words timed by the line are good, those timed one by one better: then it asks for songs like it as well, and falls back. */
static words_state_t look(air_t *a, lf_t *f, const lf_song_t *s, uint32_t *asked, char **text)
{
    static char url[AIR_URL] IN_PSRAM;                /* this task's */
    const air_to_t to = { .ctx = f, .body = on_body };
    for (int ask = 0; ask < LF_ASKS; ask++) {
        if (!lf_url(url, sizeof url, s, ask)) continue;
        lf_begin(f, s, ask);
        const fetch_t r = fetch(a, url, &to, false, go_on, asked);
        ESP_LOGI(TAG, "question %d: %d, %d", ask, r, r == FETCH_REFUSED ? a->status : 0);
        if (r == FETCH_REFUSED && (a->status == 404 || a->status == 400)) continue;       /* it doesn't know that one */
        if (r == FETCH_OK) ESP_LOGI(TAG, "%u songs, %u with these names, nearest timed one %d ms off%s", (unsigned)f->songs, (unsigned)f->named, f->near == UINT32_MAX ? -1 : (int)f->near, lf_found(f) ? ": found" : "");
        if (r != FETCH_OK || f->j.bad) return *text ? WORDS_FOUND : WORDS_FAILED;
        if (!lf_found(f) || (*text && !lf_by_word(f))) continue;
        free(*text);
        if (!(*text = strdup(lf_found(f)))) return WORDS_FAILED;
        if (lf_by_word(f)) break;
    }
    return *text ? WORDS_FOUND : WORDS_NONE;
}

static void words_task(void *arg)
{
    (void)arg;
    static char path[PATH];                  /* this task's */
    for (;;) {
        lock();
        const bool todo = s_todo, on_card = s_on_card;
        const lf_song_t song = s_song;
        uint32_t asked = s_asked;
        memcpy(path, s_path, sizeof path);
        s_todo = false;
        unlock();
        if (!todo) { ulTaskNotifyTake(pdTRUE, portMAX_DELAY); continue; }

        s_net = s_no_net = false;
        net_hold_t *net = net_acquire(on_net, NULL);
        for (const int64_t t0 = esp_timer_get_time(); net && !s_net && go_on(&asked) && (s_wait || (!s_no_net && net_on() && esp_timer_get_time() - t0 < WAIT_US));) ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(500));
        const bool online = s_net;
        air_t *a = online ? heap_caps_malloc(sizeof *a, MALLOC_CAP_SPIRAM) : NULL;
        lf_t *f = a ? heap_caps_malloc(sizeof *f, MALLOC_CAP_SPIRAM) : NULL;
        char *text = NULL;
        words_state_t st = !online ? WORDS_NO_WIFI : f ? look(a, f, &song, &asked, &text) : WORDS_FAILED;
        net_release(net);
        if (st == WORDS_FOUND && go_on(&asked) && on_card && !save(path, text)) st = WORDS_NOT_SAVED;
        heap_caps_free(f);
        heap_caps_free(a);
        lock();
        const bool mine = go_on(&asked);
        if (mine) { free(s_text); s_text = text; s_state = st; }
        unlock();
        if (mine) td_post(TD_EVT_WORDS, NULL, 0); else free(text);
    }
}

/* ---- from the outside: the controller only ---- */
void words_no_wait(void)
{
    s_wait = false;
    if (s_task) xTaskNotifyGive(s_task);
}
void words_find(const char *path, bool on_card, const lf_song_t *s, bool wait)
{
    if (!s_lock) s_lock = xSemaphoreCreateMutex();
    if (!s_lock) return;
    lock();
    snprintf(s_path, sizeof s_path, "%s", path);
    s_on_card = on_card;
    s_song = *s;
    s_wait = wait;
    s_asked++;
    free(s_text);
    s_text = NULL;
    s_todo = true;
    s_state = WORDS_BUSY;
    unlock();
    if (!s_task && xTaskCreatePinnedToCoreWithCaps(words_task, "lyrics", STACK, NULL, 3, &s_task, 0, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) != pdPASS) {
        s_task = NULL;
        lock();
        s_todo = false;
        s_state = WORDS_FAILED;
        unlock();
        td_post(TD_EVT_WORDS, NULL, 0);
        return;
    }
    xTaskNotifyGive(s_task);
}

bool words_busy(const char *path)
{
    if (!s_lock) return false;
    lock();
    const bool b = s_state == WORDS_BUSY && !strcmp(s_path, path);
    unlock();
    return b;
}

words_state_t words_take(char *path, size_t cap, char **text)
{
    *text = NULL;
    if (!s_lock) return WORDS_IDLE;
    lock();
    const words_state_t st = s_state == WORDS_BUSY ? WORDS_IDLE : s_state;
    if (st != WORDS_IDLE) {
        snprintf(path, cap, "%s", s_path);
        *text = s_text;
        s_text = NULL;
        s_state = WORDS_IDLE;
    }
    unlock();
    return st;
}
#endif
