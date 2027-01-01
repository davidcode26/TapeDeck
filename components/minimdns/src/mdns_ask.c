#include "minimdns/mdns_ask.h"
#include <stdio.h>
#include <string.h>
#include <strings.h>

/* ---- questions ---- */
static bool label(uint8_t *out, size_t cap, size_t *n, const char *s, size_t len)
{
    if (!len || len > 63 || *n + len + 1 > cap) return false;
    out[(*n)++] = (uint8_t)len;
    memcpy(out + *n, s, len);
    *n += len;
    return true;
}

size_t md_question(uint8_t *out, size_t cap, const char *name, const char *instance, uint16_t type)
{
    static const uint8_t head[12] = { 0, 0, 0, 0, 0, 1 };
    size_t n = sizeof head;
    if (cap < sizeof head + 5) return 0;
    memcpy(out, head, sizeof head);
    if (instance && !label(out, cap, &n, instance, strlen(instance))) return 0;
    while (*name) {
        const size_t k = strcspn(name, ".");
        if (!label(out, cap, &n, name, k)) return 0;
        name += k + (name[k] == '.');
    }
    if (n + 5 > cap) return 0;
    const uint8_t tail[5] = { 0, (uint8_t)(type >> 8), (uint8_t)type, 0, 1 };
    memcpy(out + n, tail, sizeof tail);
    return n + sizeof tail;
}

/* ---- answers ---- */
static uint16_t u16(const uint8_t *p) { return (uint16_t)(p[0] << 8 | p[1]); }

/* The name at `at`, with dots; first: its first label by itself. Returns where it ends, 0: damaged. */
static size_t name_at(const uint8_t *p, size_t len, size_t at, char out[MD_NAME], char first[64])
{
    size_t end = 0, n = 0;
    out[0] = 0;
    if (first) first[0] = 0;
    for (int jumps = 0;;) {
        if (at >= len) return 0;
        const uint8_t c = p[at];
        if (c >= 0xC0) {                     /* the rest of it is over there */
            if (at + 2 > len || ++jumps > 16) return 0;
            if (!end) end = at + 2;
            at = (size_t)(c & 63) << 8 | p[at + 1];
            continue;
        }
        if (c > 63) return 0;
        if (!c) return end ? end : at + 1;
        if (at + 1 + c > len || n + c + 2 > MD_NAME) return 0;
        if (memchr(p + at + 1, 0, c)) return 0;
        if (first && !n) { memcpy(first, p + at + 1, c); first[c] = 0; }
        if (n) out[n++] = '.';
        memcpy(out + n, p + at + 1, c);
        out[n += c] = 0;
        at += 1u + c;
    }
}

typedef struct { char name[MD_NAME], first[64]; uint16_t type; size_t data, n; } record_t;

/* the next record; *at 0 to begin with */
static bool next(const uint8_t *p, size_t len, size_t *at, unsigned *left, record_t *r)
{
    if (!*at) {
        if (len < 12 || !(p[2] & 0x80)) return false;         /* a question isn't for us */
        *left = (unsigned)u16(p + 6) + u16(p + 8) + u16(p + 10);
        *at = 12;
        for (unsigned q = u16(p + 4); q; q--) {
            const size_t e = name_at(p, len, *at, r->name, NULL);
            if (!e || e + 4 > len) return false;
            *at = e + 4;
        }
    }
    if (!*left) return false;
    --*left;
    const size_t e = name_at(p, len, *at, r->name, r->first);
    if (!e || e + 10 > len) return false;
    r->type = u16(p + e);
    r->data = e + 10;
    r->n = u16(p + e + 8);
    if (r->data + r->n > len) return false;
    *at = r->data + r->n;
    return true;
}

static md_service_t *service(md_found_t *f, const char *full)
{
    for (int i = 0; i < f->n; i++) if (!strcasecmp(f->s[i].full, full)) return &f->s[i];
    return NULL;
}

