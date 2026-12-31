#pragma once
/* The bodies of fake.h's ring buffer, for the one file of a test that includes this */
#include "fake.h"
#include <pthread.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdlib.h>
#include <unistd.h>

/* ring buffer: a list with a byte limit */
struct item { struct item *next; size_t n; bool ready; _Alignas(8) uint8_t d[]; };
struct fake_rb { pthread_mutex_t m; struct item *head, **tail; size_t used, cap; };
RingbufHandle_t xRingbufferCreateWithCaps(size_t n, int type, int caps)
{ (void)type; (void)caps; RingbufHandle_t r = calloc(1, sizeof *r); pthread_mutex_init(&r->m, NULL); r->tail = &r->head; r->cap = n; return r; }
int xRingbufferSendAcquire(RingbufHandle_t r, void **p, size_t n, TickType_t w)
{
    (void)w;
    pthread_mutex_lock(&r->m);
    int ok = r->used + n <= r->cap;
    if (ok) { struct item *i = calloc(1, sizeof *i + n); i->n = n; r->used += n; *r->tail = i; r->tail = &i->next; *p = i->d; }
    pthread_mutex_unlock(&r->m);
    return ok;
}
int xRingbufferSendComplete(RingbufHandle_t r, void *p)
{ pthread_mutex_lock(&r->m); ((struct item *)((uint8_t *)p - offsetof(struct item, d)))->ready = true; pthread_mutex_unlock(&r->m); return 1; }
void *xRingbufferReceive(RingbufHandle_t r, size_t *n, TickType_t w)
{
    for (unsigned t = 0; ; t++) {
        pthread_mutex_lock(&r->m);
        struct item *i = r->head;
        if (i && i->ready) { r->head = i->next; if (!r->head) r->tail = &r->head; pthread_mutex_unlock(&r->m); *n = i->n; return i->d; }
        pthread_mutex_unlock(&r->m);
        if (t >= w) return NULL;
        usleep(1000);
    }
}
void vRingbufferReturnItem(RingbufHandle_t r, void *p)
{ struct item *i = (struct item *)((uint8_t *)p - offsetof(struct item, d)); pthread_mutex_lock(&r->m); r->used -= i->n; pthread_mutex_unlock(&r->m); free(i); }
size_t xRingbufferGetCurFreeSize(RingbufHandle_t r) { pthread_mutex_lock(&r->m); size_t n = r->cap - r->used; pthread_mutex_unlock(&r->m); return n; }
