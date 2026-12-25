#include "app/clock.h"
#include "app/app_events.h"
#include "app/clock_zone.h"
#include "board/board.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "nvs.h"
#include <stdio.h>
#include <stdlib.h>
#include <sys/time.h>

#define EPOCH_2025 1735689600           /* anything earlier is a clock that was never set */

#define NO_ZONE 0x7FFF

static _Atomic int s_zone = NO_ZONE;    /* minutes east of Greenwich: what the clock and the chip are set to now */
static const zone_t *_Atomic s_picked;
static esp_timer_handle_t s_timer;
static _Atomic bool s_online;            /* that is from the internet */
static _Atomic bool s_told;             /* heard at all: s_boot_utc */
static enum { BY_NOBODY, BY_GROUP, BY_HAND } s_by;       /* who picked the zone, or said that it is none of them */
static int64_t     s_boot_utc;          /* Greenwich time at boot; 0: not heard yet */

bool clock_is_set(void) { return time(NULL) >= EPOCH_2025; }
bool clock_zone_known(void) { return s_picked || s_zone != NO_ZONE; }
const zone_t *clock_picked(void) { return s_picked; }
bool clock_greenwich(int64_t *utc)
{
    const int z = s_zone;
    if (z == NO_ZONE || !clock_is_set()) return false;
    *utc = (int64_t)time(NULL) - z * 60;
    return true;
}

bool clock_sure(int64_t *utc) { return s_told && clock_greenwich(utc); }

static void zone_load(void)
{
    nvs_handle_t h;
    int32_t v = NO_ZONE;
    if (nvs_open("deck", NVS_READONLY, &h) != ESP_OK) return;
    if (nvs_get_i32(h, "zone", &v) == ESP_OK && v >= -12 * 60 && v <= 14 * 60) s_zone = (int)v;
    char id[40];
    size_t n = sizeof id;
    if (nvs_get_str(h, "tz", id, &n) == ESP_OK) s_picked = zone_find(id);
    s_by = nvs_get_i32(h, "tz_by", &v) == ESP_OK && v >= BY_NOBODY && v <= BY_HAND ? (int)v : s_picked ? BY_HAND : BY_NOBODY;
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


static void sys_set(time_t t) { settimeofday(&(struct timeval){ .tv_sec = t }, NULL); }

static void set(time_t t)
{
    sys_set(t);
    struct tm tm;
    localtime_r(&t, &tm);
    board_rtc_write(&tm);
}

static void on_timer(void *arg) { (void)arg; td_post(TD_EVT_CLOCK, NULL, 0); }
static void wait_for_summer(void)           /* or its end. A look once a day: the timer and the clock don't run alike */
{
    int64_t utc;
    if (!s_timer) return;
    esp_timer_stop(s_timer);
    if (!s_picked || !clock_greenwich(&utc)) return;
    const int64_t s = zone_next(s_picked, utc);
    if (s != INT64_MAX) esp_timer_start_once(s_timer, (uint64_t)(s - utc > 86400 ? 86400 : s - utc + 1) * 1000000);
}

bool clock_summer(void)
{
    const zone_t *p = s_picked;
    int64_t utc;
    bool moved = false;
    if (p && clock_is_set()) {
        if (!clock_greenwich(&utc)) utc = zone_utc(p, time(NULL));          /* a clock set before there were zones */
        const int z = zone_offset(p, utc);
        moved = s_zone != NO_ZONE && z != s_zone;
        if (moved) set((time_t)(utc + z * 60));
        zone_set(z);
        if (moved) ESP_LOGI("clock", "%s: now %d minutes from Greenwich", p->id, z);
    }
    wait_for_summer();
    return moved;
}

void clock_init(void)
{
    const esp_timer_create_args_t a = { .callback = on_timer, .name = "summer" };
    if (esp_timer_create(&a, &s_timer) != ESP_OK) s_timer = NULL;
    zone_load();
    struct tm tm;
    if (board_rtc_read(&tm)) {
        time_t t = mktime(&tm);         /* no TZ is set, so this is plain arithmetic */
        if (t >= EPOCH_2025) sys_set(t);
    }
    clock_summer();                     /* it may have begun or ended while the deck was off */
    char b[40];
    clock_text(b, sizeof b);
    ESP_LOGI("clock", "%s", b);
}

static void pick(const zone_t *p, int by)
{
    s_picked = p;
    s_by = by;
    nvs_handle_t h;
    if (nvs_open("deck", NVS_READWRITE, &h) != ESP_OK) return;
    if (p) nvs_set_str(h, "tz", p->id); else nvs_erase_key(h, "tz");
    nvs_set_i32(h, "tz_by", by);
    nvs_commit(h);
    nvs_close(h);
}

void clock_pick(const char *id)
{
    const zone_t *p = zone_find(id);
    pick(p, p ? BY_HAND : BY_NOBODY);
    if (!s_picked) { wait_for_summer(); return; }
    if (s_boot_utc) clock_utc(s_boot_utc + esp_timer_get_time() / 1000000);
    else clock_summer();
}

void clock_set(time_t t)
{
    /* it tells where we are, now or when the internet is next heard from; and that knows the minutes better */
    const int64_t utc = s_boot_utc + esp_timer_get_time() / 1000000;
    int z = NO_ZONE;
    if (s_boot_utc) {
        if (clock_zone(t, utc, &z)) t = (time_t)(utc + z * 60);
        if (s_picked && z != zone_offset(s_picked, utc)) pick(NULL, BY_HAND);        /* not the time there: it's meant to be another */
    } else if (s_picked) z = zone_offset(s_picked, zone_utc(s_picked, t));
    zone_set(z);
    set(t);
    wait_for_summer();
}

static bool heard(int64_t utc)
{
    s_boot_utc = utc - esp_timer_get_time() / 1000000;
    s_told = true;
    int z = s_zone;
    if (s_picked) z = zone_offset(s_picked, utc);
    else if (z == NO_ZONE && (!clock_is_set() || !clock_zone(time(NULL), utc, &z))) return false;
    zone_set(z);
    set((time_t)(utc + z * 60));
    wait_for_summer();
    return true;
}

bool clock_utc(int64_t utc)
{
    if (utc < EPOCH_2025) return false;
    s_online = true;
    return heard(utc);
}

bool clock_group(int64_t utc, const char *zone)
{
    const zone_t *p = zone_find(zone);
    const bool other = p && p != s_picked && s_by != BY_HAND && !(s_by == BY_NOBODY && s_zone != NO_ZONE);     /* a clock set by hand is a zone too */
    int64_t is;
    if (utc < EPOCH_2025) return false;
    if (other) pick(p, BY_GROUP);
    if (s_online) return other && heard(s_boot_utc + esp_timer_get_time() / 1000000);
    if (!other && clock_greenwich(&is) && s_told && llabs(is - utc) < 5) return false;        /* it goes right as it is */
    return heard(utc);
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

#ifdef CLOCK_TEST
void test_clock_new(void) { s_zone = NO_ZONE; s_picked = NULL; s_online = s_told = false; s_by = BY_NOBODY; s_boot_utc = 0; }
#endif
