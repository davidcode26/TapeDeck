#pragma once
/*
 * What the Wi-Fi does next: which of the saved networks to join, when to look again, when to be off.
 * No radio in here (that is net_wifi.c), so that it can be tested on a computer.
 *
 * It is on only for as long as somebody needs it (net_hold.h), or until a network just asked for has answered.
 *
 * Tell it what happened, then call nb_next() and do what it says until it says NA_NONE, and come back
 * after nb_wait_ms() at the latest. The strongest saved network that is in range is joined; a new one is
 * saved once it has worked. While somebody looks at the list, it scans again and again.
 *
 * Or it is a network itself, for the group's other devices where there is none (docs/SYNC.md, 5): instead of being on one, and until
 * it is switched off or nobody has been on it for a while. One that another deck of the group makes is joined like a saved one, after those.
 * A deck may also make one when it has looked and can join nothing (nb_spare).
 *
 * While a network cable is in (nb_wire) there is no Wi-Fi at all, neither kind, also when nothing answers at the cable's other end.
 */
#include <stdbool.h>
#include <stdint.h>

#define NET_SSID  33
#define NET_PASS  65
#define NET_SAVED 16                        /* one more, and the one not joined for longest is forgotten */
#define NET_AIR   24
#define NET_LIST  (NET_AIR + NET_SAVED)

typedef struct { char ssid[NET_SSID], pass[NET_PASS]; bool hidden; } net_saved_t;       /* pass "": an open one */
typedef struct { uint8_t n; net_saved_t s[NET_SAVED]; } net_book_t;                     /* the last one joined first */

typedef enum { NET_OPEN, NET_LOCKED, NET_CANT } net_lock_t;                             /* CANT: WEP, first WPA, company logins */
typedef struct { char ssid[NET_SSID]; int8_t rssi; uint8_t lock, chan; bool saved, near; } net_t;        /* chan: of the strongest */

typedef enum { NET_OFF, NET_LOOKING, NET_IDLE, NET_JOINING, NET_ONLINE } net_state_t;
typedef enum { NET_FINE, NET_WRONG_PASSWORD, NET_NOT_FOUND, NET_NO_ADDRESS, NET_UNSAFE, NET_FAILED, NET_NO_MEMORY } net_trouble_t;

typedef enum { NA_NONE, NA_START, NA_STOP, NA_SCAN, NA_JOIN, NA_LEAVE, NA_START_OWN } net_act_t;      /* JOIN, START_OWN: nb.now */

typedef struct {
    net_book_t book;
    net_t      air[NET_AIR];                /* the last scan, each name once */
    uint8_t    missed[NET_AIR];             /* scans in a row it wasn't in */
    net_t      was[NET_AIR];                /* the list before, while a new one comes in */
    uint8_t    n_air;
    bool       on;                          /* switched on, in the settings */
    bool       need, look;                  /* somebody needs a connection; or the list of networks, even with none saved */
    bool       up, broken;                  /* the driver runs; it wouldn't start */
    enum { NP_IDLE, NP_JOINING, NP_ONLINE, NP_LEAVING, NP_OWN } phase;
    bool       scanning, want_scan, round;  /* round: there is a list to try saved networks from */
    uint32_t   tried;                       /* in this round: a bit for each in the book */
    uint8_t    rounds;                      /* in vain */
    int64_t    again;                       /* not before this the next */
    bool       timer;
    int64_t    at;
    net_saved_t now, next;                  /* being joined or joined; asked for */
    bool       now_new, has_next, drop;
    net_trouble_t trouble;
    char       trouble_with[NET_SSID];
    net_saved_t group;                      /* the network that a deck of the group makes; "": in none */
    bool       tried_group;
    bool       own;                         /* this deck is to make it */
    net_saved_t spare;                      /* the network this deck makes when it can join none; "": it makes none then */
    bool       alone;                       /* own: the spare one, not the group's */
    bool       kept;                        /* own: until it is stopped, also with nobody on it */
    uint8_t    guests;
    enum { NW_OUT, NW_IN, NW_ADDRESS } wire;    /* the network cable; ADDRESS: and the deck has one there */
    bool       save;                        /* the book has changed: write it down and clear this */
} net_brain_t;

void nb_on(net_brain_t *b, bool on);
void nb_need(net_brain_t *b, bool need, bool look);
bool nb_wants(const net_brain_t *b);        /* the radio should be on */
bool nb_join(net_brain_t *b, const char *ssid, const char *pass, bool hidden);         /* pass "" for a saved one: the saved password */
void nb_forget(net_brain_t *b, const char *ssid);

void nb_group(net_brain_t *b, const net_saved_t *s);            /* what the group's network is called. NULL: no group */
void nb_own(net_brain_t *b, bool own);                          /* make it, or stop that. Not while the Wi-Fi is off */
void nb_own_stays(net_brain_t *b, bool stays);                  /* the one that is made now: also with nobody on it. Otherwise it ends after 10 minutes of that */
void nb_spare(net_brain_t *b, const net_saved_t *s);            /* a network to make when none of the saved ones is there, so that the deck can
                                                                 * still be reached: for one without a screen. Until nobody has been on it for a
                                                                 * while, then it looks again. NULL: none */
void nb_guests(net_brain_t *b, uint8_t n);                      /* so many are on it */

void nb_wire(net_brain_t *b, bool in, bool address);            /* the cable went in or out; or it has an address now, or lost it */

void nb_scanned(net_brain_t *b, const net_t *seen, int n);      /* n < 0: the scan failed */
void nb_lost(net_brain_t *b, net_trouble_t why);
void nb_address(net_brain_t *b);
void nb_broken(net_brain_t *b);                                 /* NA_START went wrong */

net_act_t nb_next(net_brain_t *b, int64_t now_ms);
int64_t   nb_wait_ms(const net_brain_t *b, int64_t now_ms);     /* INT64_MAX: until something happens */

net_state_t nb_state(const net_brain_t *b);
bool nb_asked(const net_brain_t *b, const char **ssid);         /* JOINING, ONLINE: which; true: joining it because the user said so */
int  nb_list(const net_brain_t *b, net_t out[NET_LIST]);        /* saved ones in range, others in range, saved ones elsewhere */
bool net_pass_ok(const char *pass);                             /* 8 to 63 characters, or 64 hex digits */
bool net_book_ok(const net_book_t *k);                          /* as read back from the flash */
