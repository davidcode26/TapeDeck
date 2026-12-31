#ifdef TD_NO_EAR                             /* the boards (src/CMakeLists.txt): nothing listens to the room, and there is no ear button */
#include "audio/ear.h"
bool      ear_init(void) { return true; }
bool      ear_listening(void) { return false; }
void      ear_ask(bool on) { (void)on; }
ear_now_t ear_asked(void) { return EAR_OFF; }
bool      ear_left(uint32_t *files, int *sure) { (void)files; (void)sure; return false; }
#endif
#if !defined(TD_SLICES) && !defined(TD_NO_EAR)          /* with TD_SLICES: ear_slices.c */
#include "app/psram.h"
#include "audio/ear.h"
#include "app/app_events.h"
#include "app/app_state.h"
#include "app/disk.h"
#include "app/power.h"
#include "audio/mic.h"
#include "audio/spk_out.h"
#define AUDIOPRINTS_OLD_PRINTS                /* still in use here, knowingly: audioprints/old.h */
#include "audioprints/tones.h"
#include "lib/history.h"
#include "lib/library.h"
#include "audioprints/print.h"
#include "lib/prints.h"
#include "audioprints/rough.h"
#include "lib/roughs.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include <math.h>
#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>

static const char *TAG = "ear";

#define QUEUE    256                        /* values: 30 s, should the card take long */
#define TICK_MS  250
#define VALUE_MS (TONES_HOP * 1000 / TONES_RATE)      /* 120 */
#define SECS(s)  ((s) * 1000u / VALUE_MS)
/* n values since the song began have come: it is so far into it. The last one came when all of its sound was over, and that sound took a moment to get here */
#define SO_FAR(n) ((n) * VALUE_MS + (TONES_SPAN - TONES_HOP) * 1000 / TONES_RATE + mic_late_ms())
#ifndef EAR_QUIET
#define EAR_QUIET 20.0f                     /* below this level, -64 dB, it is silent. What isn't goes by tones_worth, not by how loud it is */
#endif
#define WORTH    SECS(10)                   /* so much of it is looked at, before the library is: is there anything to look for? */
#define PART     6                          /* steps between two blocks of the search */
#define FEW      30                         /* songs that the rough prints pick to be compared whole */
#define MORE     100                        /* and before the search gives up, as far as they fit FIT well: */
#define FIT      6.0f                       /* among 57,000 songs the right one had more in 97 of 100 clips, and a few hundred others */
/* Songs that the thin prints pick, for their rough prints to be read. So many at first and before the search gives up. Before a song is named there are more: if the right one were left out, a remix of it could be named */
#define PICK     200
#define PICK_ALL 1000
/* Before it gives up a phone or a Mac looks at many more: that takes it a moment, and where a room leaves little of a song its prints aren't
 * picked. Tried with one loud song at a real iPhone, from 8 places in it */
#ifdef ESP_PLATFORM
#define LAST     MORE
#define PICK_LAST PICK_ALL
#else
#define LAST     1000
#define PICK_LAST 4000
#endif
#define LESS     0.2f                       /* a place in the song that fits so much worse than the best one for GONE isn't it. Sooner, and the right one went in 11 of 595 tries */
#define FILES    4                          /* that are followed: the one that is named, and others that fit about as well so far, such as an edit of it */
#define PLACES   (PRINT_PLACES + 8)         /* in all of them */
#define ANSWER   40                         /* steps, 19 s, that a song has to go on from where the listening began */
#define NEAR     4                          /* steps: the same place in it, found again */
#define DOUBT    SECS(1)                    /* so long nothing fits: the search for the next one begins */
#define GONE     SECS(6)                    /* so long nothing fits, and there is nothing else to hear: it is over */
#define HOLD     SECS(12)                   /* and so long if there is: somebody talks. As loud as the music that took 13 of 85 songs away after 6 s and 2 after 20 */
#define TAIL     SECS(6)                    /* and so long it still seemed to fit, for the sound before */
/* The tones heard last are kept, no sound: a search begins with them. It looks at 49 s in all, so a song that begins during one is
 * whole in the next. Tried with 2,314 songs in rooms: with 20 s 2,015 were known and 8 wrongly, with 40 s 2,043 and 2 */
#define LATE     SECS(40)
#define ROUGH    SECS(29)                   /* the rough prints look at so much */
#define APART_MS 11000                      /* copies are as long to that, as for the printer */
#define LOST     SECS(60)                   /* so long its place is remembered: if it is still on after the talk, that shows within 2 s */

typedef struct { float v[TONES]; float level; uint32_t when; } value_t;       /* when: it came, by esp_timer in ms */

/* the microphones' task */
static struct { tones_t *t; float sum; uint32_t n; _Atomic uint32_t lost, sent; } m;
static QueueHandle_t s_q;
static _Atomic bool s_on;
static _Atomic ear_now_t s_asked;
void ear_ask(bool on) { s_asked = on ? EAR_ON : EAR_OFF; }
ear_now_t ear_asked(void) { return s_asked; }
static _Atomic uint32_t s_left;             /* files, and: */
static _Atomic int s_sure;
#define LEFT_IS   0x80000000u               /* there is a search */
bool ear_left(uint32_t *files, int *sure)
{
    const uint32_t v = s_left;
    *files = v & ~LEFT_IS;
    *sure = *files ? 0 : s_sure;
    return v & LEFT_IS;
}
static void ask_ends(ear_now_t how) { ear_now_t was = EAR_ON; atomic_compare_exchange_strong(&s_asked, &was, how); }

