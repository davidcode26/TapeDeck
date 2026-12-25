#include "net/reach.h"
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>

#define N 6
struct reach { _Atomic(const char *) name; };
static reach_t    s_h[N], s_more;                    /* s_more: for all that don't get one of their own */
static atomic_int s_n;
static _Atomic(void (*)(void)) s_cb;

static void changed(void) { void (*cb)(void) = s_cb; if (cb) cb(); }
reach_t *reach_acquire(const char *name)
{
    reach_t *h = &s_more;
    for (int i = 0; i < N && h == &s_more; i++) {
        const char *none = NULL;
        if (atomic_compare_exchange_strong(&s_h[i].name, &none, name)) h = &s_h[i];
    }
    if (atomic_fetch_add(&s_n, 1) == 0) changed();
    return h;
}
void reach_release(reach_t *h)
{
    if (!h) return;
    if (h != &s_more) h->name = NULL;
    if (atomic_fetch_sub(&s_n, 1) == 1) changed();
}
void reach_keep(reach_t **h, const char *name, bool on)
{
    if (on && !*h) *h = reach_acquire(name);
    else if (!on && *h) { reach_release(*h); *h = NULL; }
}
bool reach_held(void) { return s_n > 0; }
void reach_names(char *out, size_t cap)
{
    size_t l = 0;
    out[0] = 0;
    for (int i = 0; i < N && l < cap; i++) {
        const char *s = s_h[i].name;
        if (s) l += (size_t)snprintf(out + l, cap - l, "%s%s", l ? ", " : "", s);
    }
}
void reach_on_change(void (*cb)(void)) { s_cb = cb; }
