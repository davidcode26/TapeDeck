/* "SP", 1, 0, the model's version, how many parts, how many sounds, and two bytes 0; of each part 14 bytes; then the sounds. The low byte first */
#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "songparts/record.h"

#define HEAD 12
#define PART 14

static uint32_t get(const uint8_t *p, int n) { uint32_t v = 0; while (n--) v = v << 8 | p[n]; return v; }
static void put(uint8_t *p, uint32_t v, int n) { while (n--) { *p++ = (uint8_t)v; v >>= 8; } }

bool songparts_record_ok(const uint8_t *r, size_t size)
{
    if (size < HEAD || memcmp(r, "SP\1", 4)) return false;
    const uint32_t parts = get(r + 6, 2), sounds = get(r + 8, 2);
    if (size != HEAD + (size_t)parts * PART + (size_t)sounds * SONGPARTS_SOUND) return false;
    for (uint32_t i = 0; i < parts; i++) if (get(r + HEAD + i * PART + 8, 2) >= sounds) return false;
    return true;
}

uint16_t songparts_record_model(const uint8_t *r) { return (uint16_t)get(r + 4, 2); }
int songparts_record_parts(const uint8_t *r) { return (int)get(r + 6, 2); }
int songparts_record_sounds(const uint8_t *r) { return (int)get(r + 8, 2); }

int songparts_record_part(const uint8_t *r, int part, songparts_part_t *out)
{
    const uint8_t *p = r + HEAD + (size_t)part * PART;
    *out = (songparts_part_t){ .from = (float)get(p, 4) / 1000, .to = (float)get(p + 4, 4) / 1000, .letter = (int)get(p + 10, 2), .form = p[12], .song = p[13] };
    return (int)get(p + 8, 2);
}

const int8_t *songparts_record_sound(const uint8_t *r, int sound)
{
    return (const int8_t *)r + HEAD + (size_t)songparts_record_parts(r) * PART + (size_t)sound * SONGPARTS_SOUND;
}

float songparts_record_secs(const uint8_t *r, int sound)
{
    float secs = 0;
    songparts_part_t p;
    for (int i = 0, n = songparts_record_parts(r); i < n; i++) if (songparts_record_part(r, i, &p) == sound) secs += p.to - p.from;
    return secs;
}

float songparts_alike(const int8_t *a, const int8_t *b)
{
    int32_t ab = 0, aa = 0, bb = 0;
    for (int i = 0; i < SONGPARTS_SOUND; i++) { ab += a[i] * b[i]; aa += a[i] * a[i]; bb += b[i] * b[i]; }
    return aa && bb ? (float)ab / sqrtf((float)aa * (float)bb) : 0;
}

uint8_t *songparts_record_make(uint16_t model, const songparts_part_t *parts, const int *sound, int n, const float *sounds, int different, size_t *size)
{
    if (n < 0 || n > 65535 || different < 0 || different > 65535) return NULL;
    const size_t all = HEAD + (size_t)n * PART + (size_t)different * SONGPARTS_SOUND;
    uint8_t *r = calloc(1, all), *p = r;
    if (!r) return NULL;
    memcpy(p, "SP\1", 4);
    put(p + 4, model, 2); put(p + 6, (uint32_t)n, 2); put(p + 8, (uint32_t)different, 2);
    p += HEAD;
    for (int i = 0; i < n; i++, p += PART) {
        const songparts_part_t *q = &parts[i];
        put(p, (uint32_t)lrintf(q->from * 1000), 4); put(p + 4, (uint32_t)lrintf(q->to * 1000), 4);
        put(p + 8, (uint32_t)sound[i], 2); put(p + 10, (uint32_t)q->letter, 2);
        p[12] = (uint8_t)(q->form > 255 ? 255 : q->form); p[13] = (uint8_t)(q->song > 255 ? 255 : q->song);
    }
    for (int s = 0; s < different; s++, sounds += SONGPARTS_SOUND) {
        float most = 1e-9f;                                  /* the largest number is 127: how long it is says nothing */
        for (int i = 0; i < SONGPARTS_SOUND; i++) most = fmaxf(most, fabsf(sounds[i]));
        for (int i = 0; i < SONGPARTS_SOUND; i++) *p++ = (uint8_t)(int8_t)lrintf(sounds[i] * (127 / most));
    }
    *size = all;
    return r;
}