static bool set_path(md_service_t *s, const uint8_t *d, size_t n)
{
    for (size_t at = 0; at < n; at += 1u + d[at]) {
        const size_t k = d[at];
        const char *v = (const char *)d + at + 1;
        if (at + 1 + k > n) return false;
        if (k <= 5 || strncasecmp(v, "path=", 5)) continue;
        char b[sizeof s->path];
        size_t m = 0;
        for (size_t i = 5; i < k; i++) {
            if (m + 2 >= sizeof b || v[i] <= ' ' || v[i] >= 127 || strchr("?#\"<>", v[i])) return false;
            if (!m && v[i] != '/') b[m++] = '/';
            b[m++] = v[i];
        }
        while (m && b[m - 1] == '/') m--;
        b[m] = 0;
        if (!strcmp(b, s->path)) return false;
        memcpy(s->path, b, m + 1);
        return true;
    }
    return false;
}

static bool keep_txt(md_service_t *s, const uint8_t *d, size_t n)
{
    if (n > sizeof s->txt || (s->n_txt == n && !memcmp(s->txt, d, n))) return false;
    memcpy(s->txt, d, n);
    s->n_txt = (uint8_t)n;
    return true;
}
bool md_txt(const md_service_t *s, const char *key, char *out, size_t cap)
{
    const size_t k = strlen(key);
    for (size_t at = 0; at < s->n_txt; at += 1u + s->txt[at]) {
        const size_t n = s->txt[at];
        const char *v = (const char *)s->txt + at + 1;
        if (at + 1 + n > s->n_txt) return false;
        if (n <= k || strncasecmp(v, key, k) || v[k] != '=') continue;
        if (n - k > cap || memchr(v, 0, n)) return false;
        memcpy(out, v + k + 1, n - k - 1);
        out[n - k - 1] = 0;
        return true;
    }
    return false;
}

bool md_answer(md_found_t *f, const uint8_t *p, size_t len)
{
    record_t r;
    char to[MD_NAME], first[64];
    bool news = false;
    /* in any order, so once for each kind: who there is, where they are, and what address that has */
    for (int pass = 0; pass < 3; pass++) {
        unsigned left = 0;
        for (size_t at = 0; next(p, len, &at, &left, &r);) {
            if (pass == 0 && r.type == MD_PTR && !strcasecmp(r.name, f->service)) {
                const size_t all = strlen(f->service);
                if (!name_at(p, len, r.data, to, first) || !first[0] || f->n == MD_FOUND || service(f, to)) continue;
                const size_t k = strlen(to);
                if (k != strlen(first) + 1 + all || strcasecmp(to + k - all, f->service)) continue;
                md_service_t *s = &f->s[f->n++];
                memset(s, 0, sizeof *s);
                memcpy(s->full, to, k + 1);
                memcpy(s->name, first, sizeof s->name);
                news = true;
            }
            md_service_t *s = pass == 1 ? service(f, r.name) : NULL;
            if (s && r.type == MD_SRV && r.n > 6 && name_at(p, len, r.data + 6, to, NULL) && u16(p + r.data + 4) && to[0]) {
                if (s->port == u16(p + r.data + 4) && !strcasecmp(s->host, to)) continue;
                s->port = u16(p + r.data + 4);
                memcpy(s->host, to, sizeof s->host);
                memset(s->ip, 0, sizeof s->ip);
                news = true;
            }
            if (s && r.type == MD_TXT) news |= (int)set_path(s, p + r.data, r.n) | (int)keep_txt(s, p + r.data, r.n);
            if (pass == 2 && r.type == MD_A && r.n == 4) for (int i = 0; i < f->n; i++) {
                if (strcasecmp(f->s[i].host, r.name) || (f->s[i].ip[0] && f->s[i].ip[0] != 169)) continue;   /* the first will do, unless it gave that to itself */
                if (!memcmp(f->s[i].ip, p + r.data, 4)) continue;
                memcpy(f->s[i].ip, p + r.data, 4);
                news = true;
            }
        }
    }
    return news;
}

void md_said(const uint8_t *p, size_t len, const char *service, void (*on)(const char *name, bool here))
{
    record_t r;
    char to[MD_NAME], first[64];
    unsigned left = 0;
    for (size_t at = 0; next(p, len, &at, &left, &r);) {
        if (r.type != MD_PTR || strcasecmp(r.name, service) || !name_at(p, len, r.data, to, first) || !first[0]) continue;
        on(first, u16(p + r.data - 6) || u16(p + r.data - 4));       /* how long it may be believed: 0 s is a goodbye (RFC 6762, 10.1) */
    }
}

