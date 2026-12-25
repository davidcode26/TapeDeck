/* The file of prints against a plain list: replaced songs, power cuts at any byte, damage, tidying; and how busy a card is:  test_prints DIR */
#include "lib/prints.h"
#include "lib/disk_use.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#define CHECK(x) do { if (!(x)) { fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #x); exit(1); } } while (0)

#define N 400
static uint8_t steps[PRINTS_LONG * PRINT_STEP], back[PRINTS_LONG * PRINT_STEP];
static uint32_t len[N + 1], seed[N + 1];
static char file[400];
static void fill(uint32_t s, uint32_t n) { for (uint32_t i = 0; i < n * PRINT_STEP; i++) { s = s * 1103515245u + 12345; steps[i] = (uint8_t)(s >> 16); } }
static uint64_t id(uint32_t k) { return (uint64_t)k * 0x9E3779B97F4A7C15ull; }
static void put(uint32_t k, uint32_t s, uint32_t n) { fill(s, n); CHECK(prints_add(id(k), n * 480, k > 1 ? id(k - 1) : 0, steps, (uint16_t)n)); seed[k] = s; len[k] = n; }
static bool good(uint32_t k)
{
    const uint32_t i = prints_find(id(k), len[k] * 480);
    print_info_t p;
    uint8_t w[PRINT_STEP];
    if (i == PRINTS_NONE || !prints_get(i, &p) || p.file != id(k) || p.steps != len[k] || p.twin != (k > 1 ? id(k - 1) : 0)) return false;
    fill(seed[k], len[k]);
    print_whole(steps, p.steps, w);
    if (memcmp(w, p.whole, sizeof w) || (p.steps && prints_read(i, 0, p.steps, back, true) != p.steps) || memcmp(back, steps, p.steps * PRINT_STEP)) return false;
    return !p.steps || (prints_read(i, p.steps - 1, 9, back, false) == 1 && !memcmp(back, steps + (p.steps - 1) * PRINT_STEP, PRINT_STEP));
}
static bool wanted(void *c, uint64_t f) { (void)c; for (uint32_t k = 1; k <= N; k++) if (id(k) == f) return k % 3 != 0; return false; }
static int left;
static bool tick(void *c) { (void)c; return left < 0 || left-- > 0; }

static void disk(void)
{
    disk_use_t d = { 0 };
    disk_use_now_t n;
    uint64_t t = 1000000000;
    /* in front 20 %, the background 30 %: 100 ms long each */
    for (int i = 0; i < 100; i++, t += 100000) { disk_use_did(&d, t, t + 20000, false, i & 1, 20480); disk_use_did(&d, t + 20000, t + 50000, true, false, 30720); }
    disk_use_now(&d, t, &n);
    CHECK(n.front == 20 && n.back == 30 && n.front_kb == 200 && n.back_kb == 300 && n.read_ms == 30 && n.write_ms == 20 && disk_use_free(&d, t));
    for (int i = 0; i < 100; i++, t += 100000) { disk_use_did(&d, t, t + 60000, false, true, 1); if (disk_use_free(&d, t)) disk_use_did(&d, t + 60000, t + 90000, true, false, 1); }
    disk_use_now(&d, t, &n);
    if (n.front != 60 || n.back > 14 || n.back < 3) { fprintf(stderr, "%d %% in front, %d %% behind\n", n.front, n.back); exit(1); }
    /* a write that takes a second is spread over the time it took, and forgotten later but for the record */
    disk_use_did(&d, t, t + 1000000, false, true, 1); disk_use_waited(&d, t + 1000000, 900000);
    disk_use_now(&d, t + 1000000, &n); CHECK(n.write_ms == 1000 && n.waited_ms == 900 && n.front > 60 && n.front <= 80);
    t += 60000000; disk_use_now(&d, t, &n); CHECK(!n.front && !n.back && !n.write_ms && n.write_most == 1000 && n.waited_most == 900 && disk_use_free(&d, t));
    for (int i = 0; i < 100; i++, t += 100000) disk_use_did(&d, t, t + 100000, false, false, 1);
    CHECK(disk_use_free(&d, t));                                        /* nothing for 3 s: one piece it may */
}

