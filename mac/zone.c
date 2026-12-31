/* The phone's or the Mac's time zone, for the deck, which keeps local time in its clock; and its first settings. Which zone that is, zone.m
 * finds out on Apple's devices, and android/zone.c on Android. */
#include "chip.h"
#include "mac.h"
#include "app/app_state.h"
#include "app/app_events.h"
#include "app/zones.h"
#undef time

long mac_zone;                                          /* s east of Greenwich */
static char s_mac_zone[40];
bool mac_zone_id(char id[40]) { strcpy(id, s_mac_zone); return id[0]; }
void mac_zone_is(const char *id) { snprintf(s_mac_zone, sizeof s_mac_zone, "%s", id ? id : ""); }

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
void mac_zone_told(void)
{
    nvs_handle_t h;
    if (nvs_open("deck", NVS_READWRITE, &h) != ESP_OK) return;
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
        nvs_set_i32(h, "zone", zone_offset(zone_find(id), time(NULL)));
        nvs_commit(h);
    }
    nvs_close(h);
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
