#pragma once
/*
 * A few results that took long to find out, kept on the card by name in one file that never grows beyond KEPT_MOST places of KEPT_ROOM bytes. When all
 * are taken, a new one goes where the one is that was wanted longest ago. The file may be deleted. What was cut short by a power failure isn't
 * found any more. Portable C; one task at a time for a file.
 */
#include <stdbool.h>
#include <stddef.h>

#define KEPT_MOST 16
#define KEPT_ROOM (96 * 1024)
#define KEPT_NAME 1000                                       /* bytes of a name, at most */
#define KEPT_DATA (KEPT_ROOM - KEPT_NAME - 64)               /* and of a result */

bool  kept_put(const char *path, const char *name, const void *data, size_t n);     /* in place of an earlier one of that name. false: too large, or the card can't be written to */
void *kept_get(const char *path, const char *name, size_t *n);                      /* to be freed. NULL: there is none */
