#include "lib/tags.h"
#include "songid/song_id.h"
#include "songparts/record.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

_Static_assert(TAG_DIM == SONGPARTS_SOUND, "made for these records");

const char *tags_path(int tag) { return tag >= 0 && tag < TAGS ? TAG_RULE[tag].path : NULL; }
int tags_find(const char *path)
{
    for (int i = 0; i < TAGS; i++) if (!strcmp(TAG_RULE[i].path, path)) return i;
    return -1;
}

/* ---- a song: how much each of its sounds is of every direction, and how long it has that sound ---- */
typedef struct { int n; float secs; float *raw, *len; } song_t;      /* raw: n times TAG_RAWS */

static bool open_song(song_t *s, const uint8_t *rec)
{
    memset(s, 0, sizeof *s);
    if (songparts_record_model(rec) != TAG_MODEL) return true;
    s->n = songparts_record_sounds(rec);
    if (!s->n) return true;
    float *p = calloc((size_t)s->n * (TAG_RAWS + 1), sizeof *p);
    if (!p) return false;
    s->raw = p;
    s->len = p + (size_t)s->n * TAG_RAWS;
    for (int i = 0; i < songparts_record_parts(rec); i++) {
        songparts_part_t q;
        const int k = songparts_record_part(rec, i, &q);
        s->len[k] += q.to - q.from;
        s->secs += q.to - q.from;
    }
    for (int k = 0; k < s->n; k++, p += TAG_RAWS) {
        const int8_t *v = songparts_record_sound(rec, k);
        int32_t sq = 0;
        for (int i = 0; i < TAG_DIM; i++) sq += v[i] * v[i];
        const float is = sq ? 1 / sqrtf((float)sq) : 0;
        for (int r = 0; r < TAG_RAWS; r++) {
            const int8_t *w = TAG_WAY[r];
            int32_t sum = 0;
            for (int i = 0; i < TAG_DIM; i++) sum += v[i] * w[i];
            p[r] = TAG_STEP[r] * (float)sum * is + TAG_OFF[r];
        }
    }
    return true;
}
static void close_song(song_t *s) { free(s->raw); }

/* What at least half of the song has: a solo doesn't make it a piano piece */
static float most(const song_t *s, const float *v)
{
    float seen = -INFINITY;
    for (float sum = 0; ; ) {                                /* a few sounds: the next larger one each time */
        float next = INFINITY;
        for (int k = 0; k < s->n; k++) if (v[k] > seen && v[k] < next) next = v[k];
        if (next == INFINITY) return seen;
        for (int k = 0; k < s->n; k++) if (v[k] == next) sum += s->len[k];
        seen = next;
        if (sum >= .5f * s->secs - .01f) return seen;
    }
}
static float mean(const float *v, int n) { float s = 0; for (int i = 0; i < n; i++) s += v[i]; return s / (float)n; }
static float larger(const float *v, int n) { float m = v[0]; for (int i = 1; i < n; i++) m = fmaxf(m, v[i]); return m; }