static void on_tones(void *arg, uint32_t n, const float v[TONES])
{
    (void)arg; (void)n;
    value_t x;
    memcpy(x.v, v, sizeof x.v);
    x.level = m.n ? sqrtf(m.sum / (float)m.n) : 0;
    x.when = (uint32_t)(esp_timer_get_time() / 1000);
    m.sum = 0;
    m.n = 0;
    if (xQueueSend(s_q, &x, 0) == pdTRUE) m.sent++; else m.lost++;
}
static void on_sound(const int16_t *pcm, size_t frames)      /* 48 kHz stereo */
{
    for (size_t i = 0; i < frames * 2; i += 8) { m.sum += (float)pcm[i] * (float)pcm[i]; m.n++; }
    tones_feed(m.t, pcm, frames);
}

/* the ear's own task */
typedef enum { IDLE, SEARCH } phase_t;
static struct {
    phase_t       phase;
    uint32_t      now;                      /* values since the microphones went on */
    bool          sound;                    /* there was any */
    uint32_t      loud, still, from, wait_until;      /* loud: values since it was silent; still: silent ones since then */
    int           part;                     /* steps heard at the last block, 0: none yet */
    int           old, looked;              /* steps heard before the search began, and since then, when songs were picked last */
    uint32_t      next, count, age, rough;  /* songs looked at; how many there are; how many had a rough print when the search began */
    bool          all, fresh;
    bool          again, sure, last_look;   /* looks a second time; before it names one: has done so; before giving up: has done so */
    bool          name;                     /* this look is for a name */
    rough_t       heard;
    rough_thin_t *thin;
    struct { uint32_t song; float fit; } few[LAST];          /* the best fits first */
    int           fews, few_at;
    struct { uint32_t song; float fit; } *pick;              /* PICK_LAST of them, likewise, by their thin prints */
    int           picks, pick_at;
    struct { uint32_t song; int by; } seen[8 * LAST];        /* compared whole in this search, by so many steps, of those that have a rough print */
    int           seens;
    float       (*late)[TONES];             /* a ring, by `now` */
    uint32_t      since;                    /* what was before has been answered */
    print_find_t *f;
    uint8_t      *steps;
    /* the song that is on */
    bool          on;                       /* it fits, or did a moment ago: its name is shown. The search for the next one may run beside that */
    bool          kept;                     /* its place is known, though it may not be on any more */
    bool          have;                     /* it isn't written down yet */
    uint32_t      song, begin, last;        /* its print; when it began (it may have been before the listening, so this wraps); when it was heard last */
    uint32_t      first;
    print_info_t  info;
    uint8_t      *its;                      /* room for the steps of the first file; the others have their own */
    /* where in it that may be: a song has its refrain more than once. Each place is followed, and goes when another fits clearly better. `begin` is the best one's */
    struct { uint32_t begin, worse; float like; uint8_t file, phase; print_go_t go; } at[PLACES];        /* phase: it began so many values later, less than a step */
    int           places;
    /* [is] is the one that is named, and `song`, `info` and `begin` are of it */
    struct { uint32_t song; print_info_t info; uint8_t *its; int got; } file[FILES];
    int           files, is;
    uint32_t      when;                     /* the newest value came. The search may have been busy since */
    uint32_t      told, told_begin;         /* the song whose place was told */
    bool          placed;
    uint32_t      mark[TD_PLACES]; int marks;                /* the places that were told, by when it began */
} e IN_PSRAM;

static int read_some(void *arg, uint32_t song, int step, int n, uint8_t *out) { (void)arg; return prints_read(song, step, n, out, false); }

/* Two files of one recording. The library knows that of its own copies, but not of a file here and the same one on another deck: those were
 * two songs, as like as can be, so neither was ever clearly ahead of the other and the name took minutes. Their prints tell */
static bool one_recording(uint32_t a, const print_info_t *x, uint32_t b, const print_info_t *y)
{
    static struct { uint32_t a, b, age; bool known, is; } was[8];               /* it is asked again with every look */
    static int next;
    if (!x->steps || !y->steps || x->ms > y->ms + APART_MS || y->ms > x->ms + APART_MS || print_alike(x->whole, y->whole) < PRINT_ALIKE) return false;
    const uint32_t age = prints_age();
    for (int i = 0; i < 8; i++) if (was[i].known && was[i].a == a && was[i].b == b && was[i].age == age) return was[i].is;
    uint8_t *s = heap_caps_malloc(((size_t)x->steps + y->steps) * PRINT_STEP, MALLOC_CAP_SPIRAM), *t = s ? s + (size_t)x->steps * PRINT_STEP : NULL;
    const bool is = s && prints_read(a, 0, PRINTS_LONG, s, false) && prints_read(b, 0, PRINTS_LONG, t, false) && print_same(s, x->steps, t, y->steps) >= PRINT_SAME;
    heap_caps_free(s);
    if (!s) return false;
    was[next].a = a; was[next].b = b; was[next].age = age; was[next].known = true; was[next].is = is;
    next = (next + 1) % 8;
    return is;
}
static bool kin(void *arg, uint32_t a, uint32_t b)
{
    (void)arg;
    print_info_t x, y;
    if (a == b) return true;
    if (!prints_get(a, &x) || !prints_get(b, &y)) return false;
    return library_one_song(x.file, y.file) || (a < b ? one_recording(a, &x, b, &y) : one_recording(b, &y, a, &x));
}

