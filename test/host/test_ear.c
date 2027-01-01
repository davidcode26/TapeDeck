/* A room with music, and the deck in it: the real audio/ear.c, slices and search. Time goes by the sound: 1 s of it takes 10 ms or so. */
#include "fake.h"
#include "app/app_events.h"
#include "app/app_state.h"
#include "app/power.h"
#include "audio/ear.h"
#include "audio/mic.h"
#include "audioprints/slices.h"
#include "lib/history.h"
#include "lib/library.h"
#include "lib/slicebook.h"
#include "soundkit/resample.h"
#include <math.h>
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); _exit(1); } } while (0)

#define SONGS 12
#define SECS  120

/* ---- the rest of the deck ---- */
static _Atomic deck_state_t s_deck = DECK_STOPPED; deck_state_t app_state_get(void) { return s_deck; }
/* the clock goes by the sound, too, so that the ear's "then" and the song's place are about the same moment */
static _Atomic int64_t s_clock = 1000000; int64_t esp_timer_get_time(void) { return s_clock; }
static _Atomic int s_work; static _Atomic bool s_rest; void power_work(bool on) { if (on) while (s_rest) usleep(1000); s_work += on ? 1 : -1; } bool power_rest(void) { return s_rest; }
static _Atomic bool s_sounds; bool spk_out_running(void) { return s_sounds; }
static uint32_t of(uint64_t f) { return (uint32_t)f - 1 == 10 ? 11 : (uint32_t)f - 1; }
/* as the real one, it waits for what is being given to the ear */
static pthread_mutex_t s_giving = PTHREAD_MUTEX_INITIALIZER;
static _Atomic(mic_tap_t) s_tap; esp_err_t mic_ear(mic_tap_t t) { pthread_mutex_lock(&s_giving); s_tap = t; pthread_mutex_unlock(&s_giving); return ESP_OK; }
static void give(const int16_t *pcm, size_t n) { pthread_mutex_lock(&s_giving); const mic_tap_t t = s_tap; if (t) t(pcm, n); pthread_mutex_unlock(&s_giving); }
 bool mic_ear_on(void) { return s_tap != NULL; }
uint32_t mic_late_ms(void) { return 0; }
bool library_one_song(uint64_t a, uint64_t b);
static _Atomic uint32_t s_at, s_fed; static _Atomic int s_off; static _Atomic int s_ats; static _Atomic uint32_t s_shown = LIB_NONE; static _Atomic int s_told; static _Atomic uint32_t s_told_id;
/* how much of the song was fed at which moment */
static struct { uint32_t when, fed; } s_then[4096]; static _Atomic uint32_t s_thens;
static void feeds(uint32_t ms) { s_clock += 20000; s_fed = ms; s_then[s_thens % 4096].fed = ms; s_then[s_thens % 4096].when = (uint32_t)(esp_timer_get_time() / 1000); s_thens++; }
static uint32_t fed_by(uint32_t when) { for (uint32_t i = s_thens, n = 0; i && n < 4000; n++) if ((int32_t)(s_then[--i % 4096].when - when) <= 0) return s_then[i % 4096].fed; return 0; }
static _Atomic bool s_is;                               /* music is on, not only noise */
static td_nearby_places_t s_may; static _Atomic int s_several, s_lost;       /* lost: the right one wasn't among them */
esp_err_t td_post(td_event_id_t id, const void *d, size_t n) { if (id == TD_EVT_NEARBY_AT) { CHECK(n == sizeof(td_nearby_at_t)); const td_nearby_at_t *a = d; CHECK(library_one_song(a->id - 99, s_shown - 99)); s_at = a->ms; s_off = (int)a->ms - (int)fed_by(a->when); s_ats++; return ESP_OK; } if (id == TD_EVT_NEARBY_PLACES) { CHECK(n == sizeof s_may); memcpy(&s_may, d, n); if (s_may.n > 1) s_several++; bool is = false; for (uint32_t i = 0; i < s_may.n; i++) is |= abs((int)s_may.ms[i] - (int)fed_by(s_may.when)) <= 300; if (!is && s_is) s_lost++; CHECK(s_may.n && s_may.n <= TD_PLACES && s_shown != LIB_NONE); return ESP_OK; } CHECK(id == TD_EVT_NEARBY && n == 4); const uint32_t i = *(const uint32_t *)d; CHECK(i != s_shown); s_shown = i; if (i != LIB_NONE) { s_told_id = i; s_told++; } return 0; }
/* a song's file ID is its number + 1, its library id the number + 100. 10 and 11 are files of one song, and 11 is the better one */
/* 0 has a file on another deck, too: 0x1000. The library takes it for another song, and only the slices tell that it isn't */
#define THERE 0x1000
static bool s_there = true;
static bool s_gone[SONGS];
uint32_t library_of_file(uint64_t f) { return (f == THERE && s_there) || (f && f <= SONGS && !s_gone[f - 1]) ? (uint32_t)f + 99 : LIB_NONE; }
bool library_lent(uint32_t id) { return id == THERE + 99; }
bool library_one_song(uint64_t a, uint64_t b) { return of(a) == of(b); }
uint32_t library_files(uint32_t id, uint32_t **ids) { *ids = malloc(4); **ids = of(id - 99) + 100; return 1; }
bool library_get(uint32_t id, lib_track_t *t) { CHECK(id >= 100 && id < 100 + SONGS); memset(t, 0, sizeof *t); t->id = id; snprintf(t->title, sizeof t->title, "%u", (unsigned)id - 100); t->duration_ms = SECS * 1000; return true; }
static struct { int song; uint32_t heard, ago; } s_log[20]; static _Atomic int s_n;
void history_nearby(const char *title, const char *artist, const char *album, const char *path, uint32_t dur, uint32_t heard, uint32_t ago)
{ (void)artist; (void)album; (void)path; CHECK(dur == SECS * 1000 && s_n < 20); s_log[s_n].song = atoi(title); s_log[s_n].heard = heard; s_log[s_n].ago = ago; s_n++; }

