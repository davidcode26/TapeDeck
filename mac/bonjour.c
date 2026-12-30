/* How the apps of a group find each other: Bonjour, with the group's public name in its text. On iOS this needs no permission from
 * Apple, only the user's for the local network, and _tapedeck._tcp in Info.plist. */
#include "net/group.h"
#include <arpa/inet.h>
#include <dns_sd.h>
#include <stdio.h>
#include <string.h>
#include <sys/select.h>
#include <time.h>

#define TYPE "_tapedeck._tcp"

static DNSServiceRef s_shown;                /* the answering task's */

void group_show(const char *name, const char *tag, uint16_t port, uint16_t music)
{
    if (s_shown) { DNSServiceRefDeallocate(s_shown); s_shown = NULL; }
    if (!port) return;
    TXTRecordRef t;
    TXTRecordCreate(&t, 0, NULL);
    TXTRecordSetValue(&t, "group", (uint8_t)strlen(tag), tag);
    TXTRecordSetValue(&t, "name", (uint8_t)strlen(name), name);
    char m[8];
    snprintf(m, sizeof m, "%u", music);
    TXTRecordSetValue(&t, "music", (uint8_t)strlen(m), m);
    if (DNSServiceRegister(&s_shown, 0, 0, name, TYPE, NULL, NULL, htons(port), TXTRecordGetLength(&t), TXTRecordGetBytesPtr(&t), NULL, NULL) != kDNSServiceErr_NoError) s_shown = NULL;
    TXTRecordDeallocate(&t);
}

typedef struct { char name[kDNSServiceMaxServiceName], domain[kDNSServiceMaxDomainName]; uint32_t itf; } seen_t;
typedef struct { seen_t s[2 * GROUP_MOST]; int n; } all_t;
typedef struct { const char *tag, *me; bool done, ours; char host[kDNSServiceMaxDomainName]; group_peer_t p; } one_t;

static void DNSSD_API on_seen(DNSServiceRef r, DNSServiceFlags f, uint32_t itf, DNSServiceErrorType e, const char *name, const char *type, const char *domain, void *arg)
{
    (void)r; (void)type;
    all_t *a = arg;
    if (e || !(f & kDNSServiceFlagsAdd) || a->n == 2 * GROUP_MOST) return;
    for (int i = 0; i < a->n; i++) if (!strcmp(a->s[i].name, name)) return;                 /* by cable and by Wi-Fi */
    seen_t *s = &a->s[a->n++];
    snprintf(s->name, sizeof s->name, "%s", name);
    snprintf(s->domain, sizeof s->domain, "%s", domain);
    s->itf = itf;
}
static void DNSSD_API on_known(DNSServiceRef r, DNSServiceFlags f, uint32_t itf, DNSServiceErrorType e, const char *full, const char *host, uint16_t port, uint16_t len, const unsigned char *txt, void *arg)
{
    (void)r; (void)f; (void)itf; (void)full;
    one_t *o = arg;
    uint8_t n = 0, k = 0;
    o->done = true;
    if (e) return;
    const char *tag = TXTRecordGetValuePtr(len, txt, "group", &n), *name = TXTRecordGetValuePtr(len, txt, "name", &k);
    if (!tag || n != strlen(o->tag) || memcmp(tag, o->tag, n) || !name || !k || k >= sizeof o->p.name) return;
    memcpy(o->p.name, name, k);
    o->p.name[k] = 0;
    if (!strcmp(o->p.name, o->me)) return;
    snprintf(o->host, sizeof o->host, "%s", host);
    o->p.port = ntohs(port);
    uint8_t mn = 0;
    const char *m = TXTRecordGetValuePtr(len, txt, "music", &mn);
    o->p.music = 0;
    for (uint8_t i = 0; m && i < mn && i < 5 && m[i] >= '0' && m[i] <= '9'; i++) o->p.music = (uint16_t)(o->p.music * 10 + m[i] - '0');
    o->ours = true;
}
static void DNSSD_API on_address(DNSServiceRef r, DNSServiceFlags f, uint32_t itf, DNSServiceErrorType e, const char *host, const struct sockaddr *a, uint32_t ttl, void *arg)
{
    (void)r; (void)itf; (void)host; (void)ttl;
    one_t *o = arg;
    if (e || !(f & kDNSServiceFlagsAdd) || a->sa_family != AF_INET) return;
    memcpy(o->p.ip, &((const struct sockaddr_in *)(const void *)a)->sin_addr, 4);
    o->done = true;
}

static int64_t ms(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1000ll + t.tv_nsec / 1000000; }
static void run(DNSServiceRef r, int for_ms, const bool *done, bool (*go_on)(void))
{
    const int fd = DNSServiceRefSockFD(r);
    for (const int64_t t0 = ms(); fd >= 0 && ms() - t0 < for_ms && !(done && *done) && go_on();) {
        fd_set f;
        FD_ZERO(&f);
        FD_SET(fd, &f);
        struct timeval t = { .tv_usec = 200000 };
        const int k = select(fd + 1, &f, NULL, NULL, &t);
        if (k < 0 || (k > 0 && DNSServiceProcessResult(r) != kDNSServiceErr_NoError)) break;
    }
    DNSServiceRefDeallocate(r);
}

int group_look(const char *me, const char *tag, group_peer_t out[GROUP_MOST], bool (*go_on)(void))
{
    static all_t a;                          /* the asking task's */
    DNSServiceRef r;
    int n = 0;
    a.n = 0;
    if (DNSServiceBrowse(&r, 0, 0, TYPE, NULL, on_seen, &a) != kDNSServiceErr_NoError) return 0;
    run(r, 2500, NULL, go_on);
    for (int i = 0; i < a.n && n < GROUP_MOST && go_on(); i++) {
        one_t o = { .tag = tag, .me = me };
        if (DNSServiceResolve(&r, 0, a.s[i].itf, a.s[i].name, TYPE, a.s[i].domain, on_known, &o) != kDNSServiceErr_NoError) continue;
        run(r, 2000, &o.done, go_on);
        if (!o.ours) continue;
        o.done = false;
        /* its address on any way there: it may have been seen first by a way that has none of this kind, as the cable to an iPhone has */
        if (DNSServiceGetAddrInfo(&r, 0, 0, kDNSServiceProtocol_IPv4, o.host, on_address, &o) != kDNSServiceErr_NoError) continue;
        run(r, 2000, &o.done, go_on);
        if (o.done) out[n++] = o.p;
    }
    return n;
}
