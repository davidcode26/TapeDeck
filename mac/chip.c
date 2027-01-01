/* FreeRTOS, timers, events and settings on pthreads. Unlike the tests' stand-ins these wait as long as they are told to. */
#include "chip.h"
#include <errno.h>
#include <fcntl.h>
#include <sys/resource.h>
#include <sys/stat.h>
#ifdef __APPLE__
#include <pthread/qos.h>
#endif
#undef time
#undef settimeofday

/* ---- log, odds and ends ---- */
void chip_log(char level, const char *tag, const char *fmt, ...)
{
    char b[600];
    va_list a;
    va_start(a, fmt);
    vsnprintf(b, sizeof b, fmt, a);
    va_end(a);
    fprintf(stderr, "%c (%lld) %s: %s\n", level, (long long)(esp_timer_get_time() / 1000), tag, b);
}

const char *esp_err_to_name(esp_err_t e)
{
    static _Thread_local char b[24];
    switch (e) {
    case ESP_OK:                 return "ESP_OK";
    case ESP_FAIL:               return "ESP_FAIL";
    case ESP_ERR_NO_MEM:         return "ESP_ERR_NO_MEM";
    case ESP_ERR_NOT_FOUND:      return "ESP_ERR_NOT_FOUND";
    case ESP_ERR_NOT_SUPPORTED:  return "ESP_ERR_NOT_SUPPORTED";
    case ESP_ERR_TIMEOUT:        return "ESP_ERR_TIMEOUT";
    case ESP_ERR_INVALID_STATE:  return "ESP_ERR_INVALID_STATE";
    default: snprintf(b, sizeof b, "error 0x%x", (unsigned)e); return b;
    }
}

uint32_t esp_random(void) { return arc4random(); }
void esp_fill_random(void *p, size_t n) { arc4random_buf(p, n); }

const esp_app_desc_t *esp_app_get_description(void)
{
    static const esp_app_desc_t d = { .version = APP_KIND, .time = __TIME__, .date = __DATE__, .idf_ver = IDF_VER };
    return &d;
}

const esp_partition_t *esp_ota_get_running_partition(void) { static const esp_partition_t p = { 5 << 20 }; return &p; }
const esp_partition_t *esp_ota_get_next_update_partition(const esp_partition_t *from) { static const esp_partition_t p = { 5 << 20 }; (void)from; return &p; }

static _Atomic int64_t s_clock;                         /* what the deck's clock is ahead of the Mac's, s. To begin with it was never set */
static _Atomic bool s_clock_set;
time_t chip_time(time_t *out)
{
    const time_t t = s_clock_set ? time(NULL) + (time_t)s_clock : (time_t)(esp_timer_get_time() / 1000000);
    if (out) *out = t;
    return t;
}
int chip_settimeofday(const struct timeval *tv, const void *tz) { (void)tz; s_clock = tv->tv_sec - time(NULL); s_clock_set = true; return 0; }

/* ---- waiting ---- */
typedef struct { pthread_mutex_t m; pthread_cond_t c; } gate_t;
#define GATE { PTHREAD_MUTEX_INITIALIZER, PTHREAD_COND_INITIALIZER }
static void gate_init(gate_t *g) { pthread_mutex_init(&g->m, NULL); pthread_cond_init(&g->c, NULL); }
static void gate_free(gate_t *g) { pthread_mutex_destroy(&g->m); pthread_cond_destroy(&g->c); }
static int64_t until(TickType_t w) { return w == portMAX_DELAY ? INT64_MAX : esp_timer_get_time() + (int64_t)w * 1000; }
/* gate held; false: the time is up */
static bool gate_wait(gate_t *g, int64_t end)
{
    if (end == INT64_MAX) { pthread_cond_wait(&g->c, &g->m); return true; }
    const int64_t left = end - esp_timer_get_time();
    if (left <= 0) return false;
#ifdef __APPLE__
    const struct timespec t = { left / 1000000, left % 1000000 * 1000 };
    pthread_cond_timedwait_relative_np(&g->c, &g->m, &t);
#else
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    const int64_t ns = t.tv_nsec + left % 1000000 * 1000;
    t.tv_sec += (time_t)(left / 1000000 + ns / 1000000000);
    t.tv_nsec = (long)(ns % 1000000000);
    pthread_cond_timedwait_monotonic_np(&g->c, &g->m, &t);
#endif
    return true;
}
#define LOCK(x)    pthread_mutex_lock(&(x)->g.m)
#define UNLOCK(x)  pthread_mutex_unlock(&(x)->g.m)
#define TELL(x)    pthread_cond_broadcast(&(x)->g.c)
#define AWAIT(x, cond, w) do { const int64_t end_ = until(w); while (!(cond) && gate_wait(&(x)->g, end_)) {} } while (0)

