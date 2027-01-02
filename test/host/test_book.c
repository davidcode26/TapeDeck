/* A book (lib/book.h) against a plain list: replaced songs, power cuts at any byte, damage, tidying:  test_book DIR */
#include "lib/book.h"
#include <stdio.h>
#define SIZE 27
#define MOST 720
#define MAGIC 0x31424454u
static book_t *b;
static bool open_in(const char *dir) { char p[400]; snprintf(p, sizeof p, "%s/some", dir); return (b = book_open(p, MAGIC, SIZE, MOST)) != NULL; }
static void shut(void) { book_close(b); b = NULL; }
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#define CHECK(x) do { if (!(x)) { fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #x); exit(1); } } while (0)

#define N 400
static uint8_t steps[MOST * SIZE], back[MOST * SIZE];
static uint32_t len[N + 1], seed[N + 1];
static char file[400];
static void fill(uint32_t s, uint32_t n) { for (uint32_t i = 0; i < n * SIZE; i++) { s = s * 1103515245u + 12345; steps[i] = (uint8_t)(s >> 16); } }
static uint64_t id(uint32_t k) { return (uint64_t)k * 0x9E3779B97F4A7C15ull; }
static void put(uint32_t k, uint32_t s, uint32_t n) { fill(s, n); CHECK(book_add(b, id(k), n * 480, steps, n)); seed[k] = s; len[k] = n; }
static bool good(uint32_t k)
{
    const uint32_t i = book_find(b, id(k), len[k] * 480);
    book_song_t p;
    if (i == BOOK_NONE || !book_get(b, i, &p) || p.file != id(k) || p.n != len[k]) return false;
    fill(seed[k], len[k]);
    if ((p.n && book_read(b, i, 0, p.n, back, true) != p.n) || memcmp(back, steps, p.n * SIZE)) return false;
    return !p.n || (book_read(b, i, p.n - 1, 9, back, false) == 1 && !memcmp(back, steps + (p.n - 1) * SIZE, SIZE));
}
static bool is_wanted(uint64_t f) { for (uint32_t k = 1; k <= N; k++) if (id(k) == f) return k % 3 != 0; return false; }
static uint32_t s_asked;
static void wanted(void *c, const uint64_t *f, uint32_t n, bool *yes) { (void)c; s_asked += n; for (uint32_t i = 0; i < n; i++) { CHECK(!i || f[i] >= f[i - 1]); yes[i] = is_wanted(f[i]); } }
static int left;
static bool tick(void *c) { (void)c; return left < 0 || left-- > 0; }

int many(const char *dir, uint32_t n);
int main(int argc, char **argv)
{
    if (argc == 3) return many(argv[1], (uint32_t)atoi(argv[2]));
    CHECK(argc == 2);
    srand(5);
    snprintf(file, sizeof file, "%s/some.tbl", argv[1]);
    CHECK(open_in(argv[1]) && !book_count(b));
    for (uint32_t k = 1; k <= N; k++) { put(k, k, k % 50 == 7 ? 0 : k == 9 ? MOST : 1 + (uint32_t)rand() % 500); if (k % 37 == 0) { CHECK(good(k) && good(1)); } if (k % 90 == 0) book_rest(b); }
    for (uint32_t k = 1; k <= N; k++) CHECK(good(k));
    CHECK(book_find(b, id(5), 1) == BOOK_NONE && book_find(b, id(N + 5), 1) == BOOK_NONE && !book_add(b, id(1), 1, steps, MOST + 1));
    put(5, 1234, 77); CHECK(good(5) && good(6) && book_count(b) == N + 1);
    CHECK(book_keep(b)); shut(); CHECK(open_in(argv[1]) && book_count(b) == N + 1);
    for (uint32_t k = 1; k <= N; k++) CHECK(good(k));

    /* the power goes in the middle of a write: what is whole before that stays, and it goes on from there */
    struct stat st; CHECK(!stat(file, &st)); const off_t whole = st.st_size;
    for (int r = 0; r < 40; r++) {
        put(N, 900 + (uint32_t)r, 60); CHECK(book_keep(b)); shut();
        const off_t cut = whole + rand() % (60 * SIZE + 24);
        CHECK(!truncate(file, cut) && open_in(argv[1]) && book_count(b) == N + 1);
        CHECK(good(1) && good(N - 1) && !good(N));
        put(N, 7, 30); CHECK(book_keep(b) && good(N)); shut(); CHECK(open_in(argv[1]) && good(N) && book_count(b) == N + 2); shut();
        CHECK(!truncate(file, whole) && open_in(argv[1]));
    }
    put(N, 7, 30);
    /* damage: a print that isn't what was written isn't read as a whole */
    CHECK(book_keep(b)); shut();
    { FILE *f = fopen(file, "r+b"); CHECK(f); fseek(f, 4 + 32 + 20, SEEK_SET); fputc(0x5a ^ 0xff, f); fclose(f); }
    CHECK(open_in(argv[1])); book_song_t p; CHECK(book_get(b, 0, &p) && !book_read(b, 0, 0, p.n, back, true) && good(2));

    shut();

    /* the short list beside it: older than the prints, damaged, cut off, of other prints, or gone. It is made again */
    char list[420], some[420];
    snprintf(list, sizeof list, "%s/some.list", argv[1]); snprintf(some, sizeof some, "%s/list.old", argv[1]);
    CHECK(!stat(list, &st)); const off_t rows = st.st_size;
    CHECK(open_in(argv[1])); const uint32_t count = book_count(b); shut(); CHECK(rows == 4 + 24 * (off_t)count);
    for (int r = 0; r < 60; r++) {
        if (r % 4 == 0) CHECK(!remove(list));
        else if (r % 4 == 1) CHECK(!truncate(list, rand() % rows));
        else { FILE *f = fopen(list, "r+b"); CHECK(f); const long at = rand() % rows; fseek(f, at, SEEK_SET); const int c = fgetc(f); fseek(f, at, SEEK_SET); fputc(c ^ (1 << rand() % 8), f); fclose(f); }
        CHECK(open_in(argv[1]) && book_count(b) == count);
        for (uint32_t k = 2; k <= N; k += 1 + (uint32_t)rand() % 9) CHECK(good(k));
        shut(); CHECK(!stat(list, &st) && st.st_size >= rows);
    }
    CHECK(open_in(argv[1]));

    /* a third is gone; the power goes while the new file is written, and between taking the old one away and naming the new one */
    left = 100; book_tidy(b, wanted, tick, NULL); CHECK(book_count(b) > N && good(3));
    left = -1; const uint32_t age = book_age(b); book_tidy(b, wanted, tick, NULL); CHECK(book_age(b) != age && book_count(b) < N);
    for (uint32_t k = 2; k <= N; k++) CHECK(good(k) == (k % 3 != 0));
    book_tidy(b, wanted, tick, NULL); shut();
    char tmp[420]; snprintf(tmp, sizeof tmp, "%.*s.tmp", (int)strlen(file) - 4, file); CHECK(access(tmp, F_OK) && !rename(file, tmp) && open_in(argv[1]) && good(4) && good(N)); shut();
    { FILE *f = fopen(file, "wb"); CHECK(f); fputs("something else", f); fclose(f); }
    CHECK(open_in(argv[1]) && !book_count(b)); put(1, 1, 20); CHECK(good(1)); shut();
    puts("book: OK");
    return 0;
}

