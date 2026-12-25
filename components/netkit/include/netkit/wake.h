#pragma once
/*
 * What a board and an app of its group say to each other over Bluetooth LE, so that the board turns its Wi-Fi on (docs/SYNC.md, 6).
 *
 * The board says in the air that it is there: eight bytes, which mean something only to who has the group's key. An app that wants
 * something reads its state, sealed under a number that is new each time, and writes what it wants, sealed under that same number.
 * So a stranger can't wake it, and what was written once can't be sent again. Which Wi-Fi: the usual one, or one the board makes itself,
 * whose name and password both know by the key (share_wifi).
 *
 * Portable C, host-tested. The radio: bt/bt_near.c on the boards, mac/near.m in the apps.
 */
#include "netkit/seal.h"

#define WAKE_SERVICE "7D0C0001-5A1E-4B7B-9C5C-7A6E64656B31"
#define WAKE_STATE   "7D0C0002-5A1E-4B7B-9C5C-7A6E64656B31"     /* read: WAKE_SAYS bytes */
#define WAKE_ASK     "7D0C0003-5A1E-4B7B-9C5C-7A6E64656B31"     /* write: WAKE_ASKS bytes */
#define WAKE_JOIN    "7D0C0004-5A1E-4B7B-9C5C-7A6E64656B31"     /* write, only to a board that waits for it: WAKE_GIVES bytes */

#define WAKE_AIR  8                                             /* company 0xFFFF (none), then ours */
#define WAKE_NO   8
#define WAKE_SAYS (WAKE_NO + 1 + SEAL_MORE)
#define WAKE_ASKS (2 + SEAL_MORE)
#define WAKE_CODE 19                                            /* a group's code, without the 0 */
#define WAKE_GIVES (WAKE_NO + WAKE_CODE + SEAL_MORE)

enum { WAKE_ONLINE = 1, WAKE_BUSY = 2, WAKE_OWN = 4, WAKE_PAIR = 8 };        /* on a network; not now, it records a phone; it makes one itself; wants to join a group */
typedef enum { WAKE_USUAL = 1, WAKE_MAKE = 2 } wake_ask_t;

/* ---- in the air. key NULL: it is in no group. have: a number for all it has (net/knows.h), so that who hears it can tell whether that is news ---- */
void wake_air(uint8_t out[WAKE_AIR], const uint8_t *key, const char *me, uint8_t have, uint8_t flags);
bool wake_ours(const uint8_t *d, size_t n, const uint8_t key[SEAL_KEY], uint8_t *have, uint8_t *flags);      /* from a board of this group */
bool wake_is(const uint8_t *d, size_t n, const uint8_t key[SEAL_KEY], const char *name);      /* that very one */

/* ---- the board ---- */
typedef struct { uint8_t no[WAKE_NO]; bool good; } wake_board_t;                             /* one for each connection */
void wake_says(wake_board_t *b, const uint8_t key[SEAL_KEY], uint8_t flags, const uint8_t by_chance[WAKE_NO], uint8_t out[WAKE_SAYS]);
bool wake_asked(wake_board_t *b, const uint8_t key[SEAL_KEY], const uint8_t *d, size_t n, wake_ask_t *what, uint8_t *minutes);
/* ---- a board joins ---- It shows a QR code with a key made for this once, and is in the air as if that were its group: so the app that
 * has read the code knows which board it is, and what it sends can be read by that board alone */
void wake_give(const uint8_t once[SEAL_KEY], const uint8_t by_chance[WAKE_NO], const char *code, uint8_t out[WAKE_GIVES]);
bool wake_given(const uint8_t once[SEAL_KEY], const uint8_t *d, size_t n, char code[WAKE_CODE + 1]);
/* ---- the app ---- */
bool wake_heard(const uint8_t key[SEAL_KEY], const uint8_t *d, size_t n, uint8_t *flags);
void wake_ask(const uint8_t key[SEAL_KEY], const uint8_t says[WAKE_SAYS], wake_ask_t what, uint8_t minutes, uint8_t out[WAKE_ASKS]);