/* ---- tasks ---- */
struct chip_task {
    gate_t g; uint32_t n; void (*fn)(void *); void *arg; unsigned prio; char name[24];
    int own, lent;                                       /* how urgent it is by itself and at present (more is more), and by how many locks it is hurried. s_lending */
    _Atomic int now;
#ifdef __APPLE__
    pthread_t id;
#else
    pid_t id;
#endif
};
static _Thread_local TaskHandle_t t_me;
static TaskHandle_t me(void)
{
    if (!t_me) { t_me = calloc(1, sizeof *t_me); gate_init(&t_me->g); }      /* a thread of the Mac's */
    return t_me;
}
static void *task_main(void *p)
{
    t_me = p;
#ifdef __APPLE__
    t_me->id = pthread_self();
    t_me->own = t_me->now = (int)qos_class_self();
    pthread_setname_np(t_me->name);
#else
    char name[16];                                       /* Linux takes no longer one */
    snprintf(name, sizeof name, "%s", t_me->name);
    pthread_setname_np(pthread_self(), name);
    t_me->id = gettid();
    t_me->own = t_me->now = t_me->prio >= 8 ? 16 : t_me->prio >= 4 ? 4 : t_me->prio > 1 ? 0 : -10;     /* Android's own for sound, for the screen, for an app, for work behind it */
    setpriority(PRIO_PROCESS, (id_t)t_me->id, -t_me->own);
#endif
    t_me->fn(t_me->arg);
    return NULL;
}
BaseType_t xTaskCreatePinnedToCore(void (*fn)(void *), const char *name, uint32_t stack, void *arg, unsigned prio, TaskHandle_t *h, int core)
{
    (void)stack; (void)core;
    TaskHandle_t t = calloc(1, sizeof *t);               /* stays: someone may still notify it when it has ended */
    gate_init(&t->g);
    t->fn = fn;
    t->arg = arg;
    t->prio = prio;
    snprintf(t->name, sizeof t->name, "%s", name);
    if (h) *h = t;
    pthread_attr_t a;
    pthread_attr_init(&a);
    pthread_attr_setdetachstate(&a, PTHREAD_CREATE_DETACHED);
    pthread_attr_setstacksize(&a, 1 << 20);
    /* The player (9) and whatever is above it go before everything else: with the iPhone locked and an import and the library's scan at
     * work beside it, it woke some 7 ms late each time, the sound ran dry, and iOS then put the app to sleep as one that plays nothing */
#ifdef __APPLE__
    pthread_attr_set_qos_class_np(&a, prio >= 8 ? QOS_CLASS_USER_INTERACTIVE : prio > 1 ? QOS_CLASS_USER_INITIATED : QOS_CLASS_UTILITY, 0);
#endif
    pthread_t id;
    const int e = pthread_create(&id, &a, task_main, t);
    pthread_attr_destroy(&a);
    return e ? pdFAIL : pdPASS;
}
void vTaskDelete(TaskHandle_t t) { assert(!t); pthread_exit(NULL); }
void vTaskDelay(TickType_t t) { usleep(t * 1000); }
TickType_t xTaskGetTickCount(void) { return (TickType_t)(esp_timer_get_time() / 1000); }
void xTaskNotifyGive(TaskHandle_t t) { LOCK(t); t->n++; TELL(t); UNLOCK(t); }
uint32_t ulTaskNotifyTake(BaseType_t clear, TickType_t w)
{
    TaskHandle_t t = me();
    LOCK(t);
    AWAIT(t, t->n, w);
    const uint32_t n = t->n;
    if (n) t->n = clear ? 0 : n - 1;
    UNLOCK(t);
    return n;
}

