/* Who has what (net/knows.c) */
#include "net/knows.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); exit(1); } } while (0)
#define FAR(e, s) ((knows_far_t){ e, s })
static void tell(const knows_t *from, const char *name, knows_t *to) { char l[160]; for (int i = 0; knows_line(from, i, l, sizeof l); i++) knows_hear(to, l, name); }
int main(void)
{
    knows_t *p = knows_new("iphone-1"), *m = knows_new("mac-1");
    char l[160];
    CHECK(p && m && !knows_count(p) && !knows_changed(p) && !knows_line(p, 0, l, sizeof l));
    CHECK(!knows_lacks(p, "deck-1"));                                       /* nothing here, nothing missing */
    knows_far(p, "iphone-1", "iphone-1", FAR(0, 100), true);
    CHECK(knows_lacks(p, "deck-1") && !knows_count(p) && !knows_changed(p));
    /* its list */
    knows_begin(p, "mac-1"); knows_far(p, "mac-1", "mac-1", FAR(0, 500), true); knows_far(p, "mac-1", "iphone-1", FAR(0, 60), true);
    CHECK(knows_changed(p) && !knows_changed(p) && knows_count(p) == 1 && knows_lacks(p, "mac-1") && knows_waited(p, 0, 0));
    /* the same list again is nothing to save; a file that it doesn't have any more is */
    knows_begin(p, "mac-1"); knows_far(p, "mac-1", "mac-1", FAR(0, 500), true); knows_far(p, "mac-1", "iphone-1", FAR(0, 60), true); CHECK(!knows_changed(p));
    knows_begin(p, "mac-1"); knows_far(p, "mac-1", "mac-1", FAR(0, 500), true); CHECK(knows_changed(p) && !knows_changed(p));
    knows_far(p, "mac-1", "iphone-1", FAR(0, 60), true); CHECK(knows_changed(p) && !knows_changed(p));
    knows_far(p, "mac-1", "iphone-1", FAR(0, 100), false); CHECK(!knows_lacks(p, "mac-1"));           /* fetched the rest */
    knows_far(p, "mac-1", "iphone-1", FAR(0, 80), false); CHECK(!knows_lacks(p, "mac-1"));            /* old news */
    knows_far(p, "iphone-1", "iphone-1", FAR(1, 5), true); CHECK(knows_lacks(p, "mac-1"));            /* the history was erased: less, and yet new */
    knows_far(p, "mac-1", "iphone-1", FAR(1, 5), false); CHECK(!knows_lacks(p, "mac-1"));
    /* something of a third one that is here has to be passed on as well */
    knows_far(p, "iphone-1", "deck-1", FAR(0, 7), true); CHECK(knows_lacks(p, "mac-1") && !knows_lacks(p, "deck-1") == false && knows_count(p) == 1);
    knows_far(p, "mac-1", "deck-1", FAR(0, 9), false); CHECK(!knows_lacks(p, "mac-1"));               /* it is further than this one */
    /* the Mac has met the board: the phone hears of that */
    knows_far(m, "mac-1", "iphone-1", FAR(1, 5), true);
    knows_begin(m, "deck-1"); knows_far(m, "deck-1", "deck-1", FAR(0, 9), true); knows_far(m, "deck-1", "iphone-1", FAR(1, 5), false); knows_seen(m, "deck-1", 1000, 1800000000);
    CHECK(!knows_lacks(m, "deck-1"));
    CHECK(knows_lacks(p, "deck-1")); tell(m, "mac-1", p); CHECK(!knows_lacks(p, "deck-1") && knows_count(p) == 2);
    CHECK(knows_sum(p, "deck-1") == knows_sum(m, "deck-1") && knows_sum(p, "deck-1") != knows_sum(p, "mac-1") && knows_sum(p, "nobody") == 0);
    CHECK(!knows_near(p, 0, 1500) && !knows_near(p, 1, 1500) && knows_near(m, 0, 1500) && !knows_near(m, 0, 1000 + KNOWS_NEAR_MS));   /* heard of isn't near */
    /* what is said about oneself, or by somebody about itself, doesn't count */
    knows_hear(p, "iphone-1\tiphone-1\t9\t9", "mac-1"); knows_hear(p, "mac-1\tiphone-1\t9\t9", "mac-1");
    CHECK(knows_how_far(p, "iphone-1", "iphone-1").edition == 1 && knows_how_far(p, "mac-1", "iphone-1").edition == 1);
    /* gone for a long time: not waited for, unless this device doesn't know the time */
    int d = strcmp(knows_name(p, 0), "deck-1") ? 1 : 0;
    knows_far(p, "iphone-1", "iphone-1", FAR(1, 6), true);
    CHECK(knows_waited(p, d, 1800000000) && !knows_waited(p, d, 1800000000 + KNOWS_GONE_S + 1) && knows_waited(p, d, 0) && knows_lacks(p, "deck-1"));
    /* over a restart, through its lines */
    knows_t *q = knows_new("iphone-1");
    tell(p, "", q); knows_far(q, "iphone-1", "iphone-1", FAR(1, 5), true); knows_far(q, "iphone-1", "deck-1", FAR(0, 7), true);
    CHECK(knows_count(q) == 2 && !knows_lacks(q, "deck-1") && !knows_lacks(q, "mac-1") && knows_sum(q, "mac-1") == knows_sum(p, "mac-1"));
    /* rubbish, and very many */
    const char *const bad[] = { "", "\t", "\t\t", "a", "a\tb", "a\tb\t", "a\tb\t1", "../x\tb\t1\t1", "a\t../b\t1\t1", "0123456789012345678901234567890123456789012345\tb\t1\t1", "a\t0123456789012345678901234567890123456789012345\t1\t1" };
    for (size_t i = 0; i < sizeof bad / sizeof *bad; i++) knows_hear(q, bad[i], "");
    for (int i = 0; i < 400; i++) { snprintf(l, sizeof l, "x-%d\tx-%d\t0\t%d", i, i * 7 % 400, i + 1); knows_hear(q, l, ""); }
    CHECK(knows_count(q) <= 200);
    knows_forget(q); CHECK(!knows_count(q) && !knows_line(q, 0, l, sizeof l) && knows_changed(q));
    knows_free(p); knows_free(m); knows_free(q); knows_free(NULL);
    puts("who has what: ok");
}