/* its best file. false: it isn't in the library any more */
static bool song_of(uint64_t file, lib_track_t *t)
{
    uint32_t *ids, id = library_of_file(file);
    if (id == LIB_NONE) return false;
    if (library_files(id, &ids)) id = ids[0];
    free(ids);
    return library_get(id, t);
}

/* what the display says: that song, as long as it is on */
static void tell(uint32_t id) { td_post(TD_EVT_NEARBY, &id, sizeof id); }
static void show(uint32_t id)
{
    static uint32_t shown = LIB_NONE;
    if (id != shown) { shown = id; e.placed = false; e.marks = 0; tell(id); }
}

/* that song is over, or somebody else wants the microphones */
static void write_down(void)
{
    if (!e.have) return;
    e.have = false;
    const uint32_t ms = (e.last - e.first) * VALUE_MS, len = e.info.ms;
    lib_track_t *t = malloc(sizeof *t);
    if (t && song_of(e.info.file, t))
        history_nearby(t->title, t->artist, t->album, t->path, t->duration_ms, len && ms > len ? len : ms, (e.now - e.first) * VALUE_MS / 1000);
    free(t);
}

/* From the first song on, by the newest sound up to now: so many values at most */
static void look_at_all(uint32_t most)
{
    const uint32_t n = e.now < most ? e.now : most, had = e.now - e.from < n ? e.now - e.from : n;
    rough_heard(&e.heard, (const float (*)[TONES])e.late, LATE, e.now, (int)had);
    if (e.rough) rough_thin_heard(e.thin, (const float (*)[TONES])e.late, LATE, e.now, (int)had);
    e.looked = print_find_steps(e.f) - e.old;
    e.next = 0;
    e.fews = e.few_at = e.picks = e.pick_at = 0;
    e.all = false;
}

static struct { float loud; uint32_t n, wait, searches, dull, late; } w;            /* for why_not */

/* With what is in the ring since it was silent, or since the last song ended: the next one is known that much sooner. As long as there is
 * something to look for one search follows the other. If not, neither the card nor the songs are touched */
static void search(void)
{
    uint32_t had = e.loud < LATE ? e.loud : LATE;
    if ((int32_t)(e.now - e.since) < (int32_t)had) had = (int32_t)(e.now - e.since) > 0 ? e.now - e.since : 0;
    const uint32_t n = had < WORTH ? had : WORTH;
    if (!tones_worth((const float (*)[TONES])e.late, LATE, e.now - n, (int)n)) { if (n >= TONES_WORTH) { e.wait_until = e.now + SECS(1); w.dull++; } return; }
    w.searches++;
    print_find_start(e.f);
    e.old = (int)had / TONES_STEP > PRINT_FIRST ? (int)had / TONES_STEP - PRINT_FIRST : 0;
    print_find_old(e.f, e.old);
    e.phase = SEARCH;
    e.from = e.now - had;
    for (uint32_t i = e.from; i != e.now; i++) print_find_heard(e.f, e.late[i % LATE]);
    e.part = 0;
    e.fresh = e.again = e.sure = e.last_look = e.name = false;
    e.seens = 0;
    e.count = prints_count();
    e.age = prints_age();
    e.rough = roughs_count();                               /* reads its file once, after the prints have changed */
    look_at_all(ROUGH);
}
static void idle_since(uint32_t since) { e.phase = IDLE; e.wait_until = e.now; e.since = since; }
static void idle(uint32_t wait) { e.phase = IDLE; e.wait_until = e.since = e.now + wait; }

/* what is on isn't that song any more */
static void over(void)
{
    if (!e.on) return;
    e.on = false;
    const uint32_t since = e.last - e.first;
    e.last -= since < TAIL ? since : TAIL;
}

static void forget_files(void)
{
    for (int i = 1; i < e.files; i++) heap_caps_free(e.file[i].its);
    e.files = e.places = e.is = 0;
    e.placed = false;
}

/* a file to follow, at every place where it fits */
static void follow(const print_hit_t *h, const print_info_t *p)
{
    uint8_t *its = e.files ? heap_caps_malloc((size_t)p->steps * PRINT_STEP, MALLOC_CAP_SPIRAM) : e.its;
    if (!its) return;
    const int got = prints_read(h->song, 0, p->steps, its, false), n = e.files++;          /* once: from here on the card isn't needed */
    e.file[n].song = h->song;
    e.file[n].info = *p;
    e.file[n].its = its;
    e.file[n].got = got;
    int at[PRINT_PLACES];
    const int k = print_find_places(e.f, h, its, got, at);
    for (int i = 0; i < k && e.places < PLACES; i++, e.places++) {
        e.at[e.places].file = (uint8_t)n;
        e.at[e.places].phase = (uint8_t)h->phase;
        e.at[e.places].worse = 0;
        e.at[e.places].begin = e.from - (uint32_t)(at[i] * TONES_STEP);
        print_go_start(&e.at[e.places].go, e.f, its, got, at[i]);
    }
}

