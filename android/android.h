#pragma once
/* What the files of the Android app share. */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

extern char and_docs[512];                              /* the folder with the songs (card.c) */

/* zone.c. name: as Android calls the time zone; min: what it is ahead of Greenwich on each of the next ZONE_DAYS days from t on, minutes */
#define ZONE_DAYS 366
void and_zone_start(const char *name, const int *min, int64_t t);       /* first of all */
void and_zone_look(const char *name, const int *min, int64_t t);        /* it may have changed: once the deck runs */
