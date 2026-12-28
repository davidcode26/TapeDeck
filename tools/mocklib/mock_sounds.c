/*
 * What the songs of a made-up library (make_library.py) sound like, made up too:   mock_sounds FOLDER
 *
 * FOLDER/sdcard is a deck's card (make.sh puts the files there). It reads sdcard/TapeDeck/Library into a library, as a deck does, and leaves in
 * sdcard/TapeDeck what a deck would have after listening to all of it:
 * the index, a record for every song (lib/sounds.h) and the tables of which songs fit which category (lib/fits.h).
 *
 * No model listens: there is no sound in those files. Each song is given a few categories it "is" (a style, a mood or two, an instrument...), and its
 * record is their directions (soundcategories/tags_data.h) added up, with noise. Which ones:
 *   - a genre in the file that names a style mostly gets that style; an artist mostly keeps a style and a mood, and some have two
 *   - how often each category is chosen is tuned, on a few thousand of the songs, until about as many songs fit it as fit it in a large real
 *     library: the share that the tables themselves give (their mean and spread; a song fits from 0 on)
 * So a filter finds about as many songs as it would there, and what sounds alike is alike. It prints how close that came.
 */
#include "lib/fits.h"
#include "lib/library.h"
#include "lib/sounds.h"
#include "play/media_scape.h"
#include "soundcategories/tags.h"
#include "songid/song_id.h"
#include "songparts/record.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

enum { KINDS = 6, MOST = 6, PARTS = 5 };
static const char *const KIND[KINDS] = { "Style/", "Mood/", "Instrument/", "Voice/", "Sound/", "Tempo/" };
static float s_some[KINDS], s_weight[TAGS], s_push[TAGS], s_unit[TAG_RAWS][TAG_DIM], s_long[TAG_RAWS];
static double s_target[TAGS];

/* ---- chance that depends on nothing but what it is asked about: the same library every time */
typedef struct { uint64_t s; } rng_t;
static uint64_t hash(const char *t, uint64_t h) { for (; *t; t++) h = (h ^ (uint8_t)*t) * 0x100000001b3ull; return h; }
static rng_t rng(const char *a, const char *b, uint64_t salt) { return (rng_t){ hash(b, hash(a, 0xcbf29ce484222325ull ^ salt * 0x9e3779b97f4a7c15ull)) | 1 }; }
static uint64_t next(rng_t *r) { r->s ^= r->s << 13; r->s ^= r->s >> 7; r->s ^= r->s << 17; return r->s; }
static float uniform(rng_t *r) { return (float)(next(r) >> 40) / 16777216.f; }
static float normal(rng_t *r) { float s = 0; for (int i = 0; i < 6; i++) s += uniform(r); return (s - 3) * 1.4142f; }

static int kind_of(int t) { for (int k = 0; k < KINDS; k++) if (!strncmp(TAG_RULE[t].path, KIND[k], strlen(KIND[k]))) return k; return -1; }
static bool has_finer(int t) { const size_t n = strlen(TAG_RULE[t].path); return t + 1 < TAGS && !strncmp(TAG_RULE[t + 1].path, TAG_RULE[t].path, n) && TAG_RULE[t + 1].path[n] == '/'; }
/* One of a kind, by weight. Broad ones only for themselves: a finer one brings them along */
static int pick(rng_t *r, int kind)
{
    float all = 0;
    for (int t = 0; t < TAGS; t++) if (TAG_RULE[t].kind == TAG_CLUSTERS && kind_of(t) == kind) all += s_weight[t];
    float x = uniform(r) * all;
    for (int t = 0; t < TAGS; t++) if (TAG_RULE[t].kind == TAG_CLUSTERS && kind_of(t) == kind && (x -= s_weight[t]) <= 0) return t;
    return -1;
}
/* The style that a genre names, if it names one: "Indie Rock" is Rock/Indie Rock */
static int style_of(const char *genre)
{
    char plain[80] = " ";
    text_plain(plain + 1, sizeof plain - 2, genre);
    strcat(plain, " ");
    int best = -1;
    for (int t = 0; t < TAGS; t++) {
        const char *w = TAG_RULE[t].word, *p = *w ? strstr(plain, w) : NULL;
        if (p && p[-1] == ' ' && p[strlen(w)] == ' ' && kind_of(t) == 0 && (best < 0 || strlen(w) > strlen(TAG_RULE[best].word))) best = t;
    }
    return best;
}

