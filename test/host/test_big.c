/* A large MP3 collection:  test_big DIR   (made by make_big.py: 400 artists x 5 albums x 10 songs) */
#include "lib/library.h"
#include <malloc/malloc.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #x); exit(1); } } while (0)
static double now(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1e3 + t.tv_nsec / 1e6; }
static size_t heap(void) { malloc_statistics_t s; malloc_zone_statistics(NULL, &s); return s.size_in_use; }

int main(int argc, char **argv)
{
    if (argc != 2) return 2;
    char lib[400], idx[400];
    snprintf(lib, sizeof lib, "%s/Library", argv[1]);
    snprintf(idx, sizeof idx, "%s/index.bin", argv[1]);
    remove(idx);
    size_t h0 = heap();
    double t0 = now();
    CHECK(library_init_at(lib, idx) == 0 && library_count() == 20000 && library_probe_count() == 20000);
    double t1 = now();
    printf("first scan %.0f ms, %.0f bytes of memory a song\n", t1 - t0, (double)(heap() - h0) / 20000);
    t0 = now();
    CHECK(library_init_at(lib, idx) == 0 && library_count() == 20000 && library_probe_count() == 0);
    printf("next start %.0f ms (index + looking at every folder)\n", now() - t0);
    CHECK((heap() - h0) / 20000 < 260);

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
            if (i) CHECK(strcasecmp(library_shelf_name(&s, i - 1), library_shelf_name(&s, i)) <= 0);
        }
        CHECK(total == 20000);
        free(seen);
        library_shelf_free(&s);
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
    free(q);
    puts("test_big OK");
    return 0;
}
