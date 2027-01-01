#pragma once
/*
 * The other half of mdns_ask.h: says that this deck offers a service, in the way Bonjour and Avahi ask for it (RFC 6762 and 6763).
 * The apps have that from the system; this is for the boards. One service at a time, over IPv4.
 *
 * Whoever asks from a port of its own (as mdns_ask does) is answered directly, everybody else by multicast. The name isn't probed for
 * first: a deck's name in its group has a random part.
 *
 * Making the answers is portable C, host-tested; so is the rest, against the Mac's own Bonjour.
 */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define MS_TXT  160
#define MS_MOST 600                          /* an answer's length */

typedef struct {
    const char *service;                     /* "_tapedeck._tcp.local" */
    char        name[40];                    /* no dots */
    const char *also;                        /* another name for the same address, which others may answer to as well. NULL: none */
    uint16_t    port;
    uint8_t     ip[4];
    uint8_t     txt[MS_TXT];                 /* as it is sent: a length, then "key=value" */
    size_t      n_txt;
    void      (*others)(const char *name, bool here);     /* ms_serve: another one says that it offers the service, or no longer does. It hears that anyway. NULL: not wanted */
} ms_what_t;
bool   ms_txt(ms_what_t *w, const char *key, const char *value);

/* The answer to a packet, 0: it isn't about us. direct: it came from a port of its own, and goes back there */
size_t ms_answer(uint8_t out[MS_MOST], const ms_what_t *w, const uint8_t *q, size_t len, bool direct);
size_t ms_news(uint8_t out[MS_MOST], const ms_what_t *w, bool gone);        /* to all, unasked: here it is, or it goes */

/* ---- on the network: everything for a task of its own ---- */
/* Answers until go_on says no, then says goodbye. address: this deck's, false: it has none now. Looked at once a second */
void   ms_serve(const ms_what_t *w, bool (*address)(uint8_t ip[4]), bool (*go_on)(void *), void *arg);