static bool is_here(const print_info_t *p) { const uint32_t id = library_of_file(p->file); return id != LIB_NONE && !library_lent(id); }

/* A search ends, and none was sure enough: three times in four the right song was the first all the same, and else often among the best. The next
 * search has newer sound, so what is among the best again, at the place where it would be by now, counts together with what it had. Tried with 35
 * songs in a noisy room: the right one came back like that in 49 clips. Of others hardly any did but look-alikes, such as another version of it,
 * so it has to be ahead of those. Only at the same place: some songs fit a bit of everything, and are the first again somewhere else */
#define AGAIN    0.2f                       /* with 0.1 a few more were known, but with the right song missing 14 of 140 clips got a wrong name instead of 9; without all this 8 */
typedef struct { uint32_t song, begin; float worth; int n; } cand_t;       /* n: searches that had it */
static struct { cand_t c[PRINT_BEST]; int n; } was;

static void found(const print_hit_t *best)
{
    was.n = 0;
    print_info_t p;
    print_hit_t near[PRINT_BEST], hit = *best;
    const print_hit_t *h = &hit;
    const int n = print_find_best(e.f, near, NULL, NULL, NULL);
    if (!prints_get(h->song, &p)) { idle(SECS(30)); return; }
    for (int i = 0; i < n && !is_here(&p); i++) {            /* the file on this deck before the same one on another */
        print_info_t q;
        if (near[i].song == h->song || !prints_get(near[i].song, &q) || !is_here(&q) || !kin(NULL, near[i].song, h->song)) continue;
        near[i].from = h->from;
        hit = near[i];
        p = q;
    }
    if (library_of_file(p.file) == LIB_NONE) { idle(SECS(30)); return; }
    const uint32_t begin = e.from - (uint32_t)(h->at * TONES_STEP);
    const bool again = e.have && kin(NULL, h->song, e.song) && abs((int32_t)(begin - e.begin)) <= NEAR * TONES_STEP;
    e.kept = false;
    if (!again) {
        over();
        write_down();
        e.have = true;
        e.first = h->at + h->from < 0 ? begin : e.from + (uint32_t)(h->from * TONES_STEP);
        ESP_LOGI(TAG, "a song of the library, from step %d, after %d steps", (int)h->at, print_find_steps(e.f));
    }
    lib_track_t *t = malloc(sizeof *t);
    if (t && song_of(p.file, t)) show(t->id);                /* also when it is back after a pause */
    free(t);
    e.song = h->song;
    e.info = p;
    e.begin = begin;
    e.last = e.now;
    forget_files();
    follow(h, &p);
    float like = 0;
    for (int i = 0; i < n; i++) if (near[i].song == h->song) like = near[i].like;
    for (int i = 0; i < n && e.files < FILES && like > 0; i++) {
        if (near[i].song == h->song || near[i].like < PRINT_ABOUT * like || !prints_get(near[i].song, &p)) continue;
        near[i].from = h->from;
        follow(&near[i], &p);
    }
    e.on = e.kept = true;
    idle(0);
}

/* The best ones now, with what they had before. Returns how sure the best of those that came back is, of 1; *h is that one */
static float came_back(cand_t c[PRINT_BEST], int *k, print_hit_t *h)
{
    print_hit_t best[PRINT_BEST];
    const int n = *k = print_find_best(e.f, best, NULL, NULL, NULL);
    int top = -1;
    for (int i = 0; i < n; i++) {
        c[i] = (cand_t){ best[i].song, e.from - (uint32_t)(best[i].at * TONES_STEP) + (uint32_t)best[i].phase, print_find_worth(e.f, &best[i]), 1 };
        for (int j = 0; j < was.n; j++) {
            if (abs((int32_t)(c[i].begin - was.c[j].begin)) >= TONES_STEP || (was.c[j].song != c[i].song && !kin(NULL, was.c[j].song, c[i].song))) continue;
            c[i].worth += was.c[j].worth;
            c[i].n += was.c[j].n;
            break;
        }
        if (c[i].n > 1 && (top < 0 || c[i].worth > c[top].worth)) top = i;
    }
    if (top < 0) return 0;
    float lead = AGAIN;
    for (int i = 0; i < n; i++) if (i != top && c[top].worth - c[i].worth < lead && !kin(NULL, c[i].song, c[top].song)) lead = c[top].worth - c[i].worth;
    *h = best[top];
    return (lead < c[top].worth ? lead : c[top].worth) / AGAIN;
}
static bool sure_by_now(print_hit_t *h)
{
    cand_t c[PRINT_BEST];
    int n;
    const bool is = came_back(c, &n, h) >= 1;
    memcpy(was.c, c, sizeof c);
    was.n = n;
    return is;
}

static int heard_steps(void) { return print_find_steps(e.f) - e.old; }

/* Compared by about as much as was heard by now. Of a song only the places are kept that fit best, and with 5 s, some of them from before it
 * began, the right one may not be among them: so with half as much more it is compared once more */
