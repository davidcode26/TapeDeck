/* A large MP3 collection:  test_big DIR   (made by make_big.py: 400 artists x 5 albums x 10 songs) */
#include "lib/library.h"
#include "songs_files.h"
#include <malloc/malloc.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #x); exit(1); } } while (0)
static double now(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1e3 + t.tv_nsec / 1e6; }
static size_t heap(void) { malloc_statistics_t s; malloc_zone_statistics(NULL, &s); return s.size_in_use; }

static int up(const void *a, const void *b) { const uint64_t x = *(const uint64_t *)a, y = *(const uint64_t *)b; return x < y ? -1 : x > y; }

int main(int argc, char **argv)
{
    if (argc != 2) return 2;
    char lib[400], idx[400];
    snprintf(lib, sizeof lib, "%s/Library", argv[1]);
    snprintf(idx, sizeof idx, "%s/index.bin", argv[1]);
    songs_forget(idx);
    size_t h0 = heap();
    double t0 = now();
    CHECK(library_init_at(lib, idx) == 0 && library_count() == 20000 && library_probe_count() == 20000);
    double t1 = now();
    printf("first scan %.0f ms, %.0f bytes of memory a song\n", t1 - t0, (double)(heap() - h0) / 20000);
    lib_status_t st;
    library_status(&st);
    const uint64_t bytes = st.bytes;
    CHECK(st.whole && bytes > 20000 * 2600ull);
    t0 = now();
    CHECK(library_init_at(lib, idx) == 0 && library_count() == 20000 && library_probe_count() == 0);
    library_status(&st);
    CHECK(st.bytes == bytes);                     /* also when none had to be read */
    printf("next start %.0f ms (index + looking at every folder)\n", now() - t0);
    CHECK((heap() - h0) / 20000 < 235);           /* with 64-bit pointers; less on the board */

    lib_shelf_t s, in;
    static const char *const nm[] = { "artists", "albums", "genres", "songs" };
    static const uint32_t want[] = { 400, 2000, 8, 20000 };
    for (int by = 0; by < 4; by++) {
        t0 = now();
        CHECK(library_shelf((lib_by_t)by, NULL, 0, &s));
        printf("%s: %u on the shelf in %.1f ms\n", nm[by], s.ng, now() - t0);
        CHECK(s.ng == want[by] && s.n == 20000);
        uint32_t total = 0, n;
        uint8_t *seen = calloc(20000, 1);
        for (uint32_t i = 0; i < s.ng; i++) {
            const uint32_t *ids = library_shelf_songs(&s, i, &n);
            total += n;
            for (uint32_t k = 0; k < n; k++) CHECK(ids[k] < 20000 && !seen[ids[k]]++);
            if (i) CHECK(strcasecmp(library_shelf_name(&s, i - 1, LIB_ROOM), library_shelf_name(&s, i, LIB_ROOM)) <= 0);
        }
        CHECK(total == 20000);
        free(seen);
        library_shelf_free(&s);
    }
    /* whose files these are: all at once as one by one, also those that are nobody's */
    {
        uint64_t *f = malloc(20100 * sizeof *f);
        uint32_t *id = malloc(20100 * sizeof *id);
        for (uint32_t i = 0; i < 20000; i++) f[i] = library_file_key(i);
        for (uint32_t i = 20000; i < 20100; i++) f[i] = i < 20050 ? f[i - 20000] : i * 0x9e3779b97f4a7c15ull;
        qsort(f, 20100, sizeof *f, up);
        t0 = now(); library_of_files(f, 20100, id);
        printf("whose files: %.1f ms\n", now() - t0);
        uint32_t none = 0;
        for (uint32_t i = 0; i < 20100; i++) { CHECK(id[i] == library_of_file(f[i])); none += id[i] == LIB_NONE; }
        CHECK(none == 50);
        free(f);
        free(id);
    }
    /* one genre opened into albums, one album in track order */
    CHECK(library_shelf(LIB_BY_GENRE, NULL, 0, &s));
    uint32_t n, k;
    const uint32_t *ids = library_shelf_songs(&s, 3, &n);
    CHECK(library_shelf(LIB_BY_ALBUM, ids, n, &in) && in.n == n && in.ng == n / 10);
    ids = library_shelf_songs(&in, 7, &k);
    CHECK(k == 10);
    for (uint32_t i = 0; i < k; i++) { lib_track_t t; CHECK(library_get(ids[i], &t) && t.track_no == i + 1); }
    library_shelf_free(&in);
    library_shelf_free(&s);

    uint32_t *q = malloc(20000 * 4);
    t0 = now();
    CHECK(library_queue(q, 20000, true, 5, 123) == 20000 && q[0] == 123);
    printf("shuffled all in %.1f ms\n", now() - t0);
    /* shuffle, with every other song heard, higher ids later: unheard ones first, the latest far back */
    char *paths = malloc(20000 * 256);
    for (uint32_t i = 0; i < 20000; i++) { lib_track_t t; CHECK(library_get(i, &t)); snprintf(paths + i * 256, 256, "%s", t.path); }
    for (uint32_t i = 0; i < 20000; i += 2) library_heard(paths + i * 256, "", "", "", 1000 + i);
    t0 = now();
    CHECK(library_queue(q, 20000, true, 9, LIB_NONE) == 20000);
    printf("and by when they were heard in %.1f ms\n", now() - t0);
    uint32_t early = 0, sum[4] = { 0 }, cnt[4] = { 0 }, first = 20000;
    uint8_t *once = calloc(20000, 1);
    for (uint32_t i = 0; i < 20000; i++) {
        CHECK(!once[q[i]]++);
        if (i < 5000 && q[i] % 2 == 0) early++;
        if (q[i] % 2 == 0) { sum[q[i] / 5000] += i; cnt[q[i] / 5000]++; if (q[i] >= 19900 && i < first) first = i; }
    }
    printf("heard songs among the first 5000: %u; mean place by age:", early);
    for (int i = 0; i < 4; i++) printf(" %u", sum[i] / cnt[i]);
    printf("; first of the latest 50 at %u\n", first);
    CHECK(early == 0 && first > 10000);
    for (int i = 0; i < 3; i++) CHECK(sum[i] / cnt[i] < sum[i + 1] / cnt[i + 1]);
    /* everything heard, one just now: a small list keeps it back too, whatever the seed */
    for (uint32_t i = 1; i < 20000; i += 2) library_heard(paths + i * 256, "", "", "", 500 + i);
    library_heard(paths + 40 * 256, "", "", "", 0);
    uint32_t firsts = 0;
    for (uint32_t s = 1; s <= 200; s++) {
        for (uint32_t i = 0; i < 80; i++) q[i] = i;
        CHECK(library_arrange(q, 80, true, s, LIB_NONE) == 80);
        for (uint32_t i = 0; i < 40; i++) CHECK(q[i] != 40);
        firsts |= 1u << q[0] % 32;
    }
    CHECK(__builtin_popcount(firsts) > 8);          /* and it is still a shuffle */
    library_unheard();
    library_heard_done();
    CHECK(library_arrange(q, 80, true, 3, 17) == 80 && q[0] == 17);
    free(once);
    free(paths);
    free(q);
    puts("test_big OK");
    return 0;
}