struct chip_sem {
    gate_t g; int n, deep; pthread_t owner;
    bool mutex, lent;                                    /* lent: who has it is hurried for it */
    TaskHandle_t by;                                     /* who has it; NULL: nobody, or a thread of the phone's */
    int wanted;                                          /* so urgent is the most urgent that waits, and 1000 more; 0: nobody. It is left to that one */
#ifdef __APPLE__
    pthread_override_t over;
#endif
};
SemaphoreHandle_t chip_sem(int n) { SemaphoreHandle_t s = calloc(1, sizeof *s); gate_init(&s->g); s->n = n; s->mutex = n; return s; }
void vSemaphoreDelete(SemaphoreHandle_t s) { gate_free(&s->g); free(s); }
/* Whoever has a mutex is as urgent meanwhile as the most urgent that waits for it, as with FreeRTOS. Without it the work behind everything, which
 * hardly gets a processor on a busy phone, held the library's lock, and the list stood still under the finger for a third of a second at a time.
 * The system's own mutexes lend nothing on Android, and a condition lends nothing anywhere. */
static pthread_mutex_t s_lending = PTHREAD_MUTEX_INITIALIZER;
static int urgency(void)
{
#ifdef __APPLE__
    const int self = (int)qos_class_self();
#else
    const int self = 4;                                  /* the phone's own threads: as the screen */
#endif
    return t_me ? t_me->now : self;
}
/* s's gate held */
static void lend(SemaphoreHandle_t s)
{
    TaskHandle_t h = s->by;
    if (!h) return;
    pthread_mutex_lock(&s_lending);
    const int want = urgency();
    if (want > h->own && !s->lent) { s->lent = true; h->lent++; }
    if (want > h->now) {
        h->now = want;
#ifdef __APPLE__
        if (s->over) pthread_override_qos_class_end_np(s->over);
        s->over = pthread_override_qos_class_start_np(h->id, (qos_class_t)want, 0);
#else
        setpriority(PRIO_PROCESS, (id_t)h->id, -want);
#endif
    }
    pthread_mutex_unlock(&s_lending);
}
/* s's gate held, by who has it */
static void given(SemaphoreHandle_t s)
{
    TaskHandle_t h = s->by;
    s->by = NULL;
    if (!s->lent) return;
    s->lent = false;
    pthread_mutex_lock(&s_lending);
#ifdef __APPLE__
    if (s->over) { pthread_override_qos_class_end_np(s->over); s->over = NULL; }
#endif
    if (!--h->lent) {
        h->now = h->own;
#ifndef __APPLE__
        setpriority(PRIO_PROCESS, (id_t)h->id, -h->own);
#endif
    }
    pthread_mutex_unlock(&s_lending);
}
/* s's gate held. It is lent again now and then: who has it may wait for another lock, or may have become more urgent only now who waits */
static bool free_now(const struct chip_sem *s) { return s->n && !s->deep && (!s->wanted || urgency() + 1000 >= s->wanted); }
static bool wait_for(SemaphoreHandle_t s, TickType_t w)
{
    const int64_t end = until(w);
    bool ok;
    while (!(ok = free_now(s))) {
        if (w && s->mutex) { lend(s); if (urgency() + 1000 > s->wanted) s->wanted = urgency() + 1000; }
        const int64_t soon = s->mutex ? esp_timer_get_time() + 5000 : INT64_MAX;
        if (soon < end) gate_wait(&s->g, soon); else if (!gate_wait(&s->g, end)) { ok = free_now(s); break; }
    }
    if (s->wanted && urgency() + 1000 >= s->wanted) { s->wanted = 0; if (!ok) TELL(s); }      /* others that wait say so again within 5 ms */
    return ok;
}
BaseType_t xSemaphoreTake(SemaphoreHandle_t s, TickType_t w)
{
    LOCK(s);
    const bool ok = wait_for(s, w);
    if (ok) { s->n = 0; if (s->mutex) s->by = t_me; }
    UNLOCK(s);
    return ok;
}
BaseType_t xSemaphoreGive(SemaphoreHandle_t s) { LOCK(s); const bool was = s->n; if (s->mutex && !was) given(s); s->n = 1; if (s->wanted) TELL(s); else pthread_cond_signal(&s->g.c); UNLOCK(s); return !was; }
BaseType_t xSemaphoreTakeRecursive(SemaphoreHandle_t s, TickType_t w)
{
    LOCK(s);
    const bool mine = s->deep && pthread_equal(s->owner, pthread_self());
    const bool ok = mine || wait_for(s, w);
    if (ok && !s->deep++) { s->owner = pthread_self(); s->by = t_me; }
    UNLOCK(s);
    return ok;
}
BaseType_t xSemaphoreGiveRecursive(SemaphoreHandle_t s)
{
    LOCK(s);
    assert(s->deep && pthread_equal(s->owner, pthread_self()));
    if (!--s->deep) { given(s); if (s->wanted) TELL(s); else pthread_cond_signal(&s->g.c); }
    UNLOCK(s);
    return pdTRUE;
}

