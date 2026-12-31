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
#ifdef TD_NO_HTTPS                          /* the boards (src/CMakeLists.txt): a secure connection takes tens of KB of the chip's own memory */
    if (tls) { ESP_LOGW(TAG, "no https on this deck: %s", host); return NULL; }
#endif
    const int more = to->post ? (int)strlen(to->post) : 0, n = more ? air_post(req, REQ, host, port, tls, path, to->action, (size_t)more) : air_request(req, REQ, host, port, tls, path, titles, from);
    esp_tls_t *t = n ? esp_tls_init() : NULL;
    if (!t) return NULL;
#ifdef TD_NO_HTTPS
    const esp_tls_cfg_t cfg = { .is_plain_tcp = true,
#else
    const esp_tls_cfg_t cfg = { .crt_bundle_attach = esp_crt_bundle_attach, .is_plain_tcp = !tls,
#endif
 .non_block = true, .timeout_ms = (int)(TCP_US / 1000) };
    const int64_t t0 = esp_timer_get_time();
    const char *why = "no answer";
    int up = 0, sent = 0;
    while (!up && q->go_on(q->arg) && esp_timer_get_time() - t0 < CONNECT_US) {
        up = esp_tls_conn_new_async(host, (int)strlen(host), port, &cfg, t);
        if (!up && (at_home(t) < 0 || wait_for(t, false) < 0)) break;       /* it hasn't even taken the call */
    }
    /* Without TLS the call is still going out. Who is called is known from the first moment (lwIP's getpeername), but nothing can be sent
     * until it is taken: that is when the socket can be written to */
    for (int there = 0; up == 1 && !tls && there <= 0;) {
        there = q->go_on(q->arg) && esp_timer_get_time() - t0 < TCP_US ? wait_for(t, true) : -1;
        int fd, bad = 0;
        socklen_t n_bad = sizeof bad;
        if (there < 0 || (there && (esp_tls_get_conn_sockfd(t, &fd) != ESP_OK || getsockopt(fd, SOL_SOCKET, SO_ERROR, &bad, &n_bad) != 0 || bad || at_home(t) < 0))) up = -1;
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

struct fetching {
    air_t        *a;
    air_to_t      to;
    asker_t       q;
    esp_tls_t    *t;                         /* NULL: hung up */
    bool          home, tls, file;
    air_result_t  rc;                        /* how the answer ended, */
    fetch_t       res;                       /* and what that means */
    int64_t       began, heard;
    size_t        got;
    int           hop;
    char          at[AIR_HOP], req[REQ];
    uint8_t       buf[BUF];
};

/* takes what has come. false: that was all of it, res says why */
static bool step(fetching_t *f)
{
    air_t *const a = f->a;
    if (!f->q.go_on(f->q.arg)) { f->res = FETCH_STOPPED; return false; }
    if (too_long(a, f->began, f->heard, f->got)) { ESP_LOGW(TAG, "it takes too long"); return false; }
    const int there = wait_for(f->t, false);
    if (there < 0) return false;
    if (!there) return true;
    const ssize_t n = esp_tls_conn_read(f->t, f->buf, BUF);
    if (would_wait(n, f->tls)) return true;
    if (n <= 0) {
        f->rc = air_end(a);
        if (!f->rc && a->in_body && (!f->file || air_whole(a) || (!n && !a->chunked && a->length == UINT64_MAX))) f->res = FETCH_OK;
        return false;
    }
    f->heard = esp_timer_get_time();
    f->got += (size_t)n;
    if (f->got > BODY_MAX) f->got = BODY_MAX + 1;                    /* a station goes on for days */
    if ((f->rc = air_feed(a, f->buf, (size_t)n)) != AIR_OK) return false;
    if (a->list && air_whole(a)) { f->rc = air_end(a); return false; }           /* it names the station: the rest is somewhere else */
    if (f->file && air_whole(a)) { f->res = f->q.go_on(f->q.arg) ? FETCH_OK : FETCH_STOPPED; return false; }      /* some don't hang up */
    return true;
}

static void hang_up(fetching_t *f)
{
    if (f->t) esp_tls_conn_destroy(f->t);
    f->t = NULL;
    if (f->rc == AIR_REFUSED) { ESP_LOGW(TAG, "refused: %d", f->a->status); f->res = FETCH_REFUSED; }
    if (f->rc == AIR_CANT_PLAY) f->res = FETCH_CANT_PLAY;
}

/* it is over: hangs up. true: it is somewhere else, which is the next to be called */
static bool sent_on(fetching_t *f)
{
    hang_up(f);
    if (f->rc != AIR_GO_TO || f->res == FETCH_STOPPED) return false;
    strlcpy(f->at, f->a->url, AIR_HOP);
    f->res = FETCH_REFUSED;                  /* sent round in circles */
    f->hop++;
    /* Many stations are at http for the sound. The directory has no reason to be. */
    if (f->to.body && f->tls && strncasecmp(f->at, "https:", 6)) { ESP_LOGW(TAG, "sent to an open connection"); return false; }
    return true;
}

/* Calls, and goes where it is sent, until an answer has begun (false: or it has ended already, or there is none) */
static bool call(fetching_t *f)
{
    air_t *const a = f->a;
    while (f->hop < HOPS) {
        air_begin(a, f->at, &f->to);
        f->rc = AIR_OK;
        f->got = 0;
        f->tls = !strncasecmp(f->at, "https:", 6);
        f->t = f->q.go_on(f->q.arg) ? connect_to(f->req, f->at, &f->to, !f->to.body && !f->to.song, f->file ? f->to.from : 0, &f->home, &f->q) : NULL;
        f->res = f->q.go_on(f->q.arg) ? FETCH_NO_ANSWER : FETCH_STOPPED;
        if (!f->t) return false;
        f->began = f->heard = esp_timer_get_time();
        bool more;
        while ((more = step(f)) && !a->in_body) { }
        if (more) return true;
        if (!sent_on(f)) return false;
    }
    return false;
}

static fetching_t *ask(air_t *a, const char *url, const air_to_t *to, bool home, bool (*go_on)(void *), void *arg)
{
    fetching_t *f = heap_caps_calloc(1, sizeof *f, MALLOC_CAP_SPIRAM);
    if (!f) return NULL;
    f->a = a;
    f->to = *to;
    f->q = (asker_t){ go_on, arg };
    f->home = home;
    f->file = to->file || to->song;
    f->res = FETCH_NO_ANSWER;
    strlcpy(f->at, url, sizeof f->at);
    return f;
}

fetch_t fetch(air_t *a, const char *url, const air_to_t *to, bool home, bool (*go_on)(void *), void *arg)
{
    fetching_t *f = ask(a, url, to, home, go_on, arg);
    if (!f) return FETCH_NO_MEMORY;
    while (call(f)) {
        while (step(f)) { }
        if (!sent_on(f)) break;              /* a playlist, which was the body, does */
    }
    const fetch_t res = f->res;
    heap_caps_free(f);
    return res;
}

/* ---- a piece at a time ---- */
fetch_t fetch_begin(fetching_t **out, air_t *a, const char *url, const air_to_t *to, bool home, bool (*go_on)(void *), void *arg)
{
    *out = NULL;
    fetching_t *f = ask(a, url, to, home, go_on, arg);
    if (!f) return FETCH_NO_MEMORY;
    if (call(f) || f->res == FETCH_OK) { *out = f; return FETCH_OK; }
    const fetch_t res = f->res;
    heap_caps_free(f);
    return res;
}

bool fetch_more(fetching_t *f)
{
    const uint64_t had = f->a->passed;
    f->heard = esp_timer_get_time();         /* until now it was us who didn't listen */
    while (f->t && f->a->passed == had) if (!step(f)) hang_up(f);
    return f->a->passed != had;
}

void fetch_end(fetching_t *f)
{
    if (!f) return;
    if (f->t) esp_tls_conn_destroy(f->t);
    heap_caps_free(f);
}
