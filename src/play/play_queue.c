#include "play/play_queue.h"
#include <pthread.h>
#include <stdlib.h>

static pthread_mutex_t s_lock = PTHREAD_MUTEX_INITIALIZER;
static uint32_t *s_q, s_len, s_pos;
static _Atomic uint32_t s_gen;

#define LOCK()   pthread_mutex_lock(&s_lock)
#define UNLOCK() pthread_mutex_unlock(&s_lock)

void queue_set(uint32_t *ids, uint32_t n)
{
    LOCK();
    uint32_t *old = s_q;
    s_q = ids;
    s_len = ids ? n : 0;
    s_pos = 0;
    s_gen++;
    UNLOCK();
    free(old);
}

void queue_go(uint32_t at)
{
    LOCK();
    if (at < s_len && at != s_pos) { s_pos = at; s_gen++; }
    UNLOCK();
}

uint32_t queue_len(void) { LOCK(); uint32_t n = s_len; UNLOCK(); return n; }
uint32_t queue_pos(void) { LOCK(); uint32_t n = s_pos; UNLOCK(); return n; }
uint32_t queue_id(uint32_t at) { LOCK(); uint32_t id = at < s_len ? s_q[at] : QUEUE_NONE; UNLOCK(); return id; }
uint32_t queue_generation(void) { return s_gen; }

static uint32_t next(uint8_t repeat, bool user)
{
    if (!s_len) return QUEUE_NONE;
    if (repeat == REPEAT_ONE && !user) return s_pos;
    if (s_pos + 1 < s_len) return s_pos + 1;
    return repeat != REPEAT_OFF || user ? 0 : QUEUE_NONE;
}

uint32_t queue_next(uint8_t repeat, bool user) { LOCK(); uint32_t at = next(repeat, user); UNLOCK(); return at; }

void queue_view(uint8_t repeat, queue_view_t *v)
{
    LOCK();
    uint32_t at = next(repeat, false);
    *v = (queue_view_t){ .len = s_len, .pos = s_pos, .next = at == QUEUE_NONE ? QUEUE_NONE : s_q[at],
                         .ahead = !s_len ? 0 : repeat == REPEAT_ALL ? s_len - 1 : s_len - 1 - s_pos };
    UNLOCK();
}

bool queue_ahead(uint32_t k, uint32_t *at, uint32_t *id)
{
    LOCK();
    bool ok = s_len && k < s_len - 1;
    if (ok) {
        *at = (uint32_t)(((uint64_t)s_pos + 1 + k) % s_len);
        *id = s_q[*at];
    }
    UNLOCK();
    return ok;
}
