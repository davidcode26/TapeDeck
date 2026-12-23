/* The play queue: what comes next in every mode, then one task changing it while others read. */
#include "play/play_queue.h"
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#define CHECK(x) do { if (!(x)) { fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #x); exit(1); } } while (0)

static uint32_t *ids(uint32_t n, uint32_t base) { uint32_t *q = malloc((n + 1) * 4); for (uint32_t i = 0; i < n; i++) q[i] = base + i; return q; }

static _Atomic int s_stop;
/* every queue is base, base + 1 ...: a mix of two would show */
static void *reader(void *a)
{
    (void)a;
    uint32_t seen = 0;
    while (!s_stop) {
        queue_view_t v;
        for (uint8_t r = 0; r < 3; r++) {
            queue_view(r, &v);
            CHECK(v.len >= 1 && v.pos < v.len && v.ahead < v.len);
            CHECK(v.next == QUEUE_NONE ? r == REPEAT_OFF && !v.ahead : v.next % 1000 < v.len);
        }
        uint32_t at, id;
        if (queue_ahead(v.pos % 7, &at, &id)) CHECK(id % 1000 == at);
        CHECK(!queue_ahead(500, &at, &id));
        if (queue_generation() != seen) seen = queue_generation();
    }
    return NULL;
}

int main(void)
{
    queue_view_t v;
    uint32_t at, id;
    queue_view(REPEAT_ALL, &v);
    CHECK(!v.len && !v.ahead && v.next == QUEUE_NONE && !queue_ahead(0, &at, &id) && queue_next(REPEAT_ALL, true) == QUEUE_NONE);

    queue_set(ids(4, 100), 4, QUEUE_NONE);
    CHECK(queue_len() == 4 && queue_pos() == 0 && queue_id(3) == 103 && queue_id(4) == QUEUE_NONE);
    queue_view(REPEAT_OFF, &v); CHECK(v.next == 101 && v.ahead == 3);
    queue_view(REPEAT_ONE, &v); CHECK(v.next == 100 && v.ahead == 3 && queue_next(REPEAT_ONE, true) == 1);
    uint32_t g = queue_generation();
    queue_go(9); queue_go(0); CHECK(queue_generation() == g && queue_pos() == 0);       /* nothing changed */
    queue_go(3); CHECK(queue_generation() != g);
    queue_view(REPEAT_OFF, &v); CHECK(v.next == QUEUE_NONE && !v.ahead && queue_next(REPEAT_OFF, true) == 0);
    queue_view(REPEAT_ALL, &v); CHECK(v.next == 100 && v.ahead == 3);
    CHECK(queue_ahead(0, &at, &id) && at == 0 && id == 100 && queue_ahead(2, &at, &id) && id == 102 && !queue_ahead(3, &at, &id));
    /* a mix that plays, and changes: 100 101 102 103, the third plays */
    queue_go(2);
    CHECK(queue_change((uint32_t[]){ 103, 100, 102, 200, 150 }, 5));             /* 101 goes, two come */
    CHECK(queue_len() == 5 && queue_pos() == 1 && queue_id(0) == 100 && queue_id(1) == 102 && queue_id(2) == 103 && queue_id(3) == 200 && queue_id(4) == 150);
    CHECK(!queue_change((uint32_t[]){ 100, 200 }, 2));                            /* the one that plays goes: not yet */
    CHECK(queue_len() == 3 && queue_pos() == 1 && queue_id(1) == 102 && queue_id(2) == 200);
    queue_go(2); CHECK(queue_change((uint32_t[]){ 100, 200 }, 2) && queue_len() == 2 && queue_pos() == 1 && queue_id(1) == 200);
    CHECK(!queue_change(NULL, 0) && queue_len() == 1 && queue_id(0) == 200 && queue_next(REPEAT_OFF, false) == QUEUE_NONE);
    queue_set(NULL, 0, QUEUE_NONE); CHECK(queue_change((uint32_t[]){ 1 }, 1) && !queue_len());
    queue_set(ids(1, 7), 1, QUEUE_NONE);
    queue_view(REPEAT_ALL, &v); CHECK(v.next == 7 && !v.ahead);
    queue_set(NULL, 5, QUEUE_NONE); CHECK(!queue_len());

    /* a song from the middle of an album: those before it stay before it */
    queue_set(ids(5, 300), 5, 302); CHECK(queue_pos() == 2 && queue_id(0) == 300 && queue_id(2) == 302);
    queue_view(REPEAT_OFF, &v); CHECK(v.next == 303 && v.ahead == 2);
    queue_set(ids(5, 300), 5, 999); CHECK(queue_pos() == 0);                      /* it is gone */
    queue_set(NULL, 0, 5);

    /* the file */
    const char *const p = "/tmp/td-queue-test", *const t2 = "/tmp/td-queue-test.tmp";
    uint32_t *a = ids(16600, 5), *b;
    CHECK(queue_save(p, a, 16600) && queue_load(p, &b) == 16600 && b[0] == 5 && b[16599] == 16604); free(b);
    CHECK(queue_save(p, a + 1, 3) && queue_load(p, &b) == 3 && b[0] == 6); free(b);        /* over the longer one */
    CHECK(!rename(p, t2) && queue_load(p, &b) == 3 && b[2] == 8); free(b);                 /* the power went */
    FILE *f = fopen(t2, "r+b"); fseek(f, 9, SEEK_SET); fputc(99, f); fclose(f); CHECK(!queue_load(p, &b) && !b);
    CHECK(queue_save(p, a, 3)); CHECK(!truncate(p, 18) && !queue_load(p, &b) && !b);
    CHECK(queue_save(p, NULL, 0) && !queue_load(p, &b) && access(p, F_OK) && access(t2, F_OK));
    CHECK(!queue_save("/nowhere/at/all", a, 3)); free(a);

    queue_set(ids(20, 1000), 20, QUEUE_NONE);
    pthread_t t[2];
    for (int i = 0; i < 2; i++) pthread_create(&t[i], NULL, reader, NULL);
    for (uint32_t i = 0; i < 30000; i++) {
        if (i % 5 == 0) queue_set(ids(1 + i % 20, 1000 * (1 + i % 9)), 1 + i % 20, 1000 * (1 + i % 9) + i % 25);
        else queue_go(i % 23);
    }
    s_stop = 1;
    for (int i = 0; i < 2; i++) pthread_join(t[i], NULL);
    queue_set(NULL, 0, QUEUE_NONE);
    puts("test_queue OK");
    return 0;
}
