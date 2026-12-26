/* A need (app/need.h): asked for, told once, waited for alone and with others, asked again while it can't be had */
#include "app/need.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <stdio.h>
#include <stdlib.h>

#define CHECK(x) do { if (!(x)) { printf("%s:%d: %s\n", __FILE__, __LINE__, #x); exit(1); } } while (0)

static int64_t now_ms;
int64_t esp_timer_get_time(void) { return now_ms * 1000; }
int fake_usleep(unsigned us) { now_ms += us / 1000; return 0; }       /* the time passes at once: -Dusleep=fake_usleep */

/* things that come so long after they were last asked for; 0: at once; -1: never, and they say so */
enum { THINGS = 4 };
static int  takes[THINGS], asked[THINGS], told[THINGS];
static int64_t at[THINGS];
static need_is_t last[THINGS];
static void ask(uint32_t w) { asked[w]++; at[w] = now_ms; }
static need_is_t look(uint32_t w)
{
    if (takes[w] < 0) return NEED_GONE;
    return !takes[w] || (asked[w] && now_ms - at[w] >= takes[w]) ? NEED_HERE : NEED_COMING;
}
static const need_kind_t thing = { "thing", ask, look };
static void tell(need_t *n, need_is_t is, void *arg) { CHECK(arg == &told); told[need_what(n)]++; last[need_what(n)] = is; }

int main(void)
{
    /* here already: not asked for, and told at the first look */
    need_t *a = need_ask(&thing, 0, tell, &told);
    CHECK(a && !asked[0] && !told[0]);
    CHECK(need_is(a) == NEED_HERE && told[0] == 1 && last[0] == NEED_HERE);
    CHECK(need_is(a) == NEED_HERE && told[0] == 1);

    /* comes after 300 ms: asked for once, waited for, told once */
    takes[1] = 300;
    need_t *b = need_ask(&thing, 1, tell, &told);
    CHECK(asked[1] == 1 && need_is(b) == NEED_COMING && !told[1]);
    int64_t t0 = now_ms;
    CHECK(need_wait(&b, 1, true, 5000) == 1);
    CHECK(now_ms - t0 >= 300 && now_ms - t0 < 500 && told[1] == 1 && asked[1] == 1);

    /* several: one of them is enough, or all are wanted */
    takes[2] = 2000;
    need_t *c = need_ask(&thing, 2, tell, &told);
    need_t *two[] = { c, b };
    t0 = now_ms;
    CHECK(need_wait(two, 2, false, 5000) == 1 && now_ms == t0);          /* b is here */
    CHECK(need_wait(two, 2, true, 1000) == 1 && now_ms - t0 >= 1000);    /* c isn't yet: the time runs out */
    CHECK(!told[2]);
    CHECK(need_wait(two, 2, true, 5000) == 2 && told[2] == 1);

    /* can't be had: told so once, asked again every second while somebody waits, and it counts when it comes after all */
    takes[3] = -1;
    need_t *d = need_ask(&thing, 3, tell, &told);
    CHECK(asked[3] == 1);
    t0 = now_ms;
    CHECK(need_wait(&d, 1, true, 3500) == 0 && now_ms - t0 >= 3500);
    CHECK(told[3] == 1 && last[3] == NEED_GONE && asked[3] >= 3 && asked[3] <= 5);
    takes[3] = 200;
    CHECK(need_wait(&d, 1, true, 3000) == 1 && told[3] == 1);

    need_drop(a); need_drop(b); need_drop(c); need_drop(d); need_drop(NULL);
    printf("NEED OK\n");
    return 0;
}