/* The value of each tag for the song, before it is compared with other songs. v: room for a number a sound */
static void values(const song_t *s, const tag_scale_t *c, float *v, float out[TAGS])
{
    for (int t = 0; t < TAGS; t++) {
        const tag_rule_t *q = &TAG_RULE[t];
        if (q->kind == TAG_GROUP) {                          /* how much of it is nearer to this group than to any other */
            float in = 0;
            for (int k = 0; k < s->n; k++) {
                const float *x = s->raw + (size_t)k * TAG_RAWS;
                in += x[q->way] >= larger(x + q->first, q->many) ? s->len[k] : 0;
            }
            out[t] = s->secs > 0 ? in / s->secs : 0;
            continue;
        }
        for (int k = 0; k < s->n; k++) {
            const float *x = s->raw + (size_t)k * TAG_RAWS;
#define Z(r) ((x[r] - c->mean[r]) / c->std[r])
            float y = x[q->way];
            if (q->kind == TAG_SILENT) y = mean(x + q->way + 2, 2) - mean(x + q->way, 2);
            else if (q->kind == TAG_TALK) y = larger(x + q->way, 4) - larger(x + q->way + 4, 4);
            else if (q->kind == TAG_TERM || q->kind == TAG_APART || q->kind == TAG_EITHER) {
                float usual = 0;                             /* loud music is a little of everything */
                for (int r = q->first; r < q->first + q->many; r++) usual += Z(r);
                usual /= (float)q->many;
                y = Z(q->way);
                if (q->kind == TAG_EITHER) y = fmaxf(y, Z(q->other) - .5f);
                y -= usual;
                if (q->up >= 0) y = .7f * y + .3f * (Z(q->up) - usual);
                if (q->kind == TAG_APART) y -= .3f * fmaxf(Z(q->other) - usual, 0);
            }
            v[k] = y;
        }
        out[t] = most(s, v);
    }
}

/* ---- what is usual ---- */
#define BINS 1024
#define LOW  (-8.f)
#define HIGH 8.f
struct tags_learn {
    bool     again;
    uint32_t songs;
    double   secs, sum[TAG_RAWS], sq[TAG_RAWS];              /* of the directions, a second as much as any other */
    double   tsum[TAGS], tsq[TAGS];                          /* of the tags, a song as much as any other */
    tag_scale_t scale;
    uint32_t bin[TAGS][BINS];
};
tags_learn_t *tags_learn(void) { return calloc(1, sizeof(tags_learn_t)); }
void tags_learn_free(tags_learn_t *l) { free(l); }

bool tags_learn_song(tags_learn_t *l, const uint8_t *rec)
{
    song_t s;
    if (!open_song(&s, rec)) return false;
    float *v = s.n ? malloc((size_t)s.n * sizeof *v) : NULL;
    const bool ok = !s.n || v;
    if (s.n && ok && s.secs > 0) {
        if (!l->again) {
            for (int k = 0; k < s.n; k++) for (int r = 0; r < TAG_RAWS; r++) {
                const double x = s.raw[(size_t)k * TAG_RAWS + (size_t)r];
                l->sum[r] += x * s.len[k];
                l->sq[r] += x * x * s.len[k];
            }
            l->secs += s.secs;
        } else {
            float x[TAGS];
            values(&s, &l->scale, v, x);
            for (int t = 0; t < TAGS; t++) {
                l->tsum[t] += x[t];
                l->tsq[t] += (double)x[t] * x[t];
                const float b = (x[t] - LOW) * (BINS / (HIGH - LOW));
                l->bin[t][b < 0 ? 0 : b >= BINS ? BINS - 1 : (int)b]++;
            }
            l->songs++;
        }
    }
    free(v);
    close_song(&s);
    return ok;
}
static float spread(double sum, double sq, double n) { const double m = sum / n, v = sq / n - m * m; return v > 1e-12 ? (float)sqrt(v) : 1e-6f; }
void tags_learn_again(tags_learn_t *l)
{
    l->again = true;
    for (int r = 0; r < TAG_RAWS; r++) {
        l->scale.mean[r] = l->secs > 0 ? (float)(l->sum[r] / l->secs) : TAG_USUAL.mean[r];
        l->scale.std[r] = l->secs > 0 ? spread(l->sum[r], l->sq[r], l->secs) : TAG_USUAL.std[r];
    }
}
void tags_learned(tags_learn_t *l, tag_scale_t *out)
{
    if (l->songs < TAGS_FEW) { *out = TAG_USUAL; return; }
    *out = l->scale;
    out->songs = l->songs;
    for (int t = 0; t < TAGS; t++) {
        out->tag[t].mean = (float)(l->tsum[t] / l->songs);
        out->tag[t].std = spread(l->tsum[t], l->tsq[t], l->songs);
        const uint32_t want = (uint32_t)((uint64_t)l->songs * (uint32_t)TAG_RULE[t].share / 1000);
        uint32_t n = 0;
        int b = BINS;
        while (b && n < want) n += l->bin[t][--b];
        out->tag[t].cut = LOW + (float)b * ((HIGH - LOW) / BINS);
    }
}

