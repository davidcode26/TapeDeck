#include "soundkit/scape.h"
#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>

typedef struct { const char *name; int c; float lo, hi; } set_t;
static const set_t k_surf[] = {
    { "size", SURF_SIZE, 0.05f, 1.f }, { "period", SURF_PERIOD, 6.f, 25.f }, { "peel", SURF_PEEL, 0.f, 15.f }, { "straight", SURF_STRAIGHT, 0.f, 1.f },
    { "rumble", SURF_BOOM, 0.f, 2.f }, { "foam", SURF_FOAM, 0.f, 2.f }, { "wind", SURF_WIND, 0.f, 1.f }, { "far", SURF_FAR, 0.f, 1.f },
    { "highs", SURF_OPEN, 0.f, 1.f }, { "splash", SURF_SPLASH, 0.f, 4.f }, { 0 },
};
static const set_t k_rain[] = {
    { "rain", RAIN_RAIN, 0.f, 1.f }, { "changes", RAIN_CHANGES, 0.f, 1.f }, { "leaves", RAIN_LEAVES, 0.f, 1.f }, { "ground", RAIN_GROUND, 0.f, 1.f },
    { "roof", RAIN_ROOF, 0.f, 1.f }, { "puddles", RAIN_PUDDLES, 0.f, 1.f }, { "drops", RAIN_DROPS, 0.f, 2.f }, { "wind", RAIN_WIND, 0.f, 1.f },
    { "thunder", RAIN_THUNDER, 0.f, 1.f }, { "distance", RAIN_DISTANCE, 0.3f, 20.f }, { "highs", RAIN_HIGHS, 0.f, 1.f }, { 0 },
};
static const set_t k_brook[] = {
    { "flow", BROOK_FLOW, 0.f, 1.f }, { "bubbles", BROOK_BUBBLES, 0.f, 2.f }, { "deep", BROOK_DEEP, 0.f, 1.f }, { "gurgle", BROOK_GURGLE, 0.f, 1.f },
    { "fall", BROOK_FALL, 0.f, 1.f }, { "changes", BROOK_CHANGES, 0.f, 1.f }, { "highs", BROOK_HIGHS, 0.f, 1.f }, { 0 },
};
_Static_assert((int)SURF_CONTROLS <= SCAPE_CONTROLS && (int)RAIN_CONTROLS <= SCAPE_CONTROLS && (int)BROOK_CONTROLS <= SCAPE_CONTROLS, "scape_t is too small");
_Static_assert(SURF_BLOCK == RAIN_BLOCK && SURF_BLOCK == BROOK_BLOCK, "one block for all");
static const struct { const char *name; const set_t *set; } k_scene[SCENES] = { [SCENE_SURF] = { "surf", k_surf }, [SCENE_RAIN] = { "rain", k_rain }, [SCENE_BROOK] = { "brook", k_brook } };
#define EPOCH_DAYS 20807                                 /* 2026-12-20, in days since 1970 */

static float within(float v, float lo, float hi) { return v >= lo ? v <= hi ? v : hi : lo; }      /* not a number: lo */

static long days_of(int y, int m, int d)                 /* since 1970, Gregorian */
{
    y -= m <= 2;
    const int era = (y >= 0 ? y : y - 399) / 400, yoe = y - era * 400, doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    return era * 146097L + yoe * 365 + yoe / 4 - yoe / 100 + doy - 719468;
}
/* California: summer time from the second Sunday of March to the first of November, both at 2 */
static float zone_of(int y, int m, int d, float h)
{
    const int mar = 14 - (int)((days_of(y, 3, 14) + 4) % 7), nov = 7 - (int)((days_of(y, 11, 7) + 4) % 7);
    const bool after = m > 3 || (m == 3 && (d > mar || (d == mar && h >= 2.f))), before = m < 11 || (m == 11 && (d < nov || (d == nov && h < 2.f)));
    return after && before ? -7.f : -8.f;
}

