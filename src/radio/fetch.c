#include "radio/fetch.h"
#include "webtext/webtext.h"
#include "esp_crt_bundle.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "esp_tls.h"
#include <errno.h>
#include <string.h>
#include <strings.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <netinet/in.h>

static const char *TAG = "fetch";

#define HOPS       6
#define SEC        1000000ll
/* Whoever answers may send a byte now and then for ever, so nothing waits only for "something". */
#define TCP_US     (8 * SEC)                 /* until it takes the call; esp_tls waits that long in one piece */
#define CONNECT_US (15 * SEC)                /* …and has shown who it is */
#define SILENT_US  (12 * SEC)                /* nothing for so long: it is gone */
#define HEAD_US    (15 * SEC)                /* its header, and how long that can be */
#define HEAD_MAX   (16 * 1024)
#define SOUND_US   (30 * SEC)                /* the first frame of sound */
#define BODY_US    (60 * SEC)                /* all of an answer that isn't sound */
#define BODY_MAX   (1024 * 1024)
#define BUF        4096
#define REQ        (AIR_HOP + 400)

typedef struct { bool (*go_on)(void *); void *arg; } asker_t;

/* 1: there is something to do, 0: not yet, -1: broken */
static int wait_for(esp_tls_t *t, bool to_write)
{
    int fd;
    if (!to_write && esp_tls_get_bytes_avail(t) > 0) return 1;
    if (esp_tls_get_conn_sockfd(t, &fd) != ESP_OK || fd < 0) return -1;
    fd_set s;
    FD_ZERO(&s);
    FD_SET(fd, &s);
    struct timeval tv = { .tv_usec = 200000 };
    return select(fd + 1, to_write ? NULL : &s, to_write ? &s : NULL, NULL, &tv);
}

/* 1: at home, 0: out there, -1: not connected. Asked of the connection, not of the name: a name can change its mind. */
static int at_home(esp_tls_t *t)
{
    int fd;
    struct sockaddr_storage a;
    socklen_t n = sizeof a;
    if (esp_tls_get_conn_sockfd(t, &fd) != ESP_OK || fd < 0 || getpeername(fd, (struct sockaddr *)&a, &n) != 0) return -1;
    if (a.ss_family == AF_INET) return air_at_home((const uint8_t *)&((const struct sockaddr_in *)&a)->sin_addr, 4);
    if (a.ss_family == AF_INET6) return air_at_home((const uint8_t *)&((const struct sockaddr_in6 *)&a)->sin6_addr, 16);
    return 1;
}

static bool would_wait(ssize_t n, bool tls) { return n == ESP_TLS_ERR_SSL_WANT_READ || n == ESP_TLS_ERR_SSL_WANT_WRITE || (!tls && n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)); }

/* *home: may it be a device in the house? Afterwards: is it one */
static esp_tls_t *connect_to(char req[REQ], const char *url, const air_to_t *to, bool titles, uint64_t from, bool *home, const asker_t *q)
{
    bool tls;
    char host[128];
    uint16_t port;
    const char *path;
    if (!web_url_split(url, &tls, host, sizeof host, &port, &path)) return NULL;
    const int more = to->post ? (int)strlen(to->post) : 0, n = more ? air_post(req, REQ, host, port, tls, path, to->action, (size_t)more) : air_request(req, REQ, host, port, tls, path, titles, from);
    esp_tls_t *t = n ? esp_tls_init() : NULL;
    if (!t) return NULL;
    const esp_tls_cfg_t cfg = { .crt_bundle_attach = esp_crt_bundle_attach, .is_plain_tcp = !tls, .non_block = true, .timeout_ms = (int)(TCP_US / 1000) };
    const int64_t t0 = esp_timer_get_time();
    const char *why = "no answer";
    int up = 0, sent = 0;
    while (!up && q->go_on(q->arg) && esp_timer_get_time() - t0 < CONNECT_US) {
        up = esp_tls_conn_new_async(host, (int)strlen(host), port, &cfg, t);
        if (!up && (at_home(t) < 0 || wait_for(t, false) < 0)) break;       /* it hasn't even taken the call */
    }
    /* without TLS the call may still be going out */
    while (up == 1 && !tls && at_home(t) < 0) {
        const int there = q->go_on(q->arg) && esp_timer_get_time() - t0 < TCP_US ? wait_for(t, true) : -1;
        if (there < 0 || (there && at_home(t) < 0)) up = -1;
    }
    if (up == 1) {
        const bool is = at_home(t) != 0;
        if (is && !*home) { why = "it is in the house, and nobody here asked for that"; up = -1; }
        *home = is;
    }
    while (up == 1 && sent < n + more) {
        if (!q->go_on(q->arg) || esp_timer_get_time() - t0 > CONNECT_US) break;
        const ssize_t k = sent < n ? esp_tls_conn_write(t, req + sent, (size_t)(n - sent)) : esp_tls_conn_write(t, to->post + sent - n, (size_t)(n + more - sent));
        if (k > 0) { sent += (int)k; continue; }
        if (!would_wait(k, tls) || wait_for(t, true) < 0) break;
    }
    if (sent == n + more) return t;
    ESP_LOGW(TAG, "no connection to %s:%u: %s", host, port, why);
    esp_tls_conn_destroy(t);
    return NULL;
}

