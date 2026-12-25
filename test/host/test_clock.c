/* The time zones, against the computer's own time zone database; and the clock: at boot, from the internet, by hand, and when summer time comes. */
#include "app/app_events.h"
#include "app/clock.h"
#include "app/clock_zone.h"
#include "board/board.h"
#include "esp_timer.h"
#include "nvs.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/time.h>

#define CHECK(x) do { if (!(x)) { printf("%s:%d: %s\n", __FILE__, __LINE__, #x); exit(1); } } while (0)

/* ---- a board: Greenwich time, the chip, what is saved, and one timer ---- */
static int64_t now, booted, sys_off, rtc_off;       /* the clocks run with `now`, each so far from it */
static bool rtc, posted;
static int64_t due;
static char tz[40];
static int32_t zone = INT32_MIN, by = INT32_MIN;

time_t fake_time(time_t *t) { (void)t; return sys_off == INT64_MIN ? (time_t)(now - booted) : (time_t)(now + sys_off); }
int fake_settimeofday(const struct timeval *tv, const struct timezone *z) { (void)z; sys_off = tv->tv_sec - now; return 0; }
int64_t esp_timer_get_time(void) { return (now - booted) * 1000000; }
esp_err_t esp_timer_create(const esp_timer_create_args_t *a, esp_timer_handle_t *h) { (void)a; *h = (esp_timer_handle_t)&due; return ESP_OK; }
esp_err_t esp_timer_start_once(esp_timer_handle_t h, uint64_t us) { (void)h; due = now + (int64_t)(us / 1000000); return ESP_OK; }
esp_err_t esp_timer_stop(esp_timer_handle_t h) { (void)h; due = 0; return ESP_OK; }
bool board_rtc_read(struct tm *o) { const time_t t = (time_t)(now + rtc_off); return rtc && gmtime_r(&t, o); }
bool board_rtc_write(const struct tm *t) { struct tm c = *t; rtc_off = timegm(&c) - now; return rtc = true; }
int nvs_get_i32(nvs_handle_t h, const char *k, int32_t *v) { (void)h; if (!strcmp(k, "tz_by")) { if (by == INT32_MIN) return -1; *v = by; return ESP_OK; } CHECK(!strcmp(k, "zone")); if (zone == INT32_MIN) return -1; *v = zone; return ESP_OK; }
int nvs_set_i32(nvs_handle_t h, const char *k, int32_t v) { (void)h; if (!strcmp(k, "tz_by")) by = v; else zone = v; return ESP_OK; }
int nvs_get_str(nvs_handle_t h, const char *k, char *v, size_t *n) { (void)h; (void)k; if (!tz[0]) return -1; snprintf(v, *n, "%s", tz); return ESP_OK; }
int nvs_set_str(nvs_handle_t h, const char *k, const char *v) { (void)h; (void)k; snprintf(tz, sizeof tz, "%s", v); return ESP_OK; }
int nvs_erase_key(nvs_handle_t h, const char *k) { (void)h; if (!strcmp(k, "tz")) tz[0] = 0; else zone = INT32_MIN; return ESP_OK; }
esp_err_t td_post(td_event_id_t id, const void *d, size_t n) { (void)d; (void)n; CHECK(id == TD_EVT_CLOCK); posted = true; return ESP_OK; }

static bool pass(int64_t s)                         /* time goes by; true: the hour changed */
{
    bool moved = false;
    const int64_t end = now + s;
    while (due && due <= end) { now = due; due = 0; if (clock_summer()) moved = true; }
    now = end;
    return moved;
}
static bool shows(const char *s) { char b[40]; clock_text(b, sizeof b); if (strcmp(b, s)) printf("shows %s, not %s\n", b, s); return !strcmp(b, s); }
static int64_t utc(int y, int m, int d, int h, int mi) { struct tm t = { .tm_year = y - 1900, .tm_mon = m - 1, .tm_mday = d, .tm_hour = h, .tm_min = mi }; return timegm(&t); }

/* ---- the table ---- */
static int real(int64_t t) { struct tm tm; const time_t x = (time_t)t; localtime_r(&x, &tm); return (int)(tm.tm_gmtoff / 60); }
static void table(void)
{
    const int64_t from = utc(2026, 12, 1, 0, 0), to = utc(2036, 1, 1, 0, 0);
    for (int i = 0; i < zones_n; i++) {
        const zone_t *z = &zones[i];
        char path[80];
        snprintf(path, sizeof path, "/usr/share/zoneinfo/%s", z->id);
        FILE *f = fopen(path, "rb");
        if (!f) { printf("%s: not on this computer\n", z->id); continue; }
        fclose(f);
        setenv("TZ", z->id, 1);
        tzset();
        CHECK(zone_find(z->id) == z);
        CHECK(!i || z->min >= zones[i - 1].min);
        int64_t next = zone_next(z, from);
        for (int64_t t = from; t < to; t += 1800) {
            if (zone_offset(z, t) != real(t)) { printf("%s: %d at %lld, really %d\n", z->id, zone_offset(z, t), (long long)t, real(t)); exit(1); }
            if (t >= next) { CHECK(zone_offset(z, t) != zone_offset(z, t - 1800) && zone_offset(z, next - 1) != zone_offset(z, next)); next = zone_next(z, t); }
            else if (t > from) CHECK(zone_offset(z, t) == zone_offset(z, t - 1800));
            const int64_t back = zone_utc(z, t + zone_offset(z, t) * 60);
            CHECK(back == t || (z->rule && llabs(back - t) == 3600));
        }
        CHECK(z->rule ? next < to + 366 * 86400 : next == INT64_MAX);
    }
    setenv("TZ", "UTC0", 1);
    tzset();
    CHECK(!zone_find("") && !zone_find("Mars/Base") && !zone_find(NULL));
}

