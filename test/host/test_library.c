/* Host test for src/lib/library.c:  test_library OUT_DIR */
#include "lib/library.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #x); exit(1); } } while (0)

static void cp(const char *from, const char *to)
{
    char cmd[1200];
    snprintf(cmd, sizeof cmd, "mkdir -p \"$(dirname '%s')\" && cp '%s' '%s'", to, from, to);
    CHECK(system(cmd) == 0);
}

int main(int argc, char **argv)
{
    if (argc != 2) return 2;
    const char *out = argv[1];
    char lib[400], idx[400], a[600], b[600];
    snprintf(lib, sizeof lib, "%s/libtest/Library", out);
    snprintf(idx, sizeof idx, "%s/libtest/index.bin", out);
    snprintf(a, sizeof a, "rm -rf '%s/libtest'", out);
    CHECK(system(a) == 0);

    /* three tagged files + one untagged Apple file + a non-audio file */
    snprintf(a, sizeof a, "%s/full.m4a", out);  snprintf(b, sizeof b, "%s/The Dial Tones/FM Summer/03 Midnight Static.m4a", lib); cp(a, b);
    snprintf(a, sizeof a, "%s/full.opus", out); snprintf(b, sizeof b, "%s/The Dial Tones/Late Night FM/03 Radio Song.opus", lib); cp(a, b);
    snprintf(a, sizeof a, "%s/crash.opus", out); snprintf(b, sizeof b, "%s/Abba Tribute/Tape 07/Recovered.opus", lib); cp(a, b);
    snprintf(a, sizeof a, "%s/ref.m4a", out);   snprintf(b, sizeof b, "%s/Unknown Artist/Tape 07/Track 01.m4a", lib); cp(a, b);
    snprintf(a, sizeof a, "%s/cover.jpg", out); snprintf(b, sizeof b, "%s/The Dial Tones/FM Summer/cover.jpg", lib); cp(a, b);

    CHECK(library_init_at(lib, idx) == 0);
    CHECK(library_count() == 4 && library_probe_count() == 4);

    lib_track_t t;
    const char *want[] = { "Midnight Static", "Radio Song", "Radio Song", "Track 01" };
    for (uint32_t i = 0; i < 4; i++) {
        CHECK(library_at(i, &t));
        printf("  %u. %-16s | %-14s | %-13s | #%u %u ms %s%s%s\n", i, t.title, t.artist, t.album, t.track_no,
               t.duration_ms, t.format == 1 ? "m4a" : "opus", t.has_art ? " art" : "", t.partial ? " partial" : "");
        CHECK(!strcmp(t.title, want[i]));      /* tags win over folders; "The Dial Tones" sorts as "Dial" < "Unknown" */
    }
    CHECK(!library_at(4, &t));

    /* second boot: everything comes from the index */
    CHECK(library_init_at(lib, idx) == 0);
    CHECK(library_count() == 4 && library_probe_count() == 0);
    CHECK(library_at(0, &t) && !strcmp(t.album, "FM Summer") && t.has_art && t.track_total == 11);
    CHECK(library_at(1, &t) && t.partial && strstr(t.path, "Recovered"));   /* same tags: ordered by path */

    /* a new recording arrives */
    snprintf(a, sizeof a, "%s/full.m4a", out); snprintf(b, sizeof b, "%s/Blondie/Parallel/01 Hanging.m4a", lib); cp(a, b);
    uint32_t id = library_add(b);
    CHECK(id != LIB_NONE && library_count() == 5 && library_pos_of(id) == 0);   /* same tags as track 0, its path sorts first */
    CHECK(library_add(b) == id && library_count() == 5);                        /* no duplicates */
    CHECK(library_init_at(lib, idx) == 0 && library_count() == 5 && library_probe_count() == 0);

    /* queues */
    uint32_t q[8], n;
    CHECK(library_at(2, &t));
    uint32_t start = t.id;
    n = library_queue(q, 8, false, 0, start);
    CHECK(n == 5 && q[0] == start);
    for (uint32_t i = 0; i < n; i++) { lib_track_t u; CHECK(library_get(q[i], &u)); CHECK(library_pos_of(q[i]) == (2 + i) % 5); }
    n = library_queue(q, 8, true, 1234, start);
    CHECK(n == 5 && q[0] == start);
    uint32_t seen = 0;
    for (uint32_t i = 0; i < n; i++) seen |= 1u << q[i];
    CHECK(seen == 0x1F);                       /* a permutation */
    uint32_t q2[8];
    library_queue(q2, 8, true, 1234, start);
    CHECK(!memcmp(q, q2, sizeof(uint32_t) * 5));   /* same seed, same order */

    /* genres: tagged files are "Synthpop"; untagged ones group last as "" */
    lib_genre_t g[8];
    uint32_t ng = library_genres(g, 8), sum = 0;
    CHECK(ng >= 1 && ng <= 2);
    for (uint32_t i = 0; i < ng; i++) { sum += g[i].count; printf("  genre \"%s\" x%u\n", g[i].name, (unsigned)g[i].count); }
    CHECK(sum == 5);
    CHECK(!strcmp(g[0].name, "Synthpop"));
    if (ng == 2) CHECK(g[1].name[0] == 0);
    n = library_queue_genre(q, 8, " synthpop ", false, 0, LIB_NONE);   /* trimmed, any case */
    CHECK(n == g[0].count);
    for (uint32_t i = 0; i < n; i++) { lib_track_t u; CHECK(library_get(q[i], &u) && !strcasecmp(u.genre, "Synthpop")); }
    n = library_queue_genre(q, 8, "", true, 7, LIB_NONE);
    CHECK(n == (ng == 2 ? g[1].count : 0));
    CHECK(library_queue_genre(q, 8, "Polka", false, 0, LIB_NONE) == 0);
    const char *two[] = { "SYNTHPOP", "" };                              /* several genres at once */
    CHECK(library_queue_genres(q, 8, two, ng, true, 99, LIB_NONE) == 5);
    const char *odd[] = { "Polka", "synthpop" };
    CHECK(library_queue_genres(q, 8, odd, 2, false, 0, LIB_NONE) == g[0].count);
    puts("test_library OK");
    return 0;
}