static bool has_seen(uint32_t song)
{
    for (int i = 0; i < e.seens; i++) if (e.seen[i].song == song) return heard_steps() < e.seen[i].by + e.seen[i].by / 2;
    return false;
}
static void saw(uint32_t song)
{
    int i = 0;
    while (i < e.seens && e.seen[i].song != song) i++;
    if (i == (int)(sizeof e.seen / sizeof *e.seen)) return;
    if (i == e.seens) e.seens++;
    e.seen[i].song = song;
    e.seen[i].by = heard_steps();
}

/* one of the few that fit best so far? */
static void rank(uint32_t song, float fit)
{
    const int most = e.last_look ? LAST : e.again ? MORE : FEW;
    if ((e.fews >= FEW && fit < FIT && !(e.last_look && LAST > MORE)) || (e.fews == most && fit <= e.few[most - 1].fit)) return;
    int k = e.fews < most ? e.fews++ : most - 1;
    for (; k && e.few[k - 1].fit < fit; k--) e.few[k] = e.few[k - 1];
    e.few[k].song = song;
    e.few[k].fit = fit;
}

static void pick(uint32_t song, float fit)
{
    const int most = e.last_look ? PICK_LAST : e.name ? PICK_ALL : PICK;
    if (e.picks == most && fit <= e.pick[most - 1].fit) return;
    int k = e.picks < most ? e.picks++ : most - 1;
    for (; k && e.pick[k - 1].fit < fit; k--) e.pick[k] = e.pick[k - 1];
    e.pick[k].song = song;
    e.pick[k].fit = fit;
}

/* the whole print, from the card */
static void compare(uint32_t song, int steps)
{
    /* the first block has most of the work, before anything is ruled out: not with places so near the end that the song would be
     * over before there is an answer */
    const int end = steps > PRINT_LONG && e.part < ANSWER ? ANSWER - e.part : 0;
    const int n = prints_read(song, 0, steps, e.steps, false);
    if (n <= end) return;
    print_find_song(e.f, song);
    print_find_look(e.f, e.steps, (size_t)(n - end));
}

/* For whoever looks on */
static void tell_left(void)
{
    if (e.phase != SEARCH || !e.count) { s_left = 0; return; }
    const uint32_t files = (e.count - e.next) + (uint32_t)(e.picks - e.pick_at) + (uint32_t)(e.fews - e.few_at);
    if (!e.all) { s_left = LEFT_IS | (files ? files : 1); return; }
    print_hit_t h;
    cand_t c[PRINT_BEST];
    int n;
    float sure = 0;
    print_find_best(e.f, (print_hit_t[PRINT_BEST]){ 0 }, &sure, kin, NULL);
    sure /= PRINT_SURE;
    const float all = came_back(c, &n, &h), most = all > sure ? all : sure;
    s_sure = most < 0 ? 0 : most > 0.99f ? 99 : (int)(most * 100);
    s_left = LEFT_IS;
}

/* A piece of the search that fits between two values. The thin prints of all songs pick some, the rough prints of those pick a few, and
 * only the whole prints of these are read. false:
 * nothing to do until the next value comes */
static bool look_on(void)
{
    if (e.phase != SEARCH || !e.part || e.all) return false;
    if (e.age != prints_age()) { idle(SECS(1)); return false; }             /* the prints were put in another order */
    print_info_t p;
    for (int i = 0; i < 16 && e.next < e.count; i++) {
        const uint32_t song = e.next;
        if (song < e.rough) {
            int steps;
            if (!roughs_near(song) && !disk_free()) { vTaskDelay(pdMS_TO_TICKS(20)); return true; }
            const uint8_t *thin = roughs_thin(song, &steps);
            if (thin && prints_get(song, &p)) pick(song, rough_fit_thin(e.thin, thin, steps));
            e.next++;
            continue;
        }
        if (e.again) { e.next = e.count; break; }            /* those were compared whole already */
        if (!disk_free()) { vTaskDelay(pdMS_TO_TICKS(20)); return true; }
        const bool is = prints_get(song, &p) && p.steps;
        if (is) compare(song, p.steps);
        roughs_add(song, is ? e.steps : NULL, p.steps);
        e.next++;
        return true;
    }
    if (e.next < e.count) return true;
    if (e.pick_at < e.picks) {
        if (!disk_free()) { vTaskDelay(pdMS_TO_TICKS(20)); return true; }
        for (int i = 0; i < 8 && e.pick_at < e.picks; i++) {
            int steps;
            const uint32_t song = e.pick[e.pick_at++].song;
            const uint8_t *rough = roughs_get(song, &steps);
            if (rough) rank(song, rough_fit(&e.heard, rough, steps));
        }
        return true;
    }
    while (e.few_at < e.fews && has_seen(e.few[e.few_at].song)) e.few_at++;
    if (e.few_at < e.fews) {
        if (!disk_free()) { vTaskDelay(pdMS_TO_TICKS(20)); return true; }
        const uint32_t song = e.few[e.few_at++].song;
        if (prints_get(song, &p)) compare(song, p.steps);
        saw(song);
        return true;
    }
    roughs_rest();
    print_find_all(e.f);
    e.all = e.fresh = true;
    e.sure = e.name;
    return true;
}

static void part(void)
{
    const int steps = print_find_steps(e.f);
    if (steps < PRINT_FIRST || (e.part && (steps < e.part + PART || (steps < PRINT_LONG && steps % PART)))) return;
    if (!print_find_part(e.f, read_some, NULL)) return;
    e.part = steps;
}

