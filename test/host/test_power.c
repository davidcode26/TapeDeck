/* When the deck may sleep, and what the power log makes of the fuel gauge's readings. */
#include "app/power_log.h"
#include "app/power_rule.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); exit(1); } } while (0)

static pr_do_t run(pr_t *r, pr_in_t in, uint32_t *now, uint32_t sec) { pr_do_t d = PR_AWAKE; while (sec--) d = pr_next(r, &in, *now += 1000); return d; }

int main(void)
{
    /* every combination: asleep only when nothing at all speaks against it */
    for (int m = 0; m < 128; m++) {
        pr_in_t in = { m & 1, m & 2, m & 4, m & 8, m & 16, m & 32, m & 64 };
        pr_t r = { 0 };
        uint32_t now = 0xFFFFFFFFu - 5000;                       /* the clock wraps around on the way */
        pr_do_t d = run(&r, in, &now, 10);
        bool may = in.dark && in.on_battery && !in.moving && in.stopped && !in.working && !in.usb;
        CHECK((d == PR_SLEEP) == (may && !in.radio) && (d == PR_RADIO_OFF) == (may && in.radio));
        if (d == PR_AWAKE) { d = run(&r, in, &now, 1000); CHECK((d == PR_LET_GO) == (in.dark && in.on_battery && !in.moving && !in.stopped && !in.working)); }
    }
    /* left paused for 14 minutes, looked at, left again: another whole quarter of an hour */
    pr_t r = { 0 };
    uint32_t now = 0;
    pr_in_t paused = { .dark = true, .on_battery = true, .radio = true }, lit = paused;
    lit.dark = false;
    CHECK(run(&r, paused, &now, 14 * 60) == PR_AWAKE && run(&r, lit, &now, 1) == PR_AWAKE);
    CHECK(run(&r, paused, &now, 14 * 60) == PR_AWAKE && run(&r, paused, &now, 61) == PR_LET_GO);

    /* the current gets too small to see once the screen is dark; a charger is still noticed */
    CHECK(pr_on_battery(false, true, true, false, false) && pr_on_battery(true, true, false, false, true));
    CHECK(!pr_on_battery(true, true, false, false, false) && !pr_on_battery(true, true, false, true, true) && !pr_on_battery(true, false, false, false, true));

    /* the log: a line when what it does changes, one every ten minutes, none for a single reading */
    pl_t p = { 0 };
    char l[160] = "";
    pl_reading_t a = { 3900, 100, 900, 5, 90 }, b = { 3800, 200, 890, 15, 89 };
    CHECK(!pl_add(&p, "playing,bluetooth,on", &a, 0, l, sizeof l) && !pl_add(&p, "playing,bluetooth,on", &b, 5000, l, sizeof l));
    CHECK(pl_add(&p, "playing,bluetooth,off", &a, 10000, l, sizeof l) && !strcmp(l, "playing,bluetooth,on,10,150,577,3.85,10,89,890,15\n"));
    CHECK(!pl_add(&p, NULL, NULL, 15000, l, sizeof l));
    int lines = 0;
    for (uint32_t t = 0; t <= 3600000; t += 5000) lines += pl_add(&p, "stopped,,on", &a, t, l, sizeof l);
    CHECK(lines == 6 && pl_add(&p, NULL, NULL, 3700000, l, sizeof l) == false);
    /* asleep: 40 mAh in 10 hours is 4 mA; charged meanwhile, or hardly any time: nothing */
    pl_reading_t c = { 3700, 0, 860, 55, 86 };
    CHECK(pl_slept("light sleep,touch,off", &a, &c, 36000000, l, sizeof l) && !strncmp(l, "light sleep,touch,off,36000,4,15,3.80,40,86,860,", 48));
    CHECK(!pl_slept("x", &c, &a, 36000000, l, sizeof l) && !pl_slept("x", &a, &c, 5000, l, sizeof l));
    int commas = 0, heads = 0;
    for (const char *q = l; *q; q++) commas += *q == ',';
    for (const char *q = pl_head; *q; q++) heads += *q == ',';
    CHECK(commas + 1 == heads);                                  /* the time comes in front */
    puts("test_power OK");
}
