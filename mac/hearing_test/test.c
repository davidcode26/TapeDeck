/* Songs are listened to with the model, as the workbench does it: test FILE ... Says for each what it took, its parts and the tags that fit it best.
 * With -o FOLDER the records are kept there, as 0.rec, 1.rec ... */
#include "lib/tags.h"
#include "songparts/record.h"
#include "work/hearing.h"
#include "work/render.h"
#include "esp_timer.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static bool on(void *ctx, uint32_t permille) { (void)ctx; (void)permille; return true; }
int main(int argc, char **argv)
{
    const char *to = NULL;
    int a = 1, bad = 0;
    if (argc > 2 && !strcmp(argv[1], "-o")) { to = argv[2]; a = 3; }
    if (!hearing_ready()) { printf("no model, or it may not work now: on battery, hot, or saving power\n"); return 2; }
    const songparts_model_t *m = hearing_open();
    if (!m) return 1;
    for (int k = 0; a < argc; a++, k++) {
        const int64_t t = esp_timer_get_time();
        songparts_t *s;
        const rn_result_t rc = render_sound(argv[a], &s, on, NULL);
        const int64_t u = esp_timer_get_time();
        size_t size = 0;
        uint8_t *rec = rc == RN_OK ? songparts_describe(s, m, &size) : NULL, row[TAGS];
        songparts_destroy(s);
        if (!rec || !songparts_record_ok(rec, size)) { printf("%d: FAIL, %d\n", k, rc); bad++; free(rec); continue; }
        const tag_facts_t none = { "", "", "" };
        const bool any = tags_of(&TAG_USUAL, rec, &none, row);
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
        free(rec);
    }
    hearing_close();
    printf(bad ? "%d of them FAILED\n" : "hearing: OK\n", bad);
    return bad != 0;
}