static void line_of(scape_t *sc, const char *k, char *v)
{
    if (!strcasecmp(k, "title")) { snprintf(sc->title, sizeof sc->title, "%s", v); return; }
    if (!strcasecmp(k, "seed")) { sc->seed = (uint32_t)strtoul(v, NULL, 10); return; }
    if (!strcasecmp(k, "fade")) { sc->fade = within(strtof(v, NULL), 0, 600); return; }
    if (!strcasecmp(k, "level")) { sc->level = within(strtof(v, NULL), -40, 6); return; }
    if (!strcasecmp(k, "length")) {
        char *e;
        float n = strtof(v, &e);
        while (isspace((unsigned char)*e)) e++;
        n *= tolower((unsigned char)*e) == 'd' ? 86400 : tolower((unsigned char)*e) == 'h' ? 3600 : tolower((unsigned char)*e) == 's' ? 1 : 60;
        if (n >= 1) sc->seconds = (uint32_t)within(n, 1, SCAPE_LONGEST);
        return;
    }
    if (!strcasecmp(k, "time")) {
        int y, m, d, h = 12, min = 0;
        if (!strcasecmp(v, "now")) { sc->clock = sc->now = true; return; }
        if (sscanf(v, "%4d-%2d-%2d %2d:%2d", &y, &m, &d, &h, &min) < 3 || y < 1900 || y > 2200 || m < 1 || m > 12 || d < 1 || d > 31 || h < 0 || h > 23 || min < 0 || min > 59) return;
        sc->clock = true; sc->now = false;
        sc->zone = zone_of(y, m, d, (float)h);
        sc->hour = (days_of(y, m, d) - EPOCH_DAYS) * 24.0 + h + min / 60.0 - sc->zone;
        return;
    }
    for (const set_t *s = k_scene[sc->scene].set; s->name; s++) {
        if (strcasecmp(k, s->name)) continue;
        char *e;
        const float a = strtof(v, &e);
        if (e == v) return;
        while (isspace((unsigned char)*e)) e++;
        const float b = *e == '>' ? strtof(e + 1, NULL) : a;
        sc->given |= 1u << s->c;
        sc->from[s->c] = within(a, s->lo, s->hi);
        sc->to[s->c] = within(b, s->lo, s->hi);
        return;
    }
}

static bool parse(const char *t, size_t len, scape_t *sc, bool only_scene)
{
    bool scene = false;
    if (len >= 3 && !memcmp(t, "\xEF\xBB\xBF", 3)) { t += 3; len -= 3; }
    for (size_t at = 0; at < len;) {
        char l[256];
        size_t n = 0;
        for (; at < len && t[at] != '\n' && t[at] != '\r'; at++) if (n < sizeof l - 1) l[n++] = t[at];
        while (at < len && (t[at] == '\n' || t[at] == '\r')) at++;
        l[n] = 0;
        char *v = strchr(l, '='), *k = l;
        while (isspace((unsigned char)*k)) k++;
        if (!v || *k == '#') continue;
        char *e = v;
        *v++ = 0;
        while (e > k && isspace((unsigned char)e[-1])) *--e = 0;
        while (isspace((unsigned char)*v)) v++;
        if ((e = strstr(v, " #"))) *e = 0;
        for (e = v + strlen(v); e > v && isspace((unsigned char)e[-1]);) *--e = 0;
        if (!only_scene) { line_of(sc, k, v); continue; }
        if (strcasecmp(k, "scene")) continue;
        scene = false;
        for (int i = 0; i < SCENES; i++) if (!strcasecmp(v, k_scene[i].name)) { scene = true; sc->scene = (scape_scene_t)i; }
    }
    return scene;
}

/* the scene first, wherever it stands: it says what the settings are */
bool scape_parse(const char *t, size_t len, scape_t *sc)
{
    *sc = (scape_t){ .seconds = 1800, .fade = 4.f };
    const bool ok = parse(t, len, sc, true);
    parse(t, len, sc, false);
    return ok;
}

size_t scape_write(const scape_t *sc, char *t, size_t cap)
{
    size_t n = (size_t)snprintf(t, cap, "scene = %s\ntitle = %s\nlength = %u s\nfade = %g\n", k_scene[sc->scene].name, sc->title, (unsigned)sc->seconds, (double)sc->fade);
#define MORE(...) do { if (n < cap) n += (size_t)snprintf(t + n, cap - n, __VA_ARGS__); } while (0)
    if (sc->level != 0) MORE("level = %g\n", (double)sc->level);
    if (sc->seed) MORE("seed = %u\n", (unsigned)sc->seed);
    if (sc->now) MORE("time = now\n");                    /* a date isn't written: nothing makes one yet */
    for (const set_t *s = k_scene[sc->scene].set; s->name; s++) {
        if (!(sc->given >> s->c & 1)) continue;
        MORE("%s = %.4g", s->name, (double)sc->from[s->c]);
        if (sc->to[s->c] != sc->from[s->c]) MORE(" > %.4g", (double)sc->to[s->c]);
        MORE("\n");
    }
#undef MORE
    return n < cap ? n : 0;
}

struct scape_player {
    scape_t  sc;
    uint64_t pos, end;
    uint32_t seed, rng;
    float    gain, left[SURF_BLOCK], right[SURF_BLOCK];
    union { surf_t s; rain_t r; brook_t b; };
};