/* A song's record: what it is, and its parts */
static uint8_t *record(const lib_track_t *t, size_t *size)
{
    rng_t a = rng(t->artist, "", 1), s = rng(t->artist, t->title, 2);
    int is[MOST], n = 0;
    /* the artist's own style and mood, or their second ones in every other album */
    const bool second = uniform(&a) < .15f && hash(t->album, 7) % 2;
    rng_t own = rng(t->artist, second ? "2" : "1", 3);
    const int named = style_of(t->genre), style = named >= 0 && uniform(&s) < .75f ? named : uniform(&s) < .8f ? pick(&own, 0) : pick(&s, 0);
    if (style >= 0) is[n++] = style;
    if (uniform(&s) < s_some[1]) { const int mood = uniform(&s) < .7f ? pick(&own, 1) : pick(&s, 1); if (mood >= 0) is[n++] = mood; }
    if (uniform(&s) < s_some[1] - 1) { const int mood = pick(&s, 1); if (mood >= 0) is[n++] = mood; }      /* a second one */
    for (int k = 2; k < KINDS && n < MOST - 1; k++) if (uniform(&s) < s_some[k]) { const int x = uniform(&s) < .6f ? pick(&own, k) : pick(&s, k); if (x >= 0) is[n++] = x; }

    const int parts = 1 + (int)(uniform(&s) * uniform(&s) * PARTS), secs = (int)(t->duration_ms / 1000);
    static float x[PARTS][SONGPARTS_SOUND];
    songparts_part_t p[2 * PARTS];
    int of[2 * PARTS], pieces = 0;
    for (int k = 0; k < parts; k++) {
        int mine[MOST + 1], m = n;
        memcpy(mine, is, sizeof is);
        if (k && uniform(&s) < .6f) { const int other = pick(&s, 1); if (other >= 0) mine[m > 1 ? 1 : m++] = other; }     /* another part, another mood */
        /* Noise of length 1, and of each category just enough of one of its directions to be inside its border by a little: more would
         * bring in every category that is like it */
        float noise[SONGPARTS_SOUND], much[MOST + 1], want[MOST + 1];
        const float *w[MOST + 1];
        for (int i = 0; i < SONGPARTS_SOUND; i++) noise[i] = normal(&s) / 16;
        for (int j = 0; j < m; j++) {
            const tag_rule_t *q = &TAG_RULE[mine[j]];
            const int r = q->way + (int)(uniform(&s) * (float)q->many) % q->many;
            w[j] = s_unit[r];
            want[j] = ((j ? .05f : .25f) + .5f * uniform(&s) - TAG_OFF[r]) / (TAG_STEP[r] * s_long[r]);      /* as a cosine */
            much[j] = want[j];
        }
        for (int round = 0; round < 6; round++) {
            float len = 0;
            for (int i = 0; i < SONGPARTS_SOUND; i++) { float v = noise[i]; for (int j = 0; j < m; j++) v += much[j] * w[j][i]; x[k][i] = v; len += v * v; }
            len = sqrtf(len);
            for (int j = 0; j < m; j++) {
                float dot = 0;
                for (int i = 0; i < SONGPARTS_SOUND; i++) dot += x[k][i] * w[j][i];
                much[j] = fmaxf(0, much[j] + (want[j] - dot / len) * len);
            }
        }
        /* What it wasn't given but is anyway, because it is near something it was given: out again, as often as keeps a rare category rare */
        for (int q = 0; q < TAGS; q++) {
            if (s_push[q] <= 0 || uniform(&s) >= s_push[q]) continue;
            bool given = false;
            const size_t ql = strlen(TAG_RULE[q].path);
            for (int j = 0; j < m; j++) if (!strncmp(TAG_RULE[mine[j]].path, TAG_RULE[q].path, ql)) given = true;        /* itself, or something finer */
            for (int r = TAG_RULE[q].way; !given && r < TAG_RULE[q].way + TAG_RULE[q].many; r++) {
                float dot = 0, len = 0;
                for (int i = 0; i < SONGPARTS_SOUND; i++) { dot += x[k][i] * s_unit[r][i]; len += x[k][i] * x[k][i]; }
                len = sqrtf(len);
                const float over = dot / len - (-.1f - TAG_OFF[r]) / (TAG_STEP[r] * s_long[r]);
                if (over > 0) for (int i = 0; i < SONGPARTS_SOUND; i++) x[k][i] -= over * len * s_unit[r][i];
            }
        }
    }
    /* A, B, A, ...: the first sound takes most of it */
    float at = 0;
    for (int k = 0; k < parts; k++) {
        const float len = k == parts - 1 ? (float)secs - at : (float)secs * (parts == 1 ? 1 : (.25f + .2f * uniform(&s)));
        if (len < 1) break;
        p[pieces] = (songparts_part_t){ .from = at, .to = at + len, .letter = k % 2 && parts > 1 ? k / 2 + 1 : 0, .form = k % 2 ? 0 : k / 2 };
        of[pieces++] = k % 2 && parts > 1 ? k : 0;
        at += len;
    }
    int used = 0, map[PARTS];
    for (int k = 0; k < PARTS; k++) map[k] = -1;
    for (int i = 0; i < pieces; i++) { if (map[of[i]] < 0) { map[of[i]] = used; if (used != of[i]) memcpy(x[used], x[of[i]], sizeof x[0]); used++; } of[i] = map[of[i]]; }
    return songparts_record_make(TAG_MODEL, p, of, pieces, x[0], used, size);
}