/* ---- music: three voices, a new tone every 0.3 s or so, as in test_print; noise beside it */
static double s_f[SONGS + 1][3][400];
static uint32_t s_seed; static double chance(void) { s_seed = s_seed * 1664525u + 1013904223u; return s_seed / 4294967296.0; }
static double s_over;                                       /* and so loud is music that isn't in the library, over all of it */
static void sound(int which, double t, double noise, int16_t *o, int frames)          /* which -1: only the noise */
{
    for (int i = 0; i < frames; i++, t += 1 / 48000.0) {
        double x = 0;
        if (which >= 0) { const double beat = 0.25 + which % 7 * 0.03; for (int v = 0; v < 3; v++) for (int h = 1; h < 4; h++) x += sin(6.283185307 * fmod(s_f[which][v][(int)(t / beat / (v + 1)) % 400] * h * t, 1)) / h; }
        if (s_over > 0) { double y = 0; for (int v = 0; v < 3; v++) for (int h = 1; h < 4; h++) y += sin(6.283185307 * fmod(s_f[SONGS][v][(int)(t / 0.21 / (v + 1)) % 400] * h * t, 1)) / h; x += y * s_over; }
        x = x * 1500 + noise * (chance() - 0.5) * 8000;
        o[2 * i] = o[2 * i + 1] = (int16_t)fmax(-32768, fmin(32767, x));      /* too loud for the microphone */
    }
}
/* a song's slices, of its sound at 8 kHz */
static uint8_t s_slices[SLICES_KINDS][SLICES_LONGEST * SLICE_WIDE]; static int s_blocks;
static void slices_of(int which)
{
    static int16_t b[480 * 2], mono[480], low[160];
    const size_t size[SLICES_KINDS] = { SLICE_NARROW, SLICE_WIDE };
    slices_plan_t plan[SLICES_KINDS]; slices_t *s[SLICES_KINDS]; int n[SLICES_KINDS] = { 0 };
    CHECK(slices_plan_make(&plan[0], SLICES_SCAN_WIDTH, 1) && slices_plan_make(&plan[1], SLICES_CONFIRM_WIDTH, 1));
    for (int k = 0; k < SLICES_KINDS; k++) CHECK((s[k] = slices_create(plan[k], SLICES_LOWEST, SLICES_HIGHEST)) != NULL);
    rs_t *r = rs_create_rate(1, 48000, SLICES_RATE); CHECK(r);
    for (int i = 0; i < SECS * 100; i++) {
        sound(which, i * 0.01, 0, b, 480); for (int f = 0; f < 480; f++) mono[f] = b[2 * f];
        const size_t got = rs_process(r, mono, 480, low, 160);
        for (int k = 0; k < SLICES_KINDS; k++) { const int16_t *p = low; size_t left = got; while (slices_put(s[k], &p, &left, s_slices[k] + size[k] * (size_t)n[k])) n[k]++; }
    }
    rs_destroy(r);
    for (int k = 0; k < SLICES_KINDS; k++) { while (slices_end(s[k], s_slices[k] + size[k] * (size_t)n[k])) n[k]++; slices_destroy(s[k]); }
    CHECK(n[0] == n[1] && n[0] >= SECS / 5); s_blocks = n[0];
}

