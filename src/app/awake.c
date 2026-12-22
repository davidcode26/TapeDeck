#include "app/awake.h"
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>

#define N 12
struct awake { _Atomic(const char *) name; };
static awake_t    s_h[N], s_more;           /* s_more: for all that don't get one of their own */
static atomic_int s_n_more;

awake_t *awake_acquire(const char *name)
{
    for (int i = 0; i < N; i++) {
        const char *none = NULL;
        if (atomic_compare_exchange_strong(&s_h[i].name, &none, name)) return &s_h[i];
    }
    s_n_more++;
    return &s_more;
}

void awake_release(awake_t *h)
{
    if (h == &s_more) s_n_more--;
    else if (h) h->name = NULL;
}

void awake_keep(awake_t **h, const char *name, bool on)
{
    if (on && !*h) *h = awake_acquire(name);
    else if (!on && *h) { awake_release(*h); *h = NULL; }
}

bool awake_held(void)
{
    for (int i = 0; i < N; i++) if (s_h[i].name) return true;
    return s_n_more > 0;
}

void awake_names(char *out, size_t cap)
{
    size_t l = 0;
    out[0] = 0;
    for (int i = 0; i < N && l < cap; i++) {
        const char *s = s_h[i].name;
        if (s) l += (size_t)snprintf(out + l, cap - l, "%s%s", l ? ", " : "", s);
    }
    if (s_n_more > 0 && l < cap) snprintf(out + l, cap - l, ", more");
}