static bool go_on(void *ctx) { (void)ctx; return true; }
static const tag_facts_t NO_FACTS = { "", "", "" };
/* How many of a sample fit each category by their sound alone */
static void count(uint32_t step, double share[TAGS])
{
    uint32_t n = 0, fit[TAGS] = { 0 };
    static lib_track_t t;
    for (uint32_t pos = 0; library_at(pos, &t); pos += step) {
        size_t size;
        uint8_t *r = record(&t, &size), tags[TAGS];
        if (r && tags_of(r, &NO_FACTS, tags)) { n++; for (int k = 0; k < TAGS; k++) fit[k] += tags[k] >> 7; }
        free(r);
    }
    for (int k = 0; k < TAGS; k++) share[k] = n ? (double)fit[k] / n : 0;
}

int main(int argc, char **argv)
{
    if (argc != 2) { fprintf(stderr, "mock_sounds FOLDER      (tools/mocklib/make.sh runs it)\n"); return 2; }
    /* as on a card: see card_paths.h */
    static const char music[] = "/sdcard/TapeDeck/Library", root[] = "/sdcard/TapeDeck";
    char path[700];
    snprintf(path, sizeof path, "%s/sdcard", argv[1]);
    card_at(path);
    mkdir(root, 0775);
    snprintf(path, sizeof path, "%s/Tables", root); mkdir(path, 0775);
    snprintf(path, sizeof path, "%s/device.txt", root);
    { FILE *f = fopen(path, "wb"); if (!f) { perror(path); return 1; } fputs("mock\n", f); fclose(f); }
    media_scape_init();
    if (library_init_at(music, "/sdcard/TapeDeck/index.bin") || !library_count()) { fprintf(stderr, "no songs in %s/sdcard/TapeDeck/Library\n", argv[1]); return 1; }
    printf("%u songs read\n", (unsigned)library_count());

    for (int r = 0; r < TAG_RAWS; r++) {
        float sq = 0;
        for (int i = 0; i < TAG_DIM; i++) sq += (float)TAG_WAY[r][i] * (float)TAG_WAY[r][i];
        s_long[r] = sqrtf(sq);
        for (int i = 0; i < TAG_DIM; i++) s_unit[r][i] = (float)TAG_WAY[r][i] / s_long[r];
    }
    for (int t = 0; t < TAGS; t++) {
        s_target[t] = .5 * erfc(-(double)TAG_RULE[t].mean / TAG_RULE[t].std / sqrt(2));       /* the share that is over 0 in a large library */
        s_weight[t] = has_finer(t) ? (float)s_target[t] * .3f : (float)s_target[t];
    }
    /* tune how often each is chosen, and how many songs have one of a kind at all, on every 13th song */
    double share[TAGS];
    for (int k = 0; k < KINDS; k++) s_some[k] = k < 2 ? 1 : .5f;
    for (int round = 0; round < 16; round++) {
        count(13, share);
        for (int k = 1; k < KINDS; k++) {
            double want = 0, got = 0;
            for (int t = 0; t < TAGS; t++) if (TAG_RULE[t].kind == TAG_CLUSTERS && kind_of(t) == k && !has_finer(t)) { want += s_target[t]; got += share[t]; }
            s_some[k] = (float)fmin(k == 1 ? 2 : 1, s_some[k] * pow(fmin(fmax(want / fmax(got, 1e-4), .5), 2), .6));
        }
        for (int t = 0; t < TAGS; t++) if (TAG_RULE[t].kind == TAG_CLUSTERS && kind_of(t) >= 0)
        {
            s_weight[t] *= (float)pow(fmin(fmax(s_target[t] / fmax(share[t], 1e-4), .25), 4), .6);
            if (share[t] > s_target[t] * 1.15 + .0005) s_push[t] = fminf(1, s_push[t] + .2f);
            else if (share[t] < s_target[t] * .85) s_push[t] = fmaxf(0, s_push[t] - .1f);
        }
    }

    if (!sounds_open(root)) { fprintf(stderr, "no memory\n"); return 1; }
    static lib_track_t t;
    uint32_t n = 0, fit[TAGS] = { 0 };
    uint64_t bytes = 0;
    for (uint32_t pos = 0; library_at(pos, &t); pos++) {
        size_t size;
        uint8_t *r = record(&t, &size), tags[TAGS];
        if (!r || !sounds_add(library_song_key(t.id), t.duration_ms, TAG_MODEL, r, size)) { fprintf(stderr, "can't write the records\n"); return 1; }
        if (tags_of(r, &NO_FACTS, tags)) for (int k = 0; k < TAGS; k++) fit[k] += tags[k] >> 7;
        free(r);
        bytes += size; n++;
    }
    printf("%u records, %.1f MB\n", (unsigned)n, (double)bytes / 1e6);
    fits_init(root);
    if (!fits_update(go_on, NULL)) { fprintf(stderr, "the tables can't be made\n"); return 1; }
    sounds_close();

    /* how close it came, by kind, and for some by name */
    printf("\nsongs that fit, of %u: in a large real library by its tables, and here\n", (unsigned)n);
    for (int k = 0; k < KINDS; k++) {
        double want = 0, got = 0, off = 0; int many = 0;
        for (int q = 0; q < TAGS; q++) if (TAG_RULE[q].kind == TAG_CLUSTERS && kind_of(q) == k) { const double g = (double)fit[q] / n; want += s_target[q]; got += g; off += fabs(log(fmax(g, 1e-4) / fmax(s_target[q], 1e-4))); many++; }
        printf("  %-12s %3d categories: %6.0f on average there, %6.0f here; a category is off by a factor of %.2f in the middle\n", KIND[k], many, want / many * n, got / many * n, exp(off / many));
    }
    static const char *const SHOW[] = { "Mood/Sad", "Mood/Calm", "Mood/Dark/Eerie", "Style/Rock", "Style/Rock/Punk", "Style/Electronic", "Style/Electronic/Trance", "Style/Electronic/Downtempo",
                                        "Style/Classical", "Style/Screen & Season/Soundtrack", "Instrument/Piano", "Instrument/Percussion/Bells", "Voice/Woman", "Voice/No Voice", "Tempo/Fast", "Sound/Retro" };
    for (size_t i = 0; i < sizeof SHOW / sizeof *SHOW; i++) { const int q = tags_find(SHOW[i]); if (q >= 0) printf("  %-34s %6.0f there, %6u here\n", SHOW[i], s_target[q] * n, (unsigned)fit[q]); }
    if (getenv("MOCK_ALL")) for (int q = 0; q < TAGS; q++) if (TAG_RULE[q].kind == TAG_CLUSTERS) printf("  %-44s %6.0f there, %6u here\n", TAG_RULE[q].path, s_target[q] * n, (unsigned)fit[q]);
    return 0;
}