static void searching(const value_t *x)
{
    print_hit_t h;
    print_find_heard(e.f, x->v);
    const int before = e.part;
    part();
    if (!e.count) { idle(SECS(60)); return; }
    if (!e.all) return;
    const bool end = print_find_steps(e.f) >= PRINT_LONG;
    const bool ask = e.fresh || e.part != before || end;     /* at once when the last song was compared */
    e.fresh = false;
    if (ask && print_find_answer(e.f, &h, read_some, kin, NULL)) {
        /* The songs were picked by what was heard at the beginning. The one that is on may have come later, and this one only sounds like
         * it: so they are picked once more, by what is heard now, before one is named. Without that 3 of 1,872 were wrong, with it none */
        if (e.sure) { found(&h); return; }
        e.again = e.name = true;
        look_at_all(ROUGH);
        return;
    }
    e.sure = e.again = e.name = false;
    /* What was heard at first, 5 s perhaps, may have picked the wrong ones: so again whenever there is half as much more. Waiting for the end
     * with that took 49 s */
    const int since = e.part - e.old;                        /* the room was heard before the song began: only by what came since the search began */
    if (!end && e.part != before && e.looked < PRINT_FULL && since >= e.looked + (e.looked / 2 > PART ? e.looked / 2 : PART)) {
        e.again = true;
        look_at_all((uint32_t)since * TONES_STEP < ROUGH ? (uint32_t)since * TONES_STEP : ROUGH);
        return;
    }
    if (!end || e.part < PRINT_LONG) return;
    /* Before it gives up, what the rough prints left out is looked at again, further down the list */
    if (!e.last_look) { e.last_look = e.again = true; look_at_all(ROUGH); return; }
    if (sure_by_now(&h)) { ESP_LOGI(TAG, "sure by several searches"); found(&h); return; }
    ESP_LOGI(TAG, "no answer after %d steps, %d of them old: the search goes on", print_find_steps(e.f), e.old);
    /* Some of this may have been the song before, or talk: again, from the newest both ways, for as long as it takes */
    idle_since(e.now - LATE);
}

/* The file that was named doesn't fit any more, and another that did all along still does: it was that one. Still the same listen */
static void instead(int file)
{
    const bool same = kin(NULL, e.file[file].song, e.song);
    e.is = file;
    e.song = e.file[file].song;
    e.info = e.file[file].info;
    if (same) return;                                        /* only another file of it */
    ESP_LOGI(TAG, "it is another song, much like it");
    lib_track_t *t = malloc(sizeof *t);
    if (t && e.on && song_of(e.info.file, t)) show(t->id);
    free(t);
}

/* How well it fits where it fits best. Places that fit worse than that one for a while go, and so do those beyond the song's end, until one
 * is left. Tried 595 times: from the best place alone 6 lost the song, from all of them none */
static float places(const value_t *x)
{
    int best = 0, mine = -1;                                 /* mine: of the file that is named */
    for (int i = 0; i < e.places; i++) {
        const uint32_t at = e.now - 1 - e.at[i].begin, step = at / TONES_STEP;
        const int f = e.at[i].file;
        e.at[i].like = (int32_t)at >= 0 && step < (uint32_t)e.file[f].got ? print_go(&e.at[i].go, x->v, e.file[f].its + step * PRINT_STEP, at) : -1;
        if (e.at[i].like > e.at[best].like) best = i;
        if (f == e.is && (mine < 0 || e.at[i].like > e.at[mine].like)) mine = i;
    }
    const float like = e.at[best].like;
    if (like >= PRINT_IS_BACK && (mine < 0 || e.at[mine].like < 0)) { mine = best; instead(e.at[best].file); }      /* also at its end */
    if (mine >= 0) e.begin = e.at[mine].begin;
    if (e.places > 1 && like >= PRINT_IS_BACK) {             /* not while somebody talks */
        int n = 0;
        for (int i = 0; i < e.places; i++) {
            e.at[i].worse = e.at[i].like >= like - LESS ? 0 : e.at[i].worse + 1;
            if (e.at[i].worse < GONE) e.at[n++] = e.at[i];
        }
        e.places = n;
    }
    return like;
}

/* All that is left of the file that is named is one place. Others may fit as well: a single or an extended version of it fits as long as
 * they play the same, and which one it is may never show. If it was another one, that is named, and its place is told then */
static bool one_place(int *which)
{
    bool is = false;
    for (int i = 0; i < e.places; i++) {
        if (e.at[i].file != e.is) continue;
        if (abs((int32_t)(e.at[i].begin - e.begin)) > NEAR * TONES_STEP) return false;
        if (!is || e.at[i].like > e.at[*which].like) *which = i;
        is = true;
    }
    return is;
}