/* So many songs: the memory and the time they take.  test_book DIR songs */
#include "heap.h"
#include <time.h>
static double ms(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (double)t.tv_sec * 1e3 + (double)t.tv_nsec / 1e6; }
static size_t heap(void) { return heap_in_use(); }
static void most(void *c, const uint64_t *f, uint32_t n, bool *yes) { (void)c; s_asked += n; for (uint32_t i = 0; i < n; i++) { CHECK(!i || f[i] >= f[i - 1]); yes[i] = f[i] % 3 != 0; } }
static void nearly_all(void *c, const uint64_t *f, uint32_t n, bool *yes) { (void)c; s_asked += n; for (uint32_t i = 0; i < n; i++) yes[i] = f[i] % 10 != 0; }
int many(const char *dir, uint32_t n)
{
    const size_t h0 = heap();
    CHECK(open_in(dir));
    double t = ms();
    for (uint32_t k = 1; k <= n; k++) { fill(k, 12); CHECK(book_add(b, id(k), k, steps, 12)); }
    CHECK(book_keep(b)); printf("%u songs: added in %.0f ms", (unsigned)n, ms() - t);
    shut(); t = ms(); CHECK(open_in(dir) && book_count(b) == n); printf("; opened in %.0f ms", ms() - t);
    const size_t takes = heap() - h0;
    printf(", %.1f bytes of memory each", (double)takes / n); CHECK(takes < n * 10);
    book_song_t p;
    t = ms(); for (uint32_t k = 1; k <= n; k++) CHECK(book_find(b, id(k), k) == k - 1); printf("; all found in %.0f ms", ms() - t);
    t = ms(); for (uint32_t k = 0; k < n; k++) CHECK(book_get(b, k, &p) && p.ms == k + 1); printf(", gone through in %.0f ms", ms() - t);
    t = ms(); for (uint32_t k = n + 1; k <= 2 * n; k++) CHECK(book_find(b, id(k), k) == BOOK_NONE); printf("; as many others not found in %.0f ms", ms() - t);
    /* a tenth gone isn't worth it: that is seen from a few */
    left = -1; s_asked = 0; t = ms(); book_tidy(b, nearly_all, tick, NULL); CHECK(book_count(b) == n && s_asked < 2100); printf("; %u asked for, and nothing to do, in %.0f ms", (unsigned)s_asked, ms() - t);
    uint32_t stay = 0; for (uint32_t k = 1; k <= n; k++) stay += id(k) % 3 != 0;
    t = ms(); book_tidy(b, most, tick, NULL); CHECK(book_count(b) == stay); printf("; a third left out in %.0f ms\n", ms() - t);
    for (uint32_t k = 1; k <= n; k += 7) CHECK((book_find(b, id(k), k) != BOOK_NONE) == (id(k) % 3 != 0));
    shut();
    return 0;
}
