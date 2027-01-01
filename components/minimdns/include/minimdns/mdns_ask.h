#pragma once
/*
 * Who offers a service in the house: asks the way Bonjour (macOS) and Avahi (Linux) are asked, by multicast DNS. Only
 * questions from a port of our own (RFC 6762 §6.7, "legacy"), which are answered to us alone: nothing keeps listening.
 *
 * The answers come from anybody on the network and aren't believed to be well-formed. The reader is portable C,
 * host-tested.
 */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define MD_FOUND 12
#define MD_NAME  256

typedef struct {
    char     name[64];                       /* as people see it: "Navidrome on MacBook" */
    char     full[MD_NAME];                  /* with the service after it */
    char     host[MD_NAME];                  /* "macbook.local"; "" until it has said so */
    uint16_t port;
    uint8_t  ip[4];                          /* 0.0.0.0: not known yet */
    char     path[48];                       /* "/music", or "" (TXT path=) */
    uint8_t  txt[160];                       /* all of it, for md_txt */
    uint8_t  n_txt;
} md_service_t;
typedef struct { const char *service; md_service_t s[MD_FOUND]; int n; } md_found_t;      /* service: "_subsonic._tcp.local" */

enum { MD_A = 1, MD_PTR = 12, MD_TXT = 16, MD_SRV = 33 };
size_t md_question(uint8_t *out, size_t cap, const char *name, const char *instance, uint16_t type);   /* instance: a first label that may have dots, or NULL */
bool   md_answer(md_found_t *f, const uint8_t *p, size_t len);                    /* true: something new in it */
bool   md_address(const uint8_t *p, size_t len, const char *host, uint8_t ip[4]);
bool   md_txt(const md_service_t *s, const char *key, char *out, size_t cap);    /* what it says of itself. false: not that, or it doesn't fit */
/* Who says in this packet that it offers the service, or (here false) that it no longer does. Each is told with its name as people see it */
void   md_said(const uint8_t *p, size_t len, const char *service, void (*on)(const char *name, bool here));
bool   md_is_local(const char *host);        /* ends in .local */

/* ---- on the network; they wait, for a task of its own ---- */
/* f->service is set. news (may be NULL) is called whenever f has changed. */
void   md_browse(md_found_t *f, uint32_t ms, void (*news)(void *), bool (*go_on)(void *), void *arg);
bool   md_find_host(const char *host, uint8_t ip[4], bool (*go_on)(void *), void *arg);