static unsigned s_pace = 1;                                 /* TD_TEST_PACE: so many times slower, for a computer that can't keep up with 90 s of sound a second */
/* so much of it is in the room. Slower than the ear, or it would miss some */
static void play(int which, double from, double secs, double noise)
{
    static int16_t b[5760 * 2];                              /* a value of the tones */
    s_is = which >= 0;
    for (double t = 0; t < secs; t += 0.12) {
        const mic_tap_t tap = s_tap;
        if (tap) { sound(which, from + t, noise, b, 5760); for (int i = 0; i < 6; i++) { feeds((uint32_t)((from + t + (i + 1) * 0.02) * 1000)); give(b + i * 960 * 2, 960); usleep(100 * s_pace); } }
        usleep(700 * s_pace);
    }
}
static void on(bool want) { if (want) ear_ask(true); for (int i = 0; (s_tap != NULL) != want || (want && !ear_listening()); i++) { CHECK(i < 8000); usleep(1000); } usleep(20000); }
static void written(int n) { for (int i = 0; s_n < n; i++) { if (i > 3000) { fprintf(stderr, "%d written, not %d\n", s_n, n); for (int k = 0; k < s_n; k++) fprintf(stderr, "%d: %u ms\n", s_log[k].song, s_log[k].heard); _exit(1); } usleep(1000); } usleep(20000); CHECK(s_n == n); }
static bool near(uint32_t ms, double want, double less, double more) { if (ms >= (want - less) * 1000 && ms <= (want + more) * 1000) return true; fprintf(stderr, "%u ms heard, not %.0f\n", (unsigned)ms, want * 1000); return false; }

static bool go_on(void *ctx) { (void)ctx; return true; }
static bool all_but_first(void *ctx, uint64_t file) { (void)ctx; return file != 1; }
static void heard(int song, double want) { CHECK(s_log[s_n - 1].song == song && near(s_log[s_n - 1].heard, want, 26, 8)); }      /* from when it was named on */
/* it is named, within so many seconds */
static void names(int song, double from, double secs, double noise) { const int was = s_told; play(song, from, secs, noise); CHECK(s_told == was + 1 && s_told_id == (song == 10 ? 111u : 100u + (unsigned)song) && s_shown == s_told_id); }

