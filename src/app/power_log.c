#include "app/power_log.h"
#include <stdio.h>
#include <string.h>

const char pl_head[] = "time,doing,with,screen,seconds,mA,mW,V,mAh used,percent left,mAh left,gauge count\n";

static bool put(char *line, size_t cap, const char *what, uint32_t ms, int ma, int mv, const pl_reading_t *a, const pl_reading_t *b)
{
    snprintf(line, cap, "%s,%u,%d,%d,%d.%02d,%d,%d,%d,%d\n", what, (unsigned)(ms / 1000), ma, (int)((int64_t)ma * mv / 1000),
             mv / 1000, mv % 1000 / 10, a->left_mah - b->left_mah, b->percent, b->left_mah, b->count);
    return true;
}

static void begin(pl_t *p, const char *what, uint32_t now)
{
    memset(p, 0, sizeof *p);
    if (what) snprintf(p->what, sizeof p->what, "%s", what);
    p->since = now;
}

bool pl_add(pl_t *p, const char *what, const pl_reading_t *r, uint32_t now, char *line, size_t cap)
{
    bool ended = false;
    if (p->what[0] && (!what || strcmp(what, p->what) || now - p->since >= PL_STRETCH_MS)) {
        const uint32_t ms = now - p->since;
        if (p->n > 1) ended = put(line, cap, p->what, ms, (int)(p->sum_ma / p->n), (int)(p->sum_mv / p->n), &p->first, &p->last);
        p->what[0] = 0;
    }
    if (!what) { p->what[0] = 0; return ended; }
    if (!p->what[0]) begin(p, what, now);
    if (!p->n++) p->first = *r;
    p->last = *r;
    p->sum_ma += r->ma;
    p->sum_mv += r->mv;
    return ended;
}

bool pl_slept(const char *what, const pl_reading_t *a, const pl_reading_t *b, uint32_t ms, char *line, size_t cap)
{
    const int used = a->left_mah - b->left_mah;
    if (ms < 60000 || used < 0) return false;
    return put(line, cap, what, ms, (int)(((int64_t)used * 3600000 + ms / 2) / ms), (a->mv + b->mv) / 2, a, b);
}

#ifndef PL_HOST
#include "rec/recorder.h"       /* TD_ROOT */
#include "esp_log.h"
#include <sys/stat.h>
#include <time.h>

void power_log_write(const char *line)
{
    static const char path[] = TD_ROOT "/power.csv", old[] = TD_ROOT "/power-old.csv";
    ESP_LOGI("power", "%.*s", (int)strcspn(line, "\n"), line);
    struct stat st;
    bool there = !stat(path, &st);
    if (there && st.st_size > 1000000) { remove(old); there = rename(path, old) != 0; }
    FILE *f = fopen(path, "a");
    if (!f) return;
    if (!there) fputs(pl_head, f);
    const time_t t = time(NULL);
    struct tm tm;
    char when[24];
    localtime_r(&t, &tm);
    strftime(when, sizeof when, "%Y-%m-%d %H:%M:%S", &tm);
    fprintf(f, "%s,%s", when, line);
    fclose(f);
}
#endif
