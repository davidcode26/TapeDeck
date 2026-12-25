#pragma once
/*
 * Who needs the group's other devices. While anybody holds one of these, a board keeps its Wi-Fi on, and an app looks for the others
 * more often. Whoever holds one lets go when it has what it wanted, or gives up: one that is never let go would empty the battery.
 * Each has a name, for the log. Portable C.
 */
#include <stdbool.h>
#include <stddef.h>

typedef struct reach reach_t;
reach_t *reach_acquire(const char *name);            /* never fails. The name has to stay where it is */
void     reach_release(reach_t *h);                  /* NULL is fine */
void     reach_keep(reach_t **h, const char *name, bool on);     /* for one owner: holds it while on, and only then */

bool     reach_held(void);
void     reach_names(char *out, size_t cap);
void     reach_on_change(void (*cb)(void));          /* the first was taken, or the last let go: from the task that did it */