/* ---- queues ---- */
struct chip_queue { gate_t g; size_t item, cap, n, first; uint8_t d[]; };
QueueHandle_t xQueueCreate(size_t cap, size_t item)
{
    QueueHandle_t q = calloc(1, sizeof *q + cap * item);
    gate_init(&q->g);
    q->item = item;
    q->cap = cap;
    return q;
}
BaseType_t xQueueSend(QueueHandle_t q, const void *p, TickType_t w)
{
    LOCK(q);
    AWAIT(q, q->n < q->cap, w);
    const bool ok = q->n < q->cap;
    if (ok) { memcpy(q->d + (q->first + q->n++) % q->cap * q->item, p, q->item); TELL(q); }
    UNLOCK(q);
    return ok;
}
BaseType_t xQueueReceive(QueueHandle_t q, void *p, TickType_t w)
{
    LOCK(q);
    AWAIT(q, q->n, w);
    const bool ok = q->n;
    if (ok) { memcpy(p, q->d + q->first * q->item, q->item); q->first = (q->first + 1) % q->cap; q->n--; TELL(q); }
    UNLOCK(q);
    return ok;
}
BaseType_t xQueueReset(QueueHandle_t q) { LOCK(q); q->n = 0; TELL(q); UNLOCK(q); return pdTRUE; }

struct chip_stream { gate_t g; size_t cap, trigger, n, first; uint8_t d[]; };
StreamBufferHandle_t xStreamBufferCreateWithCaps(size_t cap, size_t trigger, int caps)
{
    (void)caps;
    StreamBufferHandle_t s = calloc(1, sizeof *s + cap);
    gate_init(&s->g);
    s->cap = cap;
    s->trigger = trigger ? trigger : 1;
    return s;
}
void vStreamBufferDeleteWithCaps(StreamBufferHandle_t s) { gate_free(&s->g); free(s); }
size_t xStreamBufferSend(StreamBufferHandle_t s, const void *p, size_t n, TickType_t w)
{
    LOCK(s);
    AWAIT(s, s->cap - s->n >= n, w);
    if (n > s->cap - s->n) n = s->cap - s->n;
    const size_t at = (s->first + s->n) % s->cap, a = n < s->cap - at ? n : s->cap - at;
    memcpy(s->d + at, p, a);
    memcpy(s->d, (const uint8_t *)p + a, n - a);
    s->n += n;
    TELL(s);
    UNLOCK(s);
    return n;
}
size_t xStreamBufferReceive(StreamBufferHandle_t s, void *p, size_t n, TickType_t w)
{
    LOCK(s);
    if (!s->n) AWAIT(s, s->n >= s->trigger, w);
    if (n > s->n) n = s->n;
    const size_t a = n < s->cap - s->first ? n : s->cap - s->first;
    memcpy(p, s->d + s->first, a);
    memcpy((uint8_t *)p + a, s->d, n - a);
    s->first = (s->first + n) % s->cap;
    s->n -= n;
    TELL(s);
    UNLOCK(s);
    return n;
}
size_t xStreamBufferBytesAvailable(StreamBufferHandle_t s) { LOCK(s); const size_t n = s->n; UNLOCK(s); return n; }
size_t xStreamBufferSpacesAvailable(StreamBufferHandle_t s) { return s->cap - xStreamBufferBytesAvailable(s); }
BaseType_t xStreamBufferReset(StreamBufferHandle_t s) { LOCK(s); s->n = s->first = 0; TELL(s); UNLOCK(s); return pdTRUE; }

