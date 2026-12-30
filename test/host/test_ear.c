/* A room with music, and the deck in it: the real audio/ear.c, tones, prints and search. Time goes by the sound: 1 s of it takes 10 ms or so. */
#include "fake.h"
#include "app/app_events.h"
#include "app/app_state.h"
#include "app/power.h"
#include "audio/ear.h"
#include "audio/mic.h"
#define AUDIOPRINTS_OLD_PRINTS                /* still in use here, knowingly: audioprints/old.h */
#include "audioprints/tones.h"
#include "lib/history.h"
#include "lib/library.h"
#include "audioprints/print.h"
#include "lib/prints.h"
#include <math.h>
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); _exit(1); } } while (0)

#define SONGS 12
#define SECS  120

/* ---- the rest of the deck ---- */
static _Atomic deck_state_t s_deck = DECK_STOPPED; deck_state_t app_state_get(void) { return s_deck; }
#include <time.h>
int64_t esp_timer_get_time(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1000000LL + t.tv_nsec / 1000; }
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
static void feeds(uint32_t ms) { s_fed = ms; s_then[s_thens % 4096].fed = ms; s_then[s_thens % 4096].when = (uint32_t)(esp_timer_get_time() / 1000); s_thens++; }
static uint32_t fed_by(uint32_t when) { for (uint32_t i = s_thens, n = 0; i && n < 4000; n++) if ((int32_t)(s_then[--i % 4096].when - when) <= 0) return s_then[i % 4096].fed; return 0; }
static td_nearby_places_t s_may; static uint32_t s_may_fed;
esp_err_t td_post(td_event_id_t id, const void *d, size_t n) { if (id == TD_EVT_NEARBY_AT) { CHECK(n == sizeof(td_nearby_at_t)); const td_nearby_at_t *a = d; CHECK(library_one_song(a->id - 99, s_shown - 99)); s_at = a->ms; s_off = (int)a->ms - (int)fed_by(a->when); s_ats++; return ESP_OK; } if (id == TD_EVT_NEARBY_PLACES) { CHECK(n == sizeof s_may); memcpy(&s_may, d, n); s_may_fed = s_fed; CHECK(s_may.n && s_may.n <= TD_PLACES && s_shown != LIB_NONE); return ESP_OK; } CHECK(id == TD_EVT_NEARBY && n == 4); const uint32_t i = *(const uint32_t *)d; CHECK(i != s_shown); s_shown = i; if (i != LIB_NONE) { s_told_id = i; s_told++; } return 0; }
/* a song's file ID is its number + 1, its library id the number + 100. 10 and 11 are files of one song, and 11 is the better one */
/* 0 has a file on another deck, too: 0x1000. The library takes it for another song, and only the prints tell that it isn't */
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
static uint8_t s_print[(SECS + 1) * 1000 / 480 * PRINT_STEP]; static int s_steps;
static void keep(void *a, uint32_t n, const float v[TONES]) { (void)a; if (n % TONES_STEP) return; print_pack(v, s_print + n / TONES_STEP * PRINT_STEP); s_steps = (int)(n / TONES_STEP) + 1; }

static bool s_slow;                                         /* the place is measured */
static unsigned s_pace = 1;                                 /* TD_TEST_PACE: so many times slower, for a computer that can't keep up with 90 s of sound a second */
/* so much of it is in the room. Slower than the ear, or it would miss some */
static void play(int which, double from, double secs, double noise)
{
    static int16_t b[5760 * 2];                              /* a value of the tones */
    for (double t = 0; t < secs; t += 0.12) {
        const mic_tap_t tap = s_tap;
        if (tap) { sound(which, from + t, noise, b, 5760); for (int i = 0; i < 6; i++) { feeds((uint32_t)((from + t + (i + 1) * 0.02) * 1000)); give(b + i * 960 * 2, 960); usleep(s_slow ? 1000 : 100 * s_pace); } }
        usleep(700 * s_pace);
    }
}
static void on(bool want) { if (want) ear_ask(true); for (int i = 0; (s_tap != NULL) != want || (want && !ear_listening()); i++) { CHECK(i < 8000); usleep(1000); } usleep(20000); }
static void written(int n) { for (int i = 0; s_n < n; i++) { if (i > 3000) { fprintf(stderr, "%d written, not %d\n", s_n, n); for (int k = 0; k < s_n; k++) fprintf(stderr, "%d: %u ms\n", s_log[k].song, s_log[k].heard); _exit(1); } usleep(1000); } usleep(20000); CHECK(s_n == n); }
static bool near(uint32_t ms, double want, double less, double more) { if (ms >= (want - less) * 1000 && ms <= (want + more) * 1000) return true; fprintf(stderr, "%u ms heard, not %.0f\n", (unsigned)ms, want * 1000); return false; }