int main(int argc, char **argv)
{
    if (getenv("TD_TEST_PACE")) s_pace = (unsigned)atoi(getenv("TD_TEST_PACE")) ? (unsigned)atoi(getenv("TD_TEST_PACE")) : 1;
    CHECK(argc == 2 && slicebook_open(argv[1]));
    for (int s = 0; s <= SONGS; s++) { s_seed = (uint32_t)s * 7919 + 1; for (int n = 0; n < 400; n++) for (int v = 0; v < 3; v++) s_f[s][v][n] = 220 * pow(2, v + chance()); }
    for (int n = 0; n < 400; n++) for (int v = 0; v < 3; v++) s_f[2][v][n] = round(s_f[2][v][n] * 29.76) / 29.76;                  /* whole waves, so that it is the same sound */
    for (int n = 0; n < 96; n++) for (int v = 0; v < 3; v++) if (n < 96 / (v + 1)) s_f[2][v][n + 96 / (v + 1)] = s_f[2][v][n];         /* 2: its first 29.76 s come twice */
    memcpy(s_f[11], s_f[4], sizeof s_f[4]);
    memcpy(s_f[10], s_f[3], sizeof s_f[3]);
    ear_ask(false);
    CHECK(ear_init());
    usleep(1500000); CHECK(!ear_listening());                /* off: nothing listens; nor without slices */
    ear_ask(true); for (int i = 0; ear_asked() == EAR_ON; i++) { CHECK(i < 2000); usleep(1000); } CHECK(ear_asked() == EAR_NO_PRINTS && !s_tap); ear_ask(false); CHECK(ear_asked() == EAR_OFF);
    /* 9 is another deck's, which sent only the narrow ones; 8 can't be listened to */
    for (int s = 0; s < SONGS; s++) {
        if (s == 3 || s == 4) continue;
        slices_of(s);
        if (s == 9) CHECK(book_add(slicebook(SLICES_NARROW), 10, SECS * 1000, s_slices[0], (uint32_t)s_blocks));
        else CHECK(slicebook_add((uint64_t)s + 1, SECS * 1000, s_slices[0], s_slices[1], s == 8 ? 0 : (uint32_t)s_blocks));
    }
    CHECK(slicebook_keep());
    on(true); CHECK(s_work == 1);

    /* silence and noise; then a song from the middle, with noise beside it, that stops before its end */
    play(-1, 0, 20, 0.001); play(-1, 0, 5, 0.01); CHECK(!s_told); names(5, 20, 80, 0.7); play(-1, 0, 45, 0.01);
    written(1); CHECK(s_shown == LIB_NONE); heard(5, 80);
    /* one after another, without a pause */
    names(7, 0, 110, 0.3); names(6, 0, 40, 0.3); play(-1, 0, 45, 0.01); written(3); CHECK(s_log[1].song == 7); heard(6, 40);
    /* the one that has no wide ones is named, too */
    names(9, 10, 60, 0.3); play(-1, 0, 45, 0.01); written(4); heard(9, 60);
    /* not in the library, or never listened to: never another */
    { const int told = s_told; uint32_t n; int sure; play(SONGS, 0, 12, 0); CHECK(ear_left(&n, &sure) && n <= SONGS && sure >= 0 && sure < 100); play(SONGS, 12, 60, 0); play(8, 0, 60, 0); play(-1, 0, 45, 0.01); CHECK(s_told == told && s_n == 4); }
    /* two files of one song: the better one is written down. Somebody wants the microphones: what was heard so far counts */
    names(10, 10, 70, 0.3); s_deck = DECK_PLAYING; on(false); written(5); CHECK(s_shown == LIB_NONE && !s_work); heard(11, 70);
    s_deck = DECK_SPEAKER_PICK; on(true); s_sounds = true; on(false); s_sounds = false; on(true);        /* a tape was stopped, the library is open */
    s_deck = DECK_STOPPED; on(true);
    /* taken away without a word, as by mic_start; and before the deck sleeps */
    names(6, 10, 70, 0.3); mic_ear(NULL); for (int i = 0; ear_listening(); i++) { CHECK(i < 3000); usleep(1000); } written(6); CHECK(s_log[5].song == 6); on(true);
    s_rest = true; on(false); CHECK(!s_work); s_rest = false; on(true);
    /* the files are tidied while it listens: what it has goes on meaning the same songs */
    play(-1, 0, 5, 0.01); for (int k = 0; k < SLICES_KINDS; k++) book_tidy(slicebook(k), all_but_first, go_on, NULL);
    names(7, 30, 40, 0.3); play(-1, 0, 45, 0.01); written(7); heard(7, 40);
    /* deleted, but its slices are still there */
    s_gone[1] = true; on(true); ear_ask(false); on(false); on(true); { const int told = s_told; play(1, 0, 60, 0); play(-1, 0, 45, 0.01); CHECK(s_told == told && s_n == 7); }
    /* wherever the listening begins, its place is right to 0.15 s: lyrics go by it */
    for (int k = 0; k < 3; k++) { const int was = s_ats; play(5 + k % 3, 20 + k * 0.6, 25, 0.2); fprintf(stderr, "begun %d ms later: %d ms off\n", k * 120, s_off); CHECK(s_ats == was + 1 && s_off >= -150 && s_off <= 150); play(-1, 0, 45, 0.01); }
    /* it is in what comes twice: both places are told until it is out of it, and then the right one, once */
    s_pace *= 4;                                             /* the whole song is laid on every second as long as that isn't clear */
    for (int k = 0; k < 2; k++) { const int was = s_ats, may = s_several; play(2, 1 + k * 29.76, 50, 0.2); fprintf(stderr, "twice in it: told %d times of several places, %d without the right one, %d times of one, %d ms off\n", s_several - may, s_lost, s_ats - was, s_off); CHECK(s_several > may && s_ats == was + 1 && !s_lost && s_off >= -150 && s_off <= 150); play(-1, 0, 45, 0.01); }
    s_pace /= 4;
    ear_ask(false); on(false); CHECK(!s_work);
    /* also while a song is paused; not once that plays, nor afterwards by itself */
    s_deck = DECK_PAUSED; usleep(1500000); CHECK(!s_tap); ear_ask(true); on(true); names(5, 20, 40, 0.1); CHECK(ear_asked() == EAR_ON);
    s_deck = DECK_PLAYING; on(false); CHECK(ear_asked() == EAR_OFF && s_shown == LIB_NONE); s_deck = DECK_PAUSED; usleep(4000000); CHECK(!s_tap);
    ear_ask(true); on(true); ear_ask(false); on(false); CHECK(ear_asked() == EAR_OFF);
    /* a microphone that isn't allowed gives nothing at all: it says so, and stops */
    ear_ask(true); on(true); { static int16_t none[960 * 2]; for (int i = 0; i < 6 * 40 && s_tap; i++) { give(none, 960); usleep(500); } } on(false); CHECK(ear_asked() == EAR_NO_SOUND);
    puts("ear: OK");
    return 0;
}
