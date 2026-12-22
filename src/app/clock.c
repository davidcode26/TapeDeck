#include "app/clock.h"
#include "board/board.h"
#include "esp_log.h"
#include <stdio.h>
#include <sys/time.h>

#define EPOCH_2025 1735689600           /* anything earlier is a clock that was never set */

bool clock_is_set(void) { return time(NULL) >= EPOCH_2025; }

static void sys_set(time_t t) { settimeofday(&(struct timeval){ .tv_sec = t }, NULL); }

void clock_init(void)
{
    struct tm tm;
    if (board_rtc_read(&tm)) {
        time_t t = mktime(&tm);         /* no TZ is set, so this is plain arithmetic */
        if (t >= EPOCH_2025) sys_set(t);
    }
    char b[40];
    clock_text(b, sizeof b);
    ESP_LOGI("clock", "%s", b);
}

void clock_set(time_t t)
{
    sys_set(t);
    struct tm tm;
    localtime_r(&t, &tm);
    board_rtc_write(&tm);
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