int main(int argc, char **argv)
{
    if (getenv("TD_TEST_PACE")) s_pace = (unsigned)atoi(getenv("TD_TEST_PACE")) ? (unsigned)atoi(getenv("TD_TEST_PACE")) : 1;
    CHECK(argc == 2 && prints_open(argv[1]));
    for (int s = 0; s <= SONGS; s++) { s_seed = (uint32_t)s * 7919 + 1; for (int n = 0; n < 400; n++) for (int v = 0; v < 3; v++) s_f[s][v][n] = 220 * pow(2, v + chance()); }
    memcpy(s_f[11], s_f[4], sizeof s_f[4]);                  /* beats differ: 11 % 7 is 4 % 7, so 11 sounds as 4 … */
    memcpy(s_f[10], s_f[3], sizeof s_f[3]);                  /* … and 10 as 3: look-alikes, but 3 and 4 are gone from the library's prints */
    for (int v = 0; v < 3; v++) for (int n = 32 / (v + 1); n <= 114 / (v + 1); n++) s_f[2][v][n + 192 / (v + 1)] = s_f[2][v][n];       /* 2 has a refrain from 10 to 35 s, and again 59.52 s later */
    for (int v = 0; v < 3; v++) for (int n = 220 / (v + 1); n <= 371 / (v + 1); n++) if (n % 8) s_f[1][v][n] = s_f[8][v][n];      /* 1 and 8 are nearly the same from 62 to 104 s, and have the same beat */
#define SWITCH(on) ear_ask(on)
    SWITCH(false);
    CHECK(ear_init());
    usleep(1500000); CHECK(!ear_listening());                /* off: nothing listens; nor without prints */
    ear_ask(true); for (int i = 0; ear_asked() == EAR_ON; i++) { CHECK(i < 2000); usleep(1000); } CHECK(ear_asked() == EAR_NO_PRINTS && !s_tap); ear_ask(false); CHECK(ear_asked() == EAR_OFF);
    static int16_t b[5760 * 2];
    for (int s = 0; s < SONGS; s++) {
        if (s == 3 || s == 4) continue;
        tones_t *t = tones_create(48000, 2, keep, NULL); CHECK(t);
        for (int i = 0; i < SECS * 1000 / 120; i++) { sound(s, i * 0.12, 0, b, 5760); tones_feed(t, b, 5760); }
        tones_destroy(t);
        if (!s) CHECK(prints_add(THERE, SECS * 1000, 0, s_print, (uint16_t)s_steps));      /* the other deck's first: the one here is named all the same */
        CHECK(prints_add((uint64_t)s + 1, SECS * 1000, 0, s_print, (uint16_t)s_steps));
    }
    on(true); CHECK(s_work == 1);

    { uint32_t n; int sure; CHECK(!ear_left(&n, &sure)); }
    /* silence and noise; then a song from the middle, with noise beside it, that stops before its end */
    play(-1, 0, 20, 0.001); play(-1, 0, 5, 0.01); play(5, 20, 80, 0.7); play(-1, 0, 100, 0.01);
    written(1); CHECK(s_shown == LIB_NONE && s_told == 1 && s_told_id == 105 && s_log[0].song == 5 && near(s_log[0].heard, 78, 16, 17));
    /* somebody talks for 20 s in the middle: its name goes and comes back, and it is still one listen */
    play(6, 0, 45, 0.3); play(-1, 0, 20, 2); play(6, 65, 54, 0.3); play(-1, 0, 100, 0.01);
    written(2); CHECK(s_told == 3 && s_told_id == 106 && s_log[1].song == 6 && near(s_log[1].heard, 119, 20, 5));
    /* one after another, to the end; the second only for a moment longer than it takes to know it: whether that is enough is for the history */
    play(7, 0, 120, 0.3); play(8, 0, 40, 0.3); play(-1, 0, 100, 0.01);
    written(4); CHECK(s_log[2].song == 7 && near(s_log[2].heard, 118, 5, 3) && s_log[3].song == 8 && near(s_log[3].heard, 40, 6, 5));
    /* a song that isn't in the library: never another */
    { uint32_t n; int sure; play(SONGS, 0, 12, 0); CHECK(ear_left(&n, &sure) && n <= prints_count() && sure >= 0 && sure < 100); }      /* it searches, and says so */
    const int told = s_told; play(SONGS, 12, 98, 0); play(-1, 0, 130, 0.01); CHECK(s_told == told && s_n == 4);
    /* two files of one song: the better one is written down. Somebody wants the microphones: what was heard so far counts */
    play(11, 10, 70, 0.3); CHECK(s_told == told + 1 && s_shown == 111 && s_n == 4);
    s_deck = DECK_PLAYING; on(false); written(5); CHECK(s_shown == LIB_NONE && s_log[4].song == 11 && near(s_log[4].heard, 68, 20, 7) && !s_work);
    s_deck = DECK_SPEAKER_PICK; on(true); s_sounds = true; on(false); s_sounds = false; on(true);        /* a tape was stopped, the library is open */
    s_deck = DECK_STOPPED; on(true);
    /* taken away without a word, as by mic_start; and before the deck sleeps */
    play(9, 10, 70, 0.3); mic_ear(NULL); for (int i = 0; ear_listening(); i++) { CHECK(i < 3000); usleep(1000); } written(6); CHECK(s_log[5].song == 9); on(true);
    s_rest = true; on(false); CHECK(!s_work); s_rest = false; on(true);
    /* the next track, in the middle of one: known as soon as the one before is given up, from what was kept since */
    play(9, 10, 50, 0.3); CHECK(s_told_id == 109); play(5, 30, 15, 0.3); CHECK(s_told_id == 105); play(-1, 0, 100, 0.01);
    written(8); CHECK(s_log[6].song == 9 && near(s_log[6].heard, 50, 6, 4) && s_log[7].song == 5 && near(s_log[7].heard, 15, 9, 4));
    /* 18 s of music nobody knows, then a song: the search began too early for it, and begins again from the newest sound */
    const int before = s_told; play(SONGS, 0, 18, 0); play(6, 30, 34, 0.3); CHECK(s_told == before + 1 && s_told_id == 106); play(6, 64, 20, 0.3); play(-1, 0, 100, 0.01); written(9);
    /* a loud fan for minutes, then a song beside it; its pause of 4 s doesn't count as silence */
    const int fan = s_told; play(-1, 0, 60, 0.7); CHECK(s_told == fan); play(7, 20, 20, 0.7); CHECK(s_told == fan + 1 && s_told_id == 107); play(-1, 0, 4, 0); play(7, 44, 30, 0.7); CHECK(s_told <= fan + 2); play(-1, 0, 100, 0.01); written(10);
    /* minutes of music nobody knows: it never gives up. Whenever a song begins then, it is known within 20 s */
    for (int i = 0; i < 2; i++) { const int was = s_told; play(SONGS, 0, 61 + i * 7, 0.3); CHECK(s_told == was); play(6 + i % 2 * 2, 40, 20, 0.3); CHECK(s_told == was + 1 && s_told_id == (i % 2 ? 108 : 106)); }
    play(-1, 0, 100, 0.01); written(12);
    /* others are louder than the song for 15 s: its name stays. For 45 s, and by far: it goes, and is back as soon as they stop */
    play(6, 0, 30, 0.1); CHECK(s_shown == 106); const int others = s_told;
    s_over = 3; play(6, 30, 15, 0.1); s_over = 0; play(6, 45, 5, 0.1); CHECK(s_shown == 106 && s_told == others);
    s_over = 8; play(6, 50, 45, 0.1); CHECK(s_shown == LIB_NONE); s_over = 0; play(6, 95, 5, 0.1); CHECK(s_shown == 106 && s_told == others + 1);
    play(-1, 0, 100, 0.01); written(13); CHECK(s_log[12].song == 6 && near(s_log[12].heard, 100, 6, 5));
    /* from a refrain on, the first or the second: which one it was shows when it is over. It is one listen */
    for (int i = 0; i < 2; i++) {
        const int was = s_told; play(2, i ? 71 : 11.48, 22, 0.1); CHECK(s_told == was + 1 && s_shown == 102);
        const int ats = s_ats;                              /* the name is known, but not yet where in it: that comes later */
        /* until then it says that there are two places, the right one and the other refrain */
        { bool here = false, there = false; for (uint32_t k = 0; k < s_may.n; k++) { const int off = (int)s_may.ms[k] - (int)s_may_fed, other = off - (i ? -59520 : 59520); here |= abs(off) < 2500; there |= abs(other) < 2500; }
          fprintf(stderr, "places: %u, %u ms heard\n", (unsigned)s_may.n, (unsigned)s_may.heard_ms); CHECK(here && there && s_may.heard_ms > 3000 && s_may.heard_ms < 23000); }
        play(2, i ? 93 : 33.48, 12, 0.1); fprintf(stderr, "where it is: %d ms off\n", s_off); CHECK(s_ats == ats + 1 && s_at > (i ? 93000 : 33000) && s_at < (i ? 105200 : 45700));
        play(2, i ? 105 : 45.48, i ? 14 : 28, 0.1); CHECK(s_told == was + 1 && s_ats == ats + 1); play(-1, 0, 100, 0.01);
        written(14 + i); CHECK(s_log[13 + i].song == 2 && near(s_log[13 + i].heard, i ? 48 : 62, 6, 5));
    }
    /* two songs with a part in common, nearly: it is named as the one, and then goes on as the other. That is known at once, and only the
     * other is written down, from the beginning and up to its end, which is 4 s later */
    const int both = s_told, where = s_ats; play(8, 63, 40, 0.1); CHECK(s_told == both + 1 && s_shown == 108);
    CHECK(s_ats == where + 1 && s_at > 63000 && s_at < 105500);      /* there is one place in that one, so it is told, though the other still fits */
    play(1, 103, 13, 0.1); CHECK(s_told == both + 2 && s_shown == 101 && s_ats == where + 2);
    play(-1, 0, 100, 0.01); written(16); CHECK(s_log[15].song == 1 && near(s_log[15].heard, 57, 6, 6));
    /* also on another deck, and the library doesn't know that they are one: neither is ever ahead of the other, and still it is known as soon
     * as any, as the file that is here, and where in it the room is */
    const int two = s_told, placed = s_ats; play(0, 30, 24, 0.1); CHECK(s_told == two + 1 && s_shown == 100 && s_ats == placed + 1);
    play(0, 54, 66, 0.1); play(-1, 0, 100, 0.01); written(17); CHECK(s_told == two + 1 && s_log[16].song == 0 && near(s_log[16].heard, 90, 6, 5));
    /* deleted, but its print is still there */
    s_gone[0] = true; s_there = false; play(0, 0, 60, 0); CHECK(s_n == 17); s_gone[0] = false;
    /* wherever in a song's steps of 0.48 s the listening begins, its place is right to 0.15 s: lyrics go by it */
    s_slow = true;
    for (int k = 0; k < 4; k++) { const int was = s_ats; s_n = 17; play(5 + k % 3, 20 + k * 0.6, 25, 0.2); fprintf(stderr, "begun %d ms later: %d ms off\n", k * 120, s_off); CHECK(s_ats == was + 1 && s_off >= -150 && s_off <= 150); play(-1, 0, 60, 0.01); }
    s_n = 17; s_slow = false;
    SWITCH(false); on(false); s_n = 17; CHECK(!s_work && s_n == 17);
    /* also while a song is paused; not once that plays, nor afterwards by itself */
    s_deck = DECK_PAUSED; usleep(1500000); CHECK(!s_tap); ear_ask(true); on(true); { const int was = s_told; play(5, 20, 40, 0.1); CHECK(s_told == was + 1 && s_shown == 105 && ear_asked() == EAR_ON); }
    s_deck = DECK_PLAYING; on(false); CHECK(ear_asked() == EAR_OFF && s_shown == LIB_NONE); s_deck = DECK_PAUSED; usleep(4000000); CHECK(!s_tap);
    ear_ask(true); on(true); ear_ask(false); on(false); CHECK(ear_asked() == EAR_OFF);
    /* a microphone that isn't allowed gives nothing at all: it says so, and stops */
    ear_ask(true); on(true); { static int16_t none[960 * 2]; for (int i = 0; i < 6 * 40 && s_tap; i++) { give(none, 960); usleep(500); } } on(false); CHECK(ear_asked() == EAR_NO_SOUND);
    puts("ear: OK");
    return 0;
}