static void steer(scape_player_t *p, bool at_once)
{
    const float t = p->end ? (float)((double)p->pos / (double)p->end) : 0;
    for (int c = 0; c < SCAPE_CONTROLS; c++) {
        if (!(p->sc.given >> c & 1)) continue;
        const float v = p->sc.from[c] + (p->sc.to[c] - p->sc.from[c]) * t;
        if (p->sc.scene == SCENE_RAIN) { rain_set(&p->r, (rain_control_t)c, v, at_once); continue; }
        if (p->sc.scene == SCENE_BROOK) { brook_set(&p->b, (brook_control_t)c, v, at_once); continue; }
        surf_hold(&p->s, (surf_control_t)c, v);
        if (at_once) p->s.now[c] = v;
    }
}

void scape_seek(scape_player_t *p, uint32_t ms)
{
    p->pos = (uint64_t)ms * SCAPE_RATE / 1000 / SURF_BLOCK * SURF_BLOCK;
    if (p->pos > p->end) p->pos = p->end;
    if (p->sc.scene == SCENE_RAIN) { rain_init(&p->r, SCAPE_RATE, p->seed, (double)p->pos / SCAPE_RATE); steer(p, true); return; }
    if (p->sc.scene == SCENE_BROOK) { brook_init(&p->b, SCAPE_RATE, p->seed, (double)p->pos / SCAPE_RATE); steer(p, true); return; }
    surf_init(&p->s, SCAPE_RATE, p->seed + (uint32_t)(p->pos / SCAPE_RATE));
    if (p->sc.clock) {
        surf_zone_time(&p->s, p->sc.zone);
        surf_clock(&p->s, true, p->sc.hour + (double)p->pos / SCAPE_RATE / 3600.0);
    }
    steer(p, true);
    surf_skip(&p->s, 22.f);                              /* waves are on their way already */
}

scape_player_t *scape_open(const scape_t *sc)
{
    scape_player_t *p = calloc(1, sizeof *p);
    if (!p) return NULL;
    p->sc = *sc;
    const time_t now = time(NULL);
    p->seed = sc->seed ? sc->seed : (uint32_t)now * 2654435761u | 1;
    p->rng = p->seed | 1;
    p->end = (uint64_t)sc->seconds * SCAPE_RATE / SURF_BLOCK * SURF_BLOCK;
    p->gain = powf(10.f, (sc->level + 8.f) / 20.f);      /* about as loud as a quiet song */
    if (sc->now) {
        struct tm u;
        gmtime_r(&now, &u);
        p->sc.zone = zone_of(u.tm_year + 1900, u.tm_mon + 1, u.tm_mday, (float)u.tm_hour - 8.f);
        p->sc.hour = (double)now / 3600.0 - EPOCH_DAYS * 24.0;
    }
    scape_seek(p, 0);
    return p;
}

static inline int16_t to16(scape_player_t *p, float v)
{
    const float a = fabsf(v) - 0.75f;
    if (a > 0) v = copysignf(0.75f + 0.24f * a / (a + 0.24f), v);
    p->rng = p->rng * 1664525u + 1013904223u; const float d1 = (float)(p->rng >> 16);
    p->rng = p->rng * 1664525u + 1013904223u; const float d2 = (float)(p->rng >> 16);
    return (int16_t)lrintf(v * 32700.f + (d1 - d2) * (1.f / 65536.f));       /* dither: long fades stay smooth */
}

size_t scape_read(scape_player_t *p, int16_t *pcm, size_t frames)
{
    size_t done = 0;
    const float fade = fminf(p->sc.fade, p->end * 0.5f / SCAPE_RATE) * SCAPE_RATE;
    while (frames - done >= SURF_BLOCK && p->pos < p->end) {
        if (p->pos % (SURF_BLOCK * 256) == 0) steer(p, false);
        switch (p->sc.scene) {
        case SCENE_RAIN: rain_render(&p->r, p->left, p->right, SURF_BLOCK); break;
        case SCENE_BROOK: brook_render(&p->b, p->left, p->right, SURF_BLOCK); break;
        default: surf_render(&p->s, p->left, p->right, SURF_BLOCK);
        }
        for (int i = 0; i < SURF_BLOCK; i++) {
            const float in = (float)(p->pos + i), out = (float)(p->end - p->pos - i), e = fade > 0 ? fminf(1.f, fminf(in, out) / fade) : 1.f;
            const float g = p->gain * e * (2.f - e);
            *pcm++ = to16(p, p->left[i] * g);
            *pcm++ = to16(p, p->right[i] * g);
        }
        p->pos += SURF_BLOCK;
        done += SURF_BLOCK;
    }
    return done;
}

uint64_t scape_pos(const scape_player_t *p) { return p->pos; }
void scape_close(scape_player_t *p) { free(p); }
