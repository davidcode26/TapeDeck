#pragma once
/* The time of day. Kept by the board's clock chip if it has one; otherwise until the power goes.
 * Local time throughout: there are no time zones to pick, and summer time is set by hand. The time from the
 * internet is Greenwich's; how far we are from there follows from the clock as it was set by hand. */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <time.h>

void clock_init(void);                      /* from the clock chip, at boot */
bool clock_is_set(void);
void clock_set(time_t local);
bool clock_utc(int64_t utc);                /* from the internet. False: it can't be used yet, somebody has to set the clock once */
bool clock_zone_known(void);
void clock_text(char *out, size_t n);       /* "Tue Dec 22 2026, 2:03 PM" or "Not set" */
