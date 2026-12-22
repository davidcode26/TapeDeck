#pragma once
/*
 * When the deck may sleep, apart from how (power.c), so that it can be tested on a computer.
 *
 * Only on battery, with the screen dark and nothing going on. If it was left paused, or waiting for a
 * phone or a speaker, it lets go of that after a quarter of an hour: what holds a connection can't sleep.
 */
#include <stdbool.h>
#include <stdint.h>

#define PR_LET_GO_MS (15 * 60 * 1000u)
#define PR_SETTLE_MS 3000u              /* sounds end, files are closed */

typedef struct {
    bool dark;                          /* the screen is off */
    bool on_battery;
    bool moving;                        /* playing or recording */
    bool stopped;                       /* neither, nor paused or waiting to */
    bool working;                       /* workbench jobs, or reading the card */
    bool usb;                           /* something is plugged in: it wouldn't survive */
    bool radio;                         /* Bluetooth is up */
} pr_in_t;

typedef enum { PR_AWAKE, PR_LET_GO, PR_RADIO_OFF, PR_SLEEP } pr_do_t;

typedef struct { uint32_t since; bool quiet; } pr_t;

pr_do_t pr_next(pr_t *r, const pr_in_t *in, uint32_t now_ms);       /* about once a second */

/* The current that shows we are on battery gets too small to see as things are switched off, so in the
 * dark the answer stands until the battery is seen charging. */
bool pr_on_battery(bool before, bool known, bool discharging, bool charging, bool dark);
