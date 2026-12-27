/* The workbench listens to the songs (work/listener.c): each once, only when the model may work, stopped at any moment, with songs that can't be read, new
 * ones and a model that fails; and the tables follow. The model and the reading of files are pretended */
#include "lib/fits.h"
#include "lib/library.h"
#include "lib/sounds.h"
#include "lib/tags.h"
#include "songparts/record.h"
#include "work/hearing.h"
#include "work/listener.h"
#include "work/render.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#define OK(c) do { if (!(c)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); exit(1); } } while (0)

static int s_songs, s_read, s_opened, s_ready = 1, s_works = 1, s_left = -1; static uint32_t s_added;
static bool s_scanning;
uint32_t library_next_file(uint32_t from, uint64_t *file, uint32_t *ms) { if (from >= (uint32_t)s_songs) return LIB_NONE; *file = 1000 + from; *ms = 60000; return from; }
uint32_t library_files_between(uint32_t a, uint32_t b) { const uint32_t n = (uint32_t)s_songs; return (b < n ? b : n) - (a < n ? a : n); }
uint32_t library_of_file(uint64_t file) { return file >= 1000 && file < 1000 + (uint64_t)s_songs ? (uint32_t)(file - 1000) : LIB_NONE; }
const char *library_text(uint32_t id, lib_text_t what) { (void)id; (void)what; return ""; }
const char *library_path(uint32_t id, char *out) { snprintf(out, 256, "%u", (unsigned)id); return out; }
void library_status(lib_status_t *st) { *st = (lib_status_t){ .whole = true, .scanning = s_scanning, .added = s_added }; }
/* every tenth can't be read */
rn_result_t render_sound(const char *in, songparts_t **out, rn_tick_t tick, void *ctx)
{
    *out = NULL;
    for (int i = 0; i < 20; i++) if (!tick(ctx, 0)) return RN_STOPPED;
    s_read++;
    if (atoi(in) % 10 == 9) return RN_ERR_CODEC;
    *out = malloc(1);
    return RN_OK;
}
void songparts_destroy(songparts_t *s) { free(s); }
uint8_t *songparts_describe(songparts_t *s, const songparts_model_t *m, size_t *size)
{
    (void)s;
    static float x[SONGPARTS_SOUND]; float v[2];
    for (int i = 0; i < 5; i++) if (!m->hear(m->arg, x, v)) return NULL;
    for (int i = 0; i < SONGPARTS_SOUND; i++) x[i] = TAG_WAY[TAG_RULE[tags_find("Mood/Sad")].way][i];
    const songparts_part_t p = { .to = 60 };
    return songparts_record_make(m->version, &p, (int[]){ 0 }, 1, x, 1, size);
}
static bool hear(void *arg, const float *s, float *v) { (void)arg; (void)s; v[0] = 1; return s_works; }
bool hearing_ready(void) { return s_ready; }
const songparts_model_t *hearing_open(void) { static const songparts_model_t m = { .hear = hear, .dim = 2, .version = TAG_MODEL }; s_opened = 1; return &m; }
void hearing_close(void) { s_opened = 0; }
int64_t esp_timer_get_time(void) { static int64_t t; return t += 1000; }
static bool on(void *ctx) { (void)ctx; return s_left < 0 || s_left-- > 0; }
static int go(void) { int n = 0; while (listener_work(on, NULL)) OK(++n < 5000); return n; }
static uint32_t sad(void) { const int t = tags_find("Mood/Sad"); uint32_t n; free(fits_find(&t, 1, &n)); return n; }

int main(void)
{
    uint32_t done, all;
    mkdir(TD_ROOT, 0775); mkdir(TD_ROOT "/Tables", 0775);
    s_songs = 60; s_scanning = true; OK(!listener_work(on, NULL) && !listener_count(&done, &all)); s_scanning = false;
    s_ready = 0; OK(!go() && !s_read && !listener_count(&done, &all));                 /* on battery */
    s_ready = 1;
    /* a message comes: as often as it likes, nothing is lost and nothing counted twice */
    for (int k = 0; k < 40; k++) { s_left = k; listener_work(on, NULL); } s_left = -1;
    go(); OK(listener_count(&done, &all) && done == 60 && all == 60 && s_read >= 60 && !s_opened && fits_count() == 54 && sad() == 54);
    const int was = s_read; go(); go(); OK(s_read == was);                             /* each once */
    s_songs = 70; s_added = 10; s_ready = 0; go(); OK(s_read == was && fits_count() == 54); s_ready = 1; go(); OK(s_read == was + 10 && fits_count() == 63 && sad() == 63);
    s_songs = 1300; go(); OK(s_read == was + 1240 && fits_count() == 1170 && sounds_open(TD_ROOT) && sounds_count() == 1300); sounds_close();
    /* the model fails: it is left alone, and the song isn't written down as one without a sound */
    s_songs = 1301; s_works = 0; go(); go(); OK(s_read == was + 1241 && !listener_count(&done, &all) && sounds_open(TD_ROOT) && !sounds_has(2300, 60000, TAG_MODEL, NULL));
    printf("listener: OK\n"); return 0;
}