/* each piece costs 8 bytes more and is rounded up, as in ESP-IDF */
typedef struct piece { struct piece *next; size_t n; bool full, out; _Alignas(16) uint8_t d[]; } piece_t;
struct chip_ring { gate_t g; size_t cap, used; piece_t *first, *last; };
#define COST(n) (((n) + 3 & ~(size_t)3) + 8)
RingbufHandle_t xRingbufferCreateWithCaps(size_t n, int type, int caps) { (void)type; (void)caps; RingbufHandle_t r = calloc(1, sizeof *r); gate_init(&r->g); r->cap = n; return r; }
BaseType_t xRingbufferSendAcquire(RingbufHandle_t r, void **p, size_t n, TickType_t w)
{
    *p = NULL;
    if (COST(n) > r->cap / 2) return pdFALSE;
    LOCK(r);
    AWAIT(r, r->cap - r->used >= COST(n), w);
    piece_t *x = r->cap - r->used >= COST(n) ? malloc(sizeof *x + n) : NULL;
    if (x) {
        *x = (piece_t){ .n = n };
        r->used += COST(n);
        if (r->last) r->last->next = x; else r->first = x;
        r->last = x;
        *p = x->d;
    }
    UNLOCK(r);
    return x != NULL;
}
static piece_t *piece(void *p) { return (piece_t *)((uint8_t *)p - offsetof(piece_t, d)); }
BaseType_t xRingbufferSendComplete(RingbufHandle_t r, void *p) { LOCK(r); piece(p)->full = true; TELL(r); UNLOCK(r); return pdTRUE; }
static piece_t *next_piece(RingbufHandle_t r) { piece_t *x = r->first; while (x && x->out) x = x->next; return x && x->full ? x : NULL; }
void *xRingbufferReceive(RingbufHandle_t r, size_t *n, TickType_t w)
{
    LOCK(r);
    AWAIT(r, next_piece(r), w);
    piece_t *x = next_piece(r);
    if (x) { x->out = true; *n = x->n; }
    UNLOCK(r);
    return x ? x->d : NULL;
}
void vRingbufferReturnItem(RingbufHandle_t r, void *p)
{
    piece_t *x = piece(p), *before = NULL;
    LOCK(r);
    for (piece_t *i = r->first; i != x; i = i->next) before = i;
    if (before) before->next = x->next; else r->first = x->next;
    if (r->last == x) r->last = before;
    r->used -= COST(x->n);
    TELL(r);
    UNLOCK(r);
    free(x);
}
size_t xRingbufferGetCurFreeSize(RingbufHandle_t r) { LOCK(r); const size_t left = r->cap - r->used; UNLOCK(r); return left > 8 ? left - 8 : 0; }

struct chip_flags { gate_t g; EventBits_t b; };
EventGroupHandle_t xEventGroupCreate(void) { EventGroupHandle_t f = calloc(1, sizeof *f); gate_init(&f->g); return f; }
EventBits_t xEventGroupSetBits(EventGroupHandle_t f, EventBits_t b) { LOCK(f); const EventBits_t r = f->b |= b; TELL(f); UNLOCK(f); return r; }
EventBits_t xEventGroupClearBits(EventGroupHandle_t f, EventBits_t b) { LOCK(f); const EventBits_t was = f->b; f->b &= ~b; UNLOCK(f); return was; }
EventBits_t xEventGroupGetBits(EventGroupHandle_t f) { LOCK(f); const EventBits_t r = f->b; UNLOCK(f); return r; }
EventBits_t xEventGroupWaitBits(EventGroupHandle_t f, EventBits_t b, BaseType_t clear, BaseType_t all, TickType_t w)
{
    LOCK(f);
    AWAIT(f, all ? (f->b & b) == b : (f->b & b) != 0, w);
    const EventBits_t r = f->b;
    if (clear) f->b &= ~b;
    UNLOCK(f);
    return r;
}

/* ---- timers: one thread calls them all, as on the chip ---- */
struct chip_timer { void (*cb)(void *); void *arg; int64_t due; uint64_t period; bool on; struct chip_timer *next; };
static struct { gate_t g; struct chip_timer *all; bool runs; } s_timers = { .g = GATE };

int64_t esp_timer_get_time(void)
{
    static _Atomic uint64_t t0;
#ifdef __APPLE__
    const uint64_t t = clock_gettime_nsec_np(CLOCK_UPTIME_RAW);
#else
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);                /* like the other it stands still while the device sleeps */
    const uint64_t t = (uint64_t)now.tv_sec * 1000000000 + (uint64_t)now.tv_nsec;
