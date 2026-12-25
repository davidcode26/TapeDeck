#include "netkit/net_hold.h"
#include <pthread.h>
#include <stddef.h>

struct net_hold { net_cb_t cb; void *arg; bool used, look; uint32_t no; enum { NOTHING, GONE, THERE } told; };

static net_hold_t s_h[NET_HOLDS];
static uint32_t   s_no;
static pthread_mutex_t s_lock;              /* recursive, and kept during the callbacks: that is what makes net_release final */
static pthread_once_t  s_once = PTHREAD_ONCE_INIT;

static void make(void)
{
    pthread_mutexattr_t a;
    pthread_mutexattr_init(&a);
    pthread_mutexattr_settype(&a, PTHREAD_MUTEX_RECURSIVE);
    pthread_mutex_init(&s_lock, &a);
    pthread_mutexattr_destroy(&a);
}
static void lock(void) { pthread_once(&s_once, make); pthread_mutex_lock(&s_lock); }
static void unlock(void) { pthread_mutex_unlock(&s_lock); }

static net_hold_t *acquire(net_cb_t cb, void *arg, bool look)
{
    net_hold_t *h = NULL;
    lock();
    for (int i = 0; i < NET_HOLDS && !h; i++) if (!s_h[i].used) h = &s_h[i];
    if (h) *h = (net_hold_t){ .cb = cb, .arg = arg, .used = true, .look = look, .no = ++s_no };
    unlock();
    if (h) net_holds_changed();
    return h;
}

net_hold_t *net_acquire(net_cb_t cb, void *arg) { return acquire(cb, arg, false); }
net_hold_t *net_acquire_list(net_cb_t cb, void *arg) { return acquire(cb, arg, true); }

void net_release(net_hold_t *h)
{
    if (!h) return;
    lock();
    h->used = false;
    unlock();
    net_holds_changed();
}

bool net_wanted_by_others(const net_hold_t *me)
{
    bool yes = false;
    lock();
    for (int i = 0; i < NET_HOLDS; i++) yes |= s_h[i].used && &s_h[i] != me;
    unlock();
    return yes;
}

net_wanted_t net_wanted(void)
{
    net_wanted_t w = { 0 };
    lock();
    for (int i = 0; i < NET_HOLDS; i++) if (s_h[i].used) { w.need = true; w.look |= s_h[i].look; }
    w.seen = s_no;
    unlock();
    return w;
}

void net_tell(net_wanted_t w, net_avail_t a)
{
    lock();
    for (int i = 0; i < NET_HOLDS; i++) {
        net_hold_t *h = &s_h[i];
        if (!h->used || (int32_t)(h->no - w.seen) > 0) continue;
        if (a == NET_YES ? h->told == THERE : h->told == GONE || (a == NET_PERHAPS && h->told == NOTHING)) continue;
        h->told = a == NET_YES ? THERE : GONE;
        if (h->cb) h->cb(a == NET_YES, h->arg);
    }
    unlock();
}
