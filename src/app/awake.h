#pragma once
/*
 * Who needs the deck awake. While anybody holds one of these it doesn't sleep; what sleep is otherwise
 * waiting for is in power_rule.h. Each has a name, for the log: one that is never let go would empty the battery.
 *
 * Two things sleep doesn't wait for but switches off, so they hold nothing: a deck left paused, and Bluetooth
 * when nobody plays or records.
 */
#include <stdbool.h>
#include <stddef.h>

typedef struct awake awake_t;
awake_t *awake_acquire(const char *name);           /* never fails. The name has to stay where it is */
void     awake_release(awake_t *h);                 /* NULL is fine */
void     awake_keep(awake_t **h, const char *name, bool on);     /* for one owner: holds it while on, and only then */

bool     awake_held(void);
void     awake_names(char *out, size_t cap);        /* "recording, Wi-Fi" */
