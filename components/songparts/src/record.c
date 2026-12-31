/* "SP", 1, 0, the model's version, how many parts, how many sounds, and two bytes 0; of each part 14 bytes; then the sounds. The low byte first */
#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "songparts/record.h"

#ifdef ESP_PLATFORM
#include "soc/soc_caps.h"
#if SOC_CPU_HAS_PIE
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#define SIMD_S31 1
#endif
#endif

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

static float alike(int32_t ab, int32_t aa, int32_t bb) { return aa && bb ? (float)ab / sqrtf((float)aa * (float)bb) : 0; }

static int32_t dot_plain(const int8_t *a, const int8_t *b)
{
    int32_t s = 0;
    for (int i = 0; i < SONGPARTS_SOUND; i++) s += a[i] * b[i];
    return s;
}

#if SIMD_S31
/* The S31's SIMD multiplies and adds 16 values at a time, on core 1 only. One of the two, a, has to lie at an address that 16 divides, which a
 * songparts_ask_t sees to. The other lies anywhere: it is loaded in whole 16s from below it and put together from two of them (usar, src.q), so
 * up to 16 bytes behind its end are read as well, and not used. */
#define LOOP(mul) \
    "esp.zero.xacc\n" \
    "esp.ld.128.usar.ip q0, a1, 16\n" \
    "1:\n" \
    "esp.ld.128.usar.ip q1, a1, 16\n" \
    "esp.src.q q2, q0, q1\n" \
    mul \
    "esp.ld.128.usar.ip q0, a1, 16\n" \
    "esp.src.q q2, q1, q0\n" \
    mul \
    "addi a2, a2, -1\n" \
    "bnez a2, 1b\n" \
    "esp.movx.r.xacc.l a3\n"

static int32_t dot_simd(const int8_t *a, const int8_t *b)
{
    register const int8_t *pa __asm__("a0") = a;
    register const int8_t *pb __asm__("a1") = b;
    register int left __asm__("a2") = SONGPARTS_SOUND / 32;
    register int32_t s __asm__("a3");
    __asm__ volatile(LOOP("esp.vld.128.ip q3, a0, 16\nesp.vmulas.s8.xacc q2, q3\n") : "+r"(pa), "+r"(pb), "+r"(left), "=r"(s) : : "memory");
    return s;
}
static int32_t sum_simd(const int8_t *b)
{
    register const int8_t *pb __asm__("a1") = b;
    register int left __asm__("a2") = SONGPARTS_SOUND / 32;
    register int32_t s __asm__("a3");
    __asm__ volatile(LOOP("esp.vmulas.s8.xacc q2, q2\n") : "+r"(pb), "+r"(left), "=r"(s) : : "memory");
    return s;
}

/* -1: not known yet. Used only if it gives what plain C gives, wherever the second one lies */
static int s_simd = -1;
static bool simd(void)
{
    if (xPortGetCoreID() != 1) return false;
    if (s_simd < 0) {
        static _Alignas(16) int8_t a[SONGPARTS_SOUND], b[SONGPARTS_SOUND + 32];
        unsigned x = 7;
        for (int i = 0; i < SONGPARTS_SOUND; i++) { x = x * 1103515245u + 12345u; a[i] = (int8_t)(x >> 16); }
        for (size_t i = 0; i < sizeof b; i++) { x = x * 1103515245u + 12345u; b[i] = (int8_t)(x >> 16); }
        bool same = true;
        for (int o = 0; o < 16; o++) same = same && dot_simd(a, b + o) == dot_plain(a, b + o) && sum_simd(b + o) == dot_plain(b + o, b + o);
        s_simd = same;
        ESP_LOGI("songparts", "comparing sounds with %s", same ? "SIMD" : "plain C: SIMD gives something else");
    }
    return s_simd;
}
static int32_t dot(const int8_t *a, const int8_t *b) { return simd() ? dot_simd(a, b) : dot_plain(a, b); }
int32_t songparts_sum(const int8_t *b) { return simd() ? sum_simd(b) : dot_plain(b, b); }
#elif (defined(__APPLE__) || defined(__ANDROID__)) && defined(__aarch64__)
#include <arm_neon.h>
#ifdef __ANDROID__
#include <sys/auxv.h>
#define HAS_DOTPROD (getauxval(AT_HWCAP) >> 20 & 1)           /* HWCAP_ASIMDDP: phones with only the oldest 64-bit cores don't */
#else
#define HAS_DOTPROD 1                                         /* every Mac with Apple's chip, iPhones since the A11 */
#endif
__attribute__((target("dotprod"))) static int32_t dot_neon(const int8_t *a, const int8_t *b)
{
    int32x4_t s = vdupq_n_s32(0);
    for (int i = 0; i < SONGPARTS_SOUND; i += 16) s = vdotq_s32(s, vld1q_s8(a + i), vld1q_s8(b + i));
    return vaddvq_s32(s);
}
static int32_t dot(const int8_t *a, const int8_t *b) { return HAS_DOTPROD ? dot_neon(a, b) : dot_plain(a, b); }
int32_t songparts_sum(const int8_t *b) { return dot(b, b); }
#else
static int32_t dot(const int8_t *a, const int8_t *b) { return dot_plain(a, b); }
int32_t songparts_sum(const int8_t *b) { return dot_plain(b, b); }
#endif

void songparts_ask(songparts_ask_t *q, const int8_t *a)
{
    memcpy(q->v, a, SONGPARTS_SOUND);
    q->sum = dot_plain(q->v, q->v);
}
float songparts_alike_ask(const songparts_ask_t *q, const int8_t *b, int32_t b_sum) { return alike(dot(q->v, b), q->sum, b_sum); }

float songparts_alike(const int8_t *a, const int8_t *b)
{
    songparts_ask_t q;
    songparts_ask(&q, a);
    return songparts_alike_ask(&q, b, songparts_sum(b));
}
float songparts_alike_plain(const int8_t *a, const int8_t *b) { return alike(dot_plain(a, b), dot_plain(a, a), dot_plain(b, b)); }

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
