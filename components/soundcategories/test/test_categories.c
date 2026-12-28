/* SoundCategories' own test: songs made of the tags' own directions, so what they should fit is known; the names and sentences; and clusters */
#include "soundcategories/clusters.h"
#include "soundcategories/says.h"
#include "soundcategories/tags.h"
#include "songparts/record.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define OK(c) do { if (!(c)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); exit(1); } } while (0)

static uint32_t s_seed = 5;
static float chance(void) { s_seed = s_seed * 1664525u + 1013904223u; return (float)(s_seed >> 8) / 8388608.f - 1; }

/* Two sounds: 150 s of noise with `like` in it (-1: without), then 50 s of noise */
static uint8_t *record(int like, uint16_t model)
{
    float x[2][SONGPARTS_SOUND];
    size_t size;
    for (int i = 0; i < SONGPARTS_SOUND; i++) { x[0][i] = 40 * chance(); x[1][i] = 40 * chance(); if (like >= 0) x[0][i] += .8f * (float)TAG_WAY[TAG_RULE[like].way][i]; }
    const songparts_part_t p[2] = { { .from = 0, .to = 150 }, { .from = 150, .to = 200, .letter = 1 } };
    uint8_t *r = songparts_record_make(model, p, (int[]){ 0, 1 }, 2, x[0], 2, &size);
    OK(r && songparts_record_ok(r, size));
    return r;
}
static int fitting(int tag, int like, const tag_facts_t *f, int songs)
{
    int n = 0;
    for (int k = 0; k < songs; k++) {
        uint8_t *r = record(like, TAG_MODEL), t[TAGS];
        OK(tags_of(r, f, t));
        n += (t[tag] & TAG_FITS) != 0;
        free(r);
    }
    return n;
}

int main(void)
{
    const tag_facts_t none = { "", "", "" };
    /* ---- names and sentences */
    for (int t = 0; t < TAGS; t++) {
        const char *p = tags_path(t);
        OK(p && tags_find(p) == t && strchr(p, '/'));
        if (!*tags_says(p) && strncmp(p, "Decade/", 7) && strncmp(p, "Group/", 6)) {      /* those two are named by what is in them */ printf("FAIL: nothing is said about %s\n", p); exit(1); }
    }
    OK(!tags_path(TAGS) && !tags_path(-1) && tags_find("Mood/Purple") < 0 && !*tags_says("Mood/Purple"));
    const int sad = tags_find("Mood/Sad"), bells = tags_find("Instrument/Percussion/Bells"), drums = tags_find("Instrument/Percussion"), rock = tags_find("Style/Rock"),
              film = tags_find("Style/Screen & Season/Soundtrack"), wave = tags_find("Style/Pop/New Wave");
    OK(sad >= 0 && bells >= 0 && drums >= 0 && rock >= 0 && film >= 0 && wave >= 0);

    /* ---- by sound: what has a tag's direction in it fits it, noise doesn't; a finer tag brings the broad one */
    const int with = fitting(sad, sad, &none, 40), without = fitting(sad, -1, &none, 40), fine = fitting(bells, bells, &none, 40), broad = fitting(drums, bells, &none, 40);
    printf("  sad: %d of 40 with it, %d of 40 without; bells: %d of 40, and percussion with them %d\n", with, without, fine, broad);
    OK(with >= 36 && without <= 4 && fine >= 36 && broad >= fine);

    /* ---- by what the file says: the genre, the album, the artist */
    OK(fitting(rock, -1, &(tag_facts_t){ "Indie Rock", "", "" }, 5) == 5 && fitting(rock, -1, &(tag_facts_t){ "Baroque", "", "" }, 20) <= 3);
    OK(fitting(film, -1, &(tag_facts_t){ "", "The Film (Original Motion Picture Soundtrack)", "" }, 5) == 5);
    OK(fitting(wave, -1, &(tag_facts_t){ "", "", "The Human League" }, 5) == 5);

    /* ---- a record of another model, and one without sound, have no tags */
    uint8_t t[TAGS], zero[TAGS] = { 0 }, *r = record(sad, TAG_MODEL + 1);
    OK(!tags_of(r, &none, t) && !memcmp(t, zero, TAGS));
    free(r);

    /* ---- clusters: the sounds of two kinds of song make two, those of one kind one */
    sound_list_t l = { 0 };
    int of[SOUND_SMALL];
    for (int k = 0; k < 30; k++) { r = record(k % 2 ? sad : bells, TAG_MODEL); OK(sound_list_add(&l, r, 0)); free(r); }
    OK(l.n == 30);
    int many = sound_clusters(&l, of);
    printf("  30 sounds of two kinds: %d small clusters, %d large\n", l.n, many);
    OK(many == 2 && l.n >= 2 && l.n <= SOUND_SMALL);
    float secs[2] = { 0 };
    for (int i = 0; i < l.n; i++) { OK(of[i] == 0 || of[i] == 1); secs[of[i]] += l.s[i].len; }
    OK(secs[0] == 15 * 150 && secs[1] == 15 * 150);
    l.n = 0;
    for (int k = 0; k < 30; k++) { r = record(sad, TAG_MODEL); OK(sound_list_add(&l, r, -1)); free(r); }
    OK(l.n == 60);                                           /* both sounds of each */
    l.n = 0;
    for (int k = 0; k < 30; k++) { r = record(sad, TAG_MODEL); OK(sound_list_add(&l, r, 0)); free(r); }
    OK(sound_clusters(&l, of) == 1);
    l.n = 0;
    OK(sound_clusters(&l, of) == 0);
    free(l.s);
    puts("soundcategories: ok");
    return 0;
}