/* As long as there are several: which ones, by the file that is named, when one is gone or new */
static void tell_places(void)
{
    uint32_t mark[TD_PLACES];
    int n = 0;
    if (!e.on || e.placed) return;
    for (int i = 0; i < e.places && n < TD_PLACES; i++) {
        bool had = e.at[i].file != e.is || e.at[i].like < 0;
        for (int k = 0; k < n && !had; k++) had = abs((int32_t)(mark[k] - e.at[i].begin - e.at[i].phase)) <= NEAR * TONES_STEP;
        if (!had) mark[n++] = e.at[i].begin + e.at[i].phase;
    }
    if (!n || (n == e.marks && !memcmp(mark, e.mark, (size_t)n * sizeof *mark))) return;
    memcpy(e.mark, mark, sizeof mark);
    e.marks = n;
    td_nearby_places_t p = { .when = e.when, .n = (uint32_t)n };
    p.heard_ms = (e.now - e.first) * VALUE_MS;
    for (int i = 0; i < n; i++) p.ms[i] = SO_FAR(e.now - mark[i]);
    td_post(TD_EVT_NEARBY_PLACES, &p, sizeof p);
}

/* Once only one place is left it is known where in the song the room is: for whoever wants to go along with it */
static void tell_place(void)
{
    int is = 0;
    if (!e.on || !e.places || (e.placed && e.told == e.song && abs((int32_t)(e.begin - e.told_begin)) <= NEAR * TONES_STEP) || !one_place(&is)) return;
    /* the file it was compared with, not the best one of the song: another may begin with a longer pause */
    const uint32_t values = e.now - e.begin - e.at[is].phase;
    const td_nearby_at_t at = { library_of_file(e.info.file), SO_FAR(values), e.when };
    if (at.id == LIB_NONE) { ESP_LOGW(TAG, "its place is known, but its file isn't in the library"); return; }
    ESP_LOGI(TAG, "the room is %u s into it", (unsigned)(at.ms / 1000));
    ESP_LOGI(TAG, "shift %u, %u values waited, the microphone is %u ms late", (unsigned)e.at[is].phase, (unsigned)(m.sent - e.now), (unsigned)mic_late_ms());
    td_post(TD_EVT_NEARBY_AT, &at, sizeof at);
    e.placed = true;
    e.told = e.song;
    e.told_begin = e.begin;
}

/* is there anything else than a fan, or silence? */
static bool others(void) { return e.loud >= TONES_WORTH && tones_worth((const float (*)[TONES])e.late, LATE, e.now - TONES_WORTH, TONES_WORTH); }

/* The match only gets longer: sound is contiguous, so what comes has to be the song's next step. Without a word to anybody, until it
 * is over. When it can't be heard for a while its place goes on: it either comes back there, or not at all */
static void following(const value_t *x)
{
    const float like = places(x);
    const uint32_t at = e.now - 1 - e.begin, step = at / TONES_STEP;         /* this value's place in the song */
    if ((int32_t)at < 0) return;                             /* it begins in a moment */
    if (step >= e.info.steps && e.info.steps < PRINTS_LONG) {                /* that was its end */
        if (e.now - e.last <= GONE) e.last = e.begin + (uint32_t)e.info.steps * TONES_STEP;
        e.on = e.kept = false;
        write_down();
        show(LIB_NONE);
        if (e.phase == IDLE) idle(0);
        return;
    }
    /* beyond the 30 minutes there is a print of nobody can tell: it is taken to go on */
    const uint32_t gap = e.now - e.last;
    const bool fits = step < (uint32_t)e.file[e.is].got ? like >= (e.on && gap <= GONE ? PRINT_GOES_ON : PRINT_IS_BACK) : e.on && step >= PRINTS_LONG && at < e.info.ms / VALUE_MS;
    if (fits) {
        e.last = e.now;
        idle(0);                                             /* a word in between: no search */
        if (e.on) { tell_place(); tell_places(); return; }
        e.on = true;
        lib_track_t *t = malloc(sizeof *t);
        if (t && song_of(e.info.file, t)) show(t->id);
        free(t);
    } else if (!e.on) return;
    else if (gap == DOUBT && e.phase == IDLE) idle_since(e.now - DOUBT - TAIL / 2);        /* another one may be on since then */
    else if (gap > HOLD || (gap > GONE && gap % SECS(1) == 0 && !others())) { over(); show(LIB_NONE); }
}

/* When nothing is known for half a minute, and then half as often each time: what it has to go by, to tell a microphone that hears nothing from a search that finds nothing */
static void why_not(const value_t *x)
{
    if (e.on) { memset(&w, 0, sizeof w); return; }
    w.loud += x->level;
    const uint32_t late = m.sent - e.now;
    if (late > w.late) w.late = late;
    if (++w.n < SECS(30) << w.wait) return;
    if (!w.searches) { memset(&w, 0, sizeof w); return; }     /* a quiet room */
    const uint32_t wait = w.wait < 6 ? w.wait + 1 : 6;
    print_hit_t best[PRINT_BEST];
    float sure = 0;
    float like = 0;
    if (e.phase == SEARCH && e.all && print_find_best(e.f, best, &sure, kin, NULL)) like = best[0].like;
    ESP_LOGI(TAG, "nothing known for %u s: level %.0f, %u searches, %u moments without tones, %u values late; now %d steps, %s, best %.2f, ahead by %.2f",
             (unsigned)(w.n * VALUE_MS / 1000), w.loud / (float)w.n, (unsigned)w.searches, (unsigned)w.dull, (unsigned)w.late, e.phase == SEARCH ? print_find_steps(e.f) : 0,
             e.phase != SEARCH ? "not searching" : e.all ? "all compared" : "comparing", like, sure);
    (void)like;                                              /* the tests' log takes nothing */
    memset(&w, 0, sizeof w);
    w.wait = wait;
}

