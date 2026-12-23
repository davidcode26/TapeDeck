#pragma once
/*
 * New firmware from GitHub: the "latest-build" release, which .github/workflows/build.yml keeps up to date. Only when the
 * user asks. It goes into the half of the flash that isn't running, so the one in use stays until the new one is complete
 * and has been checked; then the deck restarts into it. If that doesn't get as far as running for a few seconds, the
 * bootloader goes back to the old one at the next start.
 *
 * Who it is from is known by the connection (https, github.com's certificate). Whether it is for this board, and newer,
 * stands in the file itself, right behind ESP-IDF's own description.
 *
 * Changes are announced as TD_EVT_UPDATE. One task, only while there is something to do.
 */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define UP_VERSION 32

typedef enum { UP_IDLE, UP_CHECKING, UP_NEWEST, UP_THERE, UP_INSTALLING, UP_READY, UP_FAILED } up_state_t;    /* NEWEST: we have it. READY: restart */
typedef enum { UP_FINE, UP_NO_WIFI, UP_NO_ANSWER, UP_NOT_OURS, UP_DAMAGED, UP_FLASH, UP_NO_MEMORY } up_trouble_t;
typedef struct {
    up_state_t   state;
    up_trouble_t trouble;                    /* FAILED */
    char         version[UP_VERSION];        /* THERE and later: the new one */
    bool         again;                      /* it was tried before, and didn't start */
    uint16_t     permille;                   /* INSTALLING */
} up_info_t;

bool        update_init(void);               /* last at boot. True: this is the first start of a new one */
const char *update_version(void);            /* "2026-12-22 20:15 f36dfe3" */
void        update_check(void);
void        update_install(void);            /* THERE. Nothing else should be going on */
void        update_info(up_info_t *out);
bool        update_installing(void);         /* also when READY */

/* ---- portable, host-tested ---- */
#define UP_HEAD 336                          /* so much of the file says what it is */
bool up_read_head(const uint8_t *p, size_t n, const char *board, char version[UP_VERSION]);     /* false: not firmware of ours, for this board */
bool up_newer(const char *there, const char *here);