/* ---- a song's tags ---- */
#define TALKS     .12f                                       /* more like speech than like singing by so much */
#define IN_GROUP  .2f                                        /* so much of it */
static bool has_word(const char *plain, const char *word)    /* plain: with a blank at both ends */
{
    const size_t n = strlen(word);
    for (const char *p = plain; n && (p = strstr(p, word)); p++) if (p[-1] == ' ' && p[n] == ' ') return true;
    return false;
}
static bool in_list(const char *list, const char *artist)
{
    const size_t n = strlen(artist);
    for (const char *p = list; n && (p = strstr(p, artist)); p++) if (p[-1] == '\n' && p[n] == '\n') return true;
    return false;
}
static bool of_a_film(const char *album)
{
    static const char *const SAYS[] = { "ost", "o s t", "soundtrack", "soundtracks", "motion picture", "film score", "movie score", "game score",
                                        "music from the film", "music from the movie", "music from the motion" };
    for (size_t i = 0; i < sizeof SAYS / sizeof *SAYS; i++) if (has_word(album, SAYS[i])) return true;
    return false;
}
static void plain(char *out, size_t cap, const char *in)
{
    out[0] = ' ';
    text_plain(out + 1, cap - 2, in);
    strcat(out, " ");
}

bool tags_of(const tag_scale_t *c, const uint8_t *rec, const tag_facts_t *f, uint8_t out[TAGS])
{
    song_t s;
    memset(out, 0, TAGS);
    if (!open_song(&s, rec)) return false;
    float *v = s.n && s.secs > 0 ? malloc((size_t)s.n * sizeof *v) : NULL, x[TAGS], z[TAGS], latest = -INFINITY;
    if (!v) { close_song(&s); return false; }
    values(&s, c, v, x);
    char genre[200], album[260], artist[260];
    plain(genre, sizeof genre, f->genre);
    plain(album, sizeof album, f->album);
    text_plain(artist, sizeof artist, f->artist);
    const char *who = strncmp(artist, "the ", 4) ? artist : artist + 4;
    for (int t = 0; t < TAGS; t++) {
        z[t] = (x[t] - c->tag[t].mean) / c->tag[t].std;
        if (TAG_RULE[t].kind == TAG_DECADE) latest = fmaxf(latest, z[t]);
    }
    for (int t = 0; t < TAGS; t++) {
        const tag_rule_t *q = &TAG_RULE[t];
        bool fits;
        float more = 0;
        switch (q->kind) {
        case TAG_DECADE: fits = z[t] > .25f && z[t] > latest - .5f; break;
        case TAG_TALK:   fits = x[t] > TALKS; break;
        case TAG_GROUP:  fits = x[t] > IN_GROUP; z[t] = x[t] * 6 - 2; break;       /* none of it is nothing, and not less than usual */
        default:         fits = x[t] >= c->tag[t].cut;
        }
        if (has_word(genre, q->word)) more = q->surely ? 3 : 1;
        if (!strcmp(q->word, "soundtrack") && of_a_film(album)) more = 3;
        if (q->kind == TAG_SCENE && in_list(strcmp(q->word, "grunge") ? TAG_NEW_WAVE : TAG_GRUNGE, who)) more = 3;
        const float y = (z[t] + more + 2) * 12.5f;
        out[t] = (uint8_t)((fits || more > 0 ? TAG_FITS : 0) | (y < 0 ? 0 : y > 127 ? 127 : (int)(y + .5f)));
    }
    free(v);
    close_song(&s);
    return true;
}
