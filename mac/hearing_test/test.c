/* Songs are listened to with the model, as the workbench does it: test FILE ... Says for each what it took, its parts and the tags that fit it best.
 * With -j they are listened to again, as many at a time as the app does it, and must sound the same. With -o FOLDER the records are kept there, as 0.rec, 1.rec ... */
#include "soundcategories/tags.h"
#include "songparts/record.h"
#include "work/hearing.h"
#include "work/render.h"
#include "esp_timer.h"
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static bool on(void *ctx, uint32_t permille) { (void)ctx; (void)permille; return true; }
/* several at a time */
static struct { char **in; uint8_t **rec; size_t *size; const songparts_model_t *m; int n; _Atomic int at, wrong; } s_j;
static void *worker(void *arg)
{
    for (int i; (i = s_j.at++) < s_j.n;) {
        songparts_t *s;
        size_t size = 0;
        const rn_result_t rc = render_sound(s_j.in[i], &s, NULL, on, NULL);
        uint8_t *rec = rc == RN_OK ? songparts_describe(s, s_j.m, &size) : NULL;
        songparts_destroy(s);
        if (!rec != !s_j.rec[i] || (rec && (size != s_j.size[i] || memcmp(rec, s_j.rec[i], size)))) { printf("%d: not the same\n", i); s_j.wrong++; }
        free(rec);
    }
    return arg;
}
int main(int argc, char **argv)
{
    const char *to = NULL;
    int a = 1, bad = 0;
    const bool many = argc > 2 && !strcmp(argv[1], "-j");
    if (many) { argc--; argv++; }
    if (argc > 2 && !strcmp(argv[1], "-o")) { to = argv[2]; a = 3; }
    if (!hearing_ready()) { printf("no model, or it may not work now: on battery, hot, or saving power\n"); return 2; }
    const songparts_model_t *m = hearing_open();
    if (!m) return 1;
    s_j.in = argv + a; s_j.m = m; s_j.n = argc - a; s_j.rec = calloc((size_t)argc, sizeof *s_j.rec); s_j.size = calloc((size_t)argc, sizeof *s_j.size);
    const int64_t t0 = esp_timer_get_time();
    for (int k = 0; a < argc; a++, k++) {
        const int64_t t = esp_timer_get_time();
        songparts_t *s;
        const rn_result_t rc = render_sound(argv[a], &s, NULL, on, NULL);
        const int64_t u = esp_timer_get_time();
        size_t size = 0;
        uint8_t *rec = rc == RN_OK ? songparts_describe(s, m, &size) : NULL, row[TAGS];
        songparts_destroy(s);
        if (!rec || !songparts_record_ok(rec, size)) { printf("%d: FAIL, %d\n", k, rc); bad++; free(rec); continue; }
        const tag_facts_t none = { "", "", "" };
        const bool any = tags_of(rec, &none, row);
        printf("%d: read in %d ms, heard in %d ms, %d parts, %d sounds, %d bytes:", k, (int)((u - t) / 1000), (int)((esp_timer_get_time() - u) / 1000), songparts_record_parts(rec),
               songparts_record_sounds(rec), (int)size);
        for (int i = 0; any && i < 4; i++) {
            int best = -1;
            for (int j = 0; j < TAGS; j++) if (row[j] >= TAG_FITS && (best < 0 || row[j] > row[best])) best = j;
            if (best < 0) break;
            printf(" %s", tags_path(best));
            row[best] = 0;
        }
        printf("\n");
        if (to) {
            char p[600];
            snprintf(p, sizeof p, "%s/%d.rec", to, k);
            FILE *f = fopen(p, "wb");
            if (!f || fwrite(rec, 1, size, f) != size) bad++;
            if (f) fclose(f);
        }
        s_j.rec[k] = rec;
        s_j.size[k] = size;
    }
    if (many) {
        const int64_t t1 = esp_timer_get_time();
        pthread_t th[HEARING_MOST];
        const int n = hearing_at_once();
        for (int i = 0; i < n; i++) pthread_create(&th[i], NULL, worker, NULL);
        for (int i = 0; i < n; i++) pthread_join(th[i], NULL);
        printf("%d songs: %d ms one by one, %d ms with %d at a time\n", s_j.n, (int)((t1 - t0) / 1000), (int)((esp_timer_get_time() - t1) / 1000), n);
        bad += s_j.wrong;
    }
    hearing_close();
    printf(bad ? "%d of them FAILED\n" : "hearing: OK\n", bad);
    return bad != 0;
}
