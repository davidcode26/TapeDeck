#pragma once
/*
 * The group over Bluetooth LE (docs/SYNC.md, 5 and 6): an app gives a board the group's code, and later has it turn its Wi-Fi on. The
 * boards' half is bt/bt_near.c, the apps' mac/near.m; what they say to each other is net/wake.h.
 */
#include "net/share.h"
#include "netkit/wake.h"

#define BOARD_QR "tapedeck:board/"           /* what a board shows that wants to join, with the key for that after it */

bool near_board(void);                       /* this is one that can be added and woken */

/* ---- a board ---- the event loop's */
#define NEAR_PAIR_S 120
void     near_keep(void);                    /* sees to it that it is in the air, if it is to be. Starts Bluetooth */
bool     near_due(void);                     /* near_keep() has something to do. Anybody's */
bool near_wanted(void);                       /* Bluetooth has to stay up for it */
void     near_pair(bool on);                 /* wants to: for two minutes */
int      near_pair_s(void);                  /* so long still; 0: no */
void     near_pair_code(char out[SHARE_CODE]);    /* for the QR code, after BOARD_QR. A new one each time */

/* ---- both ---- Boards hear each other as well, but don't wake each other: each of the two turns its own Wi-Fi on */
enum { NEAR_WANTS = 1, NEAR_ASLEEP = 2 };
int  near_boards(void);                      /* boards in the air it is worth syncing with (group_air): is there one, and is there one whose Wi-Fi is off? */

/* ---- an app ---- */
typedef enum { NEAR_OFF, NEAR_LOOKING, NEAR_JOINING, NEAR_JOINED, NEAR_FAILED, NEAR_NO_BLUETOOTH } near_state_t;     /* NO_BLUETOOTH: off, or not allowed */
void near_look(bool on);                     /* the system asks whether the app may use Bluetooth the first time, never before */
near_state_t near_state(void);
void near_add(const char *code);             /* what its QR code says: finds that board and gives it this group's code */
/* For the other tasks. Which board: by its name; NULL: all of the group. None if the user never allowed Bluetooth */
bool near_there(const char *name);           /* it is in the air, and could be woken */
bool near_wake(const char *name, wake_ask_t what, uint8_t minutes, bool (*go_on)(void *), void *arg);       /* takes seconds. true: one of them said yes */
/* All of them that aren't on a Wi-Fi, without waiting; for WAKE_MAKE one of them. only: those it is worth syncing with. then: on another task, or NULL */
void near_ask(wake_ask_t what, uint8_t minutes, bool only, void (*then)(bool yes));
