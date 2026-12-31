/* Getting an address (fetch.c) from servers that mean no good: they answer a byte at a time, never finish, send us
 * into the house or from a safe connection to an open one. The clock is pretended: a day passes in a moment. */
#include "radio/fetch.h"
#include "esp_tls.h"
#include "esp_timer.h"
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/select.h>
#include <sys/socket.h>
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); exit(1); } } while (0)

typedef struct {
    const char *host, *ip;
    int no_call;                    /* never takes the call */
    int64_t shake;                  /* how long it draws out showing who it is */
    const char *head;               /* what it answers, … */
    int64_t each;                   /* … one byte in so many us; 0: at once */
    int then;                       /* 0: hangs up, 1: sound for ever, 2: 'x' for ever, 3: nothing any more, 4: a new title after each byte */
    int64_t stop;                   /* how long the sound goes on */
} server_t;
static const server_t *s_srv; static int s_nsrv;
static int64_t s_now, s_since; static const server_t *s_at; static size_t s_given; static bool s_tls, s_up;
static int s_calls, s_asked, s_open, s_titles, s_frames; static int64_t s_stop_at;

int64_t esp_timer_get_time(void) { return s_now; }
esp_err_t esp_crt_bundle_attach(void *c) { (void)c; return 0; }
esp_tls_t *esp_tls_init(void) { s_open++; s_at = NULL; s_up = false; return calloc(1, sizeof(esp_tls_t)); }
int esp_tls_conn_destroy(esp_tls_t *t) { s_open--; free(t); return 0; }
int esp_tls_conn_new_async(const char *h, int n, int port, const esp_tls_cfg_t *c, esp_tls_t *t)
{
    CHECK(c->non_block && c->crt_bundle_attach && port && (size_t)n == strlen(h));
    if (!t->state++) {
        s_calls++; s_tls = !c->is_plain_tcp; s_since = s_now; s_given = 0;
        for (int i = 0; i < s_nsrv; i++) if (!strcmp(s_srv[i].host, h)) s_at = &s_srv[i];
        if (!s_at) return -1;
        if (!s_tls) return 1;                              /* it is still ringing */
        if (s_at->no_call) { s_now += c->timeout_ms * 1000ll; return 0; }
        s_up = true;
    }
    if (s_now - s_since < s_at->shake) return 0;
    s_since = s_now;
    return 1;
}
esp_err_t esp_tls_get_conn_sockfd(esp_tls_t *t, int *fd) { (void)t; *fd = 3; return 0; }
ssize_t esp_tls_get_bytes_avail(esp_tls_t *t) { (void)t; return 0; }
int fake_getsockopt(int fd, int level, int what, void *v, socklen_t *n) { (void)fd; (void)level; (void)what; (void)n; *(int *)v = 0; return 0; }      /* the call is taken */
int fake_getpeername(int fd, struct sockaddr *a, socklen_t *n)
{
    (void)fd; (void)n;
    if (!s_up) return -1;
    if (strchr(s_at->ip, ':')) { a->sa_family = AF_INET6; CHECK(inet_pton(AF_INET6, s_at->ip, &((struct sockaddr_in6 *)(void *)a)->sin6_addr) == 1); }
    else { a->sa_family = AF_INET; CHECK(inet_pton(AF_INET, s_at->ip, &((struct sockaddr_in *)(void *)a)->sin_addr) == 1); }
    return 0;
}
static bool there(void)
{
    if (s_tls && s_now - s_since < s_at->shake) return true;                         /* drips of the handshake */
    const size_t all = strlen(s_at->head);
    if (s_given >= all && s_at->then == 3) return false;
    return !s_at->each || s_now - s_since >= (int64_t)(s_given + 1) * s_at->each;
}
int fake_select(int n, fd_set *r, fd_set *w, fd_set *e, struct timeval *tv)
{
    (void)n; (void)e;
    if (w) { if (!s_up && !s_at->no_call) { s_up = true; return 1; } if (s_up) return 1; s_now += tv->tv_usec; return 0; }
    CHECK(r);
    if (there()) { s_now += 1000; return 1; }
    s_now += tv->tv_usec;
    return there();
}
ssize_t esp_tls_conn_write(esp_tls_t *t, const void *p, size_t n) { (void)t; CHECK(s_up && !memcmp(p, "GET ", 4)); s_asked++; s_since = s_now; return (ssize_t)n; }
ssize_t esp_tls_conn_read(esp_tls_t *t, void *p, size_t n)
{
    (void)t;
    static const uint8_t hdr[4] = { 0xFF, 0xFB, 0x90, 0x00 };                        /* 128 kbit/s, 44.1 kHz: 417 bytes */
    const size_t all = strlen(s_at->head);
    if (s_given < all) { const size_t k = s_at->each ? 1 : all - s_given < n ? all - s_given : n; memcpy(p, s_at->head + s_given, k); s_given += k; return (ssize_t)k; }
    if (!s_at->then) return 0;
    if (s_at->then == 2) { memset(p, 'x', n); const size_t k = s_at->each ? 1 : n; s_given += k; return (ssize_t)k; }
    if (s_at->stop && s_now - s_since > s_at->stop) return 0;
    if (s_at->then == 4) {                                 /* a byte of sound, 16 of title: metaint is 1 */
        uint8_t b[18]; size_t at = (s_given - all) / 18; static int no;
        b[0] = at % 417 < 4 ? hdr[at % 417] : 0; b[1] = 1; memset(b + 2, 0, 16); snprintf((char *)b + 2, 16, "StreamTitle='%c", 'a' + no++ % 26);
        memcpy(p, b, 18); s_given += 18; s_now += 50; return 18;
    }
    uint8_t *o = p; size_t k = n < 417 ? n : 417;
    for (size_t i = 0; i < k; i++) { const size_t at = (s_given - all + i) % 417; o[i] = at < 4 ? hdr[at] : 0; }
    s_given += k; s_now += 26000; return (ssize_t)k;
}

