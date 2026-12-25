/* What wakes a board over Bluetooth (wake.c): only its group can, each time anew; and the group's own Wi-Fi (share.c). */
#include "netkit/wake.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); exit(1); } } while (0)
int main(void)
{
    uint8_t key[SEAL_KEY], other[SEAL_KEY], air[WAKE_AIR], f = 99, h = 0;
    for (int i = 0; i < SEAL_KEY; i++) { key[i] = (uint8_t)(i * 7 + 3); other[i] = (uint8_t)(i * 7 + 3 + (i == 31)); }
    wake_air(air, key, "board-07de", 77, WAKE_ONLINE);
    CHECK(wake_ours(air, sizeof air, key, &h, &f) && f == WAKE_ONLINE && h == 77 && !wake_ours(air, sizeof air, other, &h, &f) && !wake_ours(air, 7, key, &h, &f));
    CHECK(wake_is(air, sizeof air, key, "board-07de") && !wake_is(air, sizeof air, key, "board-07df") && !wake_is(air, sizeof air, key, "board-0d7e") && !wake_is(air, sizeof air, other, "board-07de"));
    wake_air(air, NULL, "board-07de", 0, 0); CHECK(!wake_ours(air, sizeof air, key, &h, &f));
    uint8_t g[WAKE_GIVES], by[WAKE_NO] = { 1, 2, 3, 4, 5, 6, 7, 200 };                                   /* a group's code for a board */
    char code[WAKE_CODE + 1];
    wake_give(key, by, "K7QM-2XFP-9DTR-HW4C", g);
    CHECK(wake_given(key, g, sizeof g, code) && !strcmp(code, "K7QM-2XFP-9DTR-HW4C") && !wake_given(other, g, sizeof g, code) && !wake_given(key, g, sizeof g - 1, code));
    for (int i = 0; i < WAKE_GIVES * 8; i++) { g[i / 8] ^= (uint8_t)(1 << i % 8); CHECK(!wake_given(key, g, sizeof g, code)); g[i / 8] ^= (uint8_t)(1 << i % 8); }

    wake_board_t b = { 0 };
    uint8_t says[WAKE_SAYS], asks[WAKE_ASKS], old[WAKE_ASKS], no[WAKE_NO], m = 0;
    wake_ask_t w;
    srand(5);
    memset(asks, 0, sizeof asks); CHECK(!wake_asked(&b, key, asks, sizeof asks, &w, &m));                 /* it hasn't said anything yet */
    for (int i = 0; i < 2000; i++) {
        for (int k = 0; k < WAKE_NO; k++) no[k] = (uint8_t)rand();
        wake_says(&b, key, WAKE_BUSY | WAKE_ONLINE, no, says);
        CHECK(wake_heard(key, says, sizeof says, &f) && f == (WAKE_BUSY | WAKE_ONLINE) && !wake_heard(other, says, sizeof says, &f));
        const int bit = rand() % (WAKE_SAYS * 8);
        if (bit != 63) { says[bit / 8] ^= (uint8_t)(1 << bit % 8); CHECK(!wake_heard(key, says, sizeof says, &f)); says[bit / 8] ^= (uint8_t)(1 << bit % 8); }        /* bit 63 isn't used */
        const wake_ask_t want = i & 1 ? WAKE_MAKE : WAKE_USUAL;
        wake_ask(key, says, want, (uint8_t)(i % 40), asks);
        if (i % 5 == 1) { CHECK(!wake_asked(&b, key, old, sizeof old, &w, &m)); continue; }              /* yesterday's */
        if (i % 5 == 2) { asks[rand() % WAKE_ASKS] ^= (uint8_t)(1 << rand() % 8); CHECK(!wake_asked(&b, key, asks, sizeof asks, &w, &m)); continue; }
        if (i % 5 == 3) { wake_ask(other, says, want, 10, asks); CHECK(!wake_asked(&b, key, asks, sizeof asks, &w, &m)); continue; }
        CHECK(wake_asked(&b, key, asks, sizeof asks, &w, &m) && w == want && m >= 1 && m <= 30 && (i % 40 < 1 || i % 40 > 30 || m == i % 40));
        CHECK(!wake_asked(&b, key, asks, sizeof asks, &w, &m));                                          /* once */
        memcpy(old, asks, sizeof old);
    }
    puts("waking a board: ok");
}
