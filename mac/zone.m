/* Which time zone the Mac or the iPhone is in: zone.c */
#import <Foundation/Foundation.h>
#include "chip.h"
#include "mac.h"
#include "app/app_state.h"
#include "app/app_events.h"
#include <unistd.h>
#include "app/zones.h"
#undef time

static void find_zone(NSTimeZone *own)                  /* by its name, else one whose clocks show the same for a year */
{
    const zone_t *found = zone_find(own.name.UTF8String);
    const int64_t t = time(NULL);
    for (int i = 0; i < zones_n && !found; i++) {
        bool same = true;
        for (int d = 0; d < 366 && same; d++) same = zone_offset(&zones[i], t + d * 86400) * 60 == [own secondsFromGMTForDate:[NSDate dateWithTimeIntervalSince1970:(double)(t + d * 86400)]];
        if (same) found = &zones[i];
    }
    mac_zone_is(found ? found->id : NULL);
}
void mac_zone_start(void)
{
    const time_t t = time(NULL);
    struct tm tm;
    localtime_r(&t, &tm);
    mac_zone = tm.tm_gmtoff;
    find_zone(NSTimeZone.localTimeZone);
    setenv("TZ", "UTC0", 1);                            /* as on the board: its clock holds local time, and it knows no zones */
    tzset();
}

/* While the app runs: from the system's own link, since TZ says something else in here */
void mac_zone_look(void)
{
    char to[200];
    ssize_t n = readlink("/etc/localtime", to, sizeof to - 1);
    if (n > 0 && n < (ssize_t)sizeof to && !memmem(to, (size_t)n, "zoneinfo/", 9)) n = readlink("/var/db/timezone/localtime", to, sizeof to - 1);
    if (n <= 0) return;
    to[n] = 0;
    const char *name = strstr(to, "zoneinfo/");
    NSTimeZone *own = name ? [NSTimeZone timeZoneWithName:@(name + 9)] : nil;
    if (!own) return;
    find_zone(own);
    mac_zone_told();
}
