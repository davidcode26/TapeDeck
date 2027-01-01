/* How the apps of a group find each other: Bonjour, with the group's public name in its text. On iOS this needs no permission from
 * Apple, only the user's for the local network, and _tapedeck._tcp in Info.plist. */
#include "net/group.h"
#include <arpa/inet.h>
#include <dispatch/dispatch.h>
#include <dns_sd.h>
#include <stdio.h>
#include <string.h>
#include <sys/select.h>
#include <time.h>
#include <unistd.h>

#define TYPE "_tapedeck._tcp"

#define FIRST_MS 2500                        /* so long after it began, the list is taken for complete */

static DNSServiceRef s_shown;                /* the answering task's */
static void watch(bool on);

void group_show(const char *name, const char *tag, uint16_t port, uint16_t music)
{
    if (s_shown) { DNSServiceRefDeallocate(s_shown); s_shown = NULL; }
    if (!port) { watch(false); return; }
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
typedef struct { seen_t s[64]; int n; } all_t;       /* one that is there by cable and by Wi-Fi: twice */
typedef struct { const char *tag, *me; bool done, ours; char host[kDNSServiceMaxDomainName]; group_peer_t p; } one_t;

/* Bonjour says who comes and goes for as long as this deck is in the group and may use the network. All of it in a queue of its own */
static all_t         s_all;
static DNSServiceRef s_watch;
static int64_t       s_since;
static dispatch_queue_t queue(void)
{
    static dispatch_queue_t q;
    static dispatch_once_t once;
    dispatch_once(&once, ^{ q = dispatch_queue_create("bonjour", DISPATCH_QUEUE_SERIAL); });
    return q;
}
static int64_t ms(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1000ll + t.tv_nsec / 1000000; }
static bool listed(const char *name) { for (int i = 0; i < s_all.n; i++) if (!strcmp(s_all.s[i].name, name)) return true; return false; }
static void stop(void) { if (s_watch) DNSServiceRefDeallocate(s_watch); s_watch = NULL; s_all.n = 0; }

static void DNSSD_API on_seen(DNSServiceRef r, DNSServiceFlags f, uint32_t itf, DNSServiceErrorType e, const char *name, const char *type, const char *domain, void *arg)
{
    (void)r; (void)type; (void)arg;
    if (e) { stop(); return; }               /* as after the iPhone has put the app to sleep: the next look begins anew */
    const bool was = listed(name);
    int i = 0;
    while (i < s_all.n && (s_all.s[i].itf != itf || strcmp(s_all.s[i].name, name) || strcmp(s_all.s[i].domain, domain))) i++;
    if (f & kDNSServiceFlagsAdd) {
        if (i == s_all.n && s_all.n < (int)(sizeof s_all.s / sizeof *s_all.s)) {
            seen_t *s = &s_all.s[s_all.n++];
            snprintf(s->name, sizeof s->name, "%s", name);
            snprintf(s->domain, sizeof s->domain, "%s", domain);
            s->itf = itf;
        }
    } else if (i < s_all.n) s_all.s[i] = s_all.s[--s_all.n];
    if (listed(name) != was && ms() - s_since >= FIRST_MS) group_heard(name, !was);          /* before, somebody waits for the list */
}
static void watch(bool on)
{
    dispatch_sync(queue(), ^{
        if (!on) { stop(); return; }
        if (s_watch) return;
        s_since = ms();
        if (DNSServiceBrowse(&s_watch, 0, 0, TYPE, NULL, on_seen, NULL) != kDNSServiceErr_NoError) s_watch = NULL;
        else if (DNSServiceSetDispatchQueue(s_watch, queue()) != kDNSServiceErr_NoError) stop();
    });
}
/* false: the list isn't complete yet */
static bool listing(all_t *a)
{
    __block bool is = false;
    watch(true);
    dispatch_sync(queue(), ^{
        if (!s_watch || ms() - s_since < FIRST_MS) return;
        is = true;
        a->n = 0;
        for (int i = 0; i < s_all.n; i++) {
            bool twice = false;
            for (int k = 0; k < a->n; k++) twice |= !strcmp(a->s[k].name, s_all.s[i].name);
            if (!twice) a->s[a->n++] = s_all.s[i];
        }
    });
    return is;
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
    snprintf(o->p.host, sizeof o->p.host, "%s", host);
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
    while (!listing(&a)) { if (!go_on()) return 0; usleep(100000); }        /* only the first time */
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
