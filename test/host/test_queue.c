/* The play queue: what comes next in every mode, then one task changing it while others read. */
#include "play/play_queue.h"
#include <pthread.h>
#include <stdio.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <stdatomic.h>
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

/* a source that is read again and again: lo … hi, then lo2 … hi2, without `skip` */
typedef struct { uint32_t lo, hi, lo2, hi2, skip; } span_t;
typedef struct { const span_t *s; uint32_t i; int part; } span_it_t;
static _Atomic int s_reads, s_rows;               /* readings begun; songs given */
static void *span_open(void *arg) { span_it_t *it = calloc(1, sizeof *it); it->s = arg; it->i = it->s->lo; s_reads++; return it; }
static bool span_next(void *p, uint32_t *id)
{
    span_it_t *it = p;
    for (;;) {
        if (!it->part && it->i >= it->s->hi) { it->part = 1; it->i = it->s->lo2; }
        if (it->part && it->i >= it->s->hi2) return false;
        *id = it->i++;
        if (*id != it->s->skip) { s_rows++; return true; }
    }
}
static void span_close(void *p) { free(p); }
static uint32_t place_of(void *arg, uint32_t id) { (void)arg; uint32_t h = (id + 1) * 2654435761u; h ^= h >> 15; h *= 2246822519u; return h ^ h >> 13; }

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
    CHECK(queue_len() == 5 && queue_pos() == 2 && queue_id(0) == 103 && queue_id(1) == 100 && queue_id(2) == 102 && queue_id(3) == 200 && queue_id(4) == 150);       /* the list is the order */
    CHECK(!queue_change((uint32_t[]){ 100, 200, 150 }, 3));                       /* the one that plays goes: it plays on, and then what was after it */
    CHECK(queue_len() == 3 && queue_pos() == 2 && queue_next(REPEAT_OFF, false) == 2 && queue_id(2) == 150);
    queue_view(REPEAT_OFF, &v); CHECK(v.next == 150 && v.ahead == 1 && queue_ahead(0, &at, &id) && id == 150 && at == 2);
    queue_go(2); CHECK(queue_change((uint32_t[]){ 100, 150 }, 2) && queue_len() == 2 && queue_pos() == 1 && queue_id(1) == 150);
    CHECK(!queue_change(NULL, 0) && !queue_len() && queue_next(REPEAT_ALL, true) == QUEUE_NONE);
    queue_set(NULL, 0, QUEUE_NONE); CHECK(queue_change((uint32_t[]){ 1 }, 1) && queue_len() == 1);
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

    /* shuffled: each song has a place of its own, so the others stay where they are when songs come and go. Nothing is kept but a few
     * rows: the songs are read again when others are needed */
    {
        span_t sp = { 0, 3000, 0, 0, UINT32_MAX };
        const queue_src_t src = { span_open, span_next, span_close, &sp };
        s_reads = 0;
        CHECK(queue_make(&src, place_of, NULL, 1234));
        CHECK(queue_len() == 3000 && queue_pos() == 0 && queue_id(0) == 1234 && s_reads <= 2);
        for (uint32_t i = 1; i < QUEUE_SHOWN; i++) CHECK(queue_id(i) != QUEUE_NONE);                /* what a screen shows is there */
        CHECK(queue_id(QUEUE_SHOWN) == QUEUE_NONE && !queue_ahead(QUEUE_SHOWN, &at, &id) && queue_ahead(QUEUE_SHOWN - 2, &at, &id));
        uint32_t *was = malloc(3200 * 4), last = 0, k = 0;
        for (uint32_t i = 0; i < 3000; i++) { was[i] = queue_fetch(i); CHECK(was[i] < 3000); if (i > 1) CHECK(place_of(NULL, was[i]) >= last); if (i) last = place_of(NULL, was[i]); }
        CHECK(was[1] != 0 || was[2] != 1);                                     /* it is shuffled */
        CHECK(s_reads < 2 + 3000 / QUEUE_SHOWN + 3);                           /* one reading for each screenful */
        CHECK(queue_fetch(3000) == QUEUE_NONE);
        for (uint32_t i = 2999; i > 2900; i--) CHECK(queue_fetch(i) == was[i]);          /* and backwards */
        s_reads = 0; queue_go(1500); CHECK(s_reads <= 4 && queue_pos() == 1500);         /* anywhere: by counting, not by going there */
        const uint32_t cur = queue_id(1500);
        CHECK(cur == was[1500] && queue_id(1501) == was[1501] && queue_id(1500 + QUEUE_SHOWN - 1) == was[1500 + QUEUE_SHOWN - 1]);
        /* a screen scrolled away from there: those rows are kept as well, and the ones the player needs stay */
        CHECK(queue_id(700) == QUEUE_NONE); s_reads = 0; queue_look(700, 16); CHECK(s_reads <= 4 && queue_id(700) == was[700] && queue_id(715) == was[715] && queue_id(699) == QUEUE_NONE && queue_id(716) == QUEUE_NONE);      /* the rows that show, and no others */
        CHECK(queue_id(1500) == cur && queue_id(1501) == was[1501] && queue_pos() == 1500);
        s_reads = 0; queue_look(700, 16); CHECK(!s_reads); queue_look(705, 7); CHECK(!s_reads); queue_look(2990, 16); CHECK(queue_id(2990) == was[2990] && queue_id(2999) == was[2999] && queue_id(700) == QUEUE_NONE && queue_id(3000) == QUEUE_NONE);
        queue_look(3, 0); CHECK(queue_id(0) == was[0] && queue_id(3) == was[3] && queue_id(20) == was[20]);
        sp.lo2 = 5000; sp.hi2 = 5200;                                          /* 200 more */
        CHECK(queue_again() && queue_len() == 3200 && queue_id(queue_pos()) == cur);
        const uint32_t pos = queue_pos();
        for (uint32_t i = 0; i < 3200; i++) { const uint32_t x = queue_fetch(i); if (x < 3000) CHECK(x == was[k++]); else CHECK(x >= 5000 && x < 5200); }
        CHECK(k == 3000 && queue_pos() == pos);                                /* the old ones in the order they had, the new ones among them */
        sp.hi2 = sp.lo2;
        CHECK(queue_again() && queue_len() == 3000 && queue_pos() == 1500 && queue_id(1500) == cur && queue_id(1501) == was[1501]);
        /* as they come nobody reads the tape to its end to count it: it is known as far as was read, and that there is more */
        s_rows = 0;
        CHECK(queue_order(NULL, NULL) && s_rows <= 2 * (int)(cur + QUEUE_SHOWN + 2) && !queue_whole() && queue_len() == cur + QUEUE_SHOWN + 1);
        { queue_view_t qv; queue_view(REPEAT_ALL, &qv); CHECK(!qv.whole && qv.ahead && qv.next == cur + 1); CHECK(!queue_ahead(QUEUE_SHOWN + 5, &at, &id)); }
        if (cur < 2000) { s_rows = 0; queue_look(cur + 400, 16); CHECK(s_rows <= (int)(cur + 400 + 16 + 2) && queue_id(cur + 400) == cur + 400 && !queue_whole() && queue_len() > cur + 400 && queue_len() < 3000); }
        CHECK(queue_fetch(2999) == 2999 && queue_whole() && queue_len() == 3000 && queue_fetch(3000) == QUEUE_NONE);     /* at the end it is known */
        CHECK(queue_again() && queue_id(cur) == cur);
        CHECK(queue_pos() == cur && queue_id(cur) == cur && queue_id(cur + 1) == cur + 1);     /* as they came, and the same song plays on */
        for (uint32_t i = 0; i < 3000; i += 7) CHECK(queue_fetch(i) == i);
        CHECK(queue_pos() == cur);
        CHECK(queue_order(place_of, NULL) && queue_pos() == 0 && queue_id(0) == cur);    /* shuffled again: it is at the top */
        const uint32_t then = queue_id(1);
        sp.skip = cur;                                                         /* the one that plays leaves: what was after it comes next */
        CHECK(!queue_again() && queue_len() == 2999 && queue_pos() == 0 && queue_next(REPEAT_OFF, false) == 0 && queue_fetch(0) == then);
        queue_go(0); CHECK(queue_again() && queue_pos() == 0 && queue_id(0) == then);
        free(was);
        queue_set(NULL, 0, QUEUE_NONE);
    }
    puts("test_queue OK");
    return 0;
}
