#pragma once
/*
 * The Tape Decks that belong together (docs/SYNC.md, 5). Whoever has the group's code is in it. While the network is there, each
 * finds the others on it, asks them now and then what is new (net/share.h), and answers when it is asked. No device is in charge.
 *
 * While it is in a group a deck also gives out its songs, by its own music server, and plays those of the others (server/decks.h).
 *
 * Changes are announced as TD_EVT_GROUP; it says what has come. The code is in the deck's flash, not encrypted.
 */
#include "net/share.h"

#define GROUP_MOST 8                         /* others that are there at the same time */

typedef enum { GROUP_NONE, GROUP_NO_WIFI, GROUP_ALONE, GROUP_BUSY, GROUP_FINE, GROUP_TROUBLE } group_state_t;     /* TROUBLE: somebody is there, but it doesn't work */
typedef struct {
    group_state_t state;
    char     code[SHARE_CODE];               /* "": in none */
    char     me[40];
    int      n;                              /* how many others were there last time */
    char     name[GROUP_MOST][40];
    uint16_t music;                          /* the port of this deck's own music server (server/own.h); 0: not now */
    char     pass[17];                       /* and its password, for other players. It doesn't give the code away */
    uint32_t ago_s;                          /* since everything was fetched from one of them; UINT32_MAX: not yet */
} group_info_t;

void group_init(const char *root);           /* the TapeDeck folder */
bool group_join(const char *code);           /* false: it isn't one. "": a new group */
void group_leave(void);                      /* what has come from the others stays */
void group_info(group_info_t *out);
void group_rest(bool rest);                  /* the system is about to stop the whole app: not to be found, nothing asked. false: it goes on, at once */
void group_now(void);                        /* don't wait: there is something new, or the user wants it */

/* ---- the code as a QR code: every device shows it, the apps read it (mac/scan.m). It is a link, so an iPhone's Camera reads it as well
 * (ios/main.m): since any web page can have such a link, that way asks before it joins ---- */
#define GROUP_QR "tapedeck:join/"            /* the code after it */
bool group_can_scan(void);
void group_scan(void);                       /* joins, as TD_EVT_UI_GROUP */

/* ---- finding each other: Bonjour, by mac/bonjour.c in the apps ---- */
typedef struct { char name[40]; uint8_t ip[4]; uint16_t port, music; } group_peer_t;     /* music: where its music server is; 0: it has none */
void group_show(const char *name, const char *tag, uint16_t port, uint16_t music);       /* port 0: no longer */
int  group_look(const char *me, const char *tag, group_peer_t out[GROUP_MOST], bool (*go_on)(void));      /* waits a few seconds */