bool md_address(const uint8_t *p, size_t len, const char *host, uint8_t ip[4])
{
    record_t r;
    unsigned left = 0;
    for (size_t at = 0; next(p, len, &at, &left, &r);)
        if (r.type == MD_A && r.n == 4 && !strcasecmp(r.name, host)) { memcpy(ip, p + r.data, 4); return true; }
    return false;
}

bool md_is_local(const char *host)
{
    const size_t n = strlen(host);
    return n > 6 && !strcasecmp(host + n - 6, ".local");
}

/* ---- on the network ---- */
#ifndef MD_NO_NET
#include <sys/select.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <unistd.h>
#include <time.h>

static int64_t now_us(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (int64_t)t.tv_sec * 1000000 + t.tv_nsec / 1000; }

static int open_socket(void)
{
    const int fd = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (fd < 0) return -1;
    const uint8_t ttl = 255;
    setsockopt(fd, IPPROTO_IP, IP_MULTICAST_TTL, &ttl, sizeof ttl);
    struct sockaddr_in me = { .sin_family = AF_INET };
    if (bind(fd, (struct sockaddr *)&me, sizeof me) == 0) return fd;
    close(fd);
    return -1;
}

static void ask(int fd, const char *name, const char *instance, uint16_t type)
{
    uint8_t q[320];
    const size_t n = md_question(q, sizeof q, name, instance, type);
    struct sockaddr_in to = { .sin_family = AF_INET, .sin_port = htons(5353) };
    to.sin_addr.s_addr = htonl(0xE00000FBu);                  /* 224.0.0.251 */
    if (n) (void)sendto(fd, q, n, 0, (struct sockaddr *)&to, sizeof to);
}

/* an answer, within 200 ms; 0: none, -1: the network has gone */
static int hear(int fd, uint8_t *p, size_t cap)
{
    fd_set s;
    FD_ZERO(&s);
    FD_SET(fd, &s);
    struct timeval tv = { .tv_usec = 200000 };
    const int there = select(fd + 1, &s, NULL, NULL, &tv);
    if (there <= 0) return there;
    const ssize_t n = recvfrom(fd, p, cap, 0, NULL, NULL);
    return n < 0 ? -1 : (int)n;
}

#define AGAIN_US 1000000ll
#define PACKET   1500                        /* on the stack of whoever asks */

void md_browse(md_found_t *f, uint32_t ms, void (*news)(void *), bool (*go_on)(void *), void *arg)
{
    const int fd = open_socket();
    if (fd < 0) return;
    uint8_t p[PACKET];
    const int64_t t0 = now_us();
    for (int64_t asked = t0 - AGAIN_US; go_on(arg);) {
        const int64_t now = now_us();
        if (now - t0 > ms * 1000ll) break;
        if (now - asked >= AGAIN_US) {
            asked = now;
            ask(fd, f->service, NULL, MD_PTR);
            for (int i = 0; i < f->n; i++) {                   /* most say it all at once; the others are asked for the rest */
                if (!f->s[i].port) ask(fd, f->service, f->s[i].name, MD_SRV);
                else if (!f->s[i].ip[0]) ask(fd, f->s[i].host, NULL, MD_A);
            }
        }
        const int n = hear(fd, p, sizeof p);
        if (n < 0) break;
        if (n && md_answer(f, p, (size_t)n) && news) news(arg);
    }
    close(fd);
}

bool md_find_host(const char *host, uint8_t ip[4], bool (*go_on)(void *), void *arg)
{
    const int fd = open_socket();
    if (fd < 0) return false;
    uint8_t p[PACKET];
    bool ok = false;
    const int64_t t0 = now_us();
    for (int64_t asked = t0 - AGAIN_US; !ok && go_on(arg);) {
        const int64_t now = now_us();
        if (now - t0 > 4 * AGAIN_US) break;
        if (now - asked >= AGAIN_US) { asked = now; ask(fd, host, NULL, MD_A); }
        const int n = hear(fd, p, sizeof p);
        if (n < 0) break;
        ok = n && md_address(p, (size_t)n, host, ip);
    }
    close(fd);
    return ok;
}
#endif
