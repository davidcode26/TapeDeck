#pragma once
/* The time of day. Kept by the board's clock chip if it has one; otherwise until the power goes. The chip and the deck run on
 * local time throughout. The time from the internet is Greenwich's. How far we are from there says the time zone that was picked
 * (zones.h), summer time included; without one it follows from the clock as it was set by hand, and summer time is set by hand too.
 *
 * All but the questions at the end: from the event loop, or before it runs. */
#include "app/zones.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <time.h>

void clock_init(void);                      /* from the clock chip, at boot */
void clock_set(time_t local);               /* by hand. A zone it can't be in is no longer picked */
bool clock_utc(int64_t utc);                /* from the internet. False: it can't be used yet, somebody has to pick a zone or set the clock once */
/* What another device of the group says (net/group.h). The time counts until the internet is heard from, the zone unless one was picked by
 * hand here, or the clock was set by hand to one it can't be in. True: something changed */
bool clock_group(int64_t utc, const char *zone);
void clock_pick(const char *id);            /* a zone's; "": none */
bool clock_summer(void);                    /* on TD_EVT_CLOCK: the hour may have changed. True: it has */

bool clock_is_set(void);
bool clock_zone_known(void);
const zone_t *clock_picked(void);           /* NULL: none */
bool clock_sure(int64_t *utc);              /* the same, if it is from the internet or the group, not by hand */
bool clock_greenwich(int64_t *utc);         /* false: not known */
void clock_text(char *out, size_t n);       /* "Tue Dec 22 2026, 2:03 PM" or "Not set" */