#endif
    uint64_t none = 0;
    __c11_atomic_compare_exchange_strong(&t0, &none, t, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST);
    return (int64_t)((t - t0) / 1000);
}
static void timers_task(void *arg)
{
    (void)arg;
    LOCK(&s_timers);
    for (;;) {
        struct chip_timer *t = NULL;
        for (struct chip_timer *i = s_timers.all; i; i = i->next) if (i->on && (!t || i->due < t->due)) t = i;
        if (!t) { gate_wait(&s_timers.g, INT64_MAX); continue; }
        if (gate_wait(&s_timers.g, t->due)) continue;                   /* perhaps something has changed */
        if (t->period) t->due += (int64_t)t->period; else t->on = false;
        UNLOCK(&s_timers);
        t->cb(t->arg);
        LOCK(&s_timers);
    }
}
esp_err_t esp_timer_create(const esp_timer_create_args_t *a, esp_timer_handle_t *h)
{
    struct chip_timer *t = calloc(1, sizeof *t);
    t->cb = a->callback;
    t->arg = a->arg;
    LOCK(&s_timers);
    t->next = s_timers.all;
    s_timers.all = t;
    if (!s_timers.runs) { s_timers.runs = true; xTaskCreatePinnedToCore(timers_task, "timers", 0, NULL, 22, NULL, 0); }
    UNLOCK(&s_timers);
    *h = t;
    return ESP_OK;
}
static esp_err_t timer_start(esp_timer_handle_t t, uint64_t us, uint64_t period)
{
    LOCK(&s_timers);
    const bool was = t->on;
    if (!was) { t->on = true; t->period = period; t->due = esp_timer_get_time() + (int64_t)us; TELL(&s_timers); }
    UNLOCK(&s_timers);
    return was ? ESP_ERR_INVALID_STATE : ESP_OK;
}
esp_err_t esp_timer_start_once(esp_timer_handle_t t, uint64_t us) { return timer_start(t, us, 0); }
esp_err_t esp_timer_start_periodic(esp_timer_handle_t t, uint64_t us) { return timer_start(t, us, us); }
esp_err_t esp_timer_stop(esp_timer_handle_t t) { LOCK(&s_timers); const bool was = t->on; t->on = false; UNLOCK(&s_timers); return was ? ESP_OK : ESP_ERR_INVALID_STATE; }

/* ---- events ---- */
typedef struct { esp_event_base_t base; int32_t id; void *data; } event_t;
#define HANDLERS 32
struct chip_loop { QueueHandle_t q; pthread_mutex_t m; _Atomic int n; struct { esp_event_base_t base; int32_t id; esp_event_handler_t f; void *arg; } h[HANDLERS]; };
static esp_event_loop_handle_t s_default;
static void loop_task(void *arg)
{
    esp_event_loop_handle_t l = arg;
    for (event_t e;;) {
        if (!xQueueReceive(l->q, &e, portMAX_DELAY)) continue;
        for (int i = 0; i < l->n; i++) if (l->h[i].base == e.base && (l->h[i].id == ESP_EVENT_ANY_ID || l->h[i].id == e.id)) l->h[i].f(l->h[i].arg, e.base, e.id, e.data);
        free(e.data);
    }
}
esp_err_t esp_event_loop_create(const esp_event_loop_args_t *a, esp_event_loop_handle_t *out)
{
    esp_event_loop_handle_t l = calloc(1, sizeof *l);
    l->q = xQueueCreate((size_t)a->queue_size, sizeof(event_t));
    pthread_mutex_init(&l->m, NULL);
    *out = l;
    return xTaskCreatePinnedToCore(loop_task, a->task_name, a->task_stack_size, l, a->task_priority, NULL, 0) ? ESP_OK : ESP_FAIL;
}
esp_err_t esp_event_post_to(esp_event_loop_handle_t l, esp_event_base_t b, int32_t id, const void *d, size_t n, TickType_t w)
{
    event_t e = { b, id, NULL };
    if (d && n) { e.data = malloc(n); memcpy(e.data, d, n); }
    if (xQueueSend(l->q, &e, w)) return ESP_OK;
    free(e.data);
    return ESP_ERR_TIMEOUT;
}
esp_err_t esp_event_handler_register_with(esp_event_loop_handle_t l, esp_event_base_t b, int32_t id, esp_event_handler_t f, void *arg)
{
    pthread_mutex_lock(&l->m);
    const int n = l->n;
    assert(n < HANDLERS);
    l->h[n].base = b; l->h[n].id = id; l->h[n].f = f; l->h[n].arg = arg;
    l->n = n + 1;
    pthread_mutex_unlock(&l->m);
    return ESP_OK;
}
esp_err_t esp_event_loop_create_default(void)
{
    if (s_default) return ESP_ERR_INVALID_STATE;
    const esp_event_loop_args_t a = { .queue_size = 32, .task_name = "sys_evt", .task_priority = 20 };
    return esp_event_loop_create(&a, &s_default);
}
esp_err_t esp_event_handler_register(esp_event_base_t b, int32_t id, esp_event_handler_t f, void *arg) { return esp_event_handler_register_with(s_default, b, id, f, arg); }
esp_err_t chip_event_post(esp_event_base_t b, int32_t id, const void *d, size_t n) { return esp_event_post_to(s_default, b, id, d, n, portMAX_DELAY); }

