/* The Mac's or the phone's time zone, for the deck, which keeps local time in its clock; and its first settings. */
#import <Foundation/Foundation.h>
#include "chip.h"
#include "mac.h"
#include "app/app_state.h"
#include "app/app_events.h"
#include <unistd.h>
#include "app/zones.h"
#include "net/net_brain.h"
#undef time

long mac_zone;                                          /* s east of Greenwich */
static char s_mac_zone[40];
bool mac_zone_id(char id[40]) { strcpy(id, s_mac_zone); return id[0]; }
static void find_zone(NSTimeZone *own)                  /* by its name, else one whose clocks show the same for a year */
{
    const zone_t *found = zone_find(own.name.UTF8String);
    const int64_t t = time(NULL);
    for (int i = 0; i < zones_n && !found; i++) {
        bool same = true;
        for (int d = 0; d < 366 && same; d++) same = zone_offset(&zones[i], t + d * 86400) * 60 == [own secondsFromGMTForDate:[NSDate dateWithTimeIntervalSince1970:(double)(t + d * 86400)]];
        if (same) found = &zones[i];
    }
    if (found) strlcpy(s_mac_zone, found->id, sizeof s_mac_zone);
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

/* Is the system's zone another than when the deck last looked? One picked by hand stays until then */
static bool zone_moved(nvs_handle_t h)
{
    char was[40], is[40];
    size_t n = sizeof was;
    const bool known = nvs_get_str(h, "tz_sys", was, &n) == ESP_OK;
    if (!mac_zone_id(is) || (known && !strcmp(was, is))) return false;
    nvs_set_str(h, "tz_sys", is);
    nvs_commit(h);
    return known;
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
    nvs_handle_t h;
    if (!own || nvs_open("deck", NVS_READWRITE, &h) != ESP_OK) return;
    s_mac_zone[0] = 0;
    find_zone(own);
    if (zone_moved(h)) td_post(TD_EVT_UI_ZONE, s_mac_zone, strlen(s_mac_zone) + 1);
    nvs_close(h);
}

void mac_state_init(void);
void mac_state_init(void)                                        /* for app_state_init, of main.c: no phone can play to the Mac app */
{
    app_state_init();
    app_settings()->rec_source = REC_SRC_MIC;
    char id[40];
    size_t n = sizeof id;
    nvs_handle_t h;
    if (nvs_open("deck", NVS_READWRITE, &h) != ESP_OK) return;
    const bool none = nvs_get_str(h, "tz", id, &n) != ESP_OK, moved = zone_moved(h);
    if ((none || moved) && mac_zone_id(id)) {                    /* none was picked, or the Mac has been taken somewhere else since: the Mac's */
        nvs_set_str(h, "tz", id);
        nvs_set_i32(h, "zone", zone_offset(zone_find(id), clock_gettime_nsec_np(CLOCK_REALTIME) / 1000000000));
        nvs_commit(h);
    }
    nvs_close(h);
#ifdef TD_ANY_WIDTH                                              /* the iPhone app is on the network from the first start: who would connect an app */
    if (nvs_open("wifi", NVS_READWRITE, &h) != ESP_OK) return;
    uint8_t on;
    if (nvs_get_u8(h, "on", &on) != ESP_OK) {
        static net_book_t k = { .n = 1, .s = { { .ssid = MAC_SSID } } };
        nvs_set_u8(h, "on", 1);
        nvs_set_blob(h, "nets", &k, sizeof k);
        nvs_commit(h);
    }
    nvs_close(h);
#endif
}
long mac_deck_zone(long otherwise)                               /* what the deck has set its clock chip to, s east of Greenwich */
{
    nvs_handle_t h;
    int32_t min;
    if (nvs_open("deck", NVS_READONLY, &h) != ESP_OK) return otherwise;
    if (nvs_get_i32(h, "zone", &min) == ESP_OK) otherwise = min * 60;
    nvs_close(h);
    return otherwise;
}
