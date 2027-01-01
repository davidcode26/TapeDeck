/* See gate.h */
#include "app/gate.h"
#include <stdatomic.h>

static atomic_int s_shut;                    /* the volume, from 1; 0: none */

int gate_take(const gate_lock_t *l, int vol)
{
    if (s_shut == vol + 1) return 0;
    if (!l->take(vol)) return 0;
    if (s_shut != vol + 1) return 1;
    l->give(vol);                            /* it was shut while this one waited */
    return 0;
}
bool gate_shut(const gate_lock_t *l, int vol, int tries)
{
    s_shut = vol + 1;
    while (tries-- > 0) if (l->take(vol)) { l->give(vol); return true; }
    return false;
}