static void heard(const value_t *x)
{
    why_not(x);
    memcpy(e.late[e.now % LATE], x->v, sizeof e.late[0]);
    e.when = x->when;
    e.now++;
    if (x->level > 0) e.sound = true;
    else if (!e.sound && e.now == SECS(3)) ask_ends(EAR_NO_SOUND);        /* nothing at all, not even hiss: the app may not use the microphone */
    if (x->level >= EAR_QUIET) { e.loud++; e.still = 0; }
    else if (e.loud && ++e.still <= GONE) e.loud++;          /* a pause */
    else { e.loud = 0; if (e.phase == SEARCH) idle(0); }
    if (e.kept) following(x);
    if (!e.on && e.now - e.last > LOST) { e.kept = false; write_down(); }
    if (e.phase == SEARCH) searching(x);
    else if (e.loud && (int32_t)(e.now - e.wait_until) >= 0 && (!e.on || e.now - e.last >= DOUBT)) search();
}

static void stop(void)
{
    forget_files();
    mic_ear(NULL);
    s_on = false;
    s_left = 0;
    write_down();
    show(LIB_NONE);
    print_find_destroy(e.f);
    heap_caps_free(e.late);
    heap_caps_free(e.steps);
    heap_caps_free(e.its);
    heap_caps_free(e.thin);
    heap_caps_free(e.pick);
    tones_destroy(m.t);
    m.t = NULL;
    memset(&e, 0, sizeof e);
    power_work(false);
}

static bool start(void)
{
    power_work(true);                       /* waits here while the deck sleeps */
    memset(&e, 0, sizeof e);
    m.sum = 0;
    m.n = 0;
    m.lost = m.sent = 0;
    xQueueReset(s_q);
    m.t = tones_create(48000, 2, on_tones, NULL);
    e.f = print_find_create();
    e.late = heap_caps_malloc(LATE * sizeof *e.late, MALLOC_CAP_SPIRAM);
    e.steps = heap_caps_malloc(PRINTS_LONG * PRINT_STEP, MALLOC_CAP_SPIRAM);
    e.its = heap_caps_malloc(PRINTS_LONG * PRINT_STEP, MALLOC_CAP_SPIRAM);
    e.pick = heap_caps_malloc(PICK_LAST * sizeof *e.pick, MALLOC_CAP_SPIRAM);
    e.thin = heap_caps_get_free_size(MALLOC_CAP_INTERNAL) >= sizeof *e.thin + 96 * 1024 ? heap_caps_malloc(sizeof *e.thin, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT) : NULL;      /* 16 KB, read all the time: inside where there is plenty */
    if (!e.thin) e.thin = heap_caps_malloc(sizeof *e.thin, MALLOC_CAP_SPIRAM);
    if (m.t && e.f && e.late && e.steps && e.its && e.pick && e.thin && mic_ear(on_sound) == ESP_OK) { ESP_LOGI(TAG, "listening"); return s_on = true; }
    stop();
    return false;
}

/* also with the library open or a tape stopped: the deck then keeps its speaker, but it is silent */
static bool idles(void) { const deck_state_t s = app_state_get(); return s == DECK_STOPPED || (s == DECK_SPEAKER_PICK && !spk_out_running()); }

static bool wanted(void)
{
    bool want = false;
    if (s_asked == EAR_ON) {
        if (!(idles() || (app_state_get() == DECK_PAUSED && !spk_out_running())) || power_rest()) ask_ends(EAR_OFF);
        else if (!prints_count()) ask_ends(EAR_NO_PRINTS);
        else want = true;
    }
    return want;
}

static void nap(int ms) { for (; ms > 0 && s_asked != EAR_ON; ms -= 100) vTaskDelay(pdMS_TO_TICKS(100)); vTaskDelay(pdMS_TO_TICKS(100)); }      /* the button has it look at once */
static void ear_task(void *arg)
{
    (void)arg;
    static value_t x;
    disk_back();
    for (;;) {
        if (!s_on) {
            nap(1000);
            if (wanted() && !start()) { ask_ends(EAR_NO_SOUND); nap(10000); }
            continue;
        }
        if (!mic_ear_on() || !wanted()) { stop(); nap(3000); continue; }      /* somebody took them: he comes first */
        if (m.lost) { ESP_LOGW(TAG, "the search was too slow"); m.lost = 0; if (e.phase != IDLE) idle(0); }
        const bool more = look_on();
        if (more || e.phase != SEARCH) tell_left();
        if (xQueueReceive(s_q, &x, more ? 0 : pdMS_TO_TICKS(TICK_MS)) == pdTRUE) heard(&x);
    }
}

bool ear_listening(void) { return s_on; }

bool ear_init(void)
{
    s_q = xQueueCreateWithCaps(QUEUE, sizeof(value_t), MALLOC_CAP_SPIRAM);
    /* the core with the SIMD instructions; after everything else but the workbench */
    return s_q && xTaskCreatePinnedToCoreWithCaps(ear_task, "ear", 10240, NULL, 2, NULL, 1, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) == pdPASS;
}
#endif
