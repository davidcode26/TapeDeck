#include "minimdns/mdns_say.h"
#include "minimdns/mdns_ask.h"
#include <arpa/inet.h>
#include <netinet/in.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <unistd.h>

#define TTL    120                           /* s: what others may keep of it */
#define ANY    255
#define FLUSH  0x8000                        /* in an answer: only this deck has that. In a question: answer me directly */

bool ms_txt(ms_what_t *w, const char *key, const char *value)
{
    const size_t k = strlen(key) + 1 + strlen(value);
    if (k > 255 || w->n_txt + k + 1 >= sizeof w->txt) return false;
    w->txt[w->n_txt] = (uint8_t)k;
    snprintf((char *)w->txt + w->n_txt + 1, k + 1, "%s=%s", key, value);
    w->n_txt += k + 1;
    return true;
}

/* ---- writing. Names are written out in full, so nothing points anywhere ---- */
typedef struct { uint8_t *b; size_t n; bool bad; } out_t;
static void put(out_t *o, const void *d, size_t n) { if (o->bad || o->n + n > MS_MOST) { o->bad = true; return; } memcpy(o->b + o->n, d, n); o->n += n; }
static void u16(out_t *o, unsigned v) { put(o, (uint8_t[]){ (uint8_t)(v >> 8), (uint8_t)v }, 2); }
static void name(out_t *o, const char *first, const char *rest)          /* a label, then labels with dots between them */
{
    if (first) { const uint8_t k = (uint8_t)strlen(first); put(o, &k, 1); put(o, first, k); }
    while (*rest) {
        const uint8_t k = (uint8_t)strcspn(rest, ".");
        put(o, &k, 1);
        put(o, rest, k);
        rest += k + (rest[k] == '.');
    }
    put(o, "", 1);
}
typedef struct { const ms_what_t *w; bool direct, gone; } how_t;
static size_t head(out_t *o, const how_t *h, const char *first, const char *rest, unsigned type, bool ours)       /* where the length goes */
{
    name(o, first, rest);
    u16(o, type);
    u16(o, 1 | (ours && !h->direct ? FLUSH : 0));
    u16(o, 0);
    u16(o, h->gone ? 0 : h->direct ? 10 : TTL);           /* RFC 6762, 6.7: whoever asks once isn't told of changes */
    u16(o, 0);
    return o->n;
}
static void tail(out_t *o, size_t at) { if (o->bad) return; o->b[at - 2] = (uint8_t)((o->n - at) >> 8); o->b[at - 1] = (uint8_t)(o->n - at); }

enum { HAS_PTR = 1, HAS_SRV = 2, HAS_TXT = 4, HAS_A = 8, HAS_ALSO = 16, HAS_ALL = 31 };
static int records(out_t *o, const how_t *h, int which)
{
    const ms_what_t *w = h->w;
    int n = 0;
    if (which & HAS_PTR) { const size_t at = head(o, h, NULL, w->service, MD_PTR, false); name(o, w->name, w->service); tail(o, at); n++; }
    if (which & HAS_SRV) { const size_t at = head(o, h, w->name, w->service, MD_SRV, true); u16(o, 0); u16(o, 0); u16(o, w->port); name(o, w->name, "local"); tail(o, at); n++; }
    if (which & HAS_TXT) { const size_t at = head(o, h, w->name, w->service, MD_TXT, true); if (w->n_txt) put(o, w->txt, w->n_txt); else put(o, "", 1); tail(o, at); n++; }
    if (which & HAS_A)   { const size_t at = head(o, h, w->name, "local", MD_A, true); put(o, w->ip, 4); tail(o, at); n++; }
    if (which & HAS_ALSO && w->also) { const size_t at = head(o, h, w->also, "local", MD_A, false); put(o, w->ip, 4); tail(o, at); n++; }      /* not ours alone */
    return n;
}

/* ---- reading a question ---- */
static size_t skip_name(const uint8_t *p, size_t len, size_t at, char out[MD_NAME])       /* the name at `at`; where it ends, 0: damaged */
{
    size_t end = 0, n = 0;
    for (int jumps = 0;;) {
        if (at >= len) return 0;
        const uint8_t c = p[at];
        if (c >= 0xC0) {
            if (at + 2 > len || ++jumps > 16) return 0;
            if (!end) end = at + 2;
            at = (size_t)(c & 63) << 8 | p[at + 1];
            continue;
        }
        if (c > 63) return 0;
        if (!c) { out[n] = 0; return end ? end : at + 1; }
        if (at + 1 + c > len || n + c + 2 > MD_NAME) return 0;
        if (n) out[n++] = '.';
        memcpy(out + n, p + at + 1, c);
        n += c;
        at += 1u + c;
    }
}

