#include "radio/far.h"
#include "app/psram.h"
#include "server/server.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include <string.h>

static const char *TAG = "far";

#define KEPT  (64 * 1024)
#define STEP  (128 * 1024)                   /* what is so little further on comes sooner than a new connection would */

static uint8_t    *s_kept;                   /* byte n of the file is at n % KEPT. Made once, and stays */
static uint64_t    s_lo, s_hi;               /* these are there; the connection goes on at s_hi */
static uint64_t    s_size;                   /* 0: not known yet */
static fetching_t *s_conn;                   /* NULL: none */
static bool        s_begun, s_news, s_patient;           /* its first bytes have come; any have since the last trouble */
static air_t      *s_air;
static far_ask_t   s_ask;
static fetch_t     s_trouble;
static char        s_url[AIR_URL] IN_PSRAM;           /* "": to be asked for */

static void on_bytes(void *ctx, const uint8_t *p, size_t n)
{
    (void)ctx;
    if (!s_begun) { s_begun = true; s_lo = s_hi = s_air->partial ? s_air->to.from : 0; }
    s_news = true;
    while (n) {
        const size_t at = (size_t)(s_hi % KEPT), k = n < KEPT - at ? n : KEPT - at;
        memcpy(s_kept + at, p, k);
        s_hi += k;
        p += k;
        n -= k;
    }
    if (s_hi - s_lo > KEPT) s_lo = s_hi - KEPT;
}

static bool gone(fetch_t why) { s_trouble = why; return false; }

static void hang_up(void)
{
    fetch_end(s_conn);
    s_conn = NULL;
}

/* it is gone: again, after a while */
static bool lost(fetch_t why)
{
    hang_up();
    if (!s_ask.go_on(s_ask.arg)) return gone(FETCH_STOPPED);
    if (why != FETCH_NO_ANSWER) return gone(why);
    const bool news = s_news;
    s_news = false;
    s_url[0] = 0;                            /* it may be somewhere else now */
    return s_ask.again(s_ask.arg, why, news) || gone(s_ask.go_on(s_ask.arg) ? why : FETCH_STOPPED);
}

static bool begin_at(uint64_t at)
{
    fetch_t r = FETCH_OK;
    if (!s_url[0] && (r = sv_song_url(s_url, sizeof s_url, s_ask.id, true, 0, s_ask.go_on, s_ask.arg)) != FETCH_OK) { s_url[0] = 0; return lost(r); }
    const air_to_t to = { .body = on_bytes, .file = true, .from = at };
    s_begun = false;
    if ((r = fetch_begin(&s_conn, s_air, s_url, &to, true, s_ask.go_on, s_ask.arg)) != FETCH_OK) return lost(r);
    if (!s_size) s_size = s_air->length == UINT64_MAX ? s_ask.size : s_air->length + (s_air->partial ? at : 0);
    if (!s_size) return gone(FETCH_CANT_PLAY);             /* it is made while it is sent: that is no file */
    if (!s_begun) s_lo = s_hi = s_air->partial ? at : 0;
    if (at && !s_air->partial) ESP_LOGW(TAG, "this server only begins at the beginning");
    return true;
}

/* one step towards having that byte. false: it can't be had */
static bool nearer(uint64_t at)
{
    if (s_trouble) return false;
    if (s_conn && (at < s_lo || (at > s_hi + STEP && (s_air->partial || !s_air->to.from)))) hang_up();
    if (!s_conn) return begin_at(at);
    if (at > s_hi + STEP && !s_patient) return gone(FETCH_CANT_PLAY);
    return fetch_more(s_conn) || lost(FETCH_NO_ANSWER);
}

static size_t far_read(void *ctx, uint64_t at, void *buf, size_t n)
{
    (void)ctx;
    size_t done = 0;
    while (done < n && (!s_size || at < s_size)) {
        if (at < s_lo || at >= s_hi) { if (nearer(at)) continue; break; }
        const size_t in = (size_t)(at % KEPT);
        size_t k = n - done < KEPT - in ? n - done : KEPT - in;
        if (k > s_hi - at) k = (size_t)(s_hi - at);
        memcpy((uint8_t *)buf + done, s_kept + in, k);
        done += k;
        at += k;
    }
    return done;
}

static uint64_t far_size(void *ctx)
{
    (void)ctx;
    while (!s_size && nearer(0)) { }
    return s_size;
}

static void far_close(void *ctx) { (void)ctx; hang_up(); }

bf_t *far_open(air_t *a, const far_ask_t *ask)
{
    static const bf_source_t src = { .read = far_read, .size = far_size, .close = far_close };
    if (!s_kept && !(s_kept = heap_caps_malloc(KEPT, MALLOC_CAP_SPIRAM))) return NULL;
    s_air = a;
    s_ask = *ask;
    s_lo = s_hi = s_size = 0;
    s_news = s_patient = false;
    s_trouble = FETCH_OK;
    s_url[0] = 0;
    return bf_from(&src, NULL);
}

void    far_patient(bool on) { s_patient = on; }
fetch_t far_trouble(void)    { return s_trouble; }
