#include "app/need.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <stdlib.h>

struct need {
    const need_kind_t *kind;
    uint32_t    what;
    need_told_t told;
    void       *arg;
    bool        said;
    need_is_t   is;
};

need_t *need_ask(const need_kind_t *kind, uint32_t what, need_told_t told, void *arg)
{
    need_t *n = calloc(1, sizeof *n);
    if (!n) return NULL;
    *n = (need_t){ .kind = kind, .what = what, .told = told, .arg = arg };
    if (kind->look(what) != NEED_HERE && kind->ask) kind->ask(what);          /* what is here already is not fetched again */
    return n;
}

need_is_t need_is(need_t *n)
{
    n->is = n->kind->look(n->what);
    if (n->is != NEED_COMING && !n->said) {
        n->said = true;
        if (n->told) n->told(n, n->is, n->arg);
    }
    return n->is;
}

uint32_t need_what(const need_t *n) { return n->what; }
void need_drop(need_t *n) { free(n); }

#define STEP_MS 50
#define AGAIN_MS 1000

int need_wait(need_t *const *n, int count, bool all, int ms)
{
    const int64_t until = esp_timer_get_time() + (int64_t)ms * 1000;
    int64_t again = esp_timer_get_time() + AGAIN_MS * 1000ll;
    for (;;) {
        int here = 0;
        for (int i = 0; i < count; i++) here += need_is(n[i]) == NEED_HERE;
        const int64_t now = esp_timer_get_time();
        if (here == count || (!all && here) || now >= until) return here;
        if (now >= again) {
            again = now + AGAIN_MS * 1000ll;
            for (int i = 0; i < count; i++) if (n[i]->is == NEED_GONE && n[i]->kind->ask) n[i]->kind->ask(n[i]->what);
        }
        vTaskDelay(pdMS_TO_TICKS(STEP_MS));
    }
}