size_t ms_answer(uint8_t out[MS_MOST], const ms_what_t *w, const uint8_t *q, size_t len, bool direct)
{
    if (len < 12 || q[2] & 0x80 || q[2] & 0x78) return 0;              /* an answer, or something else than a question */
    char n[MD_NAME], full[MD_NAME], host[MD_NAME], also[MD_NAME] = "";
    snprintf(full, sizeof full, "%s.%s", w->name, w->service);
    snprintf(host, sizeof host, "%s.local", w->name);
    if (w->also) snprintf(also, sizeof also, "%s.local", w->also);
    int want = 0, more = 0;
    size_t at = 12;
    const unsigned asked = (unsigned)q[4] << 8 | q[5];
    for (unsigned i = 0; i < asked && i < 32; i++) {
        const size_t e = skip_name(q, len, at, n);
        if (!e || e + 4 > len) break;
        const unsigned type = (unsigned)q[e] << 8 | q[e + 1];
        at = e + 4;
        if (!strcasecmp(n, w->service)) { if (type == MD_PTR || type == ANY) { want |= HAS_PTR; more |= HAS_SRV | HAS_TXT | HAS_A; } }
        else if (!strcasecmp(n, full)) {
            if (type == MD_SRV || type == ANY) { want |= HAS_SRV; more |= HAS_A; }
            if (type == MD_TXT || type == ANY) want |= HAS_TXT;
        } else if (!strcasecmp(n, host) && (type == MD_A || type == ANY)) want |= HAS_A;
        else if (*also && !strcasecmp(n, also) && (type == MD_A || type == ANY)) want |= HAS_ALSO;
    }
    if (!want) return 0;
    more &= ~want;
    const how_t h = { .w = w, .direct = direct };
    out_t o = { .b = out };
    const bool again = direct && asked == 1;                           /* a simple asker wants to see its question and number again */
    put(&o, again ? (uint8_t[12]){ q[0], q[1], 0x84, 0, 0, 1 } : (uint8_t[12]){ 0, 0, 0x84 }, 12);
    if (again) put(&o, q + 12, at - 12);
    out[7] = (uint8_t)records(&o, &h, want);
    out[11] = (uint8_t)records(&o, &h, more);
    return o.bad ? 0 : o.n;
}

size_t ms_news(uint8_t out[MS_MOST], const ms_what_t *w, bool gone)
{
    const how_t h = { .w = w, .gone = gone };
    out_t o = { .b = out };
    put(&o, (uint8_t[12]){ 0, 0, 0x84 }, 12);
    out[7] = (uint8_t)records(&o, &h, gone ? HAS_PTR : HAS_ALL);
    return o.bad ? 0 : o.n;
}

/* ---- on the network ---- */
static const uint8_t ALL[4] = { 224, 0, 0, 251 };
static int open_socket(const uint8_t ip[4])
{
    const int fd = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (fd < 0) return -1;
    setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &(int){ 1 }, sizeof(int));
#ifdef SO_REUSEPORT
    setsockopt(fd, SOL_SOCKET, SO_REUSEPORT, &(int){ 1 }, sizeof(int));
#endif
    struct ip_mreq m;
    struct in_addr mine;
    memcpy(&m.imr_multiaddr, ALL, 4);
    memcpy(&m.imr_interface, ip, 4);
    memcpy(&mine, ip, 4);
    const uint8_t ttl = 255, loop = 1;
    struct sockaddr_in a = { .sin_family = AF_INET, .sin_port = htons(5353) };
    if (bind(fd, (struct sockaddr *)&a, sizeof a) || setsockopt(fd, IPPROTO_IP, IP_ADD_MEMBERSHIP, &m, sizeof m)) { close(fd); return -1; }
    setsockopt(fd, IPPROTO_IP, IP_MULTICAST_IF, &mine, sizeof mine);
    setsockopt(fd, IPPROTO_IP, IP_MULTICAST_TTL, &ttl, sizeof ttl);
    setsockopt(fd, IPPROTO_IP, IP_MULTICAST_LOOP, &loop, sizeof loop);
    return fd;
}
static void send_to(int fd, const uint8_t *b, size_t n, const struct sockaddr_in *to)
{
    struct sockaddr_in all = { .sin_family = AF_INET, .sin_port = htons(5353) };
    memcpy(&all.sin_addr, ALL, 4);
    if (n) (void)sendto(fd, b, n, 0, (const struct sockaddr *)(to ? to : &all), sizeof all);
}

void ms_serve(const ms_what_t *what, bool (*address)(uint8_t ip[4]), bool (*go_on)(void *), void *arg)
{
    ms_what_t w = *what;
    uint8_t in[1500], out[MS_MOST];
    int fd = -1, say = 0;
    while (go_on(arg)) {
        uint8_t ip[4];
        const bool there = address(ip);
        if (fd >= 0 && (!there || memcmp(ip, w.ip, 4))) { close(fd); fd = -1; }           /* another network, or none */
        struct timeval t = { .tv_sec = 1 };
        if (fd < 0) {
            if (there) { memcpy(w.ip, ip, 4); if ((fd = open_socket(ip)) >= 0) say = 2; }
            if (fd < 0) { select(0, NULL, NULL, NULL, &t); continue; }
        }
        if (say) { send_to(fd, out, ms_news(out, &w, false), NULL); say--; }              /* twice, a second apart: RFC 6762, 8.3 */
        fd_set s;
        FD_ZERO(&s);
        FD_SET(fd, &s);
        const int r = select(fd + 1, &s, NULL, NULL, &t);
        if (r < 0) { close(fd); fd = -1; continue; }
        if (!r) continue;
        struct sockaddr_in from = { 0 };
        socklen_t k = sizeof from;
        const ssize_t n = recvfrom(fd, in, sizeof in, 0, (struct sockaddr *)&from, &k);
        if (n <= 0) continue;
        if (w.others) md_said(in, (size_t)n, w.service, w.others);
        const bool direct = ntohs(from.sin_port) != 5353;
        send_to(fd, out, ms_answer(out, &w, in, (size_t)n, direct), direct ? &from : NULL);
    }
    if (fd >= 0) { send_to(fd, out, ms_news(out, &w, true), NULL); close(fd); }
}