int many(const char *dir, uint32_t n);
int main(int argc, char **argv)
{
    if (argc == 3) return many(argv[1], (uint32_t)atoi(argv[2]));
    CHECK(argc == 2);
    srand(5);
    disk();
    snprintf(file, sizeof file, "%s/Tables/prints.tbl", argv[1]);
    CHECK(prints_open(argv[1]) && !prints_count());
    for (uint32_t k = 1; k <= N; k++) { put(k, k, k % 50 == 7 ? 0 : k == 9 ? PRINTS_LONG : 1 + (uint32_t)rand() % 500); if (k % 37 == 0) { CHECK(good(k) && good(1)); } if (k % 90 == 0) prints_rest(); }
    for (uint32_t k = 1; k <= N; k++) CHECK(good(k));
    CHECK(prints_find(id(5), 1) == PRINTS_NONE && prints_find(id(N + 5), 1) == PRINTS_NONE && !prints_add(id(1), 1, 0, steps, PRINTS_LONG + 1));
    put(5, 1234, 77); CHECK(good(5) && good(6) && prints_count() == N + 1);
    CHECK(prints_keep()); prints_close(); CHECK(!prints_count() && prints_open(argv[1]) && prints_count() == N + 1);
    for (uint32_t k = 1; k <= N; k++) CHECK(good(k));

    /* the power goes in the middle of a write: what is whole before that stays, and it goes on from there */
    struct stat st; CHECK(!stat(file, &st)); const off_t whole = st.st_size;
    for (int r = 0; r < 40; r++) {
        put(N, 900 + (uint32_t)r, 60); CHECK(prints_keep()); prints_close();
        const off_t cut = whole + rand() % (60 * PRINT_STEP + 56);
        CHECK(!truncate(file, cut) && prints_open(argv[1]) && prints_count() == N + 1);
        CHECK(good(1) && good(N - 1) && !good(N));
        put(N, 7, 30); CHECK(prints_keep() && good(N)); prints_close(); CHECK(prints_open(argv[1]) && good(N) && prints_count() == N + 2); prints_close();
        CHECK(!truncate(file, whole) && prints_open(argv[1]));
    }
    put(N, 7, 30);
    /* damage: a print that isn't what was written isn't read as a whole */
    CHECK(prints_keep()); prints_close();
    { FILE *f = fopen(file, "r+b"); CHECK(f); fseek(f, 4 + 64 + 20, SEEK_SET); fputc(0x5a ^ 0xff, f); fclose(f); }
    CHECK(prints_open(argv[1])); print_info_t p; CHECK(prints_get(0, &p) && !prints_read(0, 0, p.steps, back, true) && good(2));

    prints_close();

    /* the short list beside it: older than the prints, damaged, cut off, of other prints, or gone. It is made again */
    char list[420], some[420];
    snprintf(list, sizeof list, "%s/Tables/list.tbl", argv[1]); snprintf(some, sizeof some, "%s/list.old", argv[1]);
    CHECK(!stat(list, &st)); const off_t rows = st.st_size;
    CHECK(prints_open(argv[1])); const uint32_t count = prints_count(); prints_close(); CHECK(rows == 4 + 48 * (off_t)count);
    for (int r = 0; r < 60; r++) {
        if (r % 4 == 0) CHECK(!remove(list));
        else if (r % 4 == 1) CHECK(!truncate(list, rand() % rows));
        else { FILE *f = fopen(list, "r+b"); CHECK(f); const long at = rand() % rows; fseek(f, at, SEEK_SET); const int c = fgetc(f); fseek(f, at, SEEK_SET); fputc(c ^ (1 << rand() % 8), f); fclose(f); }
        CHECK(prints_open(argv[1]) && prints_count() == count);
        for (uint32_t k = 2; k <= N; k += 1 + (uint32_t)rand() % 9) CHECK(good(k));
        prints_close(); CHECK(!stat(list, &st) && st.st_size >= rows);
    }
    CHECK(prints_open(argv[1]));

    /* a third is gone; the power goes while the new file is written, and between taking the old one away and naming the new one */
    left = 100; prints_tidy(wanted, tick, NULL); CHECK(prints_count() > N && good(3));
    left = -1; const uint32_t age = prints_age(); prints_tidy(wanted, tick, NULL); CHECK(prints_age() != age && prints_count() < N);
    for (uint32_t k = 2; k <= N; k++) CHECK(good(k) == (k % 3 != 0));
    prints_tidy(wanted, tick, NULL); prints_close();
    char tmp[420]; snprintf(tmp, sizeof tmp, "%s.tmp", file); CHECK(access(tmp, F_OK) && !rename(file, tmp) && prints_open(argv[1]) && good(4) && good(N)); prints_close();
    { FILE *f = fopen(file, "wb"); CHECK(f); fputs("something else", f); fclose(f); }
    CHECK(prints_open(argv[1]) && !prints_count()); put(1, 1, 20); CHECK(good(1)); prints_close();
    puts("prints: OK");
    return 0;
}

/* So many songs: the memory and the time they take.  test_prints DIR songs */
#include <malloc/malloc.h>
#include <time.h>
static double ms(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (double)t.tv_sec * 1e3 + (double)t.tv_nsec / 1e6; }
static size_t heap(void) { malloc_statistics_t s; malloc_zone_statistics(NULL, &s); return s.size_in_use; }
static bool most(void *c, uint64_t f) { (void)c; return f % 3 != 0; }
int many(const char *dir, uint32_t n)
{
    const size_t h0 = heap();
    CHECK(prints_open(dir));
    double t = ms();
    for (uint32_t k = 1; k <= n; k++) { fill(k, 12); CHECK(prints_add(id(k), k, 0, steps, 12)); }
    CHECK(prints_keep()); printf("%u prints: added in %.0f ms", (unsigned)n, ms() - t);
    prints_close(); t = ms(); CHECK(prints_open(dir) && prints_count() == n); printf("; opened in %.0f ms", ms() - t);
    const size_t takes = heap() - h0;
    printf(", %.1f bytes of memory each", (double)takes / n); CHECK(takes < n * 10);
    print_info_t p;
    t = ms(); for (uint32_t k = 1; k <= n; k++) CHECK(prints_find(id(k), k) == k - 1); printf("; all found in %.0f ms", ms() - t);
    t = ms(); for (uint32_t k = 0; k < n; k++) CHECK(prints_get(k, &p) && p.ms == k + 1); printf(", gone through in %.0f ms", ms() - t);
    t = ms(); for (uint32_t k = n + 1; k <= 2 * n; k++) CHECK(prints_find(id(k), k) == PRINTS_NONE); printf("; as many others not found in %.0f ms", ms() - t);
    left = -1; uint32_t stay = 0; for (uint32_t k = 1; k <= n; k++) stay += id(k) % 3 != 0;
    t = ms(); prints_tidy(most, tick, NULL); CHECK(prints_count() == stay); printf("; a third left out in %.0f ms\n", ms() - t);
    for (uint32_t k = 1; k <= n; k += 7) CHECK((prints_find(id(k), k) != PRINTS_NONE) == (id(k) % 3 != 0));
    prints_close();
    return 0;
}
