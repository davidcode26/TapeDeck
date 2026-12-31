/* Which time zone the phone is in: Android tells its name, and what its clocks show for a year. The rest is in ../mac/zone.c */
#include "android.h"
#include "chip.h"
#include "mac.h"
#include "app/zones.h"

static void find_zone(const char *name, const int *min, int64_t t)       /* by its name, else one whose clocks show the same */
{
    const zone_t *found = zone_find(name);
    for (int i = 0; i < zones_n && !found; i++) {
        bool same = true;
        for (int d = 0; d < ZONE_DAYS && same; d++) same = zone_offset(&zones[i], t + d * 86400) == min[d];
        if (same) found = &zones[i];
    }
    mac_zone_is(found ? found->id : NULL);
}
void and_zone_start(const char *name, const int *min, int64_t t)
{
    extern long mac_zone;
    mac_zone = min[0] * 60;
    find_zone(name, min, t);
    setenv("TZ", "UTC0", 1);                            /* as on the board: its clock holds local time, and it knows no zones */
    tzset();
}
void and_zone_look(const char *name, const int *min, int64_t t) { find_zone(name, min, t); mac_zone_told(); }