static void on_frame(void *c, const air_fmt_t *f, const uint8_t *d, size_t n) { (void)c; (void)d; CHECK(n == 417 && f->rate == 44100); s_frames++; }
static void on_title(void *c, const char *t) { (void)c; (void)t; s_titles++; }
static void on_body(void *c, const uint8_t *d, size_t n) { (void)d; *(size_t *)c += n; }
static bool go_on(void *a) { (void)a; return s_now < s_stop_at; }

static size_t s_body;
static fetch_t get(const server_t *s, int n, const char *url, bool dir, bool home, double *sec)
{
    static air_t a;
    const air_to_t snd = { .frame = on_frame, .title = on_title }, bdy = { .ctx = &s_body, .body = on_body };
    s_srv = s; s_nsrv = n; s_calls = s_asked = s_titles = s_frames = 0; s_body = 0;
    const int64_t t0 = s_now;
    s_stop_at = s_now + 86400ll * 1000000;
    const fetch_t r = fetch(&a, url, dir ? &bdy : &snd, home, go_on, NULL);
    *sec = (double)(s_now - t0) / 1e6;
    CHECK(!s_open);
    return r;
}
#define OK200 "HTTP/1.1 200 OK\r\n\r\n"
#define TO(u) "HTTP/1.1 302 Found\r\nLocation: " u "\r\n\r\n"