/* ---- settings: a file for each, in the folder "flash" ---- */
static char s_ns[16][16];
static _Atomic int s_ns_n;
static pthread_mutex_t s_nvs = PTHREAD_MUTEX_INITIALIZER;
esp_err_t nvs_flash_init(void) { return mkdir("flash", 0700) && errno != EEXIST ? ESP_FAIL : ESP_OK; }
esp_err_t nvs_flash_erase(void) { return ESP_FAIL; }
esp_err_t nvs_open(const char *ns, nvs_open_mode_t m, nvs_handle_t *h)
{
    (void)m;
    pthread_mutex_lock(&s_nvs);
    int i = 0;
    while (i < s_ns_n && strcmp(s_ns[i], ns)) i++;
    if (i == s_ns_n) { assert(i < 16); snprintf(s_ns[i], sizeof s_ns[i], "%s", ns); s_ns_n = i + 1; }
    pthread_mutex_unlock(&s_nvs);
    *h = i;
    return ESP_OK;
}
static void nvs_path(char *p, size_t cap, nvs_handle_t h, const char *k) { assert(strlen(k) < 16 && !strchr(k, '/')); snprintf(p, cap, "flash/%s.%s", s_ns[h], k); }
esp_err_t nvs_get_blob(nvs_handle_t h, const char *k, void *v, size_t *n)
{
    char p[64];
    nvs_path(p, sizeof p, h, k);
    pthread_mutex_lock(&s_nvs);
    esp_err_t e = ESP_ERR_NVS_NOT_FOUND;
    const int f = open(p, O_RDONLY);
    struct stat st;
    if (f >= 0 && !fstat(f, &st)) {
        const size_t size = (size_t)st.st_size;
        if (!v) e = ESP_OK;
        else if (*n < size) e = ESP_ERR_NVS_INVALID_LENGTH;
        else e = read(f, v, size) == (ssize_t)size ? ESP_OK : ESP_FAIL;
        *n = size;
    }
    if (f >= 0) close(f);
    pthread_mutex_unlock(&s_nvs);
    return e;
}
esp_err_t nvs_set_blob(nvs_handle_t h, const char *k, const void *v, size_t n)
{
    char p[64], t[72];
    nvs_path(p, sizeof p, h, k);
    snprintf(t, sizeof t, "%s~", p);
    pthread_mutex_lock(&s_nvs);
    const int f = open(t, O_WRONLY | O_CREAT | O_TRUNC, 0600);
    bool ok = f >= 0 && write(f, v, n) == (ssize_t)n;
    if (f >= 0) close(f);
    ok = ok && !rename(t, p);
    pthread_mutex_unlock(&s_nvs);
    return ok ? ESP_OK : ESP_FAIL;
}
esp_err_t nvs_erase_key(nvs_handle_t h, const char *k) { char p[64]; nvs_path(p, sizeof p, h, k); return unlink(p) ? ESP_ERR_NVS_NOT_FOUND : ESP_OK; }
esp_err_t nvs_get_str(nvs_handle_t h, const char *k, char *v, size_t *n) { return nvs_get_blob(h, k, v, n); }
esp_err_t nvs_set_str(nvs_handle_t h, const char *k, const char *v) { return nvs_set_blob(h, k, v, strlen(v) + 1); }
