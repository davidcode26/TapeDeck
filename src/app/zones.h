#pragma once
/*
 * The time zones to pick from, west to east, and when their summer time begins and ends. Where a zone's offset is the same all
 * year it has no rule. The rules are those of 2026; if a country changes its own, the table has to follow.
 * test/host/test_clock.c compares all of it with the computer's time zone database. Portable C.
 */
#include <stdbool.h>
#include <stdint.h>

typedef enum { ZR_NONE, ZR_US, ZR_EU, ZR_AU, ZR_NZ, ZR_CHILE, ZR_ISRAEL, ZR_EGYPT } zone_rule_t;
typedef struct {
    const char *name, *places;
    const char *id;                          /* as in the IANA database: what is saved */
    int16_t     min;                         /* minutes east of Greenwich, in winter */
    uint8_t     rule;                        /* zone_rule_t; summer time is an hour more */
} zone_t;

extern const zone_t zones[];
extern const int    zones_n;

const zone_t *zone_find(const char *id);                       /* NULL: not in the list */
int           zone_offset(const zone_t *z, int64_t utc);       /* minutes east of Greenwich then */
int64_t       zone_utc(const zone_t *z, int64_t local);        /* the hour that comes twice in autumn: one of the two */
int64_t       zone_next(const zone_t *z, int64_t utc);         /* when the offset changes next; INT64_MAX: never */
