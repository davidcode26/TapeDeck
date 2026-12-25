/* When a device goes after the others with its news (net/unsent.c), and who holds on to them (net/reach.c). */
#include "net/reach.h"
#include "net/unsent.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); exit(1); } } while (0)
static unsent_t u;
static unsent_in_t in;
static int64_t t;
static int tries, wakes, held;
static bool on;
static unsent_out_t o;
static void run(int s) { for (int i = 0; i < s; i++) { t += 1000; o = unsent_next(&u, &in, t); tries += o.try && !on; held += o.try; wakes += o.wake; on = o.try; } }
static void fresh(void) { memset(&u, 0, sizeof u); memset(&in, 0, sizeof in); on = false; tries = wakes = held = 0; }
static int s_changes;
static void change(void) { s_changes++; }
int main(void)
{
    t = 1000000000000ll;                                                    /* far from 32 bits */
    fresh(); run(3600); in.have++; run(3600); CHECK(!tries && !o.soon);     /* something new, but nobody near: nothing at all */
    in.near = true; run(5); CHECK(!tries && o.soon); run(10); CHECK(on && !o.soon);                              /* it comes near */
    in.near = false; in.synced++; run(1); CHECK(!on && !o.soon);            /* alike: lets go at once */
    in.have++; in.near = true; run(12); CHECK(on && tries == 2); in.near = false; in.synced++; run(1);            /* and again, without a pause */
    /* it is there all the time, and this one plays: every ten minutes at most, and when it stops */
    fresh(); in.busy = true; run(60); for (int i = 0; i < 60; i++) { in.have++; in.near = true; run(60); if (on) { in.near = false; in.synced++; } run(1); }
    printf("  an hour of songs with another one near: %d times\n", tries); CHECK(tries >= 4 && tries <= 6);
    fresh(); in.busy = true; run(9); in.have++; in.near = true; run(60); CHECK(!on && !o.soon); in.busy = false; run(1); CHECK(!on && o.soon); run(11); CHECK(on);
    /* one that comes near while this one plays doesn't have to wait for that */
    fresh(); in.busy = true; run(60); in.near = true; run(12); CHECK(on);
    /* it is near, and yet it doesn't work, for a day */
    fresh(); in.near = true; run(86400); printf("  a day in vain: %d attempts, %d minutes\n", tries, held / 60); CHECK(tries >= 22 && tries <= 28);
    /* an app, and a board: woken, once in each attempt, but only if nobody on the Wi-Fi took it */
    fresh(); in.board = in.near = true; run(12); CHECK(on && !wakes); run(10); CHECK(wakes == 1); run(60); CHECK(wakes == 1 && tries == 1);
    /* one that comes and goes at the edge of the air */
    fresh(); for (int i = 0; i < 180; i++) { in.board = in.near = i & 1; run(20); } printf("  one at the edge, an hour: %d attempts, %d times woken\n", tries, wakes);
    CHECK(tries <= 14 && wakes <= tries);
    /* asleep for a month in between: the clock jumps */
    fresh(); in.near = true; run(200); CHECK(!on); t += 31ll * 86400000; run(1); CHECK(on);

    reach_on_change(change);
    char b[80];
    reach_t *a = NULL, *many[20];
    CHECK(!reach_held()); reach_keep(&a, "changes", true); reach_keep(&a, "changes", true); CHECK(reach_held() && s_changes == 1);
    for (int i = 0; i < 20; i++) many[i] = reach_acquire("a song");
    reach_names(b, sizeof b); CHECK(!strncmp(b, "changes, a song", 15) && s_changes == 1);
    for (int i = 0; i < 20; i++) reach_release(many[i]);
    CHECK(reach_held()); reach_names(b, sizeof b); CHECK(!strcmp(b, "changes"));
    reach_keep(&a, "changes", false); reach_keep(&a, "changes", false); reach_release(NULL); CHECK(!reach_held() && s_changes == 2);
    puts("news for the others: ok");
}
