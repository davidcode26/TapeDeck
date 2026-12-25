#include "lib/disk_use.h"
#include <string.h>

static du_part_t *part(disk_use_t *d, uint64_t now)
{
    const uint64_t slot = now / DU_SLOT_US;
    if (slot > d->slot) {
        const uint64_t n = slot - d->slot;
        for (uint64_t i = 1; i <= n && i <= DU_SLOTS; i++) memset(&d->s[(d->slot + i) % DU_SLOTS], 0, sizeof d->s[0]);
        d->slot = slot;
    }
    return &d->s[d->slot % DU_SLOTS];
}
static void most(uint32_t *m, uint32_t v) { if (v > *m) *m = v; }

void disk_use_did(disk_use_t *d, uint64_t from, uint64_t to, bool back, bool write, uint32_t bytes)
{
    if (to < from) return;
    du_part_t *p = part(d, to);
    const uint32_t us = (uint32_t)(to - from);
    /* one that took longer than a slot belongs to those before as well */
    uint64_t at = from;
    for (uint64_t k = from / DU_SLOT_US; k <= d->slot; k++) {
        const uint64_t end = k == d->slot ? to : (k + 1) * DU_SLOT_US;
        if (k + DU_SLOTS > d->slot && end > at) d->s[k % DU_SLOTS].busy_us[back][write] += (uint32_t)(end - at);
        at = end;
    }
    p->bytes[back][write] += bytes;
    most(&p->longest_us[write], us);
    most(&d->ever.longest_us[write], us);
    d->busy[back] += us;
}

void disk_use_waited(disk_use_t *d, uint64_t now, uint32_t us)
{
    most(&part(d, now)->waited_us, us);
    most(&d->ever.waited_us, us);
}

void disk_use_now(disk_use_t *d, uint64_t now, disk_use_now_t *o)
{
    part(d, now);
    uint64_t busy[2] = { 0 }, bytes[2] = { 0 };
    uint32_t rd = 0, wr = 0, waited = 0;
    for (int i = 0; i < DU_SLOTS; i++) {
        const du_part_t *p = &d->s[i];
        for (int b = 0; b < 2; b++) { busy[b] += (uint64_t)p->busy_us[b][0] + p->busy_us[b][1]; bytes[b] += (uint64_t)p->bytes[b][0] + p->bytes[b][1]; }
        most(&rd, p->longest_us[0]);
        most(&wr, p->longest_us[1]);
        most(&waited, p->waited_us);
    }
    uint64_t span = (DU_SLOTS - 1) * (uint64_t)DU_SLOT_US + now % DU_SLOT_US;
    if (span > now) span = now ? now : 1;
    *o = (disk_use_now_t){ .front = (uint8_t)(busy[0] >= span ? 100 : busy[0] * 100 / span), .back = (uint8_t)(busy[1] >= span ? 100 : busy[1] * 100 / span),
                           .front_kb = (uint32_t)(bytes[0] * 1000000 / 1024 / span), .back_kb = (uint32_t)(bytes[1] * 1000000 / 1024 / span),
                           .read_ms = rd / 1000, .write_ms = wr / 1000, .waited_ms = waited / 1000,
                           .read_most = d->ever.longest_us[0] / 1000, .write_most = d->ever.longest_us[1] / 1000, .waited_most = d->ever.waited_us / 1000 };
}

bool disk_use_free(disk_use_t *d, uint64_t now)
{
    disk_use_now_t n;
    disk_use_now(d, now, &n);
    return !n.back || n.front + n.back < DU_FULL;            /* it is never locked out for good: one piece in 3 s */
}