static void boot(void)                              /* what is in memory of the clock is all it forgets: the rest is loaded again */
{
    booted = now; sys_off = INT64_MIN; due = 0;
    clock_pick("");                                 /* … but keeps what is saved */
}

int main(void)
{
    table();
    int64_t g;

    /* a new deck with no clock chip: a zone, then the internet */
    now = utc(2027, 3, 13, 18, 0);
    boot(); zone = INT32_MIN; tz[0] = 0;
    clock_init(); CHECK(shows("Not set") && !clock_zone_known() && !clock_picked());
    CHECK(!clock_utc(now) && shows("Not set"));
    clock_pick("America/Chicago"); CHECK(clock_zone_known() && shows("Sat Mar 13 2027, 12:00 PM"));       /* it was heard before */
    CHECK(clock_greenwich(&g) && g == now && zone == -360 && rtc_off == -21600);
    /* that night at two, the clock goes on an hour; in November at two, back */
    CHECK(!pass(13 * 3600 + 3540) && shows("Sun Mar 14 2027, 1:59 AM"));
    CHECK(pass(120) && shows("Sun Mar 14 2027, 3:01 AM") && zone == -300 && rtc_off == -18000);
    CHECK(!pass(200 * 86400)); CHECK(pass(60 * 86400) && zone == -360);
    /* off from January to July: the chip still has winter time */
    now = utc(2028, 1, 10, 12, 0); clock_utc(now); now = utc(2028, 7, 1, 12, 0);
    sys_off = INT64_MIN; clock_init(); CHECK(shows("Sat Jul 01 2028, 7:00 AM"));
    CHECK(zone == -300 && rtc_off == -18000);
    /* another zone; by hand, a little wrong: the internet knows the minutes. By hand, another hour: then it is no longer that zone */
    clock_pick("Asia/Kolkata"); CHECK(shows("Sat Jul 01 2028, 5:30 PM"));
    clock_set((time_t)(now + 330 * 60 + 200)); CHECK(shows("Sat Jul 01 2028, 5:30 PM") && clock_picked());
    clock_set((time_t)(now + 120 * 60)); CHECK(shows("Sat Jul 01 2028, 2:00 PM") && !clock_picked() && !tz[0] && zone == 120);
    CHECK(!due);

    /* a new board in a group, away from the internet: time and place from the phone, summer time too */
    extern void test_clock_new(void);
    now = utc(2027, 7, 1, 12, 0);
    test_clock_new(); boot(); rtc = false; zone = by = INT32_MIN; tz[0] = 0; clock_init();
    CHECK(shows("Not set") && !clock_sure(&g));
    CHECK(!clock_group(5, "Europe/Berlin") && !clock_group(now, "Nowhere") && shows("Not set"));
    CHECK(clock_group(now, "Europe/Berlin") && shows("Thu Jul 01 2027, 2:00 PM") && by == 1 && clock_sure(&g) && g == now);
    CHECK(!clock_group(now + 2, "Europe/Berlin") && clock_group(now + 60, "Europe/Berlin") && shows("Thu Jul 01 2027, 2:01 PM"));
    CHECK(clock_group(now, "America/New_York") && shows("Thu Jul 01 2027, 8:00 AM"));                /* it travels with the phone */
    CHECK(clock_utc(now + 120) && !clock_group(now, "America/New_York") && shows("Thu Jul 01 2027, 8:02 AM"));      /* the internet knows better */
    CHECK(clock_group(now, "Europe/Berlin") && shows("Thu Jul 01 2027, 2:02 PM"));
    clock_pick("Asia/Tokyo"); CHECK(!clock_group(now, "Europe/Berlin") && shows("Thu Jul 01 2027, 9:02 PM") && by == 2);       /* by hand stays */
    test_clock_new(); clock_init(); CHECK(!clock_group(now, "Europe/Berlin") || !strcmp(tz, "Asia/Tokyo"));
    test_clock_new(); by = INT32_MIN; zone = 120; tz[0] = 0; clock_init(); CHECK(clock_group(now, "America/New_York") && !tz[0] && shows("Thu Jul 01 2027, 2:00 PM"));      /* set by hand before there were groups: the time, not the place */

    {
        /* the zone, from a clock set by hand a few minutes wrong */
        const int64_t utc = 1798000000;
        int z = 1;
        CHECK(clock_zone(utc - 8 * 3600 + 200, utc, &z) && z == -480);
        CHECK(clock_zone(utc + 5 * 3600 + 45 * 60 - 390, utc, &z) && z == 345);
        CHECK(clock_zone(utc + 14 * 3600, utc, &z) && z == 840 && clock_zone(utc - 12 * 3600 - 60, utc, &z) && z == -720 && clock_zone(utc + 20, utc, &z) && z == 0);
        CHECK(!clock_zone(utc + 86400, utc, &z) && !clock_zone(utc - 13 * 3600, utc, &z) && !clock_zone(utc + 7 * 60 + 20, utc, &z) && z == 0);
    }
    puts("clock OK");
    return 0;
}