int main(void)
{
    double t;
    /* as it should be */
    const server_t good[] = { { "a.example", "93.184.216.34", .head = OK200, .then = 1, .stop = 3600ll * 1000000 }, { "6.example", "2606:2800:220:1::1", .head = OK200, .then = 1, .stop = 5000000 } };
    CHECK(get(good, 2, "http://a.example/live", false, false, &t) == FETCH_OK && t > 3599 && s_frames > 130000);
    CHECK(get(good, 2, "https://6.example:8443/", false, false, &t) == FETCH_OK && s_frames > 100);
    CHECK(get(good, 2, "http://nowhere.example/", false, false, &t) == FETCH_NO_ANSWER);

    /* nobody takes the call; a handshake a byte at a time; a header, sound and a list that never end */
    const server_t mute[] = { { "m.example", "93.184.216.34", .no_call = 1, .head = "" } };
    CHECK(get(mute, 1, "http://m.example/", false, false, &t) == FETCH_NO_ANSWER && t < 10 && !s_asked);
    CHECK(get(mute, 1, "https://m.example/", false, false, &t) == FETCH_NO_ANSWER && t < 10 && !s_asked);
    const server_t shake[] = { { "s.example", "93.184.216.34", .shake = 100000ll * 1000000, .head = OK200, .then = 1 } };
    CHECK(get(shake, 1, "https://s.example/", false, false, &t) == FETCH_NO_ANSWER && t < 16 && !s_asked);
    const server_t slow[] = { { "s.example", "93.184.216.34", .head = "HTTP/1.1 200 OK\r\nX: aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa", .each = 5000000, .then = 2 } };
    CHECK(get(slow, 1, "http://s.example/", false, false, &t) == FETCH_NO_ANSWER && t < 16);
    const server_t endless[] = { { "s.example", "93.184.216.34", .head = "HTTP/1.1 200 OK\r\nX: ", .then = 2 } };
    CHECK(get(endless, 1, "http://s.example/", false, false, &t) == FETCH_NO_ANSWER && t < 1);
    const server_t junk[] = { { "s.example", "93.184.216.34", .head = OK200, .each = 700000, .then = 2 } };
    CHECK(get(junk, 1, "http://s.example/", false, false, &t) == FETCH_NO_ANSWER && t < 46);
    CHECK(get(junk, 1, "http://s.example/", true, false, &t) == FETCH_NO_ANSWER && t < 62);
    const server_t flood[] = { { "s.example", "93.184.216.34", .head = OK200, .then = 2 } };
    CHECK(get(flood, 1, "http://s.example/", true, false, &t) == FETCH_NO_ANSWER && s_body <= 1100000);
    const server_t quiet[] = { { "s.example", "93.184.216.34", .head = OK200, .then = 3 } };
    CHECK(get(quiet, 1, "http://s.example/", false, false, &t) == FETCH_NO_ANSWER && t < 13);

    /* into the house: from a redirect, a playlist, a name that points there, an IPv6 that hides it */
    const server_t in[] = { { "r.example", "93.184.216.34", .head = TO("http://192.168.1.1/apply.cgi?reboot=1") }, { "192.168.1.1", "192.168.1.1", .head = OK200, .then = 1, .stop = 5000000 },
        { "l.example", "93.184.216.34", .head = "HTTP/1.1 200 OK\r\nContent-Type: audio/x-mpegurl\r\n\r\nhttp://192.168.1.1/x\n" }, { "n.example", "10.0.0.7", .head = OK200, .then = 1 },
        { "6.example", "fe80::1", .head = OK200, .then = 1 }, { "4.example", "::ffff:127.0.0.1", .head = OK200, .then = 1 },
        { "nas.local", "192.168.1.9", .head = TO("http://192.168.1.1/real") } };
    CHECK(get(in, 7, "http://r.example/", false, false, &t) == FETCH_NO_ANSWER && s_calls == 2 && s_asked == 1);
    CHECK(get(in, 7, "http://l.example/", false, false, &t) == FETCH_NO_ANSWER && s_calls == 2 && s_asked == 1);
    CHECK(get(in, 7, "http://n.example/", false, false, &t) == FETCH_NO_ANSWER && !s_asked);
    CHECK(get(in, 7, "https://6.example/", false, false, &t) == FETCH_NO_ANSWER && !s_asked);
    CHECK(get(in, 7, "http://4.example/", false, false, &t) == FETCH_NO_ANSWER && !s_asked);
    CHECK(get(in, 7, "http://r.example/", false, true, &t) == FETCH_NO_ANSWER && s_asked == 1);      /* written by hand, but a public one sends us there */
    CHECK(get(in, 7, "http://nas.local/", false, true, &t) == FETCH_OK && s_asked == 2 && s_frames > 100);     /* one's own server */

    /* from safe to open: a station may, the directory not */
    const server_t open[] = { { "s.example", "93.184.216.34", .head = TO("http://a.example/x") }, { "a.example", "93.184.216.34", .head = OK200 "[]", .then = 1, .stop = 5000000 }, { "b.example", "93.184.216.34", .head = OK200 "[]" }, { "c.example", "93.184.216.34", .head = TO("https://b.example/") } };
    CHECK(get(open, 4, "https://s.example/", false, false, &t) == FETCH_OK && s_frames > 100);
    CHECK(get(open, 4, "https://s.example/", true, false, &t) == FETCH_REFUSED && s_asked == 1);
    CHECK(get(open, 4, "https://c.example/", true, false, &t) == FETCH_OK && s_body == 2);

    /* GitHub sends one on to addresses of 900 characters and more; there is an end to that */
    static char far[2][4000];
    for (int i = 0; i < 2; i++) { char u[3000]; const int n = i ? 2500 : 1500; memset(u, 'q', sizeof u); u[n] = 0; snprintf(far[i], sizeof far[i], "HTTP/1.1 302 Found\r\nLocation: https://b.example/x?%s\r\n\r\n", u); }
    const server_t hop[] = { { "f.example", "93.184.216.34", .head = far[0] }, { "t.example", "93.184.216.34", .head = far[1] }, { "b.example", "93.184.216.34", .head = OK200 "[]" } };
    CHECK(get(hop, 3, "https://f.example/", true, false, &t) == FETCH_OK && s_body == 2 && s_asked == 2);
    CHECK(get(hop, 3, "https://t.example/", true, false, &t) != FETCH_OK && s_asked == 1);

    static const struct { const char *ip; bool home; } k[] = { { "8.8.8.8", 0 }, { "172.15.0.1", 0 }, { "172.16.0.1", 1 }, { "172.31.255.1", 1 }, { "172.32.0.1", 0 }, { "192.167.1.1", 0 }, { "169.254.1.1", 1 },
        { "100.64.0.1", 1 }, { "100.128.0.1", 0 }, { "0.0.0.0", 1 }, { "255.255.255.255", 1 }, { "224.0.0.1", 1 }, { "::1", 1 }, { "::", 1 }, { "fd00::1", 1 }, { "ff02::1", 1 }, { "2a00::1", 0 }, { "::ffff:8.8.8.8", 0 } };
    for (size_t i = 0; i < sizeof k / sizeof *k; i++) { uint8_t b[16]; const bool six = strchr(k[i].ip, ':'); CHECK(inet_pton(six ? AF_INET6 : AF_INET, k[i].ip, b) == 1 && air_at_home(b, six ? 16 : 4) == k[i].home); }
    fprintf(stderr, "test_fetch OK\n");
    return 0;
}
