/*
 * Who offers a service on this network: asks for three seconds and prints what answered.
 *
 *     ./browse _airplay._tcp.local
 */
#include "minimdns/mdns_ask.h"
#include <stdio.h>

static bool go_on(void *arg) { (void)arg; return true; }

int main(int argc, char **argv)
{
    static md_found_t f;
    f.service = argc > 1 ? argv[1] : "_http._tcp.local";
    md_browse(&f, 3000, NULL, go_on, NULL);
    for (int i = 0; i < f.n; i++) {
        const md_service_t *s = &f.s[i];
        printf("%-32s %u.%u.%u.%u:%u  %s\n", s->name, s->ip[0], s->ip[1], s->ip[2], s->ip[3], (unsigned)s->port, s->host);
    }
    if (!f.n) printf("nobody offers %s here\n", f.service);
    return 0;
}
