#include "app/clock.h"
#include "app/clock_zone.h"
#include "board/board.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "nvs.h"
#include <stdio.h>
#include <sys/time.h>

#define EPOCH_2025 1735689600           /* anything earlier is a clock that was never set */

#define NO_ZONE 0x7FFF

static _Atomic int s_zone = NO_ZONE;    /* minutes east of Greenwich */
static int64_t     s_boot_utc;          /* Greenwich time at boot; 0: not heard yet */

bool clock_zone_known(void) { return s_zone != NO_ZONE; }

static void zone_load(void)
{
    nvs_handle_t h;
    int32_t v = NO_ZONE;
    if (nvs_open("deck", NVS_READONLY, &h) != ESP_OK) return;
    if (nvs_get_i32(h, "zone", &v) == ESP_OK && v >= -12 * 60 && v <= 14 * 60) s_zone = (int)v;
    nvs_close(h);
}

static void zone_set(int z)
{
    if (z == s_zone) return;
    s_zone = z;
    nvs_handle_t h;
    if (nvs_open("deck", NVS_READWRITE, &h) != ESP_OK) return;
    if (z == NO_ZONE) nvs_erase_key(h, "zone"); else nvs_set_i32(h, "zone", z);
    nvs_commit(h);
    nvs_close(h);
}

bool clock_is_set(void) { return time(NULL) >= EPOCH_2025; }

static void sys_set(time_t t) { settimeofday(&(struct timeval){ .tv_sec = t }, NULL); }

void clock_init(void)
{
    zone_load();
    struct tm tm;
    if (board_rtc_read(&tm)) {
        time_t t = mktime(&tm);         /* no TZ is set, so this is plain arithmetic */
        if (t >= EPOCH_2025) sys_set(t);
    }
    char b[40];
    clock_text(b, sizeof b);
    ESP_LOGI("clock", "%s", b);
}

static void set(time_t t)
{
    sys_set(t);
    struct tm tm;
    localtime_r(&t, &tm);
    board_rtc_write(&tm);
}

void clock_set(time_t t)
{
    /* it tells where we are, now or when the internet is next heard from; and that knows the minutes better */
    const int64_t utc = s_boot_utc + esp_timer_get_time() / 1000000;
    int z = NO_ZONE;
    if (s_boot_utc && clock_zone(t, utc, &z)) t = (time_t)(utc + z * 60);
    zone_set(z);
    set(t);
}

bool clock_utc(int64_t utc)
{
    if (utc < EPOCH_2025) return false;
    s_boot_utc = utc - esp_timer_get_time() / 1000000;
    int z = s_zone;
    if (z == NO_ZONE) {
        if (!clock_is_set() || !clock_zone(time(NULL), utc, &z)) return false;
        zone_set(z);
    }
    set((time_t)(utc + z * 60));
    return true;
}

void clock_text(char *out, size_t n)
{
    time_t t = time(NULL);
    struct tm tm;
    if (!clock_is_set() || !localtime_r(&t, &tm)) { snprintf(out, n, "Not set"); return; }
    char d[24];
    strftime(d, sizeof d, "%a %b %d %Y", &tm);
    snprintf(out, n, "%s, %d:%02d %s", d, (tm.tm_hour + 11) % 12 + 1, tm.tm_min, tm.tm_hour < 12 ? "AM" : "PM");
}
