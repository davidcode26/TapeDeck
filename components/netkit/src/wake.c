#include "netkit/wake.h"
#include <string.h>

#define TOP (1ull << 63)                                        /* the two directions never share a number */

static void key_of(uint8_t out[SEAL_KEY], const uint8_t key[SEAL_KEY]) { seal_derive(out, key, (const uint8_t *)"waking a board  "); }
static uint64_t number(const uint8_t no[WAKE_NO])
{
    uint64_t v = 0;
    for (int i = 0; i < WAKE_NO; i++) v |= (uint64_t)no[i] << (8 * i);
    return v & ~TOP;
}

/* FF FF, 2 bytes for the group, 2 for the board, what it has, the flags */
static void group_of(uint8_t out[2], const uint8_t key[SEAL_KEY])
{
    uint8_t k[SEAL_KEY];
    seal_derive(k, key, (const uint8_t *)"seen in the air ");
    memcpy(out, k, 2);
}
static void board_of(uint8_t out[2], const uint8_t key[SEAL_KEY], const char *name)
{
    uint8_t k[SEAL_KEY], with[16] = { 0 };
    for (int i = 0; name[i]; i++) with[i % 16] = (uint8_t)(with[i % 16] * 31 + (uint8_t)name[i]);
    seal_derive(k, key, with);
    memcpy(out, k, 2);
}
void wake_air(uint8_t out[WAKE_AIR], const uint8_t *key, const char *me, uint8_t have, uint8_t flags)
{
    memset(out, 0, WAKE_AIR);
    out[0] = out[1] = 0xFF;
    if (key) { group_of(out + 2, key); board_of(out + 4, key, me); }
    out[6] = have;
    out[7] = flags;
}
bool wake_ours(const uint8_t *d, size_t n, const uint8_t key[SEAL_KEY], uint8_t *have, uint8_t *flags)
{
    uint8_t g[2];
    if (n != WAKE_AIR || d[0] != 0xFF || d[1] != 0xFF) return false;
    group_of(g, key);
    if (memcmp(g, d + 2, 2)) return false;
    *have = d[6];
    *flags = d[7];
    return true;
}
bool wake_is(const uint8_t *d, size_t n, const uint8_t key[SEAL_KEY], const char *name)
{
    uint8_t h, f, b[2];
    if (!wake_ours(d, n, key, &h, &f)) return false;
    board_of(b, key, name);
    return !memcmp(b, d + 4, 2);
}

void wake_says(wake_board_t *b, const uint8_t key[SEAL_KEY], uint8_t flags, const uint8_t by_chance[WAKE_NO], uint8_t out[WAKE_SAYS])
{
    uint8_t k[SEAL_KEY];
    key_of(k, key);
    memcpy(b->no, by_chance, WAKE_NO);
    b->good = true;
    memcpy(out, b->no, WAKE_NO);
    out[WAKE_NO] = flags;
    seal(k, number(b->no), NULL, 0, out + WAKE_NO, 1);
}
bool wake_asked(wake_board_t *b, const uint8_t key[SEAL_KEY], const uint8_t *d, size_t n, wake_ask_t *what, uint8_t *minutes)
{
    uint8_t k[SEAL_KEY], in[WAKE_ASKS];
    const bool good = b->good;
    b->good = false;                                            /* whatever comes: that number is used up */
    if (!good || n != WAKE_ASKS) return false;
    memcpy(in, d, n);
    key_of(k, key);
    if (!seal_open(k, number(b->no) | TOP, NULL, 0, in, n) || (in[0] != WAKE_USUAL && in[0] != WAKE_MAKE)) return false;
    *what = (wake_ask_t)in[0];
    *minutes = in[1] < 1 ? 1 : in[1] > 30 ? 30 : in[1];
    return true;
}
bool wake_heard(const uint8_t key[SEAL_KEY], const uint8_t *d, size_t n, uint8_t *flags)
{
    uint8_t k[SEAL_KEY], in[1 + SEAL_MORE];
    if (n != WAKE_SAYS) return false;
    memcpy(in, d + WAKE_NO, sizeof in);
    key_of(k, key);
    if (!seal_open(k, number(d), NULL, 0, in, sizeof in)) return false;
    *flags = in[0];
    return true;
}
void wake_ask(const uint8_t key[SEAL_KEY], const uint8_t says[WAKE_SAYS], wake_ask_t what, uint8_t minutes, uint8_t out[WAKE_ASKS])
{
    uint8_t k[SEAL_KEY];
    key_of(k, key);
    out[0] = (uint8_t)what;
    out[1] = minutes;
    seal(k, number(says) | TOP, NULL, 0, out, 2);
}

void wake_give(const uint8_t once[SEAL_KEY], const uint8_t by_chance[WAKE_NO], const char *code, uint8_t out[WAKE_GIVES])
{
    uint8_t k[SEAL_KEY];
    seal_derive(k, once, (const uint8_t *)"a group's code  ");
    memset(out, 0, WAKE_GIVES);
    memcpy(out, by_chance, WAKE_NO);
    memcpy(out + WAKE_NO, code, strnlen(code, WAKE_CODE));
    seal(k, number(by_chance), by_chance, WAKE_NO, out + WAKE_NO, WAKE_CODE);
}
bool wake_given(const uint8_t once[SEAL_KEY], const uint8_t *d, size_t n, char code[WAKE_CODE + 1])
{
    uint8_t k[SEAL_KEY], in[WAKE_CODE + SEAL_MORE];
    if (n != WAKE_GIVES) return false;
    seal_derive(k, once, (const uint8_t *)"a group's code  ");
    memcpy(in, d + WAKE_NO, sizeof in);
    if (!seal_open(k, number(d), d, WAKE_NO, in, sizeof in)) return false;
    memcpy(code, in, WAKE_CODE);
    code[WAKE_CODE] = 0;
    return true;
}
