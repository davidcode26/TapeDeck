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
#include <sys/wait.h>
#include <unistd.h>
#define OK(c) do { if (!(c)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); exit(1); } } while (0)

static int s_songs, s_read, s_opened, s_ready = 1, s_works = 1, s_left = -1; static uint32_t s_added;
static bool s_scanning;
static int s_lacks = -1;                     /* of a group: every seventh isn't on this device */
uint32_t library_next_file(uint32_t from, uint64_t *file, uint32_t *ms) { while (s_lacks >= 0 && from % 7 == (uint32_t)s_lacks) from++; if (from >= (uint32_t)s_songs) return LIB_NONE; *file = 1000 + from; *ms = 60000; return from; }
uint32_t library_files_between(uint32_t a, uint32_t b) { const uint32_t n = (uint32_t)s_songs; return (b < n ? b : n) - (a < n ? a : n); }
uint64_t library_song_key(uint32_t id) { return (1000 + (uint64_t)id) * 0x9e3779b97f4a7c15u; }
uint64_t library_song_now(uint64_t key) { return key; }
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
static int64_t s_now; int64_t esp_timer_get_time(void) { return s_now += 1000; }
static bool on(void *ctx) { (void)ctx; return s_left < 0 || s_left-- > 0; }
static int go(void) { int n = 0; while (listener_work(on, NULL)) OK(++n < 5000); return n; }
static uint32_t sad(void) { const int t = tags_find("Mood/Sad"); uint32_t n; free(fits_find(&t, 1, &n)); return n; }

/* Three devices listen at the same time, and what they have written is passed on now and then: hardly anything is listened to twice */
enum { DEVS = 3, GROUP = 1400 };
static void device(int d, int in, int out)
{
    alarm(120);                                              /* the test has failed elsewhere, and nobody writes any more */
    char p[40];
    snprintf(p, sizeof p, "dev-%d", d); OK(!mkdir(p, 0775) && !chdir(p)); mkdir(TD_ROOT, 0775); mkdir(TD_ROOT "/Tables", 0775);
    FILE *f = fopen(TD_ROOT "/device.txt", "wb"); OK(f); fprintf(f, "dev-%d\n", d); fclose(f);
    s_songs = GROUP; s_lacks = d;
    for (char c; read(in, &c, 1) == 1 && c;) {
        const int until = s_read + 10 + 8 * d;               /* one is faster than another. In a real library even less is done between two exchanges */
        s_now += 11 * 60 * 1000000ll; sounds_arrived();
        while (s_read < until && listener_work(on, NULL)) {}
        OK(write(out, &s_read, sizeof s_read) == sizeof s_read);
    }
    s_now += 11 * 60 * 1000000ll; sounds_arrived(); const int was = s_read; go();
    OK(s_read == was && fits_count() == sad() && fits_count() > GROUP * 6 / 7 * 9 / 10 - 5);        /* all of them are in its tables, whoever listened */
    exit(0);
}
static void group(void)
{
    int in[DEVS][2], out[DEVS][2], read_[DEVS] = { 0 }, sum = 0, before = -1, rounds = 0;
    pid_t pid[DEVS];
    for (int d = 0; d < DEVS; d++) { OK(!pipe(in[d]) && !pipe(out[d])); OK((pid[d] = fork()) >= 0); if (!pid[d]) device(d, in[d][0], out[d][1]); }
    for (; sum != before; rounds++) {
        before = sum; sum = 0;
        for (int d = 0; d < DEVS; d++) OK(write(in[d][1], "g", 1) == 1);
        for (int d = 0; d < DEVS; d++) { OK(read(out[d][0], &read_[d], sizeof *read_) == sizeof *read_); sum += read_[d]; }
        for (int a = 0; a < DEVS; a++) for (int b = 0; b < DEVS; b++) if (a != b) {
            char c[300]; snprintf(c, sizeof c, "mkdir -p dev-%d/%s/Sync/dev-%d && cp dev-%d/%s/Sync/dev-%d/sounds.rec dev-%d/%s/Sync/dev-%d/", b, TD_ROOT, a, a, TD_ROOT, a, b, TD_ROOT, a); OK(!system(c));
        }
    }
    int failed = 0; for (int i = 9; i < GROUP; i += 10) for (int d = 0; d < DEVS; d++) failed += i % 7 != d;        /* what one can't read, another one tries as well */
    const int twice = sum - failed - (GROUP - GROUP / 10);
    printf("three devices: %d + %d + %d songs in %d rounds, %d of %d listened to twice\n", read_[0], read_[1], read_[2], rounds, twice, GROUP);
    OK(twice >= 0 && twice < GROUP / 20);
    for (int d = 0; d < DEVS; d++) { int st; OK(write(in[d][1], "", 1) == 1); OK(waitpid(pid[d], &st, 0) == pid[d] && !st); }
}

int main(void)
{
    group();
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
    s_songs = 1301; s_works = 0; go(); go(); OK(s_read == was + 1241 && !listener_count(&done, &all) && sounds_open(TD_ROOT) && !sounds_has(library_song_key(1300), TAG_MODEL, NULL));
    printf("listener: OK\n"); return 0;
}