/* has it had its time? began: when it was asked; heard: when the last of it came; got: bytes */
static bool too_long(const air_t *a, int64_t began, int64_t heard, size_t got)
{
    const int64_t now = esp_timer_get_time();
    if (now - heard > SILENT_US) return true;
    if (!a->in_body) return now - began > HEAD_US || got > HEAD_MAX;
    if (a->to.file) return false;
    if (a->to.body) return now - began > BODY_US || got > BODY_MAX;
    return !a->frames && now - began > SOUND_US;
}

fetch_t fetch(air_t *a, const char *url, const air_to_t *to, bool home, bool (*go_on)(void *), void *arg)
{
    uint8_t *buf = heap_caps_malloc(BUF + AIR_HOP + REQ, MALLOC_CAP_SPIRAM);
    if (!buf) return FETCH_NO_MEMORY;
    char *const at = (char *)buf + BUF, *const req = at + AIR_HOP;
    const asker_t q = { go_on, arg };
    strlcpy(at, url, AIR_HOP);
    const bool file = to->file || to->song;
    fetch_t res = FETCH_NO_ANSWER;
    for (int hop = 0; hop < HOPS; hop++) {
        air_begin(a, at, to);
        const bool tls = !strncasecmp(at, "https:", 6);
        esp_tls_t *t = go_on(arg) ? connect_to(req, at, to, !to->body && !to->song, file ? to->from : 0, &home, &q) : NULL;
        res = go_on(arg) ? FETCH_NO_ANSWER : FETCH_STOPPED;
        if (!t) break;
        air_result_t rc = AIR_OK;
        size_t got = 0;
        const int64_t began = esp_timer_get_time();
        for (int64_t heard = began;;) {
            if (!go_on(arg)) { res = FETCH_STOPPED; break; }
            if (too_long(a, began, heard, got)) { ESP_LOGW(TAG, "it takes too long"); break; }
            const int there = wait_for(t, false);
            if (there < 0) break;
            if (!there) continue;
            const ssize_t n = esp_tls_conn_read(t, buf, BUF);
            if (would_wait(n, tls)) continue;
            if (n <= 0) {
                rc = air_end(a);
                if (!rc && a->in_body && (!file || air_whole(a) || (!n && !a->chunked && a->length == UINT64_MAX))) res = FETCH_OK;
                break;
            }
            heard = esp_timer_get_time();
            got += (size_t)n;
            if (got > BODY_MAX) got = BODY_MAX + 1;                          /* a station goes on for days */
            if ((rc = air_feed(a, buf, (size_t)n)) != AIR_OK) break;
            if (file && air_whole(a)) { res = go_on(arg) ? FETCH_OK : FETCH_STOPPED; break; }      /* some don't hang up */
        }
        esp_tls_conn_destroy(t);
        if (rc == AIR_REFUSED) { ESP_LOGW(TAG, "refused: %d", a->status); res = FETCH_REFUSED; }
        if (rc == AIR_CANT_PLAY) res = FETCH_CANT_PLAY;
        if (rc != AIR_GO_TO || res == FETCH_STOPPED) break;
        strlcpy(at, a->url, AIR_HOP);
        res = FETCH_REFUSED;                 /* sent round in circles */
        /* Many stations are at http for the sound. The directory has no reason to be. */
        if (to->body && tls && strncasecmp(at, "https:", 6)) { ESP_LOGW(TAG, "sent to an open connection"); break; }
    }
    heap_caps_free(buf);
    return res;
}
