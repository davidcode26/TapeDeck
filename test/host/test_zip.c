/* A zip that is sent while it is made: argv[1] the zip, then the files. Two of them are made to go away or to shrink by run.sh's own calls */
#include "lib/zip_out.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #x); exit(1); } } while (0)

static char **s_file;
static uint64_t s_sent, s_until = UINT64_MAX;
static bool path(void *ctx, uint32_t i, char *out, size_t cap) { (void)ctx; return snprintf(out, cap, "%s", s_file[i]) < (int)cap; }
static bool put(void *ctx, const void *d, size_t n) { s_sent += n; return s_sent <= s_until && fwrite(d, 1, n, ctx) == n; }

int main(int n, char **v)
{
    static char buf[16384];
    CHECK(n > 2);
    s_file = v + 2;
    zip_out_t *z = zip_plan((uint32_t)n - 2, path, NULL);
    CHECK(z);
    FILE *f = fopen(v[1], "wb");
    CHECK(f && zip_send(z, buf, sizeof buf, put, f) && !fclose(f));
    printf("zip: %u files, %llu bytes\n", (unsigned)zip_files(z), (unsigned long long)s_sent);
    CHECK(s_sent == zip_size(z));
    f = fopen("/dev/null", "wb"); s_until = s_sent / 2; s_sent = 0;                  /* whoever gets it hangs up */
    CHECK(f && !zip_send(z, buf, sizeof buf, put, f) && !fclose(f));
    zip_free(z);
    s_file = (char *[]){ "/nowhere/a.mp3", "" };
    CHECK(!zip_plan(2, path, NULL) && !zip_plan(0, path, NULL));
    return 0;
}
