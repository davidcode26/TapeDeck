/* Saved filters on three devices that pass their files on: saved, taken away, with clocks that are wrong, damaged */
#include "shape.h"
#include "lib/filters.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#define OK(c) do { if (!(c)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); exit(1); } } while (0)
static time_t s_now = 1800000000;
time_t test_time(time_t *t);
time_t test_time(time_t *t) { if (t) *t = s_now; return s_now; }
static char s_at[200];
static void on(int d) { char p[260]; snprintf(p, sizeof p, "%s/%d", s_at, d); filters_init(p); }
static bool is(const char *want)              /* "a, b": those are saved, in this order */
{
    char got[4000] = ""; int n; char (*l)[FILTERS_TEXT] = filters_all(&n); OK(l);
    for (int i = 0; i < n; i++) { if (i) strcat(got, ", "); strcat(got, l[i]); }
    free(l);
    if (strcmp(got, want)) printf("got \"%s\", not \"%s\"\n", got, want);
    return !strcmp(got, want);
}
static void sync_(int from, int to) { char c[900]; for (int d = 0; d < 3; d++) if (d != to) { snprintf(c, sizeof c, "mkdir -p '%s/%d/Sync/dev-%d' && cp '%s/%d/Sync/dev-%d/filters.tsv' '%s/%d/Sync/dev-%d/' 2>/dev/null", s_at, to, d, s_at, from, d, s_at, to, d); if (system(c)) {} } }
int main(int argc, char **argv)
{
    OK(argc == 2); snprintf(s_at, sizeof s_at, "%s", argv[1]);
    for (int d = 0; d < 3; d++) { char p[260]; snprintf(p, sizeof p, "%s/%d", s_at, d); mkdir(p, 0775); snprintf(p, sizeof p, "%s/%d/device.txt", s_at, d); FILE *f = fopen(p, "wb"); OK(f); fprintf(f, "dev-%d\n", d); fclose(f); }
    on(0); OK(is(""));
    OK(filters_save("Bells|Soundtrack") && filters_own() == 1); s_now++; OK(filters_save("Dark")); OK(is("Dark, Bells|Soundtrack"));
    OK(filters_save("Dark") && filters_own() == 2);                      /* it is already */
    OK(!filters_save("") && !filters_save("a\tb") && !filters_save("a\nb")); { char big[FILTERS_TEXT + 1]; memset(big, 'x', FILTERS_TEXT); big[FILTERS_TEXT] = 0; OK(!filters_save(big)); big[FILTERS_TEXT - 1] = 0; s_now++; OK(filters_save(big) && filters_drop(big)); }
    { char p[300]; snprintf(p, sizeof p, "%s/0/Sync/dev-0/filters.tsv", s_at); OK(SHAPE(p, "[0-9]+\t[-+]\t" SHAPE_TEXT)); }
    /* to a third one by way of the second, which was never near the first */
    sync_(0, 1); on(1); OK(is("Dark, Bells|Soundtrack")); sync_(1, 2); on(2); OK(is("Dark, Bells|Soundtrack"));
    /* its clock is a day behind: taking it away still counts, and saving it again */
    s_now -= 86400; OK(filters_drop("Dark") && is("Bells|Soundtrack")); sync_(2, 0); on(0); OK(is("Bells|Soundtrack")); OK(filters_save("Dark") && is("Dark, Bells|Soundtrack"));
    sync_(0, 2); on(2); OK(is("Dark, Bells|Soundtrack")); s_now += 86400;
    /* a line torn off, and rubbish */
    { char p[300]; snprintf(p, sizeof p, "%s/2/Sync/dev-2/filters.tsv", s_at); FILE *f = fopen(p, "ab"); OK(f); fputs("x\t+\tno\n9\t*\tno\n\t\t\n1800\t+\tto", f); fclose(f); }
    s_now += 9; OK(is("Dark, Bells|Soundtrack") && filters_save("Calm") && is("Calm, Dark, Bells|Soundtrack"));
    sync_(2, 1); on(1); OK(is("Calm, Dark, Bells|Soundtrack"));
    puts("saved filters: ok");
    return 0;
}
