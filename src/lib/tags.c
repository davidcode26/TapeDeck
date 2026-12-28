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

/* What at least half of the song has: for what a song is as a whole, like how fast */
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
static float larger(const float *v, int n) { float m = v[0]; for (int i = 1; i < n; i++) m = fmaxf(m, v[i]); return m; }

/* How hard the parts land in it, each by the time it takes: one that is clearly inside brings the song in by itself, those at the border need more of
 * the song behind them. An opera in the middle of a rock song doesn't take the rock away */
static float landing(const song_t *s, const float *v, float soft)
{
    const float top = larger(v, s->n);
    float sum = 0;
    for (int k = 0; k < s->n; k++) sum += s->len[k] * expf((v[k] - top) / soft);
    return top + soft * logf(fmaxf(sum / s->secs, 1e-9f));
}

/* The value of each tag for the song. v: room for a number a sound */
static void values(const song_t *s, float *v, float out[TAGS])
{
    for (int t = 0; t < TAGS; t++) {
        const tag_rule_t *q = &TAG_RULE[t];
        float in = 0;
        for (int k = 0; k < s->n; k++) {
            const float *x = s->raw + (size_t)k * TAG_RAWS;
            if (q->kind == TAG_GROUP) in += larger(x + q->way, q->many) >= larger(x + TAG_GROUPS_AT, TAG_RAWS - TAG_GROUPS_AT) ? s->len[k] : 0;      /* how much of it is nearer to this group than to any other */
            else v[k] = q->kind == TAG_TALK ? larger(x + q->way, 4) - larger(x + q->way + 4, 4) : larger(x + q->way, q->many);
        }
        out[t] = s->n < 1 || s->secs <= 0 ? 0 : q->kind == TAG_GROUP ? in / s->secs : q->soft > 0 ? landing(s, v, q->soft) : most(s, v);
    }
}

/* ---- a song's tags ---- */
#define TALKS     .12f                                       /* more like speech than like singing by so much */
#define IN_GROUP  .2f                                        /* so much of it */
#define BOTH      .5f                                        /* a piano and an organ are taken for each other: only the one that it is more like, unless it is this close */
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

/* Is this tag one of the finer kinds of that one? */
static bool finer(int t, int of) { const char *a = TAG_RULE[t].path, *b = TAG_RULE[of].path; const size_t n = strlen(b); return !strncmp(a, b, n) && a[n] == '/'; }

bool tags_of(const uint8_t *rec, const tag_facts_t *f, uint8_t out[TAGS])
{
    song_t s;
    memset(out, 0, TAGS);
    if (!open_song(&s, rec)) return false;
    float *v = s.n && s.secs > 0 ? malloc((size_t)s.n * sizeof *v) : NULL, x[TAGS], z[TAGS];
    if (!v) { close_song(&s); return false; }
    values(&s, v, x);
    char genre[200], album[260], artist[260];
    plain(genre, sizeof genre, f->genre);
    plain(album, sizeof album, f->album);
    text_plain(artist, sizeof artist, f->artist);
    const char *who = strncmp(artist, "the ", 4) ? artist : artist + 4;
    for (int t = 0; t < TAGS; t++) z[t] = (x[t] - TAG_RULE[t].mean) / TAG_RULE[t].std;
    const int piano = tags_find("Instrument/Piano"), organ = tags_find("Instrument/Organ");
    for (int t = 0; t < TAGS; t++) {
        const tag_rule_t *q = &TAG_RULE[t];
        bool fits;
        float more = 0;
        switch (q->kind) {
        case TAG_TALK:   fits = x[t] > TALKS; break;
        case TAG_GROUP:  fits = x[t] > IN_GROUP; z[t] = x[t] * 6 - 2; break;       /* none of it is nothing, and not less than usual */
        default:         fits = x[t] >= 0 && (t != piano || x[t] >= x[organ] + BOTH) && (t != organ || x[t] >= x[piano] - BOTH);
        }
        if (has_word(genre, q->word)) more = q->surely ? 3 : 1;
        if (!strcmp(q->word, "soundtrack") && of_a_film(album)) more = 3;
        if (!strcmp(q->word, "new wave") && in_list(TAG_NEW_WAVE, who)) more = 3;
        if (!strcmp(q->word, "grunge") && in_list(TAG_GRUNGE, who)) more = 3;
        const float y = (z[t] + more + 2) * 12.5f;
        out[t] = (uint8_t)((fits || more > 0 ? TAG_FITS : 0) | (y < 0 ? 0 : y > 127 ? 127 : (int)(y + .5f)));
    }
    /* what is a trumpet is a wind instrument */
    for (int t = 0, of = -1; t < TAGS; t++) {
        if (of < 0 || !finer(t, of)) { of = t; continue; }
        if (out[t] & TAG_FITS) out[of] = (uint8_t)(TAG_FITS | (out[of] % TAG_FITS > out[t] % TAG_FITS ? out[of] % TAG_FITS : out[t] % TAG_FITS));
    }
    /* and what nobody sings isn't sung by a woman */
    if (out[tags_find("Voice/No Voice")] & TAG_FITS)
        for (int t = 0; t < TAGS; t++) if (!strcmp(TAG_RULE[t].path, "Voice/Woman") || !strcmp(TAG_RULE[t].path, "Voice/Man") || !strcmp(TAG_RULE[t].path, "Voice/Choir")) out[t] &= (uint8_t)~TAG_FITS;
    free(v);
    close_song(&s);
    return true;
}
