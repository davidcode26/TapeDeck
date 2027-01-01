/* See web_put.h */
#ifdef TD_HEADLESS
#include "board/web_put.h"
#include "app/app_events.h"
#include "app/disk.h"
#include "app/update.h"
#include "audiofiles/bigfile.h"
#include "board/board.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/task.h"
#include "lib/library.h"
#include "net/net_wifi.h"
#include "rec/rec_files.h"
#include "rec/recorder.h"
#include "server/put_path.h"
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define PART  TD_ROOT "/.upload"                /* what isn't whole yet */
#define PIECE 32768
#define LEAVE (4u << 20)                        /* bytes of the card for the deck's own files */
#define SAME  20                                /* so many files of one name */
static const char TAG[] = "upload";

static atomic_bool s_taking;
static _Atomic uint32_t s_new_at;               /* ms: a song came then, and the library hasn't looked since */

static uint32_t ms(void) { return (uint32_t)(esp_timer_get_time() / 1000) | 1; }

/* Another site's page can make a browser send something here, but not with a header of ours without asking first */
static bool ours(httpd_req_t *r) { return httpd_req_get_hdr_value_len(r, "X-Deck") != 0; }
static esp_err_t say(httpd_req_t *r, const char *what) { httpd_resp_set_type(r, "text/plain"); return httpd_resp_sendstr(r, what); }

/* n bytes, or fewer at the end or if no more come for 30 s */
static size_t take(httpd_req_t *r, char *to, size_t n)
{
    size_t got = 0;
    int64_t since = esp_timer_get_time();
    while (got < n) {
        const int k = httpd_req_recv(r, to + got, n - got);
        if (k > 0) { got += (size_t)k; since = esp_timer_get_time(); }
        else if (k != HTTPD_SOCK_ERR_TIMEOUT || esp_timer_get_time() - since > 30 * 1000000LL) break;
    }
    return got;
}
/* Where it goes: "send" and the path; or why not */
static const char *where(const char *asked, uint64_t size, char out[LIB_PATH_MAX])
{
    char path[LIB_PATH_MAX];
    uint64_t total, left;
    if (!put_path(TD_LIB_DIR, asked, path, sizeof path)) return "no";
    for (int k = 1; k <= SAME; k++) {
        if (!put_path_other(path, k, out, LIB_PATH_MAX)) return "no";
        bf_t *f = rf_exists(out) ? bf_open(out, BF_READ) : NULL;
        if (!f) {
            if (rf_exists(out)) continue;
            return board_sd_space(&total, &left) && size + LEAVE > left ? "full" : "send";
        }
        const uint64_t is = bf_size(f);
        bf_close(f);
        if (is == size) return "have";
    }
    return "no";
}
esp_err_t web_have(httpd_req_t *r)
{
    char b[LIB_PATH_MAX + 24], path[LIB_PATH_MAX], *line;
    if (!ours(r) || r->content_len >= sizeof b || take(r, b, r->content_len) != r->content_len) return ESP_FAIL;
    b[r->content_len] = 0;
    const uint64_t size = strtoull(b, &line, 10);
    return say(r, *line == '\n' ? where(line + 1, size, path) : "no");
}
static void put_task(void *arg)                 /* only there for as long as it takes */
{
    httpd_req_t *r = arg;
    char asked[LIB_PATH_MAX], path[LIB_PATH_MAX];
    size_t n = 0, left = r->content_len;
    char *buf = heap_caps_malloc(PIECE, MALLOC_CAP_SPIRAM);
    const char *said = "bad";
    const int64_t from = esp_timer_get_time();
    disk_back();
    net_quick(true);
    while (n < sizeof asked && left && take(r, asked + n, 1) == 1) { left--; if (asked[n] == '\n') break; n++; }
    if (buf && n < sizeof asked && asked[n] == '\n') {
        const size_t size = left;
        asked[n] = 0;
        char how[8] = "";
        const bool test = httpd_req_get_hdr_value_str(r, "X-Deck", how, sizeof how) == ESP_OK && !strcmp(how, "test");      /* how fast is it? Nothing is kept */
        int64_t came = 0, waited = 0, wrote = 0, t = esp_timer_get_time();
#define TOOK(what) do { const int64_t t1 = esp_timer_get_time(); what += t1 - t; t = t1; } while (0)
        said = where(asked, size, path);
        if (!strcmp(said, "send")) {
            bf_t *f = bf_open(PART, BF_CREATE);
            bool ok = f != NULL;
            said = ok ? "bad" : "full";
            while (ok && left) {
                const size_t k = left < PIECE ? left : PIECE;
                if (take(r, buf, k) != k) { ok = false; break; }
                left -= k;
                TOOK(came);
                while (!disk_free()) vTaskDelay(pdMS_TO_TICKS(20));
                TOOK(waited);
                if (bf_write(f, buf, k) != k) { ok = false; said = "full"; }
                TOOK(wrote);
            }
            if (f && bf_close(f) && ok) { ok = false; said = "full"; }
            TOOK(wrote);
            if (ok && test) { remove(PART); said = "ok"; }
            else if (ok) {
                char *end = strrchr(path, '/');
                *end = 0;
                ok = rf_mkdirs(path) == 0;
                *end = '/';
                if (ok) ok = !rf_exists(path) && rename(PART, path) == 0;
                if (ok) { said = "ok"; atomic_store(&s_new_at, ms()); }
            }
            if (!ok) remove(PART);
            ESP_LOGI(TAG, "%s: %u KB in %u ms (%u to come over the Wi-Fi, %u for the stick to be free, %u to write): %s", path, (unsigned)(size / 1024), (unsigned)((esp_timer_get_time() - from) / 1000),
                     (unsigned)(came / 1000), (unsigned)(waited / 1000), (unsigned)(wrote / 1000), said);
        }
    }
    net_quick_for(5000);                                    /* the next file comes at once */
    net_quick(false);
    say(r, said);
    const httpd_handle_t h = r->handle;
    const int fd = httpd_req_to_sockfd(r);
    httpd_req_async_handler_complete(r);
    if (left) httpd_sess_trigger_close(h, fd);              /* the rest of the file would be taken for the next question */
    free(buf);
    atomic_store(&s_taking, false);
    vTaskDeleteWithCaps(NULL);
}
bool web_putting(void) { return atomic_load(&s_taking); }
esp_err_t web_put(httpd_req_t *r)
{
    httpd_req_t *own = NULL;
    if (!ours(r)) return ESP_FAIL;
    if (!update_installing() && !atomic_exchange(&s_taking, true)) {
        if (httpd_req_async_handler_begin(r, &own) == ESP_OK) {
            if (xTaskCreatePinnedToCoreWithCaps(put_task, "upload", 8192, own, 2, NULL, 0, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) == pdPASS) return ESP_OK;
            httpd_req_async_handler_complete(own);
        }
        atomic_store(&s_taking, false);
    }
    httpd_resp_set_status(r, "503 Service Unavailable");
    say(r, "busy");
    return ESP_FAIL;                                        /* and the line is closed: the file is still coming */
}
void web_put_turn(void)
{
    const uint32_t at = atomic_load(&s_new_at);
    if (!at || atomic_load(&s_taking) || ms() - at < 3000) return;
    lib_status_t s;
    library_status(&s);
    if (!s.scanning && td_post(TD_EVT_UI_REBUILD_LIBRARY, NULL, 0) == ESP_OK) atomic_store(&s_new_at, 0);
}
#endif
