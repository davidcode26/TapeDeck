#pragma once
/*
 * Which device of the group has what: for each of them, how far it has come with each device's files (net/share.h). A device's files only
 * grow, so that is two numbers: the edition, and how many bytes in all.
 *
 * It comes from three sides: the list a device sends when it is asked, which is certain; what it has fetched here; and what others
 * know of it, which they pass on. So a phone learns that a board got its news from the Mac, without ever meeting the board.
 *
 * Also who is near, which isn't kept. Portable C; not for several tasks at once without a lock.
 */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define KNOWS_NAME 40
#define KNOWS_NEAR_MS 150000                 /* seen so lately: it is looked once a minute */
#define KNOWS_GONE_S  (90 * 86400)           /* not seen by anybody for so long: nobody waits for it. If it comes back, it gets everything all the same */
typedef struct knows knows_t;
typedef struct { uint32_t edition, size; } knows_far_t;

knows_t *knows_new(const char *me);          /* NULL: no memory */
void     knows_free(knows_t *k);
void     knows_forget(knows_t *k);           /* everybody: another group */

void     knows_begin(knows_t *k, const char *who);               /* its own list follows: what isn't in it, it doesn't have */
void     knows_far(knows_t *k, const char *who, const char *of, knows_far_t far, bool sure);      /* sure: exactly so far. Otherwise at least */
knows_far_t knows_how_far(const knows_t *k, const char *who, const char *of);
/* It was seen: near_ms: here, just now; 0: only heard of. utc: 0: this device doesn't know the time */
void     knows_seen(knows_t *k, const char *who, int64_t near_ms, int64_t utc);

int         knows_count(const knows_t *k);   /* the others, 0 to that */
const char *knows_name(const knows_t *k, int i);
bool        knows_near(const knows_t *k, int i, int64_t now_ms);
bool        knows_lacks(const knows_t *k, const char *who);      /* there is something here that it doesn't have. One nobody knows lacks everything */
bool        knows_waited(const knows_t *k, int i, int64_t utc);  /* the same, and it isn't gone for good */
uint32_t    knows_sum(const knows_t *k, const char *who);        /* all it has, as a number: the same on each device that knows it */

/* As lines, for the others and for the card. A line: 160 bytes at most. This device itself isn't in it */
bool     knows_line(const knows_t *k, int i, char *out, size_t cap);          /* false: there are no more */
void     knows_hear(knows_t *k, const char *line, const char *from);         /* from: who says it: what it says of itself is in its list */
bool     knows_changed(knows_t *k);          /* since the last time this was asked, so that it is worth saving */
