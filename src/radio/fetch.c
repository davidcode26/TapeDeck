#include "radio/fetch.h"
#include "esp_crt_bundle.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "esp_tls.h"
#include <string.h>
#include <sys/select.h>

static const char *TAG = "fetch";

#define HOPS       6
#define CONNECT_MS 8000
#define SILENT_US  (12 * 1000000ll)          /* nothing for so long: it is gone */
#define BUF        4096

static esp_tls_t *connect_to(const char *url, bool titles)
{
    bool tls;
    char host[128], req[AIR_URL + 300];
    uint16_t port;
    const char *path;
    if (!air_split_url(url, &tls, host, sizeof host, &port, &path)) return NULL;
    const int n = air_request(req, sizeof req, host, port, tls, path, titles);
    esp_tls_t *t = n ? esp_tls_init() : NULL;
    if (!t) return NULL;
    const esp_tls_cfg_t cfg = { .crt_bundle_attach = esp_crt_bundle_attach, .is_plain_tcp = !tls, .timeout_ms = CONNECT_MS };
    int sent = 0;
    if (esp_tls_conn_new_sync(host, (int)strlen(host), port, &cfg, t) == 1)
        for (ssize_t k; sent < n && (k = esp_tls_conn_write(t, req + sent, (size_t)(n - sent))) > 0; ) sent += (int)k;
    if (sent == n) return t;
    ESP_LOGW(TAG, "no connection to %s:%u", host, port);
    esp_tls_conn_destroy(t);
    return NULL;
}

/* 1: something is there to read, 0: not yet, -1: broken */
static int wait_for(esp_tls_t *t)
{
    int fd;
    if (esp_tls_get_bytes_avail(t) > 0) return 1;
    if (esp_tls_get_conn_sockfd(t, &fd) != ESP_OK || fd < 0) return -1;
    fd_set r;
    FD_ZERO(&r);
    FD_SET(fd, &r);
    struct timeval tv = { .tv_usec = 200000 };
    return select(fd + 1, &r, NULL, NULL, &tv);
}

fetch_t fetch(air_t *a, const char *url, const air_to_t *to, bool (*go_on)(void *), void *arg)
{
    uint8_t *buf = heap_caps_malloc(BUF, MALLOC_CAP_SPIRAM);
    if (!buf) return FETCH_NO_MEMORY;
    char at[AIR_URL];
    strlcpy(at, url, sizeof at);
    fetch_t res = FETCH_NO_ANSWER;
    for (int hop = 0; hop < HOPS; hop++) {
        air_begin(a, at, to);
        res = go_on(arg) ? FETCH_NO_ANSWER : FETCH_STOPPED;
        esp_tls_t *t = res == FETCH_STOPPED ? NULL : connect_to(at, !to->body);
        if (!t) break;
        air_result_t rc = AIR_OK;
        for (int64_t heard = esp_timer_get_time();;) {
            if (!go_on(arg)) { res = FETCH_STOPPED; break; }
            const int there = wait_for(t);
            if (there < 0) break;
            if (!there) { if (esp_timer_get_time() - heard > SILENT_US) break; continue; }
            const ssize_t n = esp_tls_conn_read(t, buf, BUF);
            if (n == ESP_TLS_ERR_SSL_WANT_READ || n == ESP_TLS_ERR_SSL_WANT_WRITE) continue;
            if (n <= 0) { rc = air_end(a); if (!rc && a->in_body) res = FETCH_OK; break; }
            heard = esp_timer_get_time();
            if ((rc = air_feed(a, buf, (size_t)n)) != AIR_OK) break;
        }
        esp_tls_conn_destroy(t);
        if (rc == AIR_REFUSED) { ESP_LOGW(TAG, "refused: %d", a->status); res = FETCH_REFUSED; }
        if (rc == AIR_CANT_PLAY) res = FETCH_CANT_PLAY;
        if (rc != AIR_GO_TO || res == FETCH_STOPPED) break;
        strlcpy(at, a->url, sizeof at);
        res = FETCH_REFUSED;                 /* sent round in circles */
    }
    heap_caps_free(buf);
    return res;
}
