#pragma once
/* The time of day. Kept by the board's clock chip if it has one; otherwise until the power goes.
 * Local time throughout: there are no time zones, and summer time is set by hand. */
#include <stdbool.h>
#include <stddef.h>
#include <time.h>

void clock_init(void);                      /* from the clock chip, at boot */
bool clock_is_set(void);
void clock_set(time_t local);
void clock_text(char *out, size_t n);       /* "Tue Dec 22 2026, 2:03 PM" or "Not set" */
