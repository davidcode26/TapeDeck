#include "net/unsent.h"

#define SOON_MS 30000
static int64_t most(int64_t a, int64_t b) { return a > b ? a : b; }

static void over(unsent_t *u, int64_t now)
{
    if (!u->trying) return;
    u->trying = false;
    u->ended = now;
    if (u->tries < 3) u->tries++;
}
unsent_out_t unsent_next(unsent_t *u, const unsent_in_t *in, int64_t now)
{
    static const int k_pause_min[] = { 0, 5, 15, 60 };                   /* it is near, and yet it doesn't work */
    unsent_out_t o = { 0 };
    const bool new = in->have != u->have, stopped = u->was_busy && !in->busy, synced = in->synced != u->synced;
    u->have = in->have;
    u->synced = in->synced;
    u->was_busy = in->busy;
    if (!in->near) { over(u, now); if (synced) u->tries = 0; u->on = false; return o; }
    if (synced) u->tries = 0;
    if (!u->on) {                                                        /* it has come near, or there is something new for it */
        u->on = true;
        u->due = now + (new && in->busy ? UN_BATCH_MS : UN_SETTLE_MS);
        if (u->tries) u->due = most(u->due, u->ended + UN_AGAIN_MS * (u->tries > 1 ? 5 : 1));
    }
    if (!u->trying && stopped && !u->tries) u->due = now + UN_SETTLE_MS;
    if (!u->trying && now >= u->due) { u->trying = true; u->woke = false; u->since = now; }
    if (u->trying && now - u->since >= UN_TRY_MS) { over(u, now); u->due = now + k_pause_min[u->tries] * 60000ll; }
    if (u->trying && in->board && !u->woke && now - u->since >= UN_WAKE_MS) o.wake = u->woke = true;
    o.try = u->trying;
    o.soon = !u->trying && u->due - now < SOON_MS;
    return o;
}
