/* The files of small prints: any song in any order, cut off at any byte, damaged, and after the prints have changed:  test_roughs DIR */
#include "lib/prints.h"
#define AUDIOPRINTS_OLD_PRINTS                /* still in use here, knowingly: audioprints/old.h */
#include "audioprints/rough.h"
#include "lib/roughs.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#define CHECK(x) do { if (!(x)) { fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #x); exit(1); } } while (0)

static uint8_t steps[PRINTS_LONG * PRINT_STEP], rough[ROUGHS_LONGEST];
static uint64_t id(uint32_t k) { return (uint64_t)(k + 1) * 0x9E3779B97F4A7C15ull; }
static uint32_t rnd(void) { static uint32_t s = 5; return (s = s * 1664525u + 1013904223u) >> 8; }
static int fill(uint32_t k, uint32_t kind)                    /* now and then none, or a very long one */
{
    const int n = k % 17 == 3 ? 0 : k % 50 == 7 ? PRINTS_LONG : 300 + (int)(k * 37 % 500);
    uint32_t s = k * 7919 + kind;
    for (int i = 0; i < n * PRINT_STEP; i++) { s = s * 1103515245u + 12345; steps[i] = (uint8_t)(s >> 16); }
    return n;
}
static void put(uint32_t k, uint32_t kind) { const int n = fill(k, kind); CHECK(prints_add(id(k), 1000 + kind, 0, steps, (uint16_t)n)); }
static char path[2][300];
static void one(uint32_t i)                                   /* both are what its print gives */
{
    print_info_t p;
    int n = 0, k = 0;
    if (!prints_get(i, &p)) return;
    const uint8_t *t = roughs_thin(i, &n);
    CHECK(!t == !p.steps);
    if (!t) { CHECK(!roughs_get(i, &k)); return; }
    CHECK(n == p.steps && roughs_near(i) && prints_read(i, 0, n, steps, true) == n);
    rough_make(steps, n, rough);
    for (int s = 0; s < n / 2; s++) CHECK(t[s] == rough[s * 3]);
    const uint8_t *r = roughs_get(i, &k);
    CHECK(r && k == n && !memcmp(r, rough, (size_t)ROUGH_LEN(n)));
}
static void good(void) { for (uint32_t i = 0; i < roughs_count(); i++) one(i); }      /* those there are, are right */
static void rest_of_them(void)
{
    for (uint32_t i = roughs_count(); i < prints_count(); i++) {
        print_info_t p;
        const bool is = prints_get(i, &p) && p.steps;
        if (is) CHECK(prints_read(i, 0, p.steps, steps, false) == p.steps);
        CHECK(!roughs_add(i + 1, steps, 1) && roughs_add(i, is ? steps : NULL, p.steps));
        if (i % 90 == 0) { roughs_rest(); good(); }
    }
    roughs_rest();
    CHECK(roughs_count() == prints_count());
}
static bool third(void *c, uint64_t f) { (void)c; for (uint32_t k = 0; k < 300; k += 3) if (id(k) == f) return false; return true; }
static bool tick(void *c) { (void)c; return true; }

int main(int argc, char **argv)
{
    CHECK(argc == 2);
    CHECK(roughs_count() == 0);                               /* nothing is open */
    roughs_forget();
    for (int f = 0; f < 2; f++) snprintf(path[f], sizeof path[f], "%s/Tables/%s.tbl", argv[1], f ? "rough" : "thin");
    CHECK(prints_open(argv[1]) && roughs_count() == 0);
    for (uint32_t k = 0; k < 300; k++) put(k, 0);
    rest_of_them(); good();
    roughs_forget(); CHECK(roughs_count() == 300); good();
    for (int i = 0; i < 1000; i++) one(rnd() % 300);           /* any order */
    /* a song is replaced, more come: the ones before them stay as they are */
    put(5, 1); put(300, 0); CHECK(roughs_count() == 300); rest_of_them(); good(); CHECK(roughs_count() == 302);
    roughs_forget(); CHECK(roughs_count() == 302); good();
    /* the power goes, or a file is damaged, anywhere. What isn't right is made again */
    struct stat st;
    for (int i = 0; i < 60; i++) {
        const char *p = path[i & 1];
        roughs_rest(); roughs_forget(); CHECK(!stat(p, &st) && st.st_size > 60000);
        const off_t size = st.st_size;
        const uint32_t at = i < 4 ? 0 : i < 8 ? 4 + (uint32_t)i % 4 : rnd() % (uint32_t)size;
        if (i % 3 == 0) CHECK(!truncate(p, at));
        else if (i % 3 == 1) CHECK(!unlink(p));
        else {
            /* in the heads and checks only: a wrong bit in a print does no harm, and nobody looks for it */
            const uint32_t first = i < 4 ? 0 : 4;
            FILE *f = fopen(p, "r+b"); CHECK(f);
            fseek(f, first + (i & 1 ? i % 4 : i % 20), SEEK_SET); const int c = fgetc(f);
            fseek(f, first + (i & 1 ? i % 4 : i % 20), SEEK_SET); fputc(c ^ 1 << i % 8, f); fclose(f);
        }
        const uint32_t n = roughs_count();
        int k;
        CHECK(n < 302 || (i % 3 == 2 && (i & 1)));             /* a wrong check in rough.tbl shows when that song is read */
        if (n == 302) { CHECK(!roughs_get(0, &k) && roughs_count() == 0); }
        good(); rest_of_them(); good();
        roughs_forget(); CHECK(roughs_count() == 302); good();  /* as the next start finds them */
    }
    /* the prints get other numbers */
    prints_tidy(third, tick, NULL); CHECK(prints_count() == 201 && roughs_count() < 201); rest_of_them(); good(); CHECK(roughs_count() == 201);
    /* one of them can't be written: nothing breaks */
    for (int f = 0; f < 2; f++) {
        roughs_forget(); CHECK(!unlink(path[f]) && !mkdir(path[f], 0700));
        CHECK(roughs_count() == 0 && !roughs_add(0, steps, 0)); roughs_rest(); CHECK(!rmdir(path[f]));
        roughs_forget(); rest_of_them(); good();
    }
    prints_close(); CHECK(roughs_count() == 0);
    roughs_forget();
    puts("roughs: OK");
    return 0;
}
