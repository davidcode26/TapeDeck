#include "bt/bt_known.h"
#include "bt/bt_source.h"
#include "ui/ui_stripes.h"
#include "ui/ui_glide.h"
#include "ui/ui_find.h"
#include "app/disk.h"
#include "app/psram.h"
#include "ui/ui_icons.h"
#include "audio/ear.h"
#include "app/app_events.h"
#include "app/app_state.h"
#include "board/board.h"
#include "board/amp_pick.h"
#ifdef TD_HEADLESS
#include "board/headless.h"
#endif
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "lib/filters.h"
#include "lib/finder.h"
#include "lib/fits.h"
#include "lib/library.h"
#include "lib/lines.h"
#include "lib/path_look.h"
#include "lib/thumbs.h"
#include "app/called.h"
#include "rec/recorder.h"
#include "server/decks.h"
#include "play/player.h"
#include "ui/ui_lyrics.h"
#include "ui/ui_details.h"
#include "ui/ui_parts.h"
#include "ui/ui_taping.h"
#include "ui/ui_text.h"
#include "work/listener.h"

#ifdef TD_RADIO_FIND
#include "radio/browse.h"
#endif
#include <stdatomic.h>
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define F14    (up_font_14())
#define C_PLAYS  lv_color_hex(0x4A3416)                       /* the row of the song that plays */
#define SOON "Listening to it now, this takes a moment..."
#define C_PLAYS2 lv_color_hex(0x7A5418)                       /* and the part of it */
#define F20    (&lv_font_montserrat_20)
#define BAR_H  48
#define KEEP_SOON 40                                         /* 2 s after the last tap, 10 s after the list was moved */
#define KEEP_LATE 200
#define FW     UI_UP_W                                       /* it is upright */
#define FH     UI_UP_H
#if defined(TD_ON_A_PHONE) && defined(TD_STORE)
#define NO_SONGS "No songs yet. Import some: the gear above, then STORAGE.%.0s"
#elif defined(TD_ON_A_PHONE)
#define NO_SONGS "No songs yet. Import a folder of them (DECK, then the gear), or record some with REC on the deck.%.0s"
#else
#define NO_SONGS "No songs yet. Press REC on the deck, connect your phone to \"%s\" and play something, or copy music to TapeDeck/Library on the SD card from a computer."
#endif
#define PLAY_H 52                                            /* the player */
#define ROW_H  58                                            /* a song */
#define HEAD_H 64
#define PART_H 46
#define NOTE_H 48
#define NEAR   160                                           /* rows this far out of view are there already */
#define ROWS   32
#define PIC    (THUMB_S * THUMB_S)
#define BANDS_H 20           /* as on the cassette */
#define EARLIER 24
#define TERMS  (FIND_TERMS * 2)
#define C_WHITE lv_color_hex(0xFFFFFF)

enum { S_NONE, S_INFO = 2 };                                 /* what is open under a song. 1 was its parts, in what earlier versions kept */

/* A song that has something of its own: only those that were looked at closely */
typedef struct {
    uint32_t     at;                                         /* which one of the list */
    uint8_t      show;
    int32_t      h;                                          /* of its info */
    find_part_t *part; int parts; bool part_there, asked;
    find_term_t *about; uint32_t abouts; bool about_there, known;      /* known: it was listened to, so others can be compared with it */
    bool         wants, will, new;                           /* it was opened to see what is only known when it was listened to; that is to come soon */
} drop_t;

/* A heading and what is under it: more headings, or songs */
typedef struct group group_t;
struct group {
    group_t    *up;
    find_term_t term;
    uint64_t    key;                                         /* which one it is, whatever its place */
    uint32_t    song, songs, of, covers[4];
    int8_t      from;                                        /* top: which filter */
    int         d;                                           /* how deep: 0 the outermost, -1 all of the list */
    int         at; bool fine;                               /* what it is divided by: s.by[at], or before that once more by its own kind, into the finer ones */
    bool        every;                                       /* top: "Songs", over all the others, always */
    bool        top, open, info, there;                      /* top: over the list, for a filter. there: what is in it is known */
    find_term_t *about; uint32_t abouts; bool about_there, known;      /* known: it was listened to, so others can be compared with it */
    int32_t     h, info_h;
    group_t    *kid; uint32_t kids;
    uint32_t   *id, n;                                       /* FIND_OUT: shown, though it doesn't fit */
    drop_t     *drop; uint32_t drops, room;
    uint32_t    under_of; int under;                         /* the heading in it that this song (and 1) stands under. -1: none */
};

/* What was opened or closed by hand, by what it is and not by its place */
typedef struct { uint64_t key; uint32_t song; uint8_t what, is; } flip_t;     /* song LIB_NONE: a heading; what: 0 open, 1 info */
/* A look at the radio, instead of songs: how the stations are filtered, what is open, and how far it is scrolled. See ui_find_air.h */
#ifdef TD_RADIO_FIND
typedef struct {
    sl_by_t    by[BROWSE_LEVELS]; int n;                     /* divided by these */
    char       name[BROWSE_NAME];                            /* only stations with this in their names. "": all */
    sl_where_t in;                                           /* only there */
    char       country[48];                                  /* its name */
    area_t     open[BROWSE_LEVELS]; int opened;
    int32_t    y;
} air_view_t;
#else
typedef struct { char none; } air_view_t;
#endif
typedef struct { find_term_t t[FIND_TERMS]; int n, level; flip_t *flip; uint32_t flips; int32_t y; air_view_t *air; } search_t;        /* air: instead of the others */

typedef enum { I_HEAD, I_SONG, I_NOTE } item_kind_t;
typedef struct { item_kind_t kind; group_t *g; uint32_t i; int32_t y, h; } item_t;
typedef struct {
    item_t    is;
    lv_obj_t *o, *pic, *bands, *boxes;                      /* bands: a song on its album's heading, which has the cover: that one's two colours */
    lv_obj_t *marks;                                         /* over all of it: the places where it may be */
    lv_obj_t *bar; int32_t bar_w;                            /* a song that plays: its background as far as it has played */
    lv_image_dsc_t dsc;
    uint32_t  id, cover[4];
    lv_obj_t *name, *sub;                                    /* late: what is on the card of the song, its title first, isn't there yet: words_come */
    bool      used, stays, wait, plays, redo, late, far;           /* far: a song of a deck that isn't here, or the heading of one, when the row was made */
    int       shown;                                         /* the part that was brought into view, from 1 */
} row_t;

/* The sections of a song: the apps. A board shows none, also none that another deck found, and doesn't look for them */
#ifdef TD_NO_PRINTS
#define SECTIONS 0
#else
#define SECTIONS 1
#endif

typedef enum { J_HEADS, J_SONGS, J_COPIES, J_TOP, J_PARTS, J_ABOUT, J_PLAY, J_VALUES, J_UNDER, J_TABLES, J_CLOSE } job_kind_t;
typedef struct {
    job_kind_t what;
    uint32_t   gen, id, first, ms;
    bool       fresh;                                        /* the library was changed: look at it anew */
    bool       only;                                         /* and albums without what doesn't fit */
    find_term_t t[TERMS]; int n;
    find_kind_t by;
    char       typed[80];
    group_t   *g;                                            /* only for whoever asked: the worker doesn't look into it */
    uint32_t   at;
    uint32_t  *mine, mines;                                  /* J_PLAY: the list the song was tapped in */
    find_term_t *first_of; int firsts;                       /* J_UNDER: rather one of these headings, if the song is in it */
    /* the answer */
    find_head_t *head; find_part_t *part; find_term_t *about; find_value_t *value; uint32_t *ids;
    uint32_t   count, heard, need; int parts, under; bool asked, ok;            /* need: nothing was found, as so many songs would have to be listened to first */
    bool       new;                                          /* nobody has listened to the song */
    bool       known;                                        /* J_ABOUT: it was listened to, or a song of its was */
    bool       fine;                                         /* the headings are of the finer kinds */
    bool       again, will;                                  /* again: they had their turn. will: they have it now */
} job_t;

static struct {
    lv_obj_t *scr, *box, *space, *head, *back;
    lv_obj_t *tool[3], *follow_l, *ear_i;                    /* new, follow or the ear, deeper */
    lv_obj_t *title, *who, *words, *words_in, *words_l, *words_b, *play_l, *letter, *letter_l, *letter_up, *mode_s, *mode_r, *mode_b;
    row_t     row[ROWS];
    lv_obj_t *dead[64]; int deads;                           /* rows that go when no finger is down: one of them may be what it holds on to */
    uint16_t *px;                                            /* ROWS pictures, and four to put together */
    lv_obj_t *prog, *prog_l;                                 /* what goes on for long, and how far it is */
    int32_t   prog_h;                                        /* 0: nothing does */
    int32_t   head_h;
    bool      read;                                          /* what was searched for before the start is known */
    int       keep;                                          /* in so many turns of the timer it is all written down; 0: it is */
    lv_obj_t *shelf_b;

    search_t  now;
    search_t *old; int olds;                                 /* the last one last */
    bool      hours;                                         /* the header over everything says how many; not yet while the library is looked through */
    bool      eared;                                         /* the ear was used since something played last */
    search_t  from; bool has_from;                           /* the one that plays */
    struct { uint64_t key[TERMS]; int n, base; } home;       /* the headings that what plays was started in, the outermost first; a song may stand in others as well. base: how many of them it stays in: all but its album */
    group_t   root, *tops; int ntops;
    find_term_t extra;                                       /* the name that was tapped, while it is asked what to do with it */
    uint32_t  firsts;
    uint32_t  need, left; bool will, again;                  /* as in job_t; and how many of them aren't done */
    int       swiped; int32_t swiped_x;                      /* a header that a finger pushes out to the side, and 1; 0: none. And how far */
    int       held, held_to; int32_t held_y; bool was_held;  /* a header that a finger carries, and 1; 0: none. Where it would go, and how far it is from its place */
    find_kind_t by[FIND_TERMS]; int nby; bool one;           /* one album: its own row stands over its songs */
    int       words_h;                                       /* of the panel with the lyrics; 0: closed */
    uint32_t  words_begin;                                   /* when the room's song began */
    bool      words_have, words_timed, words_room, words_want;      /* room: of what the ear hears; want: those of what plays are to be seen, as soon as it has any */
    uint32_t  newest;                                        /* the recording ended then: the last song of it is still to come. 0: no */
    bool      titled;                                        /* something plays, or is paused */
    bool      wanted;                                        /* the key for it was pressed: a search without what plays gives way to one that has it */
    bool      reach;                         /* ui_find_reach */
    bool      dirty, rebar, none, busy_rows, moving, follow, reveal, hunt, active, by_hand;       /* by_hand: the list was moved by a finger since it last went along */

    uint32_t  song, pos, dur; bool playing, waits;           /* what plays, or is on in the room */
    struct { uint32_t song, pos, dur; } own;                 /* near: what is in the player meanwhile */
    bool      near, placed, ended, unfold;                   /* near: `song` is on in the room, or was the last that was (ended). placed: `pos` is known, and near_at is when it was 0. unfold: the headings over it are to be opened */
    uint32_t  near_at;
    struct { uint32_t ms[TD_PLACES], heard, at; int n; } may;                /* not placed yet: where it may have been at that tick, after so much was heard */
    ear_now_t ear;                                           /* as it was last shown */
    find_part_t *part; int parts; uint32_t part_of;
    struct { bool on; find_term_t t[TERMS]; int n; uint32_t first, ms, *mine, mines; bool only; } play;

    /* the panel over it */
    lv_obj_t *pan, *pan_body, *field, *keys;
    find_kind_t kind; int term; bool either, look;           /* either: another value beside those it has */
    char      typed[LIB_PATH_MAX];
    find_value_t *value; uint32_t values; bool values_there;
    path_look_t *path; int paths; uint32_t path_seen; bool path_done;     /* what is found while a path is typed */
    up_list_t list; lv_obj_t *l_name[UL_ROWS], *l_sub[UL_ROWS];

    char    (*set)[FILTERS_TEXT]; int sets;

    job_t     job;
    bool      busy, stale, close;
    bool      news;                                          /* songs came or went: take_in */
    bool      decked;                                        /* a device has its first songs, or none any more, and there is a heading for each */
    uint32_t  decks;                                         /* library_decks, as of then */
    uint32_t  changed;                                       /* lv_tick: the library changed last, and the tables are to be made anew. 0: no */
    struct { uint64_t key[8]; int n; uint32_t id; int32_t off; bool on; } at;      /* the row the list goes back to (again_here): its headings, and which song of the last one */
    uint32_t  in_front;                                      /* lv_tick: the app came to the front then */
    lv_obj_t *fourth;                                        /* the key to the deck, or the gear */
    atomic_uint gen;
    atomic_bool done;
    SemaphoreHandle_t go;
    TaskHandle_t task;
    uint32_t  heard, tried, thumb_gen, thumb_late, away, line_gen;
    bool      reads;                                         /* find.tsv is being read: kept_take */
} s IN_PSRAM;

static void choose(find_kind_t k, int term, bool either);
static void decks_seen(void);

/* ---- the worker: one question at a time ---- */
static _Atomic bool s_rest, s_cut;                           /* ui_find_rest; cut: the answer isn't whole */
static bool wanted(void *ctx)
{
    (void)ctx;
    if (s_rest) { s_cut = true; return false; }
    return s.job.what == J_PLAY || s.job.gen == atomic_load(&s.gen);
}

static void put_together(job_t *j)                           /* what was tapped plays with its heading; before it and after it comes what is there in the list */
{
    uint32_t n = 0, top = 0, last = 0;
    for (uint32_t i = 0; i < j->mines; i++) if (j->mine[i] > top) top = j->mine[i];
    uint8_t *in = calloc(top / 8 + 1, 1);
    uint32_t *out = malloc(((size_t)j->count + j->mines + 1) * sizeof *out);
    if (!in || !out) { free(in); free(out); return; }
    for (uint32_t i = 0; i < j->mines; i++) in[j->mine[i] / 8] |= (uint8_t)(1 << j->mine[i] % 8);
#define MINE(id) ((id) <= top && in[(id) / 8] >> (id) % 8 & 1)
    for (uint32_t i = 0; i < j->count; i++) if (MINE(j->ids[i])) last = i;
    for (uint32_t i = 0; i < last; i++) if (!MINE(j->ids[i])) out[n++] = j->ids[i];
    memcpy(out + n, j->mine, j->mines * sizeof *out);
    n += j->mines;
    for (uint32_t i = last; i < j->count; i++) if (!MINE(j->ids[i])) out[n++] = j->ids[i];
#undef MINE
    free(in);
    free(j->ids);
    j->ids = out;
    j->count = n;
}
static int under(finder_t *f, const job_t *j)
{
    for (int k = 0; k < j->firsts; k++) for (uint32_t i = 0; i < j->count; i++) if (finder_same(&j->head[i].term, &j->first_of[k])) { if (finder_under(f, &j->head[i], 1, j->id) == 0) return (int)i; break; }
    return finder_under(f, j->head, j->count, j->id);
}
static void answer(finder_t *f, job_t *j)
{
    j->heard = finder_heard(f);
    switch (j->what) {
    case J_HEADS: j->ok = (j->head = j->fine ? finder_inner(f, j->t, j->n, &j->count) : finder_heads(f, j->t, j->n, j->by, &j->count)) != NULL; break;
    case J_SONGS: j->ok = (j->ids = finder_songs(f, j->t, j->n, &j->count)) != NULL; break;
    case J_COPIES: j->count = library_files(j->id, &j->ids); j->ok = j->ids != NULL; break;
    case J_TOP:   j->ok = (j->head = finder_heads(f, j->t, 1, (find_kind_t)j->t[0].kind, &j->count)) != NULL; break;
    case J_PARTS: if (SECTIONS) j->part = finder_parts(f, j->id, j->t, j->n, &j->parts, &j->asked); j->new = !j->part && !library_scape(j->id); j->ok = true; break;
    case J_ABOUT: j->about = finder_about(f, j->id, j->n ? j->t : NULL, j->n, &j->count); 
        j->known = j->id != LIB_NONE ? finder_known(f, j->id) : j->n && finder_known_any(f, &j->t[j->n - 1]);
        j->new = j->id != LIB_NONE && !library_scape(j->id) && !j->known; j->ok = true; break;
    case J_VALUES: j->value = finder_values(f, j->t, j->n, j->by, j->typed, &j->count); j->ok = true; break;
    case J_UNDER: j->head = j->fine ? finder_inner(f, j->t, j->n, &j->count) : finder_heads(f, j->t, j->n, j->by, &j->count); j->under = j->head ? under(f, j) : -1; j->ok = true; break;
    case J_PLAY:
        j->ok = (j->ids = finder_order(f, j->t, j->n, j->only, &j->count)) != NULL;
        if (j->ok && j->mine) put_together(j);
        break;
    default: break;
    }
    j->need = 0;
    if ((j->what == J_HEADS || j->what == J_SONGS) && !j->count) {
        uint32_t id[LISTENER_ASKED];
        j->need = finder_unheard(f, j->t, j->n, id, LISTENER_ASKED);
        j->will = j->need && !j->again && listener_ask(id, j->need);
    }
}
static void answer_drop(job_t *j)
{
    finder_heads_free(j->head, j->count);
    finder_values_free(j->value, j->count);
    if (j->about) finder_drop(j->about, (int)j->count);
    free(j->about); free(j->part); free(j->ids);
    j->head = NULL; j->value = NULL; j->about = NULL; j->part = NULL; j->ids = NULL;
    j->count = 0; j->parts = 0; j->ok = false;
}
static void worker(void *arg)
{
    finder_t *f = NULL;
    uint32_t news[2] = { 0 };                                /* library_news, when it was opened */
    (void)arg;
    for (;;) {
        xSemaphoreTake(s.go, portMAX_DELAY);
        job_t *j = &s.job;
        if (j->what == J_CLOSE || (j->fresh && !finder_again(f))) {
            if (f && j->what != J_CLOSE) {
                uint32_t is[2];
                library_news(is);
                (void)is;
                ESP_LOGI("find", "starts over: %u changes to songs, others' songs came or went %u times, tables %s", (unsigned)(is[0] - news[0]), (unsigned)(is[1] - news[1]), finder_old(f) || !finder_heard(f) ? "anew" : "as they were");
            }
            finder_close(f);
            f = NULL;
        }
        for (int go = 0; go < 2 && j->what != J_CLOSE; go++) {       /* twice if the tables were made anew meanwhile */
            const uint32_t t0 = lv_tick_get();
            if (!f) library_news(news);
            if (!f && !(f = finder_open(TD_ROOT))) break;
            const uint32_t t1 = lv_tick_get();
            disk_sum_t d0;
            disk_sum(&d0);
            (void)t0, (void)t1, (void)d0;                       /* the tests have no log */
            finder_on(f, wanted, NULL);
            answer(f, j);
            char of[40] = "";                         /* what it was about: the kinds of its terms */
            for (int i = 0, k = 0; i < j->n && k < (int)sizeof of - 4; i++) k += snprintf(of + k, sizeof of - (size_t)k, " %d%s", j->t[i].kind, j->t[i].text ? "=" : "");
            disk_sum_t d1;
            disk_sum(&d1);
            (void)of, (void)d1;
            ESP_LOGI("find", "opened in %u ms, answered in %u ms (question %d by %d of%s), %u reads of %u KB meanwhile", (unsigned)(t1 - t0), (unsigned)(lv_tick_get() - t1), (int)j->what,
                     (int)j->by, of, (unsigned)(d1.reads - d0.reads), (unsigned)((d1.read - d0.read) / 1024));
            if (!finder_old(f)) break;
            finder_close(f);
            f = NULL;
            if (!go) answer_drop(j);
        }
        atomic_store(&s.done, true);
    }
}

/* ---- terms ---- */
static bool single(int k) { return k >= FK_LIKE || k == FK_COPY || FIND_ORDERS(k); }                /* there is one of it at most */
static bool counted(int k) { return k == FK_GENRE || k == FK_FORMAT || k == FK_YEAR || k == FK_DECK; }      /* its values are looked up, with how many songs each has */
static bool named(int k)  { return k == FK_ARTIST || k == FK_ALBUM; }
static bool divides(int k) { return !FIND_ORDERS(k) && k != FK_TITLE; }       /* without a value */
static bool several(const char *t) { return t && strchr(t, FIND_OR); }
static bool one_each(int k) { return k == FK_ALBUM || k == FK_GENRE || k == FK_FORMAT || k == FK_YEAR; }       /* a file has one: two can't both fit, but words of its name can */
static bool apart(int k)  { return named(k) || k == FK_GENRE || k == FK_FORMAT || k == FK_YEAR; }     /* a song mostly has one of these: two of them at once would hardly find any */
static bool exact(const find_term_t *t) { return t->text && !t->other && !FIND_IS_WORDS(t->text) && !several(t->text); }
static int  terms_copy(find_term_t *to, const find_term_t *t, int n)
{
    int m = 0;
    for (int i = 0; i < n; i++) if (finder_copy(&to[m], &t[i])) m++;
    return m;
}
static uint64_t mix(uint64_t h, const find_term_t *t)
{
    h = (h ^ t->kind ^ (t->other ? 128u : 0u)) * 1099511628211u;
    for (const char *p = t->text; p && *p; p++) h = (h ^ (uint8_t)*p) * 1099511628211u;
    return h;
}
static void terms_name(const find_term_t *t, int n, char *out, size_t cap)
{
    size_t at = 0;
    *out = 0;
    for (int i = 0; i < n && at + 1 < cap; i++) {
        if (at) at += (size_t)snprintf(out + at, cap - at, ", ");
        if (at < cap) { finder_name(&t[i], out + at, cap - at); at += strlen(out + at); }
    }
}
static bool blank(void) { return !s.now.n; }                 /* no header: all songs */
static lines_all_t all_of(void) { lines_all_t a; lines_all(&a); return a; }
static bool none(void) { return blank() && !all_of().count; }

/* ---- what is open ---- */
static flip_t *flip_of(uint64_t key, uint32_t song, uint8_t what)
{
    for (uint32_t i = 0; i < s.now.flips; i++) if (s.now.flip[i].key == key && s.now.flip[i].song == song && s.now.flip[i].what == what) return &s.now.flip[i];
    return NULL;
}
static void flip(uint64_t key, uint32_t song, uint8_t what, uint8_t is)
{
    flip_t *f = flip_of(key, song, what);
    if (!f) {
        flip_t *more = realloc(s.now.flip, (s.now.flips + 1) * sizeof *more);
        if (!more) return;
        s.now.flip = more;
        f = &more[s.now.flips++];
    }
    *f = (flip_t){ key, song, what, is };
    s.keep = KEEP_SOON;
}
static int     deepest(void) { int n = s.nby; for (int i = 0; i < s.nby; i++) n += finder_finer(&(find_term_t){ (uint8_t)s.by[i], false, NULL }); return n; }      /* so many headings can be in each other */

/* What plays has the room up to this far from the right end: up to the key for songs with a part like this one, which only the apps have */
#ifdef TD_NO_PRINTS
#define PLAY_END 84
#else
#define PLAY_END 160
#endif

/* ---- the tree ---- */
static void group_empty(group_t *g)
{
    for (uint32_t i = 0; i < g->kids; i++) { group_empty(&g->kid[i]); free(g->kid[i].term.text); }
    for (uint32_t i = 0; i < g->drops; i++) { drop_t *d = &g->drop[i]; free(d->part); if (d->about) finder_drop(d->about, (int)d->abouts); free(d->about); }
    if (g->about) finder_drop(g->about, (int)g->abouts);
    free(g->about); free(g->kid); free(g->id); free(g->drop);
    g->about = NULL; g->kid = NULL; g->id = NULL; g->drop = NULL;
    g->abouts = g->kids = g->n = g->drops = g->room = 0;
    g->there = g->about_there = false;
}
static uint32_t drop_from(const group_t *g, uint32_t at)     /* the first drop at this song or after it */
{
    uint32_t lo = 0, hi = g->drops;
    while (lo < hi) { const uint32_t m = (lo + hi) / 2; if (g->drop[m].at < at) lo = m + 1; else hi = m; }
    return lo;
}
static drop_t *drop_at(const group_t *g, uint32_t at) { const uint32_t i = drop_from(g, at); return i < g->drops && g->drop[i].at == at ? &g->drop[i] : NULL; }
static drop_t *drop_make(group_t *g, uint32_t at)
{
    const uint32_t i = drop_from(g, at);
    if (i < g->drops && g->drop[i].at == at) return &g->drop[i];
    if (g->drops == g->room) {
        drop_t *more = realloc(g->drop, (g->room ? g->room * 2 : 8) * sizeof *more);
        if (!more) return NULL;
        g->drop = more;
        g->room = g->room ? g->room * 2 : 8;
    }
    memmove(&g->drop[i + 1], &g->drop[i], (g->drops - i) * sizeof *g->drop);
    g->drops++;
    g->drop[i] = (drop_t){ .at = at, .h = NOTE_H };
    return &g->drop[i];
}
static int32_t drop_h(const drop_t *d) { return ROW_H + (d->show == S_INFO ? d->h : 0); }
static int32_t own_h(const group_t *g) { return g == &s.root ? 0 : HEAD_H + (g->info ? g->info_h : 0); }
static bool    leaf(const group_t *g) { return !g->fine && g->at >= s.nby; }
static find_kind_t by_of(const group_t *g) { return g->fine ? (find_kind_t)g->term.kind : s.by[g->at]; }
static int32_t songs_h(const group_t *g, uint32_t to)        /* of the first ones */
{
    int32_t h = (int32_t)to * ROW_H;
    for (uint32_t i = 0; i < g->drops && g->drop[i].at < to; i++) h += drop_h(&g->drop[i]) - ROW_H;
    return h;
}
static void measure(group_t *g)
{
    g->h = own_h(g);
    if (!g->open || g->top) return;
    if (!g->there) { g->h += leaf(g) && g->songs ? (int32_t)(g->of > g->songs ? g->of : g->songs) * ROW_H : NOTE_H; return; }
    if (!g->kids && !g->n) { g->h += NOTE_H; return; }
    for (uint32_t i = 0; i < g->kids; i++) g->h += g->kid[i].h;
    g->h += songs_h(g, g->n);
}
static void grown(group_t *g) { for (; g; g = g->up) measure(g); s.dirty = true; }

static int32_t top_of(const group_t *g)                      /* where it begins, from the top of all */
{
    int32_t y = 0;
    if (g->top) { for (const group_t *t = s.tops; t < g; t++) y += t->h; return y; }
    if (g == &s.root) { for (int i = 0; i < s.ntops; i++) y += s.tops[i].h; return y; }
    y = top_of(g->up) + own_h(g->up);
    for (const group_t *k = g->up->kid; k < g; k++) y += k->h;
    return y;
}
static int32_t place_of(const item_t *it) { return top_of(it->g) + (it->kind == I_HEAD ? 0 : own_h(it->g)) + (it->kind == I_SONG ? songs_h(it->g, it->i) : 0); }

static int path_of(const group_t *g, find_term_t *t)         /* not copied */
{
    if (g->top) { t[0] = g->term; return 1; }
    int n = 0;
    if (g == &s.root) { for (int i = 0; i < s.now.n; i++) if (s.now.t[i].text || FIND_ORDERS(s.now.t[i].kind)) t[n++] = s.now.t[i]; return n; }
    n = path_of(g->up, t);
    if (n && FIND_IS_FOLDER(&g->term) && FIND_IS_FOLDER(&t[n - 1]) && !t[n - 1].other && !several(t[n - 1].text)) n--;      /* a folder says which ones it is in */
    if (n < TERMS) t[n++] = g->term;
    return n;
}

/* ---- rows ---- */
static row_t *row_of(lv_event_t *e)
{
    lv_obj_t *o = lv_event_get_current_target(e);
    while (o && lv_obj_get_parent(o) != s.box) o = lv_obj_get_parent(o);
    for (int i = 0; o && i < ROWS; i++) if (s.row[i].used && s.row[i].o == o) return &s.row[i];
    return NULL;
}
static void row_drop(row_t *r)
{
    lv_obj_set_hidden(r->o, true);
    if (s.deads == (int)(sizeof s.dead / sizeof *s.dead)) lv_obj_delete(r->o); else s.dead[s.deads++] = r->o;
    memset(r, 0, sizeof *r);
}
static bool holds(const group_t *g);
static void redo(const group_t *g, bool head, uint32_t i)
{
    for (int k = 0; k < ROWS; k++) if (s.row[k].used && s.row[k].is.g == g && (s.row[k].is.kind == I_HEAD) == head && (head || s.row[k].is.i == i)) s.row[k].redo = true;
    s.dirty = true;
}
static void redo_all(void) { for (int k = 0; k < ROWS; k++) s.row[k].redo = true; s.dirty = true; }
static void bury(void)                                       /* when no finger is down */
{
    if (!s.deads) return;
    for (lv_indev_t *i = lv_indev_get_next(NULL); i; i = lv_indev_get_next(i)) if (lv_indev_get_state(i) == LV_INDEV_STATE_PRESSED) return;
    while (s.deads) lv_obj_delete(s.dead[--s.deads]);
}

static lv_obj_t *flex(lv_obj_t *p, int x, int y, int w, int gap)
{
    lv_obj_t *o = up_box(p, x, y, w, 10, C_ROW, 0);
    lv_obj_set_style_bg_opa(o, LV_OPA_TRANSP, 0);
    lv_obj_set_height(o, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(o, LV_FLEX_FLOW_ROW_WRAP);
    lv_obj_set_style_pad_gap(o, gap, 0);
    return o;
}
/* a button as wide as its words */
static lv_obj_t *word(lv_obj_t *p, int h, const char *t, bool on, lv_event_cb_t cb, void *arg)
{
    char b[340];
    lv_obj_t *l, *o = up_button(p, 0, 0, 10, h, "", &l, cb ? cb : NULL, arg);
    ui_text(b, sizeof b, t);
    lv_label_set_text(l, b);
    lv_point_t size;
    lv_text_get_size(&size, b, F14, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
    int32_t w = size.x + 24;
    if (w > FW - 60) { w = FW - 60; lv_obj_set_width(l, w - 20); lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_DOTS); lv_obj_set_height(l, lv_font_get_line_height(F14)); }
    lv_obj_set_width(o, w);
    up_lit(o, l, on);
    if (!cb) {                                               /* it is a filter already */
        lv_obj_set_clickable(o, false);
        lv_obj_set_style_border_color(o, C_LINE, 0);
        lv_obj_set_style_text_color(l, C_MUTED, 0);
    }
    return o;
}
/* a heading of a device: it isn't here now. Of several: none of them is */
static bool gone(const find_term_t *t)
{
    if (t->kind != FK_DECK || !t->text || t->other) return false;
    for (const char *p = t->text; p; p = strchr(p, FIND_OR), p = p ? p + 1 : NULL) {
        char v[LIB_DECK_NAME];
        snprintf(v, sizeof v, "%.*s", (int)strcspn(p, (char[]){ FIND_OR, 0 }), p);
        if (decks_reach_name(v)) return false;
    }
    return true;
}
/* text: what is chosen of the kind, or NULL. A device has the sender that its songs have, too, crossed out while it isn't here. A soundscape has a desk fan, the machine for that before there were any */
static lv_obj_t *kind_icon(lv_obj_t *p, int kind, const char *text, lv_color_t c)
{
    static const uint8_t is[FK_KINDS] = {
        [FK_ALBUM] = UI_ICON_ALBUM, [FK_ARTIST] = UI_ICON_ARTIST, [FK_COPY] = UI_ICON_ALBUM, [FK_DECADE] = UI_ICON_DECADE, [FK_FORMAT] = UI_ICON_BITS,
        [FK_GENRE] = UI_ICON_GENRE, [FK_GROUP] = UI_ICON_GROUP, [FK_INSTRUMENT] = UI_ICON_INSTRUMENT, [FK_MOOD] = UI_ICON_MOOD, [FK_ADDED] = UI_ICON_DECADE, [FK_PLAYS] = UI_ICON_PLAYS, [FK_PATH] = UI_ICON_PATH,
        [FK_SOUND] = UI_ICON_SOUND, [FK_STYLE] = UI_ICON_STYLE, [FK_TEMPO] = UI_ICON_TEMPO, [FK_TITLE] = UI_ICON_TRACK, [FK_VOICE] = UI_ICON_VOICE, [FK_YEAR] = UI_ICON_DECADE,
        [FK_LIKE] = UI_ICON_LIKE, [FK_PART] = UI_ICON_LIKE, [FK_NEAR_ARTIST] = UI_ICON_LIKE, [FK_NEAR_ALBUM] = UI_ICON_LIKE,
    };
    if (kind == FK_DECK) {
        lv_obj_t *l = lv_label_create(p);
        lv_obj_set_style_text_font(l, up_font_14(), 0);
        lv_obj_set_style_text_color(l, c, 0);
        lv_obj_set_style_pad_top(l, 1, 0);                   /* as high as the others are */
        lv_label_set_text(l, gone(&(find_term_t){ (uint8_t)kind, false, (char *)(uintptr_t)text }) ? UP_NO_AIR : UP_AIR);
        return l;
    }
    lv_obj_t *i = lv_image_create(p);
    lv_image_set_src(i, &ui_icons[kind == FK_FORMAT && text && !strcmp(text, "Soundscape") ? UI_ICON_FAN : is[kind]]);
    lv_obj_set_style_image_recolor(i, c, 0);
    lv_obj_set_style_image_recolor_opa(i, LV_OPA_COVER, 0);
    return i;
}
/* the same with the icon of a kind of filter before the words */
static lv_obj_t *kind_word(lv_obj_t *p, int h, int kind, const char *text, const char *t, bool on, lv_event_cb_t cb, void *arg)
{
    lv_obj_t *o = word(p, h, t, on, cb, arg), *l = lv_obj_get_child(o, 0), *i = kind_icon(o, kind, text, on && cb ? C_FACE : cb ? C_AMBER : C_MUTED);
    lv_obj_align(i, LV_ALIGN_LEFT_MID, 9, 0);
    lv_obj_align(l, LV_ALIGN_LEFT_MID, 33, 0);
    int32_t w = lv_obj_get_style_width(o, 0) + 21;
    if (w > FW - 60) { lv_obj_set_width(l, FW - 60 - 43); w = FW - 60; lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_DOTS); lv_obj_set_height(l, lv_font_get_line_height(F14)); }
    lv_obj_set_width(o, w);
    return o;
}
/* under a header's i: it is the filter that goes, not a song */
static void remove_word(lv_obj_t *p, lv_event_cb_t cb, void *arg)
{
    lv_obj_t *o = word(p, 34, LV_SYMBOL_CLOSE "  REMOVE", false, cb, arg);
    lv_obj_align(lv_obj_get_child(o, 0), LV_ALIGN_LEFT_MID, 12, 0);
    lv_obj_align(up_funnel(o), LV_ALIGN_RIGHT_MID, -10, 0);
    lv_obj_set_width(o, lv_obj_get_style_width(o, 0) + 25);
}
static lv_obj_t *touch(lv_obj_t *p, int x, int y, int w, int h, lv_event_cb_t cb)       /* a place to tap, to be filled */
{
    lv_obj_t *o = up_box(p, x, y, w, h, C_ROW, 4);
    lv_obj_set_style_bg_opa(o, LV_OPA_TRANSP, 0);
    lv_obj_set_clickable(o, true);
    lv_obj_set_style_opa(o, LV_OPA_60, LV_STATE_PRESSED);
    lv_obj_add_event_cb(o, cb, LV_EVENT_CLICKED, NULL);
    return o;
}

/* covers, n of them one after the other in from, each side x side: one, two halves, or four */
static void together(uint16_t *to, const uint16_t *from, int n, int side)
{
    const int half = side / 2, pic = side * side;
    for (int y = 0; y < side; y++) for (int x = 0; x < side; x++) {
        const int right = x >= half, low = y >= half;
        to[y * side + x] = n == 1 ? from[y * side + x] : n < 4 ? from[right * pic + y * side + half / 2 + x % half] : from[(low * 2 + right) * pic + y % half * 2 * side + x % half * 2];
    }
}
static void picture(row_t *r)
{
    uint16_t *to = s.px + (size_t)(r - s.row) * PIC, *tmp = s.px + (size_t)ROWS * PIC;
    int n = 0;
    r->wait = false;
    for (int i = 0; i < 4 && r->cover[i] != LIB_NONE; i++) {
        const int is = thumbs_get(r->cover[i], false, tmp + n * PIC);
        if (!is) r->wait = true;
        if (is != 1) continue;
        bool same = false;
        for (int k = 0; k < n; k++) same |= !memcmp(tmp + k * PIC, tmp + n * PIC, PIC * 2);
        if (!same) n++;
    }
    lv_obj_set_hidden(r->pic, !n);
    if (!n) return;
    together(to, tmp, n, THUMB_S);
    r->dsc = (lv_image_dsc_t){ .header = { .magic = LV_IMAGE_HEADER_MAGIC, .cf = LV_COLOR_FORMAT_RGB565, .w = THUMB_S, .h = THUMB_S, .stride = THUMB_S * 2 },
                               .data_size = PIC * 2, .data = (const uint8_t *)to };
    lv_image_set_src(r->pic, &r->dsc);
    lv_obj_invalidate(r->pic);
}
/* The two colours that the cassette gets from this cover. Worked out once for a cover: the songs of an album are under each other */
static bool cover_bands(uint32_t id, stripes_t *out, bool *wait)
{
    static struct { uint32_t sum; bool is; stripes_t of; } had[4];
    static int next;
    uint16_t *px = s.px + (size_t)ROWS * PIC;
    const int is = thumbs_get(id, false, px);
    *wait = !is;
    if (is != 1) return false;
    uint32_t sum = 2166136261u;
    for (int i = 0; i < PIC; i++) sum = (sum ^ px[i]) * 16777619u;
    int k = 0;
    while (k < 4 && !(had[k].is && had[k].sum == sum)) k++;
    if (k == 4) {
        k = next;
        next = (next + 1) % 4;
        stripes_from(px, PIC, &had[k].of);
        had[k].sum = sum;
        had[k].is = true;
    }
    *out = had[k].of;
    return true;
}
static void bands(row_t *r)
{
    stripes_t c;
    const bool has = cover_bands(r->cover[0], &c, &r->wait);
    lv_obj_set_hidden(r->bands, !has);
    if (has) ui_stripes_set(r->bands, &c);
}
/* the button that plays: glass over a cover, or by itself; over the cover's colours where that is on the heading */
#ifdef TD_HEADLESS
#define TAKE (LIB_NONE - 1)                                  /* as the first song: the list isn't for the player, on_download */
static char s_take[160];                                     /* and is called so */
#endif
typedef enum { PK_SONG, PK_ALL, PK_SOME } play_key_t;         /* PK_ALL: all that is orange plays. PK_SOME: an album with gray songs, and they play, too */
/* the ring and the arrow, in o from x on */
static void play_sign(lv_obj_t *o, int x, lv_color_t c, lv_opa_t ring)
{
    lv_obj_t *g = up_box(o, x, 0, 30, 30, C_FACE, 15);
    lv_obj_set_style_bg_opa(g, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(g, 1, 0);
    lv_obj_set_style_border_color(g, c, 0);
    lv_obj_set_style_border_opa(g, ring, 0);
    lv_obj_align(up_text(g, 0, 0, 0, F14, c, LV_SYMBOL_PLAY), LV_ALIGN_CENTER, 1, 0);
}
static bool only_fits(const group_t *g);
static bool some_gray(const group_t *g)                      /* an album of which not all fits, among what is known */
{
    if (g != &s.root && g->term.kind == FK_ALBUM && g->of > g->songs) return true;
    for (uint32_t i = 0; i < g->kids; i++) if (some_gray(&g->kid[i])) return true;
    return false;
}
static void play_place(row_t *r, int y, bool cover, bool colours, play_key_t is, lv_event_cb_t cb)
{
    lv_obj_t *o = touch(r->o, 6, y, THUMB_S, THUMB_S, cb);
    if (cover) {
        lv_obj_set_style_bg_color(o, C_LINE, 0);
        lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
        r->pic = lv_image_create(o);
        picture(r);
    } else if (colours) {
        r->bands = ui_stripes_create(o, 0, (THUMB_S - BANDS_H) / 2, THUMB_S, BANDS_H);
        bands(r);
    }
    lv_obj_t *g = up_box(o, (THUMB_S - 30) / 2, (THUMB_S - 30) / 2, 30, 30, cover ? lv_color_black() : C_FACE, 15);
    lv_obj_set_style_bg_opa(g, cover ? LV_OPA_50 : LV_OPA_COVER, 0);
    if (is != PK_SOME) { play_sign(g, 0, is == PK_SONG && cover ? C_WHITE : C_AMBER, is == PK_SONG && cover ? LV_OPA_50 : LV_OPA_COVER); return; }
    for (int k = 0; k < 2; k++) {                            /* its left half orange, the right one gray */
        lv_obj_t *half = up_box(g, k * 15, 0, 15, 30, C_FACE, 0);
        lv_obj_set_style_bg_opa(half, LV_OPA_TRANSP, 0);
        play_sign(half, -k * 15, k ? C_MUTED : C_AMBER, LV_OPA_COVER);
    }
}

/* ---- searches ---- */
static void search_free(search_t *q) { finder_drop(q->t, q->n); free(q->flip); free(q->air); memset(q, 0, sizeof *q); }
/* The saved ones are on the card, which the screen doesn't wait for (lib/lines.h). `what`: lines of + and a set to save, and - and one to drop; malloc'd,
 * or NULL. Then all are read again, and come with shelf_take */
typedef struct { char (*set)[FILTERS_TEXT]; int n; } shelf_t;
static _Atomic(shelf_t *) s_shelf;
static void shelf_work(void *arg)
{
    char *what = arg;
    bool ok = true;
    for (char *l = what, *to; l && *l && ok; l = to) {
        to = strchr(l, '\n');
        if (to) *to++ = 0;
        if (*l == '+') ok = filters_save(l + 1); else filters_drop(l + 1);
    }
    free(what);
    shelf_t *is = calloc(1, sizeof *is);
    if (!is) return;
    is->set = filters_all(&is->n);
    shelf_t *was = atomic_exchange(&s_shelf, is);
    if (was) { free(was->set); free(was); }
}
static void shelf_take(void)
{
    shelf_t *is = s.pan ? NULL : atomic_exchange(&s_shelf, NULL);      /* not under a list of them */
    if (!is) return;
    free(s.set);
    s.set = is->set;
    s.sets = is->set ? is->n : 0;
    s.rebar = true;
    free(is);
}
static void shelf_read(char *what) { if (!lines_do(shelf_work, what)) free(what); shelf_take(); }

static const char *many_of(int k)
{
    static const char *const many[FK_CHOICES] = { "Albums", "Artists", "Duplicates", "Decades", "Formats", "Genres", "Sound groups", "Instruments", "Moods", "", "", "Folders", "Sounds", "Styles", "Sync group", "Tempos", "", "Voices", "Release years" };
    return k < FK_CHOICES ? many[k] : "";
}
static void top(const find_term_t *t, int from)              /* one more header over the list, for the filter from */
{
    group_t *g = &s.tops[s.ntops];
    *g = (group_t){ .top = true, .from = (int8_t)from, .song = LIB_NONE, .covers = { LIB_NONE, LIB_NONE, LIB_NONE, LIB_NONE }, .info_h = NOTE_H, .key = mix(7, t) };
    if (!finder_copy(&g->term, t)) return;
    const flip_t *f = flip_of(g->key, LIB_NONE, 1);
    g->info = f && f->is;
    g->there = !(named(t->kind) && exact(t));                /* else its covers are looked up */
    g->about_there = !t->text;                               /* of a way to divide or to order there is only what it means */
    measure(g);
    s.ntops++;
}
static void let_go(void) { s.held = s.swiped = 0; lv_obj_set_scrollable(s.box, true); }
/* An album is one whole and not divided by how it sounds: albums and tracks stand after what tells songs apart by that, wherever they were
 * put. Artists may stand anywhere */
static bool sorts(int k) { return !named(k) && k != FK_COPY && divides(k); }
static void in_order(find_term_t *t, int n)
{
    int last = n - 1;
    while (last > 0 && !sorts(t[last].kind)) last--;
    for (int i = 0, left = last; left > 0; left--) {         /* each before the last of those goes behind it, and they stay in their order */
        if (t[i].kind != FK_ALBUM && t[i].kind != FK_TITLE) { i++; continue; }
        const find_term_t low = t[i];
        memmove(&t[i], &t[i + 1], (size_t)(last - i) * sizeof *t);
        t[last] = low;
    }
}
/* No filter: all songs are in the list, however it is divided or ordered. Only copies are fewer */
static bool everything(void) { for (int i = 0; i < s.now.n; i++) if (s.now.t[i].text || s.now.t[i].kind == FK_COPY) return false; return true; }
static int fixed(void) { return s.ntops && s.tops[0].every; }             /* "Songs" is the first one, and stays there */
/* Looks up the search that is in s.now, from the start */
static void begin(void)
{
    in_order(s.now.t, s.now.n);
    atomic_fetch_add(&s.gen, 1);                             /* whatever is being looked up isn't wanted */
    for (int i = 0; i < ROWS; i++) if (s.row[i].used) row_drop(&s.row[i]);
    group_empty(&s.root);
    for (int i = 0; i < s.ntops; i++) { group_empty(&s.tops[i]); free(s.tops[i].term.text); }
    free(s.tops);
    s.tops = NULL;
    let_go();
    s.ntops = s.nby = 0;
    s.need = 0;
    s.at.on = false;
    s.hunt = false;
    bool copy = false, by_album = false, albums = false;
    int whole = 0;
    for (int i = 0; i < s.now.n; i++) {
        const find_term_t *t = &s.now.t[i];
        if (!t->text && t->kind == FK_COPY) copy = true;
        else if (!t->text && divides(t->kind)) s.by[s.nby++] = (find_kind_t)t->kind;
        if (t->kind == FK_ALBUM && exact(t)) whole++;
        if (t->kind == FK_ALBUM) { if (t->text) albums |= !t->other; else by_album = true; }
    }
    s.one = whole == 1 && !s.nby && !copy;
    if (albums && !by_album && !copy && s.nby < FIND_TERMS) s.by[s.nby++] = FK_ALBUM;         /* whoever asks for albums sees them as such, below what else divides the list */
    if (copy && s.nby < FIND_TERMS) s.by[s.nby++] = FK_COPY; /* its files are in it, so nothing else can be */
    s.root = (group_t){ .d = -1, .open = true, .song = LIB_NONE, .key = 14695981039346656037u };
    s.tops = calloc(FIND_TERMS + 1, sizeof *s.tops);
    if (s.tops) {
        s.tops[s.ntops] = (group_t){ .top = true, .every = true, .from = -1, .there = true, .about_there = true, .song = LIB_NONE, .covers = { LIB_NONE, LIB_NONE, LIB_NONE, LIB_NONE }, .info_h = NOTE_H };
        measure(&s.tops[s.ntops++]);
    }
    for (int i = 0; s.tops && i < s.now.n; i++) top(&s.now.t[i], i);
    measure(&s.root);
    s.rebar = s.dirty = true;
    s.keep = KEEP_SOON;
}

/* ---- over a restart ----
 * The search that is there and the earlier ones, as they were left, are in find.tsv: this device's alone, unlike those saved. Each is a line
 *   S  how deep it is open  how far it was scrolled  the filters as lib/filters.h has them (none: an empty search)
 * and what was opened or closed by hand in it are lines after that
 *   F  the heading's key  the song's file, 0: the heading itself  what  is
 * One of the radio is a line that begins with R, see air_write in ui_find_air.h. The last one is the one that is there. */
static bool air_on(void);
static void air_go(const air_view_t *v);
static air_view_t air_left(void);
static bool air_same(const air_view_t *a, const air_view_t *b);
typedef struct { char *b; size_t n, cap; bool bad; } text_t;      /* it grows */
static void text_add(text_t *t, const char *f, ...) __attribute__((format(printf, 2, 3)));
static void air_write(text_t *f, const air_view_t *v);
static bool air_read(char *l, air_view_t *v);
static int32_t air_line(lv_obj_t *p, int32_t x, int32_t mid, int32_t end, const air_view_t *v);
#define KEPT TD_ROOT "/find.tsv"
#define KEPT_TEXT 3000
static void text_add(text_t *t, const char *f, ...)
{
    for (int again = 0; again < 2 && !t->bad; again++) {
        va_list a;
        va_start(a, f);
        const int n = vsnprintf(t->b + t->n, t->cap - t->n, f, a);
        va_end(a);
        if (n >= 0 && (size_t)n < t->cap - t->n) { t->n += (size_t)n; return; }
        char *more = n < 0 ? NULL : realloc(t->b, t->cap + (size_t)n + KEPT_TEXT);
        if (!more) break;
        t->b = more;
        t->cap += (size_t)n + KEPT_TEXT;
    }
    t->bad = true;
}
/* The screen's task makes the text and reads it, but never the card: what the file says instead of the song's id, its file's key, is put in and taken out
 * by lib/lines.h's task. In the text it is the id, from 1 */
static void keep_one(text_t *f, const search_t *q, int32_t y, char *b)
{
    if (q->air) { air_write(f, q->air); return; }
    *b = 0;
    if (q->n && !finder_write(q->t, q->n, b, KEPT_TEXT)) *b = 0;
    text_add(f, "S\t%d\t%d\t%s\n", q->level, (int)y, b);
    for (uint32_t i = 0; *b && i < q->flips; i++) {
        const flip_t *k = &q->flip[i];
        text_add(f, "F\t%llx\t%llx\t%d\t%d\n", (unsigned long long)k->key, k->song == LIB_NONE ? 0ull : k->song + 1ull, k->what, k->is);
    }
}
static void keep_work(void *arg)                             /* on that task */
{
    char *text = arg;
    FILE *f = fopen(KEPT ".new", "wb");
    bool ok = f != NULL;
    for (char *l = text, *to; ok && *l; l = to) {
        to = strchr(l, '\n');
        if (!to) break;
        *to++ = 0;
        unsigned long long key, song;
        int a, c;
        if (sscanf(l, "F\t%llx\t%llx\t%d\t%d", &key, &song, &a, &c) != 4 || !song) { ok = fprintf(f, "%s\n", l) > 0; continue; }
        song = library_file_key((uint32_t)(song - 1));
        if (song) ok = fprintf(f, "F\t%llx\t%llx\t%d\t%d\n", key, song, a, c) > 0;
    }
    free(text);
    if (f) { ok = ok && fflush(f) == 0 && fsync(fileno(f)) == 0; ok = fclose(f) == 0 && ok; }
    if (ok) { remove(KEPT); ok = rename(KEPT ".new", KEPT) == 0; }
    if (!ok) ESP_LOGW("find", "the searches couldn't be written down");
}
static void keep(void)
{
    s.keep = 0;
    if (!s.read) return;
    char *b = malloc(KEPT_TEXT);
    text_t f = { .b = malloc(KEPT_TEXT), .cap = KEPT_TEXT };
    if (!b || !f.b) { free(b); free(f.b); return; }
    for (int i = 0; i < s.olds; i++) keep_one(&f, &s.old[i], s.old[i].y, b);
    air_view_t air;
    if (air_on()) air = air_left();
    keep_one(&f, air_on() ? &(search_t){ .air = &air } : &s.now, s.now.y ? s.now.y : lv_obj_get_scroll_y(s.box), b);
    free(b);
    if (f.bad) free(f.b); else if (!lines_do(keep_work, f.b)) { free(f.b); s.keep = KEEP_SOON; }
}
static void kept_song(search_t *q, uint64_t key, uint64_t song, int what, int is)
{
    const uint32_t id = song ? (uint32_t)(song - 1) : LIB_NONE;
    flip_t *more = realloc(q->flip, (q->flips + 1) * sizeof *more);
    if (!more) return;
    q->flip = more;
    more[q->flips++] = (flip_t){ key, id, (uint8_t)what, (uint8_t)is };
}
static _Atomic(char *) s_kept;                               /* what was in the file; "": nothing */
static void kept_work(void *arg)                             /* on that task */
{
    (void)arg;
    char *l = malloc(KEPT_TEXT + 40);
    text_t t = { .b = calloc(1, KEPT_TEXT), .cap = KEPT_TEXT };
    FILE *f = l && t.b ? fopen(KEPT, "rb") : NULL;
    if (l && t.b && !f) f = fopen(KEPT ".new", "rb");        /* the power went between the two */
    if (!t.b) t.bad = true;
    while (f && fgets(l, KEPT_TEXT + 40, f)) {
        unsigned long long key, song;
        int a, c;
        if (sscanf(l, "F\t%llx\t%llx\t%d\t%d", &key, &song, &a, &c) != 4 || !song) { text_add(&t, "%s", l); continue; }
        const uint32_t id = library_of_file(song);
        if (id != LIB_NONE) text_add(&t, "F\t%llx\t%llx\t%d\t%d\n", key, id + 1ull, a, c);
    }
    if (f) fclose(f);
    free(l);
    if (t.bad) { free(t.b); t.b = strdup(""); }
    free(atomic_exchange(&s_kept, t.b));
}
/* Once, when the screen is first shown: the card wasn't there yet when it was made. False: it is still being read */
static bool kept_take(void)
{
    char *text = atomic_exchange(&s_kept, NULL);
    if (!text) return false;
    s.read = true;
    s.reads = false;
    search_t q = { 0 };
    bool any = false, whole = true;
    for (char *l = text, *to; *l; l = to) {
        to = strchr(l, '\n');
        if (!to) break;
        *to++ = 0;
        unsigned long long key, song;
        int a, c, at = 0;
        if (sscanf(l, "S\t%d\t%d%n", &a, &c, &at) == 2 && l[at] == '\t') {
            if (any && (q.n || q.air) && s.olds < EARLIER) s.old[s.olds++] = q; else search_free(&q);
            q = (search_t){ .level = a < 0 ? 0 : a, .y = c < 0 ? 0 : c };
            q.n = l[at + 1] ? finder_read(l + at + 1, q.t) : 0;
            whole = q.n || !l[at + 1];                       /* not: a later version's */
            any = true;
        } else if (!strncmp(l, "R\t", 2)) {
            air_view_t v, *to = air_read(l + 2, &v) ? malloc(sizeof *to) : NULL;
            if (!to) continue;                               /* a version without radio, or a later one's */
            *to = v;
            if (any && (q.n || q.air) && s.olds < EARLIER) s.old[s.olds++] = q; else search_free(&q);
            q = (search_t){ .air = to };
            any = true;
        } else if (whole && q.n && sscanf(l, "F\t%llx\t%llx\t%d\t%d", &key, &song, &a, &c) == 4) kept_song(&q, key, song, a, c);
    }
    free(text);
    if (!any) return true;
    search_free(&s.now);
    air_view_t *air = q.air;
    q.air = NULL;
    s.now = q;
    begin();
    if (air) air_go(air);
    free(air);
    s.keep = 0;
    return true;
}
static bool search_same(const search_t *a, const search_t *b)
{
    if (a->air || b->air) return a->air && b->air && air_same(a->air, b->air);
    bool same = a->n == b->n;
    for (int k = 0; same && k < a->n; k++) same = finder_same(&a->t[k], &b->t[k]);
    return same;
}
static void earlier(const search_t *q)                       /* once, as the latest. It takes what is in it */
{
    int to = 0;
    for (int i = 0; i < s.olds; i++) if (search_same(&s.old[i], q)) search_free(&s.old[i]); else s.old[to++] = s.old[i];
    s.olds = to;
    if (s.olds == EARLIER) { search_free(&s.old[0]); memmove(s.old, s.old + 1, --s.olds * sizeof *s.old); }
    s.old[s.olds++] = *q;
}
static void remember(void)                                   /* the one that is left, once, as the latest */
{
    if (!s.now.n) { free(s.now.flip); s.now.flip = NULL; s.now.flips = 0; return; }
    s.now.y = lv_obj_get_scroll_y(s.box);
    earlier(&s.now);
    memset(&s.now, 0, sizeof s.now);
}
static void air_off(void);
static void air_pan_gone(void);
static void search(find_term_t *t, int n, int level)         /* takes the texts */
{
    air_off();
    remember();
    s.again = false;
    search_free(&s.now);
    if (n) memcpy(s.now.t, t, (size_t)n * sizeof *t);
    s.now.n = n;
    s.now.level = level;
    s.follow = false;
    begin();
    s.moving = true;
    lv_obj_scroll_to_y(s.box, 0, LV_ANIM_OFF);
    s.moving = false;
}
static void go_back(int i)
{
    search_t q = s.old[i];
    memmove(&s.old[i], &s.old[i + 1], (size_t)(--s.olds - i) * sizeof *s.old);
    if (q.air) { air_go(q.air); search_free(&q); return; }
    air_off();                                               /* it is among them now, too */
    remember();
    s.now = q;
    s.follow = false;
    begin();                                                 /* and there again as soon as the list is long enough */
}
static int put(find_term_t *t, int n, find_term_t v)         /* a value: in place of the button that only divides by it, or of the one there can be; else after the others */
{
    for (int i = 0; i < n; i++) if (t[i].kind == v.kind && (!t[i].text || single(v.kind))) { finder_drop(&t[i], 1); t[i] = v; return n; }
    int at = 0;
    for (int i = 0; i < n; i++) if (t[i].text) at = i + 1;
    if (n == FIND_TERMS) { finder_drop(&v, 1); return n; }
    memmove(&t[at + 1], &t[at], (size_t)(n - at) * sizeof *t);
    t[at] = v;
    return n + 1;
}
/* v is one of the values of all, which have FIND_OR between them */
static bool is_among(const char *all, const char *v)
{
    const size_t k = strlen(v);
    for (const char *p = all; p; p = strchr(p, FIND_OR), p = p ? p + 1 : NULL) if (!strncmp(p, v, k) && (!p[k] || p[k] == FIND_OR)) return true;
    return false;
}
static bool chosen(const find_term_t *v)
{
    for (int i = 0; i < s.now.n; i++) { const find_term_t *t = &s.now.t[i]; if (finder_same(t, v) || (t->kind == v->kind && t->text && v->text && !t->other && !v->other && is_among(t->text, v->text))) return true; }
    return false;
}
/* the filter that another value like v would widen, not narrow: an artist, and here is another one. -1: none */
static int widens(const find_term_t *v)
{
    for (int i = 0; v->text && !v->other && apart(v->kind) && i < s.now.n; i++) { const find_term_t *t = &s.now.t[i]; if (t->kind == v->kind && t->text && !t->other) return i; }
    return -1;
}
static void add_term(const find_term_t *v, bool only)        /* only: in place of what is there, not beside it */
{
    find_term_t t[FIND_TERMS], c;
    if (chosen(v) || !finder_copy(&c, v)) return;
    int n = terms_copy(t, s.now.t, s.now.n);
    const int at = widens(v);
    if (at >= 0 && at < n && !only) {
        const size_t len = strlen(t[at].text) + strlen(c.text) + 2;
        char *both = malloc(len);
        if (both) { snprintf(both, len, "%s%c%s", t[at].text, FIND_OR, c.text); free(t[at].text); t[at].text = both; }
        finder_drop(&c, 1);
    } else if (at >= 0 && at < n) { finder_drop(&t[at], 1); t[at] = c; }
    else n = put(t, n, c);
    search(t, n, s.now.level);
}
static void alike(find_term_t v)                             /* what sounds like it takes the place of the filters; what they are divided by stays */
{
    find_term_t t[FIND_TERMS];
    int n = 1;
    t[0] = v;
    for (int i = 0; i < s.now.n && n < FIND_TERMS; i++) if (!s.now.t[i].text && divides(s.now.t[i].kind) && finder_copy(&t[n], &s.now.t[i])) n++;
    search(t, n, 0);
}

/* What sounds like a song, or like a part of it (-1: all of it): its title is asked for first, on the card */
typedef struct { uint32_t song; int part; bool ok; find_term_t t; } like_t;
static _Atomic(like_t *) s_like;
static void like_free(like_t *l) { if (l && l->ok) finder_drop(&l->t, 1); free(l); }
static void like_work(void *arg) { like_t *l = arg; l->ok = finder_like(&l->t, l->song, l->part); like_free(atomic_exchange(&s_like, l)); }
static void like_take(void)
{
    like_t *l = atomic_exchange(&s_like, NULL);
    if (l && l->ok) { alike(l->t); l->ok = false; }          /* the term is the search's now */
    like_free(l);
}
static void alike_song(uint32_t song, int part)
{
    like_t *l = calloc(1, sizeof *l);
    if (!l) return;
    l->song = song;
    l->part = part;
    if (lines_do(like_work, l)) like_take(); else free(l);
}

/* ---- playing ---- */
static void ask_play(const find_term_t *t, int n, const uint32_t *mine, uint32_t mines, uint32_t first, uint32_t ms)
{
    finder_drop(s.play.t, s.play.n);
    free(s.play.mine);
    s.play.on = true;
    s.play.n = terms_copy(s.play.t, t, n);
    s.play.first = first;
    s.play.ms = ms;
    s.play.mines = 0;
    if ((s.play.mine = mine ? malloc((mines + 1) * sizeof *mine) : NULL))
        for (uint32_t i = 0; i < mines; i++) s.play.mine[s.play.mines++] = mine[i] & ~FIND_OUT;
}
/* What a play key plays: an album whole, as it is on the record, and so all of them from the header by album; anything else only what fits. A heading is
 * like a filter: a song that is tapped has its own list whole, and around it what fits of the heading that this list is in */
static bool only_fits(const group_t *g) { return g == &s.root || g->term.kind != FK_ALBUM; }
static void go_along(void) { s.follow = s.rebar = true; s.by_hand = false; }              /* whatever is started here is followed */
static int all_in(const group_t *g, find_term_t *t)          /* what is in a heading and how it is divided. Not copied */
{
    int n = path_of(g->top ? &s.root : g, t);
    if (!g->top && g->fine) t[n++] = (find_term_t){ g->term.kind, true, NULL };       /* its finer ones */
    for (int d = g->top ? 0 : g->at; d < s.nby && n < TERMS; d++) t[n++] = (find_term_t){ (uint8_t)s.by[d], false, NULL };
    return n;
}
static void no_under(group_t *g) { g->under_of = 0; for (uint32_t i = 0; i < g->kids; i++) no_under(&g->kid[i]); }
/* It was started here, in this heading of this search: this is where it is followed */
static void starts_in(const group_t *g)
{
    if (s.has_from) search_free(&s.from);
    s.from = (search_t){ .level = s.now.level };
    s.from.n = terms_copy(s.from.t, s.now.t, s.now.n);
    s.has_from = true;
    s.home.n = s.home.base = 0;
    for (const group_t *k = g; !g->top && k != &s.root; k = k->up) s.home.n++;
    int i = s.home.n;
    for (const group_t *k = g; !g->top && k != &s.root; k = k->up) {
        if (--i < TERMS) s.home.key[i] = k->key;
        if (!s.home.base && k->term.kind != FK_ALBUM && k->term.kind != FK_COPY) s.home.base = i + 1;
    }
    no_under(&s.root);                                       /* it is looked for when it plays: until then the list stays */
}
/* What a heading holds is on the screen already, if all of it has been opened: then it is played from there, and the worker isn't asked
 * the whole question once more (finder_order: a fifth of a second and some dozen lists on a board). NULL: not all of it is known here */
static bool all_there(const group_t *g, uint32_t *n, uint32_t *top)
{
    if (!g->there || (!g->top && g != &s.root && g->term.kind == FK_COPY)) return false;      /* files of one song: not what plays */
    for (uint32_t i = 0; i < g->kids; i++) if (!all_there(&g->kid[i], n, top)) return false;
    if (g->kids) return true;
    for (uint32_t i = 0; i < g->n; i++) { const uint32_t id = g->id[i] & ~FIND_OUT; if (id > *top) *top = id; }
    *n += g->n;
    return true;
}
static void take_there(const group_t *g, bool only, uint8_t *had, uint32_t *out, uint32_t *n)
{
    for (uint32_t i = 0; i < g->kids; i++) take_there(&g->kid[i], only, had, out, n);
    for (uint32_t i = 0; !g->kids && i < g->n; i++) {
        const uint32_t id = g->id[i] & ~FIND_OUT;
        if ((only && g->id[i] & FIND_OUT) || had[id / 8] >> id % 8 & 1) continue;
        had[id / 8] |= (uint8_t)(1 << id % 8);
        out[(*n)++] = id;
    }
}
/* a list for the player; or, with TAKE for the first song, for the browser to save */
static bool list_goes(uint32_t *ids, uint32_t n, uint32_t first, uint32_t ms)
{
#ifdef TD_HEADLESS
    if (first == TAKE) { headless_give(ids, n, true, s_take); return true; }
#endif
    td_list_req_t r = { .ids = ids, .n = n, .first = first, .shuffle = app_settings()->shuffle, .start_ms = ms };
    return td_post(TD_EVT_UI_PLAY_LIST, &r, sizeof r) == ESP_OK;
}
static bool play_there(const group_t *g, bool only, const uint32_t *mine, uint32_t mines, uint32_t first, uint32_t ms)
{
    uint32_t most = 0, top = 0, n = 0;
    if (s.stale || !all_there(g, &most, &top) || !most) return false;
    uint8_t *had = calloc(top / 8 + 1, 1);
    uint32_t *out = malloc(((size_t)most + 1) * sizeof *out);
    if (had && out) take_there(g, only, had, out, &n);
    free(had);
    job_t j = { .ids = out, .count = n, .mines = mines };
    if (out && n && mine && (j.mine = malloc(((size_t)mines + 1) * sizeof *mine))) {
        for (uint32_t i = 0; i < mines; i++) j.mine[i] = mine[i] & ~FIND_OUT;
        put_together(&j);
        free(j.mine);
    } else if (mine) n = 0;
    if (!n || !list_goes(j.ids, j.count, first, ms)) { free(j.ids); return false; }
    return true;
}
static void play_group(const group_t *g)
{
    starts_in(g);
    if (play_there(g->top ? &s.root : g, only_fits(g), NULL, 0, LIB_NONE, 0)) { go_along(); return; }
    find_term_t t[TERMS + FIND_TERMS];
    const int n = all_in(g, t);
    ask_play(t, n, NULL, 0, LIB_NONE, 0);
    s.play.only = only_fits(g);
    go_along();
}
static void play_song(const group_t *g, uint32_t i, uint32_t ms, bool jump)
{
    const uint32_t id = g->id[i] & ~FIND_OUT;
    starts_in(g);
    go_along();
    if (id == (s.near ? s.own.song : s.song)) {              /* it plays: on to that part */
        s.hunt = true;
        if (jump) td_post(TD_EVT_UI_SEEK, &ms, sizeof ms);
        if (!s.playing) td_key(TD_KEY_PLAY, false);
        return;
    }
    find_term_t t[TERMS + FIND_TERMS];
    const group_t *in = g;                                   /* after an album the others that its heading has */
    while (in != &s.root && !in->top && (in->term.kind == FK_ALBUM || in->term.kind == FK_COPY)) in = in->up;
    if (play_there(in->top ? &s.root : in, true, g->id, g->n, id, ms)) return;
    const int n = all_in(in, t);
    ask_play(t, n, g->id, g->n, id, ms);
    s.play.only = true;
}
static int part_at(const find_part_t *p, int n, uint32_t ms) { int k = -1; for (int i = 0; i < n; i++) if (p[i].p.from * 1000 <= (float)ms) k = i; return k; }

#ifdef TD_HEADLESS                           /* its screen is a web page: the browser there saves what the play key beside it would play */
static void heading_name(const find_term_t *t, char *out, size_t cap)
{
    if (FIND_IS_FOLDER(t)) { finder_name(t, out, cap); return; }
    const char *by = t->kind == FK_ALBUM && t->text ? strchr(t->text, FIND_BY) : NULL;
    if (by && by > t->text) snprintf(out, cap, "%s - %.*s", by + 1, (int)(by - t->text), t->text); else snprintf(out, cap, "%s", t->text && !by && !t->other ? t->text : "Songs");
}
static void on_download(lv_event_t *e)
{
    const row_t *r = row_of(e);
    if (!r) return;
    if (r->is.kind != I_HEAD) {
        uint32_t *id = malloc(sizeof *id);
        if (id) { *id = r->id; headless_give(id, 1, false, ""); }
        return;
    }
    const group_t *g = r->is.g;
    heading_name(&g->term, s_take, sizeof s_take);
    if (play_there(g->top ? &s.root : g, only_fits(g), NULL, 0, TAKE, 0)) return;
    find_term_t t[TERMS + FIND_TERMS];
    const int n = all_in(g, t);
    ask_play(t, n, NULL, 0, TAKE, 0);
    s.play.only = only_fits(g);
}
#endif

/* ---- taps on rows ---- */
static void on_play(lv_event_t *e)
{
    const row_t *r = row_of(e);
    if (!r) return;
    if (r->is.kind == I_HEAD) play_group(r->is.g); else play_song(r->is.g, r->is.i, 0, false);
}
static void on_only(lv_event_t *e)                           /* under a heading's i: only this, and what it stands in */
{
    const row_t *r = row_of(e);
    if (!r || r->is.g->top || r->is.g->term.kind == FK_COPY) return;
    const group_t *at[TERMS];
    int m = 0;
    for (const group_t *g = r->is.g; g != &s.root && m < TERMS; g = g->up) at[m++] = g;
    find_term_t t[FIND_TERMS];
    int n = terms_copy(t, s.now.t, s.now.n);
    for (int i = m - 1; i >= 0; i--) { find_term_t c; if (i && at[i - 1]->term.kind == at[i]->term.kind && !at[i - 1]->term.other) continue; if (finder_copy(&c, &at[i]->term)) n = put(t, n, c); }
    search(t, n, s.now.level > m ? s.now.level - m : 0);
}
static void on_open(lv_event_t *e)
{
    row_t *r = row_of(e);
    if (!r) return;
    group_t *g = r->is.g;
    s.by_hand = !holds(g);                                   /* what plays is still followed if it was in there */
    g->open = !g->open;
    s.hunt = true;
    if (g->open) g->up->under_of = 0;                        /* rather in one that is open */
    flip(g->key, LIB_NONE, 0, g->open);
    grown(g);
    redo(g, true, 0);
    for (int i = 0; i < s.ntops; i++) redo(&s.tops[i], true, 0);              /* their arrows */
}
/* ---- a tap on a header that names something: all that is under it opens or closes, the outermost headings or, without any, the songs ---- */
static bool any_open(void)
{
    if (!s.nby || !s.root.open) return s.root.open;
    for (uint32_t i = 0; i < s.root.kids; i++) if (s.root.kid[i].open) return true;
    return false;
}
static bool opens(const group_t *k) { return k->d < s.now.level || (k->up == &s.root && (s.root.kids == 1 || s.one)); }      /* if nobody has said otherwise. One alone starts opened */
static void unflip(uint64_t key) { flip_t *f = flip_of(key, LIB_NONE, 0); if (f) *f = s.now.flip[--s.now.flips]; }
static void on_fold(lv_event_t *e)
{
    (void)e;
    if (s.was_held) return;
    const bool open = !any_open();
    s.by_hand = false;
    s.hunt = true;
    if (!s.nby) s.root.open = open;
    for (uint32_t i = 0; i < s.root.kids; i++) {             /* what is open in them stays so */
        group_t *k = &s.root.kid[i];
        k->open = open;
        if (open == opens(k)) unflip(k->key); else flip(k->key, LIB_NONE, 0, open);
        measure(k);
    }
    s.keep = KEEP_SOON;
    measure(&s.root);
    redo_all();
}
static void drop(row_t *r, uint8_t want)
{
    if (!r) return;
    group_t *g = r->is.g;
    s.by_hand = true;
    if (r->is.kind == I_HEAD) {
        g->info = !g->info;
        flip(g->key, LIB_NONE, 1, g->info);
        grown(g);
        redo(g, true, 0);
        return;
    }
    drop_t *d = drop_make(g, r->is.i);
    if (!d) return;
    d->show = d->show == want ? S_NONE : want;
    d->wants = d->show != S_NONE;
    if (d->new) d->part_there = d->about_there = false;      /* asked again: it may be known by now */
    flip(g->key, r->id, 0, d->show);
    grown(g);
    redo(g, false, r->is.i);
}
static void on_info_i(lv_event_t *e) { drop(row_of(e), S_INFO); }
static void on_part(lv_event_t *e)
{
    const row_t *r = row_of(e);
    const drop_t *d = r ? drop_at(r->is.g, r->is.i) : NULL;
    const int k = (int)(intptr_t)lv_event_get_user_data(e);
    if (d && k < d->parts) play_song(r->is.g, r->is.i, (uint32_t)(d->part[k].p.from * 1000), true);
}
static void or_only(lv_obj_t *from, const find_term_t *v);
static void on_tag(lv_event_t *e)
{
    const row_t *r = row_of(e);
    const uint32_t k = (uint32_t)(uintptr_t)lv_event_get_user_data(e);
    if (!r) return;
    const drop_t *d = r->is.kind == I_SONG ? drop_at(r->is.g, r->is.i) : NULL;
    const find_term_t *a = d ? d->about : r->is.g->about;
    if (!a || k >= (d ? d->abouts : r->is.g->abouts) || chosen(&a[k])) return;
    if (widens(&a[k]) >= 0) or_only(lv_event_get_current_target_obj(e), &a[k]); else add_term(&a[k], false);
}
static void on_like(lv_event_t *e)
{
    const row_t *r = row_of(e);
    find_term_t t;
    if (r && r->is.kind == I_SONG) alike_song(r->id, -1); else if (r && finder_near(&t, &r->is.g->term)) alike(t);
}
static bool of_song(uint32_t id, find_kind_t k, find_term_t *out)      /* its artist or its album, as a term with nobody else's */
{
    char v[300];
    const char *name = library_text(id, k == FK_ARTIST ? LIB_ARTIST : LIB_ALBUM);
    if (!*name) return false;
    snprintf(v, sizeof v, "%s", name);
    for (char *c = v; *c; c++) if (*c == FIND_OR || *c == FIND_BY) *c = ' ';
    *out = (find_term_t){ (uint8_t)k, false, strdup(v) };
    return out->text != NULL;
}
static void on_album(lv_event_t *e)                          /* by itself: a new search */
{
    const row_t *r = row_of(e);
    find_term_t t;
    if (r && of_song(r->id, FK_ALBUM, &t)) search(&t, 1, 0);
}

/* ---- making rows ---- */
/* who: only the artists, or only the others */
static void tags(lv_obj_t *f, const find_term_t *a, uint32_t n, bool there, bool who)
{
    char b[330];
    if (!there) { up_text(f, 0, 0, 0, F14, C_MUTED, "Looking..."); return; }
    for (uint32_t i = 0; i < n; i++) if ((a[i].kind == FK_ARTIST) == who) { finder_name(&a[i], b, sizeof b); kind_word(f, 34, a[i].kind, a[i].text, b, false, chosen(&a[i]) ? NULL : on_tag, (void *)(uintptr_t)i); }
}
/* The filters of a search in one line, each with the icon of its kind before it; what only divides the list has the name of its headings. Returns how wide it is */
static int32_t terms_line(lv_obj_t *p, int32_t x, int32_t mid, int32_t end, const find_term_t *t, int n, lv_color_t c)
{
    char b[340], w[340];
    for (int i = 0; i < n && x + 24 < end; i++) {
        lv_obj_set_pos(kind_icon(p, t[i].kind, t[i].text, C_AMBER), x, mid - ui_icons[0].header.h / 2);
        x += 24;
        const char *many = t[i].text ? "" : many_of(t[i].kind);
        if (t[i].text || FIND_ORDERS(t[i].kind) || *many) {
            finder_name(&t[i], b, sizeof b);
            ui_text(w, sizeof w, *many ? many : b);
            lv_point_t size;
            lv_text_get_size(&size, w, F14, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
            const int32_t room = size.x + 2 < end - x ? size.x + 2 : end - x;
            if (room > 12) up_text(p, x, mid - lv_font_get_line_height(F14) / 2, room, F14, c, w);
            x += room;
        }
        x += 12;
    }
    return x - 12;
}
/* An app listens to a song first if it has to. A board can't: there is something to compare only where another deck has listened */
#ifdef TD_NO_PRINTS
#define LIKE_WORKS(known) (known)
#else
#define LIKE_WORKS(known) true
#endif
static bool like_word(const find_term_t *t) { return exact(t) && named(t->kind); }
static void on_edit(lv_event_t *e);
static void on_edit_key(lv_event_t *e);
static void on_gone(lv_event_t *e);
static void on_hold(lv_event_t *e);
/* The cover, large, at the top of what is open under a song or a heading: THUMB_L, as the thumbnails' store keeps it; of several
 * albums together as they are on its row. It comes when it has been read; without one there is no place for it. Its pixels go with it */
#define BIG (THUMB_L * THUMB_L)
typedef struct { uint32_t id[4]; int n, got; uint16_t *px, *tmp; lv_image_dsc_t dsc; lv_obj_t *img; lv_timer_t *look; } big_t;
static bool big_read(big_t *b)                              /* true: nothing more will come. Those that have come are the first b->got in tmp */
{
    int wait = 0;
    const int had = b->got;
    for (int i = 0; i < b->n; i++) {
        uint16_t *to = b->tmp + b->got * BIG;
        const int is = thumbs_get(b->id[i], true, to);
        if (!is) { b->id[wait++] = b->id[i]; continue; }
        bool same = is != 1;
        for (int k = 0; k < b->got && !same; k++) same = !memcmp(b->tmp + k * BIG, to, BIG * 2);
        if (!same) b->got++;
    }
    b->n = wait;
    if (b->got != had) together(b->px, b->tmp, b->got, THUMB_L);
    if (!wait) { lv_free(b->tmp); b->tmp = NULL; }
    return !wait;
}
static void big_look(lv_timer_t *t)
{
    big_t *b = lv_timer_get_user_data(t);
    const int had = b->got;
    if (big_read(b)) lv_timer_pause(t);
    if (b->got != had) { lv_obj_set_hidden(b->img, false); lv_obj_invalidate(b->img); }
}
static void big_gone(lv_event_t *e) { big_t *b = lv_event_get_user_data(e); lv_timer_delete(b->look); lv_free(b->tmp); lv_free(b->px); lv_free(b); }
static bool big_cover(lv_obj_t *f, const uint32_t id[4])   /* the first thing in f; the rest goes round it with flow_round */
{
    big_t *b = lv_malloc(sizeof *b);
    if (!b) return false;
    *b = (big_t){ .n = 0 };
    while (b->n < 4 && id[b->n] != LIB_NONE) { b->id[b->n] = id[b->n]; b->n++; }
    if (b->n) { b->px = lv_malloc(BIG * 2); b->tmp = lv_malloc((size_t)b->n * BIG * 2); }
    const bool all = b->px && b->tmp && big_read(b);
    if (!b->px || (!b->tmp && !all) || (all && !b->got)) { lv_free(b->tmp); lv_free(b->px); lv_free(b); return false; }     /* no cover, or no memory: no gap either */
    b->dsc = (lv_image_dsc_t){ .header = { .magic = LV_IMAGE_HEADER_MAGIC, .cf = LV_COLOR_FORMAT_RGB565, .w = THUMB_L, .h = THUMB_L, .stride = THUMB_L * 2 },
                               .data_size = BIG * 2, .data = (const uint8_t *)b->px };
    lv_obj_t *line = up_box(f, 0, 0, THUMB_L, THUMB_L, C_ROW, 0);
    lv_obj_set_style_bg_opa(line, LV_OPA_TRANSP, 0);
    b->img = lv_image_create(line);
    lv_image_set_src(b->img, &b->dsc);
    lv_obj_set_hidden(b->img, !b->got);
    b->look = lv_timer_create(big_look, 150, b);
    if (all) lv_timer_pause(b->look);
    lv_obj_add_event_cb(b->img, big_gone, LV_EVENT_DELETE, b);
    return true;
}
/* What is in f, w wide, beside the cover for as long as that goes down, and below it from there on. A line of its own (as wide
 * as f) gets as wide as there is room; a button too wide for beside waits until below */
static void flow_round(lv_obj_t *f, int32_t w, int32_t gap)
{
    lv_obj_update_layout(f);
    lv_obj_set_layout(f, LV_LAYOUT_NONE);
    const uint32_t n = lv_obj_get_child_count(f);
    const int32_t in = THUMB_L + gap + 4;
    int32_t x = in, y = 0, tall = 0;
    for (int later = 0; later < 2; later++) {
        for (uint32_t i = 1; i < n; i++) {
            lv_obj_t *o = lv_obj_get_child(f, (int32_t)i);
            int32_t wide = lv_obj_get_width(o);
            const bool line = wide >= w && !lv_obj_is_clickable(o), waits = !line && wide > w - in;
            if (waits != (later == 1)) continue;
            int32_t from = y < THUMB_L ? in : 0;
            if (x > from && (line || x + wide > w)) { y += tall + gap; tall = 0; from = y < THUMB_L ? in : 0; x = from; }
            if (waits && from) { y = THUMB_L + gap; x = tall = 0; }
            if (line && w - x < wide) { wide = w - x; lv_obj_set_width(o, wide); lv_obj_update_layout(o); }
            lv_obj_set_pos(o, x, y);
            const int32_t h = lv_obj_get_height(o);
            tall = h > tall ? h : tall;
            x += wide + gap;
            if (line) { y += tall + gap; tall = 0; x = y < THUMB_L ? in : 0; }
        }
    }
    const int32_t end = tall ? y + tall : y - gap;
    lv_obj_set_height(f, end > THUMB_L ? end : THUMB_L);
}
static int32_t make_head(row_t *r, int x, int w)
{
    group_t *g = r->is.g;
    char b[600];
    const bool pic = named(g->term.kind) && g->song != LIB_NONE, file = !g->top && g->term.kind == FK_COPY;
    r->far = gone(&g->term);
    r->o = up_box(s.box, x, 0, w, HEAD_H, C_BAR, 6);
    const bool kind = g->top && !g->term.text;
    if (g->top) {                                            /* a filter or a group by: a line under it and no box, so that it doesn't look like one of those in the list */
        lv_obj_set_style_bg_opa(r->o, LV_OPA_TRANSP, 0);
        lv_obj_set_style_radius(r->o, 0, 0);
        lv_obj_set_style_border_side(r->o, LV_BORDER_SIDE_BOTTOM, 0);
        lv_obj_set_style_border_width(r->o, 2, 0);
        lv_obj_set_style_border_color(r->o, C_AMBER3, 0);
    }
    memcpy(r->cover, g->covers, sizeof r->cover);
    if (r->cover[0] == LIB_NONE) r->cover[0] = g->song;
    play_place(r, 9, pic, false, !only_fits(g) && some_gray(g->top ? &s.root : g) ? PK_SOME : PK_ALL, on_play);
    const bool folds = !g->top || g->every, open = g->top ? any_open() : g->open;      /* a header stands for a filter: a tap changes it. The headings in the list open and close */
    const int right = folds ? 74 : 50, tw = w - 60 - right;
    lv_obj_t *n = touch(r->o, 58, 4, w - 58 - 48, HEAD_H - 8, !g->top ? on_open : folds ? on_fold : on_edit);
    if (g->top && !g->every) for (int i = 0; i < 5; i++) lv_obj_add_event_cb(n, on_hold, (lv_event_code_t[]){ LV_EVENT_PRESSED, LV_EVENT_LONG_PRESSED, LV_EVENT_PRESSING, LV_EVENT_RELEASED, LV_EVENT_PRESS_LOST }[i], NULL);
    line_t *k = file ? malloc(sizeof *k) : NULL;
    if (k && !lines_get(g->song, k)) r->late = true;
    if (g->every) snprintf(b, sizeof b, "Songs"); else if (file) snprintf(b, sizeof b, "%s", k ? k->title : ""); else if (kind && !FIND_ORDERS(g->term.kind)) snprintf(b, sizeof b, "%s", many_of(g->term.kind)); else finder_name(&g->term, b, sizeof b);
    free(k);
    char t[600], says[600];
    ui_text(t, sizeof t, b);
    const char *by = g->term.kind == FK_ALBUM && exact(&g->term) ? strchr(g->term.text, FIND_BY) : NULL;
    if (by == g->term.text) by = NULL;                       /* songs of no album are nobody's */
    if (by) snprintf(says, sizeof says, "%s", by + 1);
    else if (file) snprintf(says, sizeof says, "%s", library_text(g->song, LIB_ARTIST));
    else if (g->every && !everything()) snprintf(says, sizeof says, "The songs that fit");
    else if (g->every) {
        const uint64_t min = all_of().ms / 60000;
        const unsigned h = (unsigned)(min / 60);
        s.hours = min != 0;
        if (!min) snprintf(says, sizeof says, "All your songs");
        else if (h < 2) snprintf(says, sizeof says, "All your songs  -  %u minutes", (unsigned)min);
        else if (h < 1000) snprintf(says, sizeof says, "All your songs  -  %u hours", h);
        else snprintf(says, sizeof says, "All your songs  -  %u,%03u hours", h / 1000, h % 1000);
    }
    else finder_says(&g->term, says, sizeof says);
    for (char *c = says; *c; c++) if (*c == '\n') *c = ' ';
    const bool means = !by && !file && *says;
    char line[660], many[40] = "";                           /* only where it explains something: why some songs of an album are gray, and why a song is here twice */
    if (!g->top && g->of > g->songs) snprintf(many, sizeof many, "%u of %u songs", (unsigned)g->songs, (unsigned)g->of);
    else if (file) snprintf(many, sizeof many, "%u files", (unsigned)g->songs);
    snprintf(line, sizeof line, "%s%s%s", says, *many && *says ? "  -  " : "", many);       /* a long sentence may end in dots: all of it is under the i */
    const int top = *line ? 5 : 16;                          /* a name alone stands in the middle */
    const int at = g->top && !g->every ? 28 : 2, in = file || g->every ? 2 : at + 26, mid = top + lv_font_get_line_height(F20) / 2;      /* the icon of its kind is before the name, and before that one the funnel of a filter */
    if (at > 2) { lv_obj_t *o = up_funnel(n); lv_obj_update_layout(o); lv_obj_align(o, LV_ALIGN_TOP_LEFT, 2, mid - lv_obj_get_height(o) / 2); }
    if (in > 2) lv_obj_set_pos(kind_icon(n, g->term.kind, g->term.text, C_AMBER), at, mid - ui_icons[0].header.h / 2);
    up_text(n, in, top, tw - 2 - in, F20, g->top && !kind ? C_AMBER : C_TEXT, t);
    ui_text(t, sizeof t, line);
    if (*line) up_text(n, 2, 33, tw - 4, F14, C_MUTED, t);
    if (folds) up_text(r->o, w - 70, 24, 0, F14, open ? C_AMBER : C_MUTED, open ? LV_SYMBOL_UP : LV_SYMBOL_DOWN);      /* a tap on it opens it */
    if (!file && !g->every) ui_details_button(r->o, w - 46, 10, 44, 44, g->info ? C_AMBER : C_MUTED, on_info_i, NULL);
    if (!g->info) return HEAD_H;
    lv_obj_t *f = flex(r->o, 12, HEAD_H - 2, w - 24, 8);
    const bool pictured = pic && big_cover(f, r->cover);
    if (means) { ui_text(t, sizeof t, says); lv_obj_t *l = up_text(f, 0, 0, w - 24, F14, C_MUTED, t); lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_WRAP); lv_obj_set_height(l, LV_SIZE_CONTENT); }
    if (g->top) {
        if (*many_of(g->term.kind)) snprintf(b, sizeof b, "Filter %s by...", many_of(g->term.kind)); else snprintf(b, sizeof b, "Change...");
        if (!single(g->term.kind)) word(f, 34, b, false, on_edit_key, NULL);
        remove_word(f, on_gone, NULL);
    }
    if (!g->top && !s.one) word(f, 34, "ONLY THIS", false, on_only, NULL);
    if (LIKE_WORKS(g->about_there && g->known) && like_word(&g->term) && !(g->term.kind == FK_ALBUM && *g->term.text == FIND_BY)) kind_word(f, 34, FK_LIKE, NULL, "SIMILAR", false, on_like, NULL);
#ifdef TD_HEADLESS
    if (g->term.kind != FK_COPY) word(f, 34, LV_SYMBOL_DOWNLOAD "  DOWNLOAD", false, on_download, NULL);
#endif
    if (g->about_there) tags(f, g->about, g->abouts, true, true);
    tags(f, g->about, g->abouts, g->about_there, false);
    if (pictured) flow_round(f, w - 24, 8);
    lv_obj_update_layout(f);
    return HEAD_H + lv_obj_get_height(f) + 8;
}
static void boxes(row_t *r, lv_obj_t *in, const drop_t *d, bool out, int w)      /* its parts, a line of their own */
{
    r->shown = 0;
    lv_obj_t *f = r->boxes = up_box(in, 0, 0, w, PART_H - 2, C_ROW, 0);
    lv_obj_set_style_bg_opa(f, LV_OPA_TRANSP, 0);
    lv_obj_set_flex_flow(f, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_gap(f, 6, 0);
    lv_obj_set_scrollable(f, true);
    lv_obj_set_scroll_dir(f, LV_DIR_HOR);
    lv_obj_set_scrollbar_mode(f, LV_SCROLLBAR_MODE_OFF);
    if (!d || !d->part_there || !d->parts) {
        up_text(f, 0, 0, 0, F14, C_MUTED, !d || !d->part_there ? "Looking..." : d->will ? SOON : library_scape(r->id) ? "A soundscape has no parts" : "Its parts are found when it is listened to");
        return;
    }
    for (int i = 0; i < d->parts; i++) {
        char l[4], up[4];
        const bool gray = out || (d->asked && !d->part[i].fits), fit = d->asked && !gray;
        finder_letter(&d->part[i].p, l, up);
        lv_obj_t *b = touch(f, 0, 0, gray ? 34 : 42, 38, on_part);
        lv_obj_remove_event_cb(b, on_part);
        lv_obj_add_event_cb(b, on_part, LV_EVENT_CLICKED, (void *)(intptr_t)i);
        lv_obj_set_style_bg_color(b, gray ? C_ROW : C_FACE, 0);
        lv_obj_set_style_bg_color(b, C_PLAYS2, LV_STATE_CHECKED);
        lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
        lv_obj_set_style_border_width(b, 1, 0);
        lv_obj_set_style_border_color(b, fit ? C_AMBER : C_LINE, 0);
        const lv_color_t c = fit ? C_AMBER : gray ? C_MUTED : C_TEXT;
        lv_obj_align(up_text(b, 0, 0, 0, gray ? F14 : F20, c, l), LV_ALIGN_CENTER, *up ? -5 : 0, 0);
        if (*up) lv_obj_align(up_text(b, 0, 0, 0, F14, c, up), LV_ALIGN_CENTER, 10, -6);
    }
}
static bool away(uint32_t id) { return library_lent(id) && !decks_reach(id); }       /* another deck has it, and that isn't here now */
static void show_pos(void);
static void near_long(void)                                  /* how long the song is that is heard in the room: known at once, or when words_come */
{
    line_t *t = malloc(sizeof *t);
    s.dur = t && lines_get(s.song, t) ? t->duration_ms : 0;
    free(t);
}
/* The two lines of a song. What is on the card of it may come later: words_come */
static void song_words(row_t *r)
{
    const group_t *g = r->is.g;
    const bool files = g->term.kind == FK_COPY, album = !g->top && g->term.kind == FK_ALBUM && g != &s.root;
    bool cover = true;
    for (int i = 0; i < s.nby; i++) cover &= s.by[i] != FK_ALBUM;
    const char *name = library_text(r->id, LIB_ALBUM);
    char t[LIB_TITLE_MAX + 200], b[LIB_PATH_MAX + 60] = "";
    line_t *k = malloc(sizeof *k);
    if (!k) return;
    r->late = !lines_get(r->id, k);
    if (album && k->track_no) snprintf(b, sizeof b, "%u  ", (unsigned)k->track_no);
    snprintf(b + strlen(b), sizeof b - strlen(b), "%s", k->title);
    ui_text(t, sizeof t, b);
    ui_label(r->name, t);
    if (files && *k->path) snprintf(b, sizeof b, "%s%s  -  %s", up_sign(r->id), finder_format(k->format), finder_path(k->path, TD_ROOT));      /* which of them it is */
    else snprintf(b, sizeof b, "%s%s", up_sign(r->id), library_text(r->id, LIB_ARTIST));
    if (cover && !files && *name) snprintf(b + strlen(b), sizeof b - strlen(b), "  -  %s", name);
    ui_text(t, sizeof t, b);
    ui_label(r->sub, t);
    free(k);
}
static void words_come(void)
{
    const uint32_t gen = lines_generation();
    if (gen == s.line_gen) return;
    s.line_gen = gen;
    for (int i = 0; i < ROWS; i++) {
        row_t *r = &s.row[i];
        if (!r->used || !r->late) continue;
        const drop_t *d = r->is.kind == I_SONG ? drop_at(r->is.g, r->is.i) : NULL;
        if (r->is.kind != I_SONG || (d && d->show == S_INFO)) r->redo = s.dirty = true; else song_words(r);
    }
    decks_seen();
    if (s.near && !s.dur) { near_long(); show_pos(); }
}
static int32_t make_song(row_t *r, int x, int w)
{
    group_t *g = r->is.g;
    const bool out = g->id[r->is.i] & FIND_OUT, album = !g->top && g->term.kind == FK_ALBUM && g != &s.root;
    r->id = g->id[r->is.i] & ~FIND_OUT;
    const drop_t *d = drop_at(g, r->is.i);
    const uint8_t show = d ? d->show : S_NONE;
    bool cover = true, filtered = false;
    for (int i = 0; i < s.nby; i++) cover &= s.by[i] != FK_ALBUM;            /* it is on the album's row then */
    for (int i = 0; i < s.now.n; i++) filtered |= s.now.t[i].text != NULL;
    for (const group_t *k = g; !g->top && k && k != &s.root; k = k->up) filtered |= k->term.kind != FK_ALBUM && k->term.kind != FK_COPY;       /* a heading it stands under is something to fit, too */
    r->o = up_box(s.box, x, 0, w, ROW_H - 4, C_ROW, 6);
    r->cover[0] = r->id;
    r->cover[1] = LIB_NONE;
    play_place(r, 5, cover, album, PK_SONG, on_play);
    const char *name = library_text(r->id, LIB_ALBUM);
    const bool far = r->far = away(r->id);
    const int right = 52, tw = w - 60 - right;
    lv_obj_t *n = touch(r->o, 58, 2, tw, ROW_H - 8, on_play);
    char b[LIB_TITLE_MAX + 260];
    r->name = up_text(n, 2, 3, tw - 4, F20, out ? C_MUTED /* only that: of a deck that isn't here, the sign says so */ : filtered ? C_AMBER : C_TEXT, "");
    r->sub = up_text(n, 2, 29, tw - 4, F14, C_MUTED, "");
    song_words(r);
    ui_details_button(r->o, w - 46, 6, 44, 42, show == S_INFO ? C_AMBER : C_MUTED, on_info_i, NULL);
    if (show != S_INFO) return ROW_H;
    lv_obj_t *f = flex(r->o, 12, ROW_H - 2, w - 24, 8);
    const bool pictured = big_cover(f, r->cover);
    line_t *k = malloc(sizeof *k);
    if (k) {
        lines_get(r->id, k);                                 /* the length may come later: then this is made again */
        int m = snprintf(b, sizeof b, "%s", finder_format(k->format));
        if (k->duration_ms) { m += snprintf(b + m, sizeof b - (size_t)m, "  -  Length: "); ui_clock(b + m, sizeof b - (size_t)m, k->duration_ms); }
        if (far) snprintf(b + strlen(b), sizeof b - strlen(b), "  -  The deck that has it isn't here");
        lv_obj_set_width(up_text(f, 0, 0, 0, F14, C_MUTED, b), w - 24);       /* a line of its own */
    }
    free(k);
    if (SECTIONS) boxes(r, f, d, out, w - 24); else { r->boxes = NULL; r->shown = 0; }
    if (LIKE_WORKS(d && d->about_there && d->known)) kind_word(f, 34, FK_LIKE, NULL, "SIMILAR", false, on_like, NULL);
#ifdef TD_HEADLESS
    if (!library_lent(r->id)) word(f, 34, LV_SYMBOL_DOWNLOAD "  DOWNLOAD", false, on_download, NULL);
#endif
    if (d && d->about_there) tags(f, d->about, d->abouts, true, true);      /* "A feat. B" has a button for each */
    if (*name) { snprintf(b, sizeof b, "Album: %s", name); kind_word(f, 34, FK_ALBUM, NULL, b, false, on_album, NULL); }
    tags(f, d ? d->about : NULL, d ? d->abouts : 0, d && d->about_there, false);
    if (d && d->about_there && d->parts && d->will) up_text(f, 0, 0, 0, F14, C_MUTED, SOON);
    if (pictured) flow_round(f, w - 24, 8);
    lv_obj_update_layout(f);
    return ROW_H + lv_obj_get_height(f) + 8;
}
static bool by_sound(void) { for (int i = 0; i < s.now.n; i++) if (finder_by_sound((find_kind_t)s.now.t[i].kind)) return true; return false; }
static void make_note(row_t *r, int x, int w)
{
    const group_t *g = r->is.g;
    char b[80] = "It hasn't been listened to yet, so nothing can be compared with it";
    if (s.will) snprintf(b, sizeof b, "Listening to it first, then comparing: %u of %u done", (unsigned)(s.need - s.left), (unsigned)s.need);
    r->o = up_box(s.box, x, 0, w, NOTE_H - 4, C_ROW, 6);
    lv_obj_set_style_bg_opa(r->o, LV_OPA_TRANSP, 0);
    up_text(r->o, 14, 12, w - 28, F14, C_MUTED, !g->there ? "Looking..." : g == &s.root && s.need ? b : g == &s.root && !s.heard && by_sound() && !listener_tabled() ? "Working out which songs fit. They come by themselves" : g == &s.root && !s.heard ? "No song has been listened to yet: what they sound like isn't known" : s.now.n == 1 && s.now.t[0].kind == FK_COPY ? "No song is here more than once" : "Nothing fits all of these.");
}
static group_t *seen_song(group_t *g, uint32_t *at)
{
    if (!g->open) return NULL;
    for (uint32_t i = 0; i < g->n; i++) if ((g->id[i] & ~FIND_OUT) == s.song) { *at = i; return g; }
    for (uint32_t i = 0; i < g->kids; i++) { group_t *k = seen_song(&g->kid[i], at); if (k) return k; }
    return NULL;
}
static bool from_here(void)                                  /* what plays was started in the search that is there now */
{
    if (s.near) return false;
    bool same = s.has_from && s.from.n == s.now.n;
    for (int i = 0; same && i < s.now.n; i++) same = finder_same(&s.from.t[i], &s.now.t[i]);
    return same;
}
static group_t *home(int n)                                  /* the nth of the headings it was started in, 0: the list. NULL: it isn't there, or in a closed one */
{
    group_t *g = &s.root;
    for (int k = 0; k < n; k++) {
        uint32_t i = 0;
        while (i < g->kids && g->kid[i].key != s.home.key[k]) i++;
        if (!g->open || i == g->kids) return NULL;
        g = &g->kid[i];
    }
    return g;
}
static int based(void) { return from_here() ? s.home.base : 0; }
/* the song among those that are open where it was started: in its album, else in what that is in */
static group_t *seen_home(uint32_t *at)
{
    if (from_here()) for (int i = s.home.n; i >= s.home.base; i--) { group_t *g = home(i); if (g && (g = seen_song(g, at))) return g; }
    return based() ? NULL : seen_song(&s.root, at);
}
static bool in_base(const group_t *g)                        /* it is in the heading that it was started in, or a closed one around that */
{
    const int n = based();
    for (; g != &s.root; g = g->up) if (g->d < n && g->key != s.home.key[g->d]) return false;
    return true;
}
/* The closed heading that it is under, as far as that is known */
static group_t *closed_over(void)
{
    group_t *g;
    for (g = &s.root; g->open; g = &g->kid[g->under]) if (!g->kids || g->under_of != s.song + 1 || g->under < 0) return NULL;
    if (g == &s.root) { bool is = false; for (uint32_t i = 0; i < g->n; i++) is |= (g->id[i] & ~FIND_OUT) == s.song; if (!is) return NULL; }
    return g;
}
/* where the song that plays is to be seen: among the songs that are open, else the closed heading that it is under (at: UINT32_MAX). It may stand
 * in several places: where it was started comes first. NULL: nowhere, or not known yet */
static group_t *stands(uint32_t *at)
{
    if (s.song == LIB_NONE) return NULL;
    group_t *g = seen_home(at), *c;
    if (g) return g;
    c = closed_over();
    if (based() && !(c && in_base(c))) {                     /* it isn't in there: anywhere else */
        if (s.hunt) return NULL;
        if ((g = seen_song(&s.root, at))) return g;
    }
    *at = UINT32_MAX;
    return c;
}
static bool holds(const group_t *g)                          /* what plays is to be seen in it, or as it */
{
    uint32_t at;
    for (const group_t *k = stands(&at); k; k = k->up) if (k == g) return true;
    return false;
}
/* Each place where it may be: what was heard of it there, up to now, which is a bright edge */
static void marks_draw(lv_event_t *e)
{
    lv_layer_t *layer = lv_event_get_layer(e);
    lv_area_t all, a;
    lv_obj_get_coords(lv_event_get_current_target_obj(e), &all);
    const int32_t w = lv_area_get_width(&all);
    const uint32_t since = lv_tick_get() - s.may.at, heard = s.may.heard + since;
    for (int go = 0; go < 2 && s.dur; go++) for (int i = 0; i < s.may.n; i++) {       /* the edges over all of them */
        const uint32_t to = s.may.ms[i] + since < s.dur ? s.may.ms[i] + since : s.dur, from = to > heard ? to - heard : 0;
        const int32_t x = (int32_t)((uint64_t)w * to / s.dur);
        lv_draw_rect_dsc_t d;
        lv_draw_rect_dsc_init(&d);
        d.bg_color = go ? C_AMBER : C_PLAYS;
        d.radius = go ? 1 : 4;
        a = all;
        a.x2 = all.x1 + (x > 3 ? x : 3) - 1;
        a.x1 = go ? a.x2 - 2 : all.x1 + (int32_t)((uint64_t)w * from / s.dur);
        if (a.x1 > a.x2 - 2) a.x1 = a.x2 - 2;
        lv_draw_rect(layer, &d, &a);
    }
}
static bool may_be(void) { return s.near && !s.placed && !s.ended && s.may.n && s.dur; }
static void now_plays(row_t *r)                              /* the song that plays, and its part, or the closed heading that it is under: another background */
{
    uint32_t in;
    if (r->is.kind == I_SONG) {
        r->plays = r->id == s.song && s.song != LIB_NONE;
        const group_t *g = r->plays ? stands(&in) : NULL;
        if (g) r->plays = g == r->is.g && in == r->is.i;     /* there, not everywhere it stands */
    }
    else if (r->is.kind == I_HEAD && !(r->is.g->top ? s.root.open : r->is.g->open)) {
        const group_t *g = stands(&in);
        r->plays = g && in == UINT32_MAX && (g == r->is.g || (g == &s.root && r->is.g == &s.tops[s.ntops - 1]));       /* all are closed: the last header stands for them */
    } else r->plays = false;
    lv_obj_set_style_outline_width(r->o, 2, LV_STATE_CHECKED);                 /* around all of the row, also where its background isn't filled yet */
    lv_obj_set_style_outline_color(r->o, C_AMBER, LV_STATE_CHECKED);
    lv_obj_set_state(r->o, LV_STATE_CHECKED, r->plays);
    if (r->plays || r->bar) {                                /* on a closed heading, too */
        if (!r->bar) {
            r->bar = up_box(r->o, 0, 0, 1, 1, C_PLAYS, 6);
            lv_obj_set_height(r->bar, lv_pct(100));
            lv_obj_move_background(r->bar);
        }
        const bool many = r->plays && may_be();
        if (many && !r->marks) {
            r->marks = up_box(r->o, 0, 0, lv_obj_get_style_width(r->o, 0), 1, C_PLAYS, 0);
            lv_obj_set_style_bg_opa(r->marks, LV_OPA_TRANSP, 0);
            lv_obj_set_height(r->marks, lv_pct(100));
            lv_obj_add_event_cb(r->marks, marks_draw, LV_EVENT_DRAW_MAIN, NULL);
            lv_obj_move_to_index(r->marks, 1);               /* behind what is written */
        }
        if (r->marks) { lv_obj_set_hidden(r->marks, !many); lv_obj_invalidate(r->marks); }
        lv_obj_set_hidden(r->bar, !r->plays || many);
        const int32_t all = lv_obj_get_style_width(r->o, 0), least = 6;           /* there is a little of it at once, or nobody would see which one it is */
        int32_t w = s.near && s.ended ? all : s.near && !s.placed ? least : !s.dur ? all : (int32_t)((uint64_t)all * s.pos / s.dur);
        w = w < least ? least : w > all ? all : w;
        if (w != r->bar_w) { r->bar_w = w; lv_obj_set_width(r->bar, w); }
    }
    const drop_t *d = r->boxes ? drop_at(r->is.g, r->is.i) : NULL;
    if (!d || !d->parts) return;
    const int at = r->plays && !(s.near && !s.placed) ? part_at(d->part, d->parts, s.pos) : -1;
    for (int i = 0; i < d->parts; i++) lv_obj_set_state(lv_obj_get_child(r->boxes, i), LV_STATE_CHECKED, i == at);
    if (at >= 0 && s.follow && r->shown != at + 1) {         /* another one than before: a finger may move them meanwhile */
        lv_obj_update_layout(r->boxes);
        lv_obj_scroll_to_view(lv_obj_get_child(r->boxes, at), LV_ANIM_ON);
        r->shown = at + 1;
    }
}

/* ---- which rows there are: those in view, and a few more ---- */
typedef struct { item_t it[ROWS]; int n; int32_t lo, hi; } view_t;
static void see(view_t *v, item_kind_t k, group_t *g, uint32_t i, int32_t y, int32_t h)
{
    if (y + h > v->lo && y < v->hi && v->n < ROWS) v->it[v->n++] = (item_t){ k, g, i, y, h };
}
static void look_at(view_t *v, group_t *g, int32_t y)
{
    if (y + g->h <= v->lo || y >= v->hi) return;
    if (g != &s.root) { see(v, I_HEAD, g, 0, y, own_h(g)); y += own_h(g); }
    if (!g->open || g->top) return;
    if (!g->there || (!g->kids && !g->n)) { see(v, I_NOTE, g, 0, y > v->lo ? y : v->lo + NEAR < y + g->h - own_h(g) - NOTE_H ? v->lo + NEAR : y, NOTE_H); return; }
    for (uint32_t i = 0; i < g->kids && y < v->hi; i++) { look_at(v, &g->kid[i], y); y += g->kid[i].h; }
    uint32_t k = 0;
    for (uint32_t i = 0; i < g->n && y < v->hi; ) {
        const uint32_t to = k < g->drops ? g->drop[k].at : g->n;
        if (i == to) { const int32_t h = drop_h(&g->drop[k++]); see(v, I_SONG, g, i++, y, h); y += h; continue; }
        const int32_t h = ROW_H;
        uint32_t skip = y < v->lo ? (uint32_t)((v->lo - y) / h) : 0;
        if (skip > to - i) skip = to - i;
        if (skip) { i += skip; y += (int32_t)skip * h; continue; }
        see(v, I_SONG, g, i++, y, h);
        y += h;
    }
}
static bool same_item(const item_t *a, const item_t *b) { return a->kind == b->kind && a->g == b->g && a->i == b->i; }
/* The header that is carried is under the finger, and the others make room for it */
static void carry(void)
{
    const int at = s.held - 1;
    int32_t y = 0;
    for (int k = 0; k < s.ntops; k++) {                      /* the kth place, and who is there now */
        const int i = k == s.held_to ? at : k < s.held_to ? k + (k >= at) : k - (k <= at);
        for (int n = 0; n < ROWS; n++) if (s.row[n].used && s.row[n].is.g == &s.tops[i]) lv_obj_set_y(s.row[n].o, i == at ? top_of(&s.tops[at]) + s.held_y : y);
        y += s.tops[i].h;
    }
}
/* The header that is pushed out goes along with the finger, and is pale once it is far enough to go for good */
#define FAR (FW / 3)
static void push(void)
{
    for (int n = 0; n < ROWS; n++) if (s.row[n].used && s.row[n].is.g == &s.tops[s.swiped - 1]) {
        lv_obj_set_style_translate_x(s.row[n].o, s.swiped_x, 0);
        lv_obj_set_style_opa(s.row[n].o, LV_ABS(s.swiped_x) > FAR ? LV_OPA_40 : LV_OPA_COVER, 0);
    }
}
static void slide(void *o, int32_t x) { lv_obj_set_style_translate_x(o, x, 0); }
static void rows(void)
{
    if (s.busy_rows) return;
    s.busy_rows = true;
    static view_t v IN_PSRAM;
    for (int go = 0; go < 4; go++) {                         /* once more if a row turned out higher than it was thought to be */
        const int32_t y0 = lv_obj_get_scroll_y(s.box);
        v = (view_t){ .lo = y0 - NEAR, .hi = y0 + lv_obj_get_height(s.box) + NEAR };
        int32_t y = 0;
        if (!none()) for (int i = 0; i < s.ntops; i++) { look_at(&v, &s.tops[i], y); y += s.tops[i].h; }
        if (!none()) { look_at(&v, &s.root, y); y += s.root.h; }
        lv_obj_set_y(s.space, y + 8);
        /* The list has got shorter, and all of it is above what is seen: LVGL leaves it there. Not while a finger or its swing pulls it over the end */
        const int32_t end = y + 9 - lv_obj_get_height(s.box);
        if (s.root.there && !s.now.y && y0 > 0 && y0 > end && !ui_glides(s.box)) {
            const bool was = s.moving;
            s.moving = true;
            lv_obj_scroll_to_y(s.box, end > 0 ? end : 0, LV_ANIM_OFF);
            s.moving = was;
            if (lv_obj_get_scroll_y(s.box) != y0) continue;
        }
        bool again = false;
        for (int i = 0; i < ROWS; i++) s.row[i].stays = false;
        for (int i = 0; i < v.n; i++) for (int k = 0; k < ROWS; k++) if (s.row[k].used && !s.row[k].redo && same_item(&s.row[k].is, &v.it[i])) s.row[k].stays = true;
        for (int i = 0; i < ROWS; i++) if (s.row[i].used && !s.row[i].stays) row_drop(&s.row[i]);
        for (int i = 0; i < v.n && !again; i++) {
            const item_t *it = &v.it[i];
            row_t *r = NULL, *room = NULL;
            for (int k = 0; k < ROWS; k++) { if (s.row[k].used && same_item(&s.row[k].is, it)) r = &s.row[k]; else if (!s.row[k].used && !room) room = &s.row[k]; }
            if (!r) {
                if (!(r = room)) break;
                *r = (row_t){ .is = *it, .used = true, .id = LIB_NONE, .cover = { LIB_NONE, LIB_NONE, LIB_NONE, LIB_NONE } };
                const int depth = it->g->top || it->g == &s.root ? 0 : it->g->d + (it->kind != I_HEAD), x = 8 + 8 * depth, w = FW - 16 - 8 * depth;
                int32_t h = it->h;
                if (it->kind == I_NOTE) make_note(r, x, w); else h = it->kind == I_HEAD ? make_head(r, x, w) : make_song(r, x, w);
                lv_obj_set_height(r->o, h - 4);
                now_plays(r);
                if (h != it->h) {
                    if (it->kind == I_HEAD) it->g->info_h = h - HEAD_H;
                    else { drop_t *d = drop_at(it->g, it->i); if (d) d->h = h - ROW_H; }
                    grown(it->g);
                    again = true;
                }
            }
            r->is = *it;
            lv_obj_set_y(r->o, it->y);
        }
        if (!again) break;
    }
    if (s.held) carry();
    if (s.swiped) push();
    s.dirty = false;
    s.busy_rows = false;
}
/* What is in view stays where it is when something over it gets longer */
static item_t anchor(int32_t *off)
{
    const int32_t y = lv_obj_get_scroll_y(s.box);
    item_t a = { .g = NULL };
    for (int i = 0; i < ROWS; i++) if (s.row[i].used && s.row[i].is.kind != I_NOTE && s.row[i].is.y >= y && (!a.g || s.row[i].is.y < a.y)) a = s.row[i].is;
    *off = a.y - y;
    if (y <= 0) a.g = NULL;
    return a;
}
static void hold(const item_t *a, int32_t off)
{
    if (!a->g) return;
    const int32_t to = place_of(a) - off;
    if (to == lv_obj_get_scroll_y(s.box)) return;
    rows();                                                  /* the list has its new length first */
    lv_obj_update_layout(s.box);
    s.moving = true;
    lv_obj_scroll_to_y(s.box, to, LV_ANIM_OFF);
    s.moving = false;
}

/* ---- to the song that plays ---- */
static void reveal(void)                                     /* nothing is opened for it */
{
    uint32_t i;
    s.reveal = false;
    group_t *g = stands(&i);
    if (!g || (g == &s.root && i == UINT32_MAX)) return;
    rows();
    lv_obj_update_layout(s.box);
    const item_t it = { i == UINT32_MAX ? I_HEAD : I_SONG, g, i == UINT32_MAX ? 0 : i, 0, 0 };
    const int32_t y = place_of(&it), at = lv_obj_get_scroll_y(s.box), h = lv_obj_get_height(s.box);
    if (y >= at && y + ROW_H <= at + h) return;
    s.moving = true;
    lv_obj_scroll_to_y(s.box, y > h / 3 ? y - h / 3 : 0, LV_ANIM_ON);
    s.moving = false;
}

/* ---- the lyrics, over the player ---- */
#define WORDS_BAR 34                                         /* whose they are, and the X */
#define WORDS_H 190                                          /* the line being sung, in up to two rows, the one before it and the next */
#define WORDS_READ 250                                       /* without times they are read, and scrolled by hand */
static int foot(void) { return PLAY_H + s.prog_h + s.words_h; }          /* what is below the list */
static void footed(void)
{
    s.moving = true;
    if (s.words_h) lv_obj_set_y(s.words, FH - foot());
    lv_obj_set_height(s.box, FH - BAR_H - foot() - s.head_h);
    lv_obj_update_layout(s.box);
    s.moving = false;
    s.dirty = true;
    if ((s.follow || s.near) && !s.by_hand) s.reveal = true;
}
static void words_look(void)
{
    const bool on = s.words_have && (s.words_room || s.words_want);
    const int h = !on ? 0 : WORDS_BAR + (s.words_timed ? WORDS_H : WORDS_READ);
    lv_obj_set_style_bg_color(s.words_b, on && !s.words_room ? C_PLAYS2 : C_FACE, 0);
    if (h == s.words_h) return;
    s.words_h = h;
    lv_obj_set_hidden(s.words, !h);
    if (h) { lv_obj_set_height(s.words, h); lv_obj_set_height(s.words_in, h - WORDS_BAR); }
    footed();
}
static void words_of(const char *title, const char *artist)
{
    char b[600];
    snprintf(b, sizeof b, "%s%s%s", title, *artist ? "  -  " : "", artist);
    ui_label(s.words_l, b);
}
static void words_go(void)                                   /* many times a second */
{
    if (s.words_h) ui_lyrics_panel_at(s.words_room ? lv_tick_elaps(s.words_begin) : player_heard_ms());
}
static void on_words(lv_event_t *e) { (void)e; s.words_want = !s.words_want; words_look(); words_go(); }
static void on_words_x(lv_event_t *e)                        /* by hand: the ear stops listening, too, or the next song would open it again */
{
    (void)e;
    if (s.words_room) { ear_ask(false); ui_find_room_words_over(); return; }
    s.words_want = false;
    words_look();
}
bool ui_find_words_shown(void) { return s.scr && s.words_h && lv_screen_active() == s.scr; }
void ui_find_words(bool have)
{
    if (!s.scr) return;
    s.words_room = false;
    s.words_have = ui_lyrics_panel_set(NULL) && have;
    s.words_timed = ui_lyrics_timed();
    const int x = have ? 212 : 168;
    lv_obj_set_hidden(s.words_b, !have);
    lv_obj_set_pos(s.title, x, 7); lv_obj_set_width(s.title, FW - PLAY_END - x);
    lv_obj_set_pos(s.who, x, 28);  lv_obj_set_width(s.who, FW - PLAY_END - x);
    if (have) words_of(lv_label_get_text(s.title), lv_label_get_text(s.who));
    words_look();
    words_go();
}
void ui_find_room_words(lyrics_t *l, const char *title, const char *artist, uint32_t ms, bool open)
{
    if (!s.scr || (!s.words_room && !open)) { lyrics_free(l); return; }
    s.words_room = true;
    s.words_timed = l->timed;
    s.words_have = ui_lyrics_panel_set(l);
    s.words_begin = lv_tick_get() - ms;
    words_of(title, artist);
    words_look();
    words_go();
}
void ui_find_room_words_over(void)
{
    if (!s.scr || !s.words_room) return;
    s.words_room = s.words_have = false;
    ui_lyrics_panel_set(NULL);
    words_look();
}

/* ---- the panel: what can be added ---- */
static void pan_close(void)
{
    air_pan_gone();
    if (!s.pan) return;
    lv_obj_set_hidden(s.pan, true);
    lv_obj_delete_async(s.pan);
    s.pan = s.pan_body = s.field = s.keys = NULL;
    finder_values_free(s.value, s.values);
    s.value = NULL;
    s.values = 0;
    s.look = s.values_there = false;
    if (s.path) path_look(TD_ROOT, NULL);
    free(s.path);
    s.path = NULL;
    s.paths = 0;
    memset(&s.list, 0, sizeof s.list);
}
static void on_pan_close(lv_event_t *e) { (void)e; pan_close(); }
static void pan_open_with(const char *title, const char *close)
{
    pan_close();
    s.pan = up_box(s.scr, 0, 0, FW, FH, C_FACE, 0);
    lv_obj_set_clickable(s.pan, true);
    char t[320];
    ui_text(t, sizeof t, title);
    up_text(s.pan, 14, 14, FW - 152, F20, C_TEXT, t);
    up_button(s.pan, FW - 130, 4, 82, 40, close, NULL, on_pan_close, NULL);      /* right of it: the battery */
}
static void pan_open(const char *title) { pan_open_with(title, "CLOSE"); }
static lv_obj_t *pan_flow(int y, int h)
{
    lv_obj_t *o = flex(s.pan, 0, y, FW, 8);
    lv_obj_set_height(o, h);
    lv_obj_set_style_pad_hor(o, 14, 0);
    lv_obj_set_scrollable(o, true);
    lv_obj_set_scroll_dir(o, LV_DIR_VER);
    return o;
}
static void take(const char *v)                              /* a value was chosen */
{
    find_term_t t[FIND_TERMS];
    int n = terms_copy(t, s.now.t, s.now.n);
    const int at = s.term;
    char *text = strdup(v);
    if (!text) { finder_drop(t, n); return; }
    if (s.either && at >= 0 && at < n && t[at].text) {       /* beside those it has; again: out */
        const char *old = t[at].text, *p = old;
        char *to = malloc(strlen(old) + strlen(v) + 2);
        bool had = false;
        if (!to) { free(text); finder_drop(t, n); return; }
        *to = 0;
        while (p) {
            const char *end = strchr(p, FIND_OR);
            const size_t k = end ? (size_t)(end - p) : strlen(p);
            if (strlen(v) == k && !strncmp(p, v, k)) had = true;
            else { if (*to) strcat(to, (char[]){ FIND_OR, 0 }); strncat(to, p, k); }
            p = end ? end + 1 : NULL;
        }
        if (!had) { if (*to) strcat(to, (char[]){ FIND_OR, 0 }); strcat(to, v); }
        free(text);
        if (!*to) { free(to); finder_drop(t, n); return; }   /* the last one stays */
        free(t[at].text);
        t[at].text = to;
        const find_kind_t k = s.kind;
        search(t, n, s.now.level);
        choose(k, at, true);
        return;
    }
    if (at >= 0 && at < n) { free(t[at].text); t[at].text = text; t[at].other = false; }
    else n = put(t, n, (find_term_t){ (uint8_t)s.kind, false, text });
    pan_close();
    search(t, n, s.now.level);
}
static void on_value(lv_event_t *e)
{
    const uint32_t i = (uint32_t)(uintptr_t)lv_event_get_user_data(e);
    if (i < s.values) take(s.value[i].value);
}
static void on_row(lv_event_t *e)
{
    const int r = (int)(intptr_t)lv_event_get_user_data(e);
    uint32_t i = s.list.at[r];
    if (i == UINT32_MAX) return;
    if (s.path) {                                            /* all that has it, or one of them: the / after it says that it is that very folder */
        if (!i--) { if (*s.typed) take(s.typed); return; }
        char w[LIB_PATH_MAX + 2];
        if (i < (uint32_t)s.paths) { snprintf(w, sizeof w, "%s%s", s.path[i].path, s.path[i].folder ? "/" : ""); take(w); }
        return;
    }
    if (*s.typed && !i--) { char w[sizeof s.typed + 2]; if (s.kind == FK_TITLE) snprintf(w, sizeof w, "%s", s.typed); else snprintf(w, sizeof w, "%c%s", FIND_WORDS, s.typed); take(w); return; }
    if (i < s.values) take(s.value[i].value);
}
static bool has_value(const char *v)
{
    if (s.term < 0 || s.term >= s.now.n || !s.now.t[s.term].text) return false;
    return is_among(s.now.t[s.term].text, v);
}
static void fill_path(int r, uint32_t i)
{
    char b[LIB_PATH_MAX + 40], in[LIB_PATH_MAX] = "";
    if (!i--) {
        snprintf(b, sizeof b, "Everything with \"%s\" in its path", s.typed);
        snprintf(in, sizeof in, "%s", !s.path_done ? "Looking..." : !s.paths ? "Nothing has it" : s.paths == PATH_LOOKS ? "There are more than these: type on" : "");
    } else {
        if (i >= (uint32_t)s.paths) return;
        const char *p = s.path[i].path, *z = strrchr(p, '/');
        snprintf(b, sizeof b, "%s  %s", s.path[i].folder ? LV_SYMBOL_DIRECTORY : LV_SYMBOL_AUDIO, z ? z + 1 : p);
        if (z) snprintf(in, sizeof in, "%.*s", (int)(z - p), p);
    }
    ui_label(s.l_name[r], b);
    ui_label(s.l_sub[r], in);
}
static void fill_title(int r, uint32_t i)
{
    char b[LIB_TITLE_MAX + 60], who[200] = "";
    if (!i--) snprintf(b, sizeof b, "Every track with \"%s\" in its name", s.typed);
    else {
        if (i >= s.values) return;
        ui_text(b, sizeof b, s.value[i].value);
        ui_text(who, sizeof who, library_text(s.value[i].song, LIB_ARTIST));
    }
    ui_label(s.l_name[r], b);
    ui_label(s.l_sub[r], who);
}
static void show_paths(void)                                 /* as the search for it goes on */
{
    if (!s.path) return;
    const bool was = s.path_done;
    const int n = path_look_have(s.path, &s.path_seen, &s.path_done);
    if (n < 0 && was == s.path_done) return;
    if (n >= 0) s.paths = *s.typed ? n : 0;
    up_list_set(&s.list, *s.typed ? (uint32_t)s.paths + 1 : 0);
}
static void fill_value(int r, uint32_t i)
{
    char b[330], sub[60] = "";
    bool on = false;
    if (*s.typed && !i--) snprintf(b, sizeof b, "Every name with \"%s\" in it", s.typed);
    else {
        if (i >= s.values) return;
        const find_term_t t = { (uint8_t)s.kind, false, s.value[i].value };
        const char *by = strchr(s.value[i].value, FIND_BY);
        finder_name(&t, b, sizeof b);
        if (by && by[1]) snprintf(b + strlen(b), sizeof b - strlen(b), "  -  %.100s", by + 1);
        snprintf(sub, sizeof sub, "%u", (unsigned)s.value[i].songs);
        on = has_value(s.value[i].value);
        if (on) { memmove(b + 5, b, strnlen(b, sizeof b - 6) + 1); b[sizeof b - 1] = 0; memcpy(b, LV_SYMBOL_OK "  ", 5); }
    }
    ui_label(s.l_name[r], b);
    ui_label(s.l_sub[r], sub);
    lv_obj_set_style_text_color(s.l_name[r], on ? C_AMBER : C_TEXT, 0);
}
static void on_typed(lv_event_t *e)
{
    (void)e;
    snprintf(s.typed, sizeof s.typed, "%s", lv_textarea_get_text(s.field));
    s.look = s.kind != FK_PATH;
    if (!s.path) return;
    path_look(TD_ROOT, s.typed);
    s.path_seen = 0;                                         /* the first row says what is typed */
    show_paths();
}
static void on_empty(lv_event_t *e) { (void)e; lv_textarea_set_text(s.field, ""); }
static void on_enter(lv_event_t *e)
{
    (void)e;
    on_typed(e);
    if (!*s.typed) return;
    char w[sizeof s.typed + 2];
    if (FIND_TYPED(s.kind)) snprintf(w, sizeof w, "%s", s.typed); else snprintf(w, sizeof w, "%c%s", FIND_WORDS, s.typed);
    take(w);
}
/* Somebody who has just added a header that only divides the list (by album, say) may not know that a tap on it chooses one:
 * for three seconds words say so under it, with an arrow at its funnel that goes up and down. A touch anywhere sends them away. */
#define HINT_MS 3000
#define HINT_AIR 1000                        /* and from here on the radio's headers */
static lv_obj_t   *air_header(int h);
static int         s_hint_kind = -1, s_hint_tries;
static lv_obj_t   *s_hint;
static lv_timer_t *s_hint_timer;
static void hint_step(void *o, int32_t v)
{
    bool touched = false;
    for (lv_indev_t *i = lv_indev_get_next(NULL); i; i = lv_indev_get_next(i)) touched |= lv_indev_get_state(i) == LV_INDEV_STATE_PRESSED;
    if (touched && v > 100) lv_obj_set_hidden(o, true);
    lv_obj_set_style_opa(o, (lv_opa_t)(v < 200 ? v * 255 / 200 : v > HINT_MS - 300 ? (HINT_MS - v) * 255 / 300 : 255), 0);
    lv_obj_set_y(lv_obj_get_child(o, 0), 4 + (lv_trigo_sin((int16_t)(v * 360 / 700 % 360)) * 4 >> 15));
}
static void hint_over(lv_anim_t *a) { if (a->var == s_hint) { lv_obj_delete(s_hint); s_hint = NULL; } }
static void hint_gone(void)
{
    if (s_hint) { lv_anim_delete(s_hint, hint_step); lv_obj_delete(s_hint); s_hint = NULL; }
    if (s_hint_timer) { lv_timer_delete(s_hint_timer); s_hint_timer = NULL; }
}
static void hint_look(lv_timer_t *tm)                        /* the header is there as soon as the list is laid out again */
{
    (void)tm;
    const lv_obj_t *at = s_hint_kind >= HINT_AIR ? air_header(s_hint_kind - HINT_AIR) : NULL;
    for (int i = 0; i < ROWS && !at && s_hint_kind < HINT_AIR; i++) {
        const row_t *w = &s.row[i];
        if (w->used && w->is.kind == I_HEAD && w->is.g->top && !w->is.g->every && !w->is.g->term.text && w->is.g->term.kind == s_hint_kind) at = w->o;
    }
    if (!at && ++s_hint_tries < 10) return;
    lv_timer_delete(s_hint_timer);
    s_hint_timer = NULL;
    if (!at || lv_screen_active() != s.scr) return;
    lv_obj_update_layout(s.scr);
    lv_area_t c;
    lv_obj_get_coords(at, &c);
    const int32_t x = c.x1 + 58 + 2 + 9, y = c.y2 - 6;       /* the funnel's middle, and just under the header's line */
    if (y < BAR_H || y + 70 > FH - PLAY_H) return;
    s_hint = up_box(s.scr, 0, y, FW, 70, C_BAR, 0);
    lv_obj_set_style_bg_opa(s_hint, LV_OPA_TRANSP, 0);
    lv_obj_set_clickable(s_hint, false);
    lv_obj_t *arrow = up_text(s_hint, 0, 4, 0, F20, C_AMBER, LV_SYMBOL_UP);
    lv_obj_update_layout(arrow);
    lv_obj_set_x(arrow, x - lv_obj_get_width(arrow) / 2);
    lv_obj_t *says = up_box(s_hint, x > 40 ? x - 32 : 8, 32, 10, 34, C_BAR, 6);
    lv_obj_set_width(says, LV_SIZE_CONTENT);
    lv_obj_set_style_border_width(says, 2, 0);
    lv_obj_set_style_border_color(says, C_AMBER, 0);
    lv_obj_set_style_pad_hor(says, 12, 0);
    lv_obj_set_clickable(says, false);
    lv_obj_align(up_text(says, 0, 0, 0, F14, C_TEXT, "Tap the header to filter"), LV_ALIGN_LEFT_MID, 0, 0);
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, s_hint);
    lv_anim_set_exec_cb(&a, hint_step);
    lv_anim_set_values(&a, 0, HINT_MS);
    lv_anim_set_duration(&a, HINT_MS);
    lv_anim_set_completed_cb(&a, hint_over);
    lv_anim_start(&a);
}
static void hint(int kind)
{
    hint_gone();
    s_hint_kind = kind;
    s_hint_tries = 0;
    s_hint_timer = lv_timer_create(hint_look, 200, NULL);
}
static void on_way(lv_event_t *e)                            /* the buttons over the values */
{
    enum { GROUP = 1, ANOTHER, EITHER, REMOVE, FIRST };
    const int what = (int)(intptr_t)lv_event_get_user_data(e), at = s.term;
    const find_kind_t k = s.kind;
    if (what == ANOTHER) { choose(k, -1, false); return; }
    if (what == EITHER) { choose(k, at, !s.either); return; }
    find_term_t t[FIND_TERMS];
    int n = terms_copy(t, s.now.t, s.now.n);
    if (what == GROUP) {
        if (at >= 0 && at < n) { finder_drop(&t[at], 1); t[at].other = false; } else if (n < FIND_TERMS) t[n++] = (find_term_t){ (uint8_t)k, false, NULL };
    } else if (at >= 0 && at < n) {
        const find_term_t was = t[at];
        memmove(&t[at], &t[at + 1], (size_t)(--n - at) * sizeof *t);
        if (what == REMOVE) free(was.text);
        else { int to = 0; while (to < n && t[to].text) to++; memmove(&t[to + 1], &t[to], (size_t)(n - to) * sizeof *t); t[to] = was; n++; }
    }
    pan_close();
    search(t, n, s.now.level);
    if (what == GROUP) hint((int)k);
}
static void on_less(lv_event_t *e)                           /* one of several goes, the others stay */
{
    int k = (int)(intptr_t)lv_event_get_user_data(e);
    if (s.term < 0 || s.term >= s.now.n || !several(s.now.t[s.term].text)) return;
    find_term_t t[FIND_TERMS];
    const int n = terms_copy(t, s.now.t, s.now.n);
    if (s.term >= n) { finder_drop(t, n); return; }
    char *from = t[s.term].text;
    while (k-- > 0 && strchr(from, FIND_OR)) from = strchr(from, FIND_OR) + 1;
    char *next = strchr(from, FIND_OR);
    if (next) memmove(from, next + 1, strlen(next + 1) + 1); else if (from > t[s.term].text) from[-1] = 0;
    pan_close();
    search(t, n, s.now.level);
}
static void choose(find_kind_t k, int term, bool either)
{
    char b[330];
    const find_term_t *t = term >= 0 ? &s.now.t[term] : NULL;
    if (t && t->text) { char w[300]; finder_name(t, w, sizeof w); snprintf(b, sizeof b, "%s: %s%s", finder_kind(k), w, either ? " or..." : ""); }
    else snprintf(b, sizeof b, "%s", finder_kind(k));
    pan_open(b);
    s.kind = k;
    s.term = term;
    s.either = either;
    *s.typed = 0;
    bool by = false;
    int bys = 0;
    for (int i = 0; i < s.now.n; i++) if (!s.now.t[i].text) { bys += divides(s.now.t[i].kind); by |= s.now.t[i].kind == k; }
    lv_obj_t *f = flex(s.pan, 14, 52, FW - 28, 8);
    if (!by && divides(k)) word(f, 40, LV_SYMBOL_LIST "  GROUP BY", false, on_way, (void *)1);
    if (t && t->text && (!one_each(k) || FIND_IS_WORDS(t->text))) word(f, 40, LV_SYMBOL_PLUS "  AND ANOTHER", false, on_way, (void *)2);
    if (t && t->text && !t->other && !FIND_IS_WORDS(t->text) && !FIND_TYPED(k)) word(f, 40, LV_SYMBOL_PLUS "  OR ANOTHER", either, on_way, (void *)3);
    const bool some = t && several(t->text) && !t->other;
    if (t) word(f, 40, some ? LV_SYMBOL_CLOSE "  REMOVE ALL" : LV_SYMBOL_CLOSE "  REMOVE", false, on_way, (void *)4);
    if (t && !t->text && bys > 1) word(f, 40, LV_SYMBOL_UP "  GROUP BY THIS FIRST", false, on_way, (void *)5);
    if (some) {                                              /* each goes by itself, too */
        int i = 0;
        for (const char *p = t->text; p; p = strchr(p, FIND_OR), p = p ? p + 1 : NULL) {
            char v[300], w[310];
            snprintf(v, sizeof v, "%.*s", (int)strcspn(p, (char[]){ FIND_OR, 0 }), p);
            finder_name(&(find_term_t){ (uint8_t)k, false, v }, w, sizeof w);
            snprintf(b, sizeof b, LV_SYMBOL_CLOSE "  %s", w);
            lv_obj_t *o = word(f, 40, b, false, on_less, (void *)(intptr_t)i);
            if (!i++) lv_obj_set_flex_in_new_track(o, true);
        }
        lv_obj_update_layout(f);
        if (lv_obj_get_height(f) > 188) { lv_obj_set_height(f, 188); lv_obj_set_scrollable(f, true); lv_obj_set_scroll_dir(f, LV_DIR_VER); }      /* of very many the first, and the others by scrolling */
    }
    lv_obj_update_layout(f);
    const int y = 60 + lv_obj_get_height(f);
    if (named(k) || FIND_TYPED(k)) {
        s.field = up_field(s.pan, 14, y, FW - 28, 42, k == FK_PATH ? LIB_PATH_MAX - 1 : 60);
        lv_textarea_set_placeholder_text(s.field, k == FK_TITLE ? "Words of its name" : k == FK_PATH ? "Part of a folder's or file's name" : "Name");
        s.keys = up_keys(s.pan, FH - UI_UP_KEYS, UI_UP_KEYS);
        lv_obj_set_width(s.keys, FW);
        lv_keyboard_set_textarea(s.keys, s.field);
        if (t && t->text && !either && !several(t->text) && *t->text != FIND_BY) {       /* what it is now: to be changed, not typed again */
            if (FIND_TYPED(k) || FIND_IS_WORDS(t->text)) snprintf(b, sizeof b, "%s", t->text + FIND_IS_WORDS(t->text)); else finder_name(t, b, sizeof b);
            lv_textarea_set_text(s.field, b);
            snprintf(s.typed, sizeof s.typed, "%s", lv_textarea_get_text(s.field));
        }
        lv_obj_set_style_pad_right(s.field, 44, 0);
        lv_obj_t *none = lv_label_create(touch(s.pan, FW - 14 - 44, y, 44, 42, on_empty));
        lv_label_set_text(none, LV_SYMBOL_CLOSE);
        lv_obj_set_style_text_color(none, lv_color_hex(0x8A7C64), 0);
        lv_obj_center(none);
        lv_obj_add_event_cb(s.field, on_typed, LV_EVENT_VALUE_CHANGED, NULL);
        lv_obj_add_event_cb(s.field, on_enter, LV_EVENT_READY, NULL);
        lv_obj_add_event_cb(s.keys, on_pan_close, LV_EVENT_CANCEL, NULL);
    } else if (!counted(k)) {            /* what is heard: always all of it. The large ones, and what is in them beside them */
        s.value = finder_values(NULL, NULL, 0, k, NULL, &s.values);
        lv_obj_t *o = s.pan_body = pan_flow(y, FH - y);
        lv_obj_set_style_pad_bottom(o, 14, 0);
        for (uint32_t i = 0; s.value && i < s.values; i++) {
            const char *v = s.value[i].value, *in = strchr(v, '/');
            const find_term_t one = { (uint8_t)k, false, s.value[i].value };
            finder_name(&one, b, sizeof b);
            lv_obj_t *w = word(o, 40, b, has_value(v), on_value, (void *)(uintptr_t)i);
            const bool more = i + 1 < s.values && !strncmp(s.value[i + 1].value, v, strlen(v)) && s.value[i + 1].value[strlen(v)] == '/', was = i && strchr(s.value[i - 1].value, '/');
            if (!in && (more || was)) lv_obj_set_flex_in_new_track(w, true);
            if (!in && more) lv_obj_set_style_border_width(w, 2, 0);
        }
        return;
    }
    const int ly = s.field ? y + 48 : y, lh = (s.field ? FH - UI_UP_KEYS - 4 : FH - 4) - ly, rh = lh / 14 > 44 ? lh / 14 : 44;     /* it has 16 rows */
    up_list_init(&s.list, s.pan, 14, ly, FW - 28, lh, FIND_TYPED(k) && rh < 52 ? 52 : rh, k == FK_PATH ? fill_path : k == FK_TITLE ? fill_title : fill_value);
    for (int r = 0; r < UL_ROWS; r++) {
        s.l_name[r] = up_text(s.list.row[r], 10, 9, FW - 110, F20, C_TEXT, "");
        s.l_sub[r] = up_text(s.list.row[r], FW - 90, 13, 50, F14, C_MUTED, "");
        if (FIND_TYPED(k)) {                                 /* where it is, or whose, stands below it */
            lv_obj_set_pos(s.l_name[r], 10, 4);
            lv_obj_set_width(s.l_name[r], FW - 48);
            lv_obj_set_pos(s.l_sub[r], 10, 30);
            lv_obj_set_width(s.l_sub[r], FW - 48);
        }
        lv_obj_set_clickable(s.list.row[r], true);
        lv_obj_add_event_cb(s.list.row[r], on_row, LV_EVENT_CLICKED, (void *)(intptr_t)r);
    }
    up_list_set(&s.list, 0);
    if (k == FK_PATH) {
        if ((s.path = calloc(PATH_LOOKS, sizeof *s.path))) on_typed(NULL);
        return;
    }
    s.look = !s.field || *s.typed;
}
static void on_add(lv_event_t *e);
static void on_kind(lv_event_t *e)
{
    const find_kind_t k = (find_kind_t)(intptr_t)lv_event_get_user_data(e);
    int at = -1;
    if (k == FK_COPY || FIND_ORDERS(k)) {                     /* nothing to choose from: there or not */
        find_term_t t[FIND_TERMS];
        int n = 0;
        bool had = false;
        for (int i = 0; i < s.now.n; i++) if (s.now.t[i].kind == k) had = true; else if (finder_copy(&t[n], &s.now.t[i])) n++;
        if (!had && n < FIND_TERMS) t[n++] = (find_term_t){ (uint8_t)k, false, NULL };
        pan_close();
        search(t, n, s.now.level);
        return;
    }
    for (int i = 0; i < s.now.n; i++) if (s.now.t[i].kind == k && (at < 0 || s.now.t[at].text)) at = i;       /* one that has no value yet */
    if (k == FK_TITLE || (at >= 0 && !s.now.t[at].text)) {   /* something to type, first */
        choose(k, at, false);
        up_button(s.pan, FW - 130 - 90, 4, 82, 40, "BACK", NULL, on_add, NULL);      /* to the other kinds */
        lv_obj_set_width(lv_obj_get_child(s.pan, 0), FW - 152 - 90);
        return;
    }
    find_term_t t[FIND_TERMS];                               /* a header, to begin with: what it is to be is chosen by a tap on it */
    int n = terms_copy(t, s.now.t, s.now.n);
    if (n < FIND_TERMS) t[n++] = (find_term_t){ (uint8_t)k, false, NULL };
    pan_close();
    search(t, n, s.now.level);
    hint(k);
}
static int by_name(const void *a, const void *b) { return strcmp(finder_kind(*(const find_kind_t *)a), finder_kind(*(const find_kind_t *)b)); }
#include "ui/ui_find_air.h"
#ifdef TD_RADIO_FIND                         /* with two tabs */
#define ADD_Y 112
#define ADD_OPEN const bool tab = air.tab; pan_open_with("Filter", "BACK"); air.tab = tab; if (air_panel()) return;
#else
#define ADD_Y 56
#define ADD_OPEN pan_open_with("Filter", "BACK");
#endif
#define ADD_MID 200                          /* the button in the middle, over the kinds */
static void on_everything(lv_event_t *e) { (void)e; const bool is = !s.now.n && !air_on(); pan_close(); if (!is) search(NULL, 0, 0); }
static void add_panel(void)
{
    find_kind_t k[FK_CHOICES];
    int kinds = 0;
    char who[LIB_DECK_NAME];
    bool group = false;                      /* the devices are only asked for where there are others */
    for (uint32_t i = 1; i <= LIB_DECKS; i++) group |= library_deck(i, who);
    for (int i = 0; i < FK_CHOICES; i++) if (i != FK_DECK || group) k[kinds++] = (find_kind_t)i;
    qsort(k, (size_t)kinds, sizeof *k, by_name);
    ADD_OPEN
    lv_obj_t *l;                             /* no filter at all: every song */
    up_lit(up_button(s.pan, (FW - ADD_MID) / 2, ADD_Y, ADD_MID, 44, "Everything", &l, on_everything, NULL), l, !s.now.n && !air_on());
    lv_obj_t *o = pan_flow(ADD_Y + 56, FH - ADD_Y - 56);
    for (int i = 0; i < kinds; i++) {
        bool on = false;
        for (int j = 0; j < s.now.n; j++) on |= s.now.t[j].kind == k[i];
        lv_obj_t *w = kind_word(o, 56, (int)k[i], NULL, finder_kind(k[i]), on, on_kind, (void *)(intptr_t)k[i]);
        lv_obj_set_width(w, (FW - 28 - 16) / 3);
    }
}
static void on_add(lv_event_t *e)
{
    (void)e;
#ifdef TD_RADIO_FIND
    air.tab = air.on;
#endif
    add_panel();
}
static int filter_of(const row_t *r)                         /* the filter that a header stands for. -1: none */
{
    if (!r) return -1;
    if (r->is.g->top) return r->is.g->from < s.now.n ? r->is.g->from : -1;
    return -1;
}
static void take_out(int i)                                  /* a header goes: its filter by its number */
{
    if (i < 0) return;
    find_term_t t[FIND_TERMS];
    int n = terms_copy(t, s.now.t, s.now.n);
    if (i >= n) { finder_drop(t, n); return; }
    finder_drop(&t[i], 1);
    memmove(&t[i], &t[i + 1], (size_t)(--n - i) * sizeof *t);
    search(t, n, s.now.level);
}
static void on_gone(lv_event_t *e) { take_out(filter_of(row_of(e))); }
static void on_edit(lv_event_t *e)                           /* a header: its filter is changed */
{
    const int i = filter_of(row_of(e));
    if (i < 0 || s.was_held) return;
    const find_term_t *t = &s.now.t[i];
    if (!single(t->kind)) { choose((find_kind_t)t->kind, i, several(t->text)); return; }
    char b[330];                                             /* there is nothing to choose: it can only go */
    if (t->kind == FK_COPY) snprintf(b, sizeof b, "%s", many_of(FK_COPY)); else finder_name(t, b, sizeof b);
    pan_open(b);
    s.kind = (find_kind_t)t->kind;
    s.term = i;
    word(flex(s.pan, 14, 60, FW - 28, 10), 56, LV_SYMBOL_CLOSE "  REMOVE", false, on_way, (void *)4);
}
/* A finger that stays on a header picks it up: what divides the list first is what stands first. One that goes sideways pushes it out of the list */
/* The key under the i does the same. A header that was carried or pushed aside before leaves was_held set until a header is
 * touched again, and this key is none: it did nothing then */
static void on_edit_key(lv_event_t *e) { s.was_held = false; on_edit(e); }
static void on_hold(lv_event_t *e)
{
    static int32_t from;
    static lv_point_t at_first;
    const lv_event_code_t c = lv_event_get_code(e);
    lv_point_t p;
    lv_indev_get_point(lv_indev_active(), &p);
    if (c == LV_EVENT_PRESSED) { s.was_held = false; at_first = p; return; }
    if (c == LV_EVENT_PRESSING && !s.held && !s.swiped && !lv_indev_get_scroll_obj(lv_indev_active())) {
        const int32_t dx = LV_ABS(p.x - at_first.x), dy = LV_ABS(p.y - at_first.y);
        const row_t *r = dx > 14 && dx > 2 * dy ? row_of(e) : NULL;
        if (filter_of(r) >= 0) {
            s.swiped = (int)(r->is.g - s.tops) + 1;
            s.was_held = true;                               /* no tap */
            lv_obj_set_scrollable(s.box, false);
            lv_anim_delete(r->o, slide);                     /* still on its way back from the last time */
        }
    }
    if (s.swiped) {
        const group_t *g = &s.tops[s.swiped - 1];
        if (c == LV_EVENT_PRESSING) { s.swiped_x = p.x - at_first.x; push(); return; }
        if (c == LV_EVENT_LONG_PRESSED) return;
        const int32_t x = s.swiped_x;
        const int which = g->from;
        s.swiped_x = 0;
        push();                                              /* as it was, and it glides back */
        let_go();
        if (c == LV_EVENT_RELEASED && LV_ABS(x) > FAR) { take_out(which); return; }
        for (int n = 0; n < ROWS; n++) if (s.row[n].used && s.row[n].is.g == g) {
            slide(s.row[n].o, x);
            lv_anim_t a;
            lv_anim_init(&a);
            lv_anim_set_var(&a, s.row[n].o);
            lv_anim_set_exec_cb(&a, slide);
            lv_anim_set_values(&a, x, 0);
            lv_anim_set_duration(&a, 160);
            lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
            lv_anim_start(&a);
        }
        return;
    }
    if (c == LV_EVENT_LONG_PRESSED) {
        row_t *r = row_of(e);
        if (!r || !r->is.g->top || s.ntops - fixed() < 2) return;
        s.held = (int)(r->is.g - s.tops) + 1;
        s.held_to = s.held - 1;
        s.held_y = 0;
        s.was_held = true;
        from = p.y;
        lv_obj_set_scrollable(s.box, false);
        lv_obj_move_foreground(r->o);
        lv_obj_set_style_bg_color(r->o, C_FACE, 0);
        lv_obj_set_style_bg_opa(r->o, LV_OPA_COVER, 0);
        lv_obj_set_style_border_side(r->o, LV_BORDER_SIDE_FULL, 0);
        lv_obj_set_style_border_width(r->o, 2, 0);
        lv_obj_set_style_border_color(r->o, C_AMBER, 0);
        return;
    }
    if (!s.held) return;
    const int at = s.held - 1;
    if (c == LV_EVENT_PRESSING) {
        s.held_y = p.y - from;
        const int32_t up = top_of(&s.tops[at]) + s.held_y, down = up + s.tops[at].h;
        s.held_to = at;                                      /* past the middle of another one it takes its place */
        for (int i = fixed(); i < s.ntops; i++) {
            const int32_t mid = top_of(&s.tops[i]) + s.tops[i].h / 2;
            if (i < at && up < mid) { s.held_to = i; break; }
            if (i > at && down > mid) s.held_to = i;
        }
        carry();
        return;
    }
    const int to = s.held_to;
    redo(&s.tops[at], true, 0);
    let_go();
    if (c != LV_EVENT_RELEASED || to == at) return;
    find_term_t t[FIND_TERMS];
    const int n = terms_copy(t, s.now.t, s.now.n), step = to > at ? 1 : -1;
    for (int i = at; i != to; i += step) {                   /* one album has no header here, and stays where it is */
        const int a = s.tops[i].from, b = s.tops[i + step].from;
        const find_term_t was = t[a];
        t[a] = t[b];
        t[b] = was;
    }
    search(t, n, s.now.level);
}

/* ---- saved ones, earlier ones ---- */
/* As text: the filters, and how far the list was opened with +/-, ";Open=2"; not if it was closed */
#define OPEN ";Open="
static bool set_write(char out[FILTERS_TEXT])
{
    if (!finder_write(s.now.t, s.now.n, out, FILTERS_TEXT - 12)) return false;
    if (s.now.level > 0) snprintf(out + strlen(out), 12, OPEN "%d", s.now.level);
    return true;
}
static size_t set_filters(const char *set) { const char *o = strstr(set, OPEN); return o ? (size_t)(o - set) : strlen(set); }      /* a ; within a value is written otherwise */
static bool set_same(const char *a, const char *b) { const size_t n = set_filters(a); return n == set_filters(b) && !strncmp(a, b, n); }
static int set_read(const char *set, find_term_t t[FIND_TERMS], int *level)
{
    char w[FILTERS_TEXT];
    const size_t n = set_filters(set);
    snprintf(w, sizeof w, "%.*s", (int)n, set);
    const int l = set[n] ? atoi(set + n + strlen(OPEN)) : 0;
    if (level) *level = l < 0 ? 0 : l > TERMS + 1 ? TERMS + 1 : l;
    return finder_read(w, t);
}
static void on_save(lv_event_t *e)
{
    (void)e;
    char t[FILTERS_TEXT];
    text_t w = { .b = malloc(KEPT_TEXT), .cap = KEPT_TEXT };
    if (!w.b || !set_write(t)) { free(w.b); return; }
    text_add(&w, "+%s\n", t);
    for (int i = 0; i < s.sets; i++) if (set_same(s.set[i], t) && strcmp(s.set[i], t)) text_add(&w, "-%s\n", s.set[i]);        /* the same, opened otherwise: this one takes its place */
    if (w.bad) free(w.b); else shelf_read(w.b);
    s.rebar = true;
}
static void on_saved(lv_event_t *e)
{
    const int i = (int)(intptr_t)lv_obj_get_user_data(lv_event_get_current_target_obj(e));
    find_term_t t[FIND_TERMS];
    pan_close();
    int level = 0;
    const int n = i < s.sets ? set_read(s.set[i], t, &level) : 0;
    if (n) search(t, n, level);
}
static void saved_name(int i, char *b, size_t cap)
{
    find_term_t t[FIND_TERMS];
    const int n = set_read(s.set[i], t, NULL);
    if (n) terms_name(t, n, b, cap); else snprintf(b, cap, "Made with a later version");
    finder_drop(t, n);
}
static void on_forget(lv_event_t *e);
static void on_forget_ask(lv_event_t *e)
{
    const int i = (int)(intptr_t)lv_obj_get_user_data(lv_event_get_current_target_obj(e));
    char b[300], t[330];
    if (i >= s.sets) return;
    saved_name(i, b, sizeof b);
    pan_open("Delete this search?");
    ui_text(t, sizeof t, b);
    lv_obj_t *l = up_text(s.pan, 14, 60, FW - 28, F14, C_TEXT, t);
    lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_height(l, LV_SIZE_CONTENT);
    lv_obj_update_layout(l);
    lv_obj_t *f = flex(s.pan, 14, 76 + lv_obj_get_height(l), FW - 28, 10);
    word(f, 56, "DELETE", false, on_forget, (void *)(intptr_t)i);
    word(f, 56, "KEEP", false, on_forget, (void *)(intptr_t)-1);
}
/* A sheet that hangs from a button, over the list: a tap beside it closes it. above: over the button if there is no room under it */
static lv_obj_t *hang(lv_obj_t *from, int x, int w, int h, bool above)
{
    lv_area_t a;
    lv_obj_update_layout(s.scr);
    lv_obj_get_coords(from, &a);
    s.pan = up_box(s.scr, 0, 0, FW, FH, C_FACE, 0);
    lv_obj_set_style_bg_opa(s.pan, LV_OPA_TRANSP, 0);
    lv_obj_set_clickable(s.pan, true);
    lv_obj_add_event_cb(s.pan, on_pan_close, LV_EVENT_CLICKED, NULL);
    int y = a.y2 + 3;
    const int most = FH - foot() - y - 8;
    if (h > most && above) y = a.y1 - 3 - h; else if (h > most) h = most;
    if (x < 0) x = a.x1 + w > FW - 8 ? FW - 8 - w : a.x1;
    lv_obj_t *l = up_box(s.pan, x, y, w, h, C_BAR, 4);
    lv_obj_set_style_border_width(l, 1, 0);
    lv_obj_set_style_border_color(l, C_AMBER3, 0);
    lv_obj_set_clickable(l, true);
    return l;
}
/* Another name of a kind that is there: beside it, or alone */
static void on_or_only(lv_event_t *e)
{
    const bool only = lv_obj_get_user_data(lv_event_get_current_target_obj(e)) != NULL;
    pan_close();
    if (s.extra.text) add_term(&s.extra, only);
}
static void or_only(lv_obj_t *from, const find_term_t *v)
{
    pan_close();
    finder_drop(&s.extra, 1);
    s.extra = (find_term_t){ 0 };
    if (!finder_copy(&s.extra, v)) return;
    lv_obj_t *l = hang(from, -1, 300, 98, true);
    for (int i = 0; i < 2; i++) {
        char w[310], b[330], t[330];
        finder_name(v, w, sizeof w);
        snprintf(b, sizeof b, i ? "Only %s" : LV_SYMBOL_PLUS "  %s", w);
        ui_text(t, sizeof t, b);
        lv_obj_t *o = touch(l, 0, i * 48, 298, 48, on_or_only), *n = up_text(o, 14, 13, 270, F20, C_AMBER, t);
        lv_label_set_long_mode(n, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_set_height(n, lv_font_get_line_height(F20));
        lv_obj_set_user_data(o, (void *)(intptr_t)i);
    }
    up_box(l, 8, 48, 282, 1, C_LINE, 0);
}
static void on_shelf(lv_event_t *e)
{
    (void)e;
    char b[400], mine[FILTERS_TEXT] = "";
    pan_close();
    if (!s.sets || !s.shelf_b) return;
    if (!set_write(mine)) *mine = 0;
    lv_obj_t *l = hang(s.shelf_b, 8, FW - 16, s.sets * 52 + 2, false);
    lv_obj_set_scrollable(l, true);
    lv_obj_set_scroll_dir(l, LV_DIR_VER);
    for (int i = 0; i < s.sets; i++) {
        lv_obj_t *o = touch(l, 0, i * 52, FW - 18 - 56, 52, on_saved), *x = touch(l, FW - 18 - 56, i * 52, 56, 52, on_forget_ask);
        const bool on = set_same(s.set[i], mine);
        find_term_t t[FIND_TERMS];
        const int n = set_read(s.set[i], t, NULL);
        if (n) terms_line(o, 14, 26, FW - 18 - 56 - 6, t, n, on ? C_AMBER : C_TEXT); else { saved_name(i, b, sizeof b); up_text(o, 14, 17, FW - 18 - 56 - 20, F14, C_MUTED, b); }
        finder_drop(t, n);
        lv_obj_center(up_text(x, 0, 0, 0, F14, C_AMBER, LV_SYMBOL_CLOSE));
        lv_obj_set_user_data(o, (void *)(intptr_t)i);
        lv_obj_set_user_data(x, (void *)(intptr_t)i);
        if (i) up_box(l, 8, i * 52, FW - 34, 1, C_LINE, 0);
    }
}
static void bar(void);
static void on_forget(lv_event_t *e)
{
    const int i = (int)(intptr_t)lv_event_get_user_data(e);
    if (i >= 0 && i < s.sets) {
        char *w = malloc(FILTERS_TEXT + 2);
        if (w) snprintf(w, FILTERS_TEXT + 2, "-%s", s.set[i]);
        if (i < --s.sets) memmove(s.set[i], s.set[i + 1], (size_t)(s.sets - i) * sizeof *s.set);      /* gone at once, wherever the card is */
        if (w) shelf_read(w);
        bar();
    }
    on_shelf(NULL);                                          /* the others, if there are any */
}
static void on_old(lv_event_t *e)
{
    const int i = (int)(intptr_t)lv_event_get_user_data(e);
    pan_close();
    if (i < s.olds) go_back(i);
}
static void on_back(lv_event_t *e)
{
    (void)e;
    pan_open("Earlier searches");
    lv_obj_t *o = pan_flow(60, FH - 60);
    if (!s.olds) up_text(o, 0, 0, 0, F20, C_MUTED, "No previous filters");      /* the key is always there: it says so itself */
    for (int i = s.olds - 1; i >= 0; i--) {
        lv_obj_t *w = word(o, 48, "", false, on_old, (void *)(intptr_t)i);
        lv_obj_set_width(w, (s.old[i].air ? air_line(w, 10, 23, FW - 60, s.old[i].air) : terms_line(w, 10, 23, FW - 60, s.old[i].t, s.old[i].n, C_AMBER)) + 12);
        lv_obj_set_flex_in_new_track(w, true);
    }
}
#if defined(TD_STORE) || defined(TD_NO_DECK)        /* there is no deck to go to: the settings are where its key is */
static void on_settings(lv_event_t *e) { (void)e; td_post(TD_EVT_UI_SETTINGS, NULL, 0); }
#else
static void on_deck(lv_event_t *e) { (void)e; td_post(TD_EVT_UI_DECK, NULL, 0); }
#endif

/* ---- the filters over the list ---- */
static bool rests(void) { return !s.playing && !s.waits; }
static bool is_ear(void)                                     /* the boards have none: there the key is for what plays also while that is paused */
{
#ifdef TD_NO_EAR
    return false;
#else
    return rests();
#endif
}
static bool air_there(void);
static bool by_album(void) { return s.now.n == 1 && s.now.t[0].kind == FK_ALBUM && !s.now.t[0].text; }
static void all_by_album(void) { find_term_t t[FIND_TERMS] = { { FK_ALBUM, false, NULL } }; search(t, 1, 0); }        /* where the ear shows what it hears */
static void tool_look(void)                                  /* the button beside FILTER, always there: to what plays, whatever is in view. While nothing plays it is an ear */
{
    const bool ear = is_ear();
    const bool on = ear ? s.ear == EAR_ON : s.follow && !air_on();
    up_lit(s.tool[1], s.follow_l, on);
    lv_obj_set_hidden(s.follow_l, ear);
    lv_obj_set_hidden(s.ear_i, !ear);
    const bool gray = !ear && s.song == LIB_NONE && !air_there();              /* nothing is there to go to */
    lv_obj_set_hidden(s.tool[1], s.none && (ear || gray));
    lv_obj_set_style_image_recolor(s.ear_i, on ? C_FACE : C_AMBER, 0);
    if (gray) lv_obj_set_style_text_color(s.follow_l, C_LINE, 0);
    lv_obj_set_style_border_color(s.tool[1], gray ? C_LINE : C_AMBER3, 0);
}
/* While it listens and no song is named: a bar from the left, where it can be any file. Up to BY_FEW it can be fewer and fewer, by the logarithm, so
 * that each halving is as long a step; from there on it is how sure the best one is, which may also get less. The place of a note, which comes first */
static lv_obj_t *s_note;
static void ear_says(void)
{
    enum { W = FW - 40, H = 62 };
    static lv_obj_t *box, *l, *bar;
    static uint32_t most;
#define BY_FEW (W * 6 / 10)
    static int32_t to, at;
    static uint32_t since;
    static bool timed;
    uint32_t n;
    int sure;
    if (s.ear != EAR_ON || (s.near && !s.ended) || s_note) { if (box) lv_obj_delete(box); box = NULL; return; }
    if (!box) {
        box = up_box(s.scr, 8, 0, FW - 16, H, C_BAR, 6);
        lv_obj_set_style_border_width(box, 1, 0);
        lv_obj_set_style_border_color(box, C_AMBER3, 0);
        lv_obj_set_clickable(box, false);     /* the list under it can be touched */
        l = up_text(box, 12, 10, W, F14, C_AMBER, "");
        lv_obj_t *rail = up_box(box, 12, 38, W, 10, C_FACE, 5);
        lv_obj_set_clickable(rail, false);
        bar = up_box(rail, 0, 0, 10, 10, C_AMBER, 5);
        most = 0;
        to = at = 10;
        timed = false;
    }
    if (!timed) {                                            /* its length isn't known at once after a start */
        char b[80];
        const unsigned h = (unsigned)(all_of().ms / 3600000);
        timed = h != 0;
        if (h >= 48) snprintf(b, sizeof b, "Searching %u days of audio...", h / 24);
        else if (h > 1) snprintf(b, sizeof b, "Searching %u hours of audio...", h);
        else snprintf(b, sizeof b, "Searching all your audio...");
        ui_label(l, b);
    }
    if (!ear_left(&n, &sure)) { if (lv_tick_elaps(since) > 3000) to = 10; }      /* nothing to search for. Between two searches it is only a moment */
    else {
        since = lv_tick_get();
        if (n > most) most = n;
        const int32_t w = !n ? BY_FEW + (W - BY_FEW) * sure / 100 : most < 2 ? 10 : 10 + (int32_t)((BY_FEW - 10) * (1 - logf((float)n) / logf((float)most)));
        if (w > to || !n) to = w;                            /* it looks at all of them again with more of the sound: what was ruled out stays so here */
    }
    if (at != to) { const int32_t d = (to - at) / 6; at += d ? d : to > at ? 1 : -1; lv_obj_set_width(bar, at); }
    lv_obj_set_y(box, FH - foot() - 6 - H);
}
static void ear_look(void)
{
    const ear_now_t now = ear_asked();
    if (now == s.ear) return;
    s.ear = now;
    tool_look();
#ifdef TD_ON_A_PHONE
    if (now == EAR_NO_SOUND) ui_find_note("The microphone is silent. Is it allowed in the phone's settings?");
#else
    if (now == EAR_NO_SOUND) ui_find_note("The microphone is silent, or can't be used");
#endif
    if (now == EAR_NO_PRINTS) ui_find_note("No song has an audio print yet, so none can be recognized");
}
static void air_show(void);
static void to_its_search(void)                              /* what plays was started in another one: that one again, as it was left */
{
    if (!air_on() && (!s.has_from || from_here())) return;
    if (!s.has_from) { all_by_album(); return; }
    for (int i = s.olds - 1; i >= 0; i--) if (search_same(&s.old[i], &s.from)) { go_back(i); s.now.y = 0; return; }
    find_term_t t[FIND_TERMS];
    const int n = terms_copy(t, s.from.t, s.from.n);
    search(t, n, s.from.level);
}
static void on_follow(lv_event_t *e)
{
    (void)e;
    if (is_ear()) {
        const bool on = ear_asked() != EAR_ON;
        ear_ask(on);
        ear_look();
        s.eared |= on;
        if (on && !by_album()) all_by_album();
        return;
    }
    s.rebar = true;
    if (s.follow && !air_on()) { s.follow = false; return; }
    if (s.song == LIB_NONE) { if (air_there()) air_show(); return; }
    to_its_search();
    s.follow = s.hunt = s.unfold = s.wanted = true;
    s.by_hand = false;
    for (int i = 0; i < ROWS; i++) if (s.row[i].used) { s.row[i].shown = 0; now_plays(&s.row[i]); }
}
static void on_level(lv_event_t *e)                          /* everything open down to here: what was opened by hand goes with it */
{
    (void)e;
    s.now.level = s.now.level >= deepest() ? 0 : s.now.level + 1;            /* one deeper; after the songs all is closed again */
    free(s.now.flip);
    s.now.flip = NULL;
    s.now.flips = 0;
    s.follow = false;
    begin();
}
static void bar(void)
{
    s.rebar = false;
    lv_obj_clean(s.head);
    s.shelf_b = NULL;
    s.none = false;
    if (!air_bar()) {
        s.shelf_b = s.sets ? word(s.head, 42, "SAVED  " LV_SYMBOL_DOWN, false, on_shelf, NULL) : NULL;
        char mine[FILTERS_TEXT] = "";
        bool saved = false;
        if (!blank() && set_write(mine)) {
            for (int i = 0; i < s.sets; i++) saved |= !strcmp(s.set[i], mine);
            if (!saved) word(s.head, 42, LV_SYMBOL_SAVE "  SAVE", false, on_save, NULL);
        }
        s.none = none();
        if (s.none) {
            char none[240];
            snprintf(none, sizeof none, NO_SONGS, deck_called());
            lv_obj_t *l = up_text(s.head, 0, 0, 0, F14, C_MUTED, none);
            lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_WRAP);
            lv_obj_set_width(l, FW - 16);
            lv_obj_set_height(l, LV_SIZE_CONTENT);
            lv_obj_set_style_pad_top(l, 13, 0);
        }
    }
    lv_obj_set_height(s.head, LV_SIZE_CONTENT);
    lv_obj_update_layout(s.head);
    const bool bare = !lv_obj_get_child_count(s.head);       /* nothing to save, nothing saved: the list has the room */
    lv_obj_set_hidden(s.head, bare);
    const int32_t h = bare ? 0 : lv_obj_get_height(s.head);
    const int32_t by = h - s.head_h, at = lv_obj_get_scroll_y(s.box);
    s.head_h = h;
    if (by) {
        s.moving = true;
        lv_obj_set_pos(s.box, 0, BAR_H + h);
        lv_obj_set_height(s.box, FH - BAR_H - foot() - h);
        lv_obj_update_layout(s.box);
        if (at > 0) lv_obj_scroll_to_y(s.box, at + by > 0 ? at + by : 0, LV_ANIM_OFF);        /* what is in view stays where it is */
        s.moving = false;
    }
    board_battery_t batt;                                    /* its picture is at the far end of the bar: the two keys there keep clear of it */
    const bool tight = board_battery_read(&batt);
    lv_obj_set_x(s.fourth, tight ? 308 : 329);
    lv_obj_set_x(s.tool[1], tight ? 362 : FW - 8 - 68);
    for (int i = 0; i < 3; i++) if (i != 1) lv_obj_set_hidden(s.tool[i], s.none || (i && air_on()));        /* FILTER stays without any song, too */
    lv_obj_set_hidden(s.mode_b, air_on());
    tool_look();
    s.dirty = true;
}

/* ---- the player at the bottom ---- */
static void on_key(lv_event_t *e) { td_key((td_key_t)(intptr_t)lv_event_get_user_data(e), false); }
#if (defined(ESP_PLATFORM) || defined(TD_OUTS)) && !defined(TD_STORE)      /* a deck: it has outputs and inputs of its own to choose from. TD_OUTS: a test of them */
#define OUTS
#endif
#ifdef OUTS
/* A tap on what plays: a list that comes up from it, of where the sound goes and where it is recorded from. The deck's own speaker; a
 * Bluetooth speaker, which brings the dial to find and pair one (ui_speakers) over this screen; and Bluetooth with the red dot: what a
 * phone plays to the deck is what gets recorded */
#ifdef TD_AMP_MA12070P                                       /* and external speakers, on an amplifier */
enum { O_HERE, O_EXT, O_BT, O_REC, O_ALL };
#else
enum { O_HERE, O_BT, O_REC, O_ALL };
#endif
static lv_obj_t *s_outs;
static void outs_away(void) { if (s_outs) lv_obj_delete_async(s_outs); s_outs = NULL; }
static void on_outs_beside(lv_event_t *e) { (void)e; outs_away(); }
/* What a phone plays to the deck goes on the tape: its screen comes, REC is pressed. fresh: a phone the deck doesn't know yet is let in */
static void record_phone(bool fresh)
{
    const td_setting_change_t c = { TD_SET_REC_SOURCE, REC_SRC_PHONE };
    td_post(TD_EVT_UI_SETTING, &c, sizeof c);
    td_post(TD_EVT_UI_MONITOR_HERE, NULL, 0);            /* and it is heard on the deck's own speaker meanwhile */
    ui_taping_show(s.scr);
    const deck_state_t st = app_state_get();
    if (st != DECK_RECORDING && st != DECK_REC_PAUSED && st != DECK_REC_STANDBY) td_key(TD_KEY_REC, false);
    if (fresh) ui_taping_new();
}
static void on_out(lv_event_t *e)
{
    const int i = (int)(intptr_t)lv_event_get_user_data(e);
    outs_away();
#ifdef TD_AMP_MA12070P
    if (i == O_EXT) { const td_peer_t ext = { .bda = { 0, 0, 0, 0, 0, 2 }, .name = "External speakers", .rssi = -40 }; td_post(TD_EVT_UI_CONNECT_SPEAKER, &ext, sizeof ext); return; }
#endif
    if (i == O_HERE) { const td_peer_t here = { .name = "This device", .rssi = -40 }; td_post(TD_EVT_UI_CONNECT_SPEAKER, &here, sizeof here); }
    else if (i == O_BT) td_post(TD_EVT_UI_BT_SPEAKER, NULL, 0);
    else record_phone(false);
}
static void on_out_pair(lv_event_t *e) { (void)e; outs_away(); td_post(TD_EVT_UI_FIND_SPEAKER, NULL, 0); }
static void on_out_phone(lv_event_t *e) { (void)e; outs_away(); record_phone(true); }
static void on_outs_vol(lv_event_t *e) { const uint8_t v = (uint8_t)lv_slider_get_value(lv_event_get_target(e)); td_post(TD_EVT_UI_VOLUME, &v, sizeof v); }
/* the slider follows when the volume is changed elsewhere: on the phone, on the speaker, by a swipe. Not under a finger */
static int s_outs_was;
static void outs_vol_look(lv_timer_t *t)
{
    lv_obj_t *sl = lv_timer_get_user_data(t);
    const int v = app_volume();
    if (v < 0 || v == s_outs_was || lv_slider_is_dragged(sl)) return;
    s_outs_was = v;
    if (lv_slider_get_value(sl) != v) lv_slider_set_value(sl, v, LV_ANIM_OFF);
}
static void outs_vol_gone(lv_event_t *e) { lv_timer_delete(lv_event_get_user_data(e)); }
static void on_outs(lv_event_t *e)
{
    (void)e;
    if (s_outs) return;
    enum { ROW = 50, W = 300, TOP = 56 };                    /* TOP: the volume, over the rows */
    const uint8_t out = app_settings()->output;
    const deck_state_t st = app_state_get();
    const bool rec = st == DECK_RECORDING || st == DECK_REC_PAUSED || st == DECK_REC_STANDBY;      /* then nothing plays: only what is recorded is lit */
#ifdef TD_AMP_MA12070P                                       /* lit is the one that really plays */
    const bool gone = amp_missing(), ext = amp_external() && !gone;
    const bool lit[O_ALL] = { !rec && out == OUT_BOARD && !ext, !rec && out == OUT_BOARD && ext, !rec && out == OUT_BT, rec && app_settings()->rec_source == REC_SRC_PHONE };
    const char *const NAME[O_ALL] = { "Internal Speaker", gone ? "External Speakers: no answer" : "External Speakers", "Bluetooth speaker", "Record from Bluetooth" };
#else
    const bool lit[O_ALL] = { !rec && out == OUT_BOARD, !rec && out == OUT_BT, rec && app_settings()->rec_source == REC_SRC_PHONE };
#if defined(ESP_PLATFORM) && !defined(TD_APP)  /* a board: its own speaker is called what it is; in the apps it is the Mac's or the phone's */
    static const char *const NAME[O_ALL] = { "Internal Speaker", "Bluetooth speaker", "Record from Bluetooth" };
#else
    static const char *const NAME[O_ALL] = { "This device", "Bluetooth speaker", "Record from Bluetooth" };
#endif
#endif
    s_outs = up_box(s.scr, 0, 0, FW, FH, C_FACE, 0);
    lv_obj_set_style_bg_opa(s_outs, LV_OPA_50, 0);
    lv_obj_set_clickable(s_outs, true);
    lv_obj_add_event_cb(s_outs, on_outs_beside, LV_EVENT_CLICKED, NULL);
    lv_obj_t *card = up_box(s_outs, 164, FH - PLAY_H - O_ALL * ROW - TOP - 14, W, O_ALL * ROW + TOP + 10, C_BAR, 8);
    lv_obj_set_clickable(card, true);
    lv_obj_set_style_border_width(card, 1, 0);
    lv_obj_set_style_border_color(card, C_AMBER3, 0);
    {                                                        /* how loud what is heard is; no speaker: it stands at nothing */
        const int v = app_volume();
        up_text(card, 20, 20, 0, F14, C_AMBER, LV_SYMBOL_VOLUME_MID);
        lv_obj_t *sl = lv_slider_create(card);
        lv_obj_set_pos(sl, 58, 22);
        lv_obj_set_size(sl, W - 58 - 30, 12);
        lv_slider_set_range(sl, 0, 127);
        lv_slider_set_value(sl, v < 0 ? 0 : v, LV_ANIM_OFF);
        s_outs_was = v;
        lv_obj_add_event_cb(sl, outs_vol_gone, LV_EVENT_DELETE, lv_timer_create(outs_vol_look, 200, sl));
        lv_obj_set_ext_click_area(sl, 16);
        lv_obj_set_style_bg_color(sl, C_LINE, LV_PART_MAIN);
        lv_obj_set_style_bg_opa(sl, LV_OPA_COVER, LV_PART_MAIN);
        lv_obj_set_style_bg_color(sl, C_AMBER, LV_PART_INDICATOR);
        lv_obj_set_style_bg_color(sl, C_AMBER, LV_PART_KNOB);
        lv_obj_add_event_cb(sl, on_outs_vol, LV_EVENT_VALUE_CHANGED, NULL);
    }
    for (int i = 0; i < O_ALL; i++) {
        enum { PAIR = 48 };                                  /* beside the speaker's row and the phone's: a small key to pair another one */
        lv_obj_t *l, *b = up_button(card, 8, TOP + 6 + i * ROW, W - 18 - (i >= O_BT ? PAIR + 6 : 0), 44, "", &l, on_out, (void *)(intptr_t)i);
        if (i >= O_BT) up_button(card, W - 10 - PAIR, TOP + 6 + i * ROW, PAIR, 44, LV_SYMBOL_PLUS, NULL, i == O_BT ? on_out_pair : on_out_phone, NULL);
        lv_obj_align(l, LV_ALIGN_LEFT_MID, 58, 0);
        /* the speaker of last time, and the phone, by their names: that is what a tap on the row calls. None yet: what the row is for */
        char own[64] = "";
        if (i == O_BT) bt_source_last_name(own, sizeof own);
        if (i == O_REC) {
            static known_t k[KNOWN_MAX] IN_PSRAM;
            const int n = known_list(k);
            for (int j = 0; j < n && !own[0]; j++) if (k[j].kind == KNOWN_PHONE) snprintf(own, sizeof own, "%s", k[j].name);
        }
        lv_obj_set_width(l, W - 18 - 58 - 8 - (i >= O_BT ? PAIR + 6 : 0));
        lv_label_set_long_mode(l, LV_LABEL_LONG_DOT);
        lv_obj_set_height(l, lv_font_get_line_height(F14));      /* one line: a long name ends in dots */
        ui_label(l, own[0] ? own : NAME[i]);
        up_lit(b, l, lit[i]);
        lv_obj_align(up_text(b, 0, 0, 0, F14, lit[i] ? C_FACE : C_AMBER, i >= O_BT ? LV_SYMBOL_BLUETOOTH : LV_SYMBOL_VOLUME_MAX), LV_ALIGN_LEFT_MID, i >= O_BT ? 34 : 12, 0);
        if (i == O_BT) lv_obj_align(up_text(b, 0, 0, 0, F14, lit[i] ? C_FACE : C_AMBER, LV_SYMBOL_VOLUME_MAX), LV_ALIGN_LEFT_MID, 12, 0);      /* Bluetooth, to be heard; below it, to be recorded */
        if (i == O_REC) {                                    /* the red dot of what is recorded */
            lv_obj_t *dot = up_box(b, 0, 0, 12, 12, lv_color_hex(0xD8362B), 6);
            lv_obj_align(dot, LV_ALIGN_LEFT_MID, 12, 0);
        }
    }
}
#endif
static void on_mode(lv_event_t *e)                           /* in order, shuffled, over and over, both */
{
    (void)e;
    const bool sh = app_settings()->shuffle, to = !sh;
    const uint8_t rep = app_settings()->repeat, next = rep ? 0 : 1;
    td_post(TD_EVT_UI_SHUFFLE, &to, sizeof to);
    if (sh) td_post(TD_EVT_UI_REPEAT, &next, sizeof next);
}
static void on_letter(lv_event_t *e)                         /* songs with a part that sounds like the one that plays */
{
    (void)e;
    const int k = s.part_of == s.song ? part_at(s.part, s.parts, s.pos) : -1;
    if (k >= 0) alike_song(s.song, k);
}
static void letter(void)
{
    char l[4] = "", up[4] = "";
    const int k = s.part && s.part_of == s.song && !s.near ? part_at(s.part, s.parts, s.pos) : -1;       /* of what the player has */
    if (k >= 0) finder_letter(&s.part[k].p, l, up);
    lv_obj_set_hidden(s.letter, k < 0 || !SECTIONS);
    ui_label(s.letter_l, l);
    ui_label(s.letter_up, up);
}
void ui_find_modes(void)
{
    if (!s.scr) return;
    lv_obj_set_style_text_color(s.mode_s, app_settings()->shuffle ? C_AMBER : C_MUTED, 0);
    lv_obj_set_style_text_color(s.mode_r, app_settings()->repeat ? C_AMBER : C_MUTED, 0);
}

/* ---- questions and answers ---- */
static void ask(job_kind_t what, const find_term_t *t, int n)       /* then fill in the rest, and go */
{
    memset(&s.job, 0, sizeof s.job);
    s.job.what = what;
    s.job.gen = atomic_load(&s.gen);
    s.job.n = terms_copy(s.job.t, t, n);
    s.job.again = s.again;
    s.job.fresh = s.stale || (!s.heard && fits_count());      /* the first songs were listened to since */
    s.stale = false;
}
static lv_timer_t *s_soon;
static bool s_takes;                                         /* an answer is being put into the list: that may scroll it, and then nothing else is asked, as both are in s.job */
static void off(void) { s.busy = true; xSemaphoreGive(s.go); if (s_soon) lv_timer_resume(s_soon); }
static void look_into(group_t *g)
{
    find_term_t t[TERMS + 1];
    const int n = path_of(g, t);
    const bool copy = !g->top && g != &s.root && g->term.kind == FK_COPY;
    ask(g->top ? J_TOP : copy ? J_COPIES : leaf(g) ? J_SONGS : J_HEADS, t, n);
    if (!g->top && !leaf(g)) { s.job.by = by_of(g); s.job.fine = g->fine; }
    s.job.id = g->song;
    s.job.g = g;
    off();
}
/* a song may stand in several headings: rather in the one it was started in, else in one that is open */
static void rather(const group_t *g)
{
    if (!(s.job.first_of = calloc(g->kids + 1, sizeof *s.job.first_of))) return;
    const int next = g->d + 1;
    const uint64_t key = from_here() && next < s.home.n && home(next) == g ? s.home.key[next] : 0;
    for (int go = 0; go < 2; go++) for (uint32_t i = 0; i < g->kids; i++) {
        const group_t *k = &g->kid[i];
        if (go ? k->open && k->key != key && !named(k->term.kind) : key && k->key == key) s.job.firsts += finder_copy(&s.job.first_of[s.job.firsts], &k->term);
    }
}
static void unfold(group_t *g)
{
    g->open = true;
    if (g != &s.root) flip(g->key, LIB_NONE, 0, true);
    grown(g);
    redo_all();
}
static void hunt(void)                                       /* for the song that plays, down from heading to heading, as far as they are open. When it begins they are opened. One that is closed by hand stays so until the next song */
{
    group_t *g = &s.root;
    uint32_t at;
    if (s.unfold && s.song != LIB_NONE && !g->open) unfold(g);
    while (s.song != LIB_NONE && g->open && !seen_home(&at)) {
        if (!g->there) { if (!s.follow && !s.unfold) break; look_into(g); return; }        /* else when it comes into view */
        if (leaf(g) || (g != &s.root && g->term.kind == FK_COPY)) break;
        if (g->under_of != s.song + 1) {
            find_term_t t[TERMS + 1];
            ask(J_UNDER, t, path_of(g, t));
            { s.job.by = by_of(g); s.job.fine = g->fine; }
            s.job.id = s.song;
            rather(g);
            s.job.g = g;
            off();
            return;
        }
        if (g->under < 0) break;
        g = &g->kid[g->under];
        if (s.unfold && !g->open) unfold(g);
    }
    const bool show = s.unfold;
    s.unfold = false;
    if (show && (s.near || s.wanted) && !seen_home(&at) && !by_album()) {            /* this search doesn't have it */
        all_by_album();
        s.follow = s.wanted;
        s.wanted = false;
        s.unfold = true;
        return;
    }
    if (show) s.wanted = false;
    s.hunt = false;
    for (int i = 0; i < ROWS; i++) if (s.row[i].used) now_plays(&s.row[i]);
    if ((s.follow || show) && !s.by_hand) s.reveal = true;
}
static void settle(void);
void ui_find_rest(bool rest)
{
    if (s_rest != rest) { finder_drop(s.play.t, s.play.n); s.play.n = 0; free(s.play.mine); s.play.mine = NULL; s.play.on = false; s.dirty = true; }
    s_rest = rest;
}
static void ask_next(void)
{
    find_term_t t[TERMS + 1];
    int n;
    if (s.busy || s.reads || s_takes || s_rest) return;
    if (s.play.on) {
        ask(J_PLAY, s.play.t, s.play.n);
        s.job.mine = s.play.mine; s.job.mines = s.play.mines; s.job.first = s.play.first; s.job.ms = s.play.ms; s.job.only = s.play.only;
        s.play.mine = NULL;
        s.play.on = false;
        off();
        return;
    }
    if (!s.active) { if (s.close) { s.close = false; ask(J_CLOSE, NULL, 0); off(); } return; }
    if (s.look) {
        if (((named(s.kind) || s.kind == FK_TITLE) && *s.typed) || counted(s.kind)) {
            n = 0;
            for (int i = 0; i < s.now.n; i++) if (s.now.t[i].text && i != s.term) t[n++] = s.now.t[i];
            ask(J_VALUES, t, n);
            s.job.by = s.kind;
            snprintf(s.job.typed, sizeof s.job.typed, "%s", s.typed);
            off();
        } else { finder_values_free(s.value, s.values); s.value = NULL; s.values = 0; up_list_set(&s.list, 0); }
        s.look = false;
        if (s.busy) return;
    }
    if (none()) return;
    settle();
    if (s.busy) return;
    if (s.hunt) { hunt(); if (s.busy) return; }
    for (int go = 0; go < 2; go++) for (int i = -1; i < ROWS; i++) {         /* first the songs, then what is told about them */
        if (i >= 0 && !s.row[i].used) continue;
        group_t *g = i < 0 ? &s.root : s.row[i].is.g;
        if (!go) {
            if (g->top ? g->there : g->there || !g->open) continue;
            look_into(g);
            return;
        }
        if (i < 0) continue;
        const item_t *it = &s.row[i].is;
        if (it->kind == I_HEAD && g->info && !g->about_there) { n = path_of(g, t); ask(J_ABOUT, t, n); s.job.id = LIB_NONE; s.job.g = g; s.job.at = UINT32_MAX; off(); return; }
        if (it->kind != I_SONG) continue;
        const drop_t *d = drop_at(g, it->i);
        if (d && d->show == S_INFO && !((d->part_there || !SECTIONS) && d->about_there)) {
            n = path_of(g, t);
            const bool parts = SECTIONS && !d->part_there;
            ask(parts ? J_PARTS : J_ABOUT, t, parts ? n : 0);
            s.job.id = s.row[i].id; s.job.g = g; s.job.at = it->i;
            off();
            return;
        }
    }
    if (SECTIONS && s.song != LIB_NONE && !s.near && s.part_of != s.song) { ask(J_PARTS, NULL, 0); s.job.id = s.song; off(); }
}
static void kids_of(group_t *g, job_t *j)
{
    g->kid = calloc(j->count + 1, sizeof *g->kid);
    for (uint32_t i = 0; g->kid && i < j->count; i++) {
        find_head_t *h = &j->head[i];
        if (!h->term.text) continue;
        group_t *k = &g->kid[g->kids++];
        *k = (group_t){ .up = g, .term = h->term, .song = h->song, .songs = h->songs, .of = h->of, .d = g->d + 1, .at = g->fine ? g->at : g->at + 1, .fine = finder_finer(&h->term), .info_h = NOTE_H, .key = mix(g->key, &h->term) };
        memcpy(k->covers, h->covers, sizeof k->covers);
        h->term.text = NULL;
    }
    for (uint32_t i = 0; i < g->kids; i++) {
        group_t *k = &g->kid[i];
        const flip_t *o = flip_of(k->key, LIB_NONE, 0), *f = flip_of(k->key, LIB_NONE, 1);
        k->open = o ? o->is : opens(k);
        k->info = f && f->is;
        measure(k);
    }
}
static void songs_of(group_t *g, job_t *j)
{
    g->id = j->ids;
    g->n = j->ids ? j->count : 0;
    j->ids = NULL;
    for (uint32_t i = 0; i < s.now.flips; i++) {
        const flip_t f = s.now.flip[i];
        if (f.key != g->key || f.song == LIB_NONE) continue;
        for (uint32_t k = 0; k < g->n; k++) if ((g->id[k] & ~FIND_OUT) == f.song) { drop_t *d = drop_make(g, k); if (d) d->show = f.is == S_INFO ? S_INFO : S_NONE; break; }
    }
}
static void soon(drop_t *d, const job_t *j)                  /* a song that was opened is listened to next, if nobody has yet */
{
    d->will = j->new && (d->wants ? listener_open(j->id) : d->will && listener_waits(j->id));
    d->wants = false;
    d->new = j->new;
}
/* Asked for afresh, the list goes back to the row that was the first in view: down to it from heading to heading, as to the song that plays (hunt), so
 * one question for each level, however many others are open. Those fill when they come into view, and until then nobody knows how long they are:
 * so a place in points would be elsewhere, or beyond the end, where all is black and nothing in view would be asked for */
static void again_here(void)
{
    int32_t off;
    const int32_t y = lv_obj_get_scroll_y(s.box);
    const item_t a = anchor(&off);
    typeof(s.at) at = { .off = off, .id = LIB_NONE };
    if (a.g && !a.g->top && a.g->d < (int)(sizeof at.key / sizeof *at.key)) {
        if (a.kind == I_SONG && a.i < a.g->n) at.id = a.g->id[a.i] & ~FIND_OUT;
        for (const group_t *g = a.g; g != &s.root; g = g->up) at.key[g->d] = g->key;
        at.n = a.g->d + 1;
        at.on = at.n || at.id != LIB_NONE;
    }
    s.now.y = y;
    begin();
    s.at = at;
}
static void settle(void)
{
    if (!s.now.y || !s.root.there || s.busy) return;
    int32_t y = s.now.y;
    if (s.at.on) {
        group_t *g = &s.root;
        int k = 0;
        for (; k < s.at.n || s.at.id != LIB_NONE; k++) {
            if (!g->there && g->open) { look_into(g); return; }
            if (k == s.at.n) break;
            uint32_t i = 0;
            while (i < g->kids && g->kid[i].key != s.at.key[k]) i++;
            if (i == g->kids) break;                         /* gone: the heading over it */
            g = &g->kid[i];
            if (k + 1 == s.at.n && s.at.id == LIB_NONE) { k++; break; }
        }
        item_t it = { I_HEAD, g, 0, 0, 0 };
        for (uint32_t i = 0; k == s.at.n && s.at.id != LIB_NONE && i < g->n; i++) if ((g->id[i] & ~FIND_OUT) == s.at.id) { it.kind = I_SONG; it.i = i; break; }
        if (g != &s.root || it.kind == I_SONG) y = place_of(&it) - s.at.off;
        s.at.on = false;
    }
    rows();
    lv_obj_update_layout(s.box);
    s.moving = true;
    lv_obj_scroll_to_y(s.box, y > 0 ? y : 0, LV_ANIM_OFF);
    s.moving = false;
    s.now.y = 0;
    s.dirty = true;                                          /* rows(): it may have got shorter than that */
}
static void take_answer(void)
{
    job_t *j = &s.job;
    group_t *g = j->g;
    int32_t dy;
    atomic_store(&s.done, false);
    s.busy = false;
    s_takes = true;
    if (j->what != J_CLOSE) s.heard = j->heard;
    if (atomic_exchange(&s_cut, false) || (s_rest && j->what == J_PLAY)) { }      /* asked again when it goes on; what was to play isn't */
    else if (j->what == J_PLAY) {
        if (j->ok && j->count && list_goes(j->ids, j->count, j->first, j->ms)) j->ids = NULL;      /* it is the receiver's now */
    } else if (j->gen == atomic_load(&s.gen)) {
        const item_t a = anchor(&dy);
        switch (j->what) {
        case J_HEADS: case J_SONGS: case J_COPIES:
            if (j->what == J_HEADS && g->fine && j->ok && !finder_worth(j->head, j->count)) {        /* none of it is of a finer kind: what comes after that */
                g->fine = false;
                grown(g);
                hold(&a, dy);
                break;
            }
            if (j->what == J_HEADS) kids_of(g, j); else songs_of(g, j);
            if (g == &s.root) for (int i = 0; i < s.ntops; i++) redo(&s.tops[i], true, 0);              /* their arrows */
            if (g == &s.root) { s.need = s.left = j->need; s.will = j->will; }
            g->there = true;
            grown(g);
            hold(&a, dy);
            redo(g, false, 0);
            s.hunt = true;
            settle();
            break;
        case J_TOP:
            g->there = true;
            if (j->count) {                                  /* whoever has a song together with this one is there, too */
                uint32_t k = 0;
                while (k < j->count && (!j->head[k].term.text || strcasecmp(j->head[k].term.text, g->term.text))) k++;
                if (k == j->count) for (uint32_t i = k = 0; i < j->count; i++) if (j->head[i].songs > j->head[k].songs) k = i;
                g->song = j->head[k].song;
                memcpy(g->covers, j->head[k].covers, sizeof g->covers);
            }
            redo(g, true, 0);
            break;
        case J_PARTS: {
            drop_t *d = g ? drop_make(g, j->at) : NULL;
            if (d) { free(d->part); d->part = j->part; d->parts = j->parts; d->asked = j->asked; d->part_there = true; j->part = NULL; soon(d, j); redo(g, false, j->at); }
            else if (!g && j->id == s.song) { free(s.part); s.part = j->part; s.parts = j->parts; s.part_of = j->id; j->part = NULL; letter(); }
            break;
        }
        case J_ABOUT: {
            drop_t *d = j->at == UINT32_MAX ? NULL : drop_make(g, j->at);
            if (d) { if (d->about) finder_drop(d->about, (int)d->abouts); free(d->about); d->about = j->about; d->abouts = j->count; d->about_there = true; d->known = j->known; soon(d, j); }
            else { g->about = j->about; g->abouts = j->count; g->about_there = true; g->known = j->known; }
            j->about = NULL;
            j->count = 0;
            redo(g, !d, j->at);
            break;
        }
        case J_UNDER:
            if (j->under < 0 && g->under_of && g->under >= 0 && *library_text(j->id, LIB_ALBUM) && !strcmp(library_text(j->id, LIB_ALBUM), library_text(g->under_of - 1, LIB_ALBUM))) {
                g->under_of = j->id + 1;                     /* a song in gray: it is with the others of its album */
                break;
            }
            g->under_of = j->id + 1;
            g->under = -1;
            for (uint32_t i = 0; j->under >= 0 && i < g->kids; i++) if (finder_same(&g->kid[i].term, &j->head[j->under].term)) { g->under = (int)i; break; }
            break;
        case J_VALUES:
            if (!s.pan || j->by != s.kind || strcmp(j->typed, s.typed)) break;
            finder_values_free(s.value, s.values);
            s.value = j->value;
            s.values = j->value ? j->count : 0;
            j->value = NULL;
            up_list_set(&s.list, s.values + (*s.typed != 0));
            for (uint32_t i = 0; i < s.values && s.kind != FK_TITLE; i++) if (has_value(s.value[i].value)) { up_list_to(&s.list, i + (*s.typed != 0)); break; }
            break;
        default: break;
        }
    }
    answer_drop(j);
    finder_drop(j->t, j->n);
    free(j->mine);
    j->mine = NULL;
    if (j->first_of) finder_drop(j->first_of, j->firsts);
    free(j->first_of);
    j->first_of = NULL;
    s_takes = false;
}

/* ---- all the time ---- */
static void lost(void)                                       /* it goes along until a finger has moved what plays out of view */
{
    if (!s.follow || !s.by_hand || s.moving || (s.eared && rests())) return;      /* while the ear has the list, nothing plays that could be left */
    const int32_t at = lv_obj_get_scroll_y(s.box), h = lv_obj_get_height(s.box);
    for (int i = 0; i < ROWS; i++) if (s.row[i].used && s.row[i].plays && s.row[i].is.y + s.row[i].is.h > at && s.row[i].is.y < at + h) return;
    s.follow = false;
    s.rebar = true;
}
/* What plays has just been listened to: what was said about that song is asked again */
static void forget(group_t *g, uint32_t id)
{
    for (uint32_t i = 0; i < g->kids; i++) forget(&g->kid[i], id);
    for (uint32_t i = 0; i < g->drops; i++) {
        drop_t *d = &g->drop[i];
        if (d->at >= g->n || ((g->id[d->at] & ~FIND_OUT) != id && !d->will)) continue;       /* or one that waits for it */
        if (d->about) finder_drop(d->about, (int)d->abouts);
        free(d->about);
        d->about = NULL;
        d->abouts = 0;
        d->part_there = d->about_there = false;
    }
}
static void near_goes_on(void);
static void take_in(void);
static void opened(void);
static void on_timer(lv_timer_t *t)
{
    (void)t;
    if (s.busy && atomic_load(&s.done)) take_answer();
    if (!s.busy && s.firsts != listener_firsts()) {
        s.firsts = listener_firsts();
        s.stale = true;
        s.part_of = LIB_NONE;
        forget(&s.root, s.song);
    }
    if (!s.busy && s.need && s.will) {                       /* what is to be compared is listened to */
        uint32_t left = listener_left();
        if (left > s.need) left = s.need;
        if (left != s.left) { s.left = left; redo(&s.root, false, 0); }
        if (!left) { s.stale = s.again = true; begin(); }
    }
    const uint32_t made = fits_made();
    if (!s.busy && !s.heard && s.root.there && made != s.tried && by_sound()) {        /* it was asked before the tables were there */
        s.tried = made;
        again_here();
    }
    const bool here = lv_screen_active() == s.scr;
    if (s.keep && (!--s.keep || !here)) keep();
    if (s.reads && kept_take()) opened();
    shelf_take();
    like_take();
    words_come();
    if (s.active && !here && !ui_find_follows && ++s.away > 20) { s.active = false; s.close = true; }        /* its tables take room that others may need. Not on a phone */
    if (here) { s.active = true; s.away = 0; }
    if (here) {
        ear_look();
        ear_says();
        if (!s.hours && all_of().ms) { s.hours = true; for (int i = 0; i < ROWS; i++) if (s.row[i].used && s.row[i].is.kind == I_HEAD && s.row[i].is.g->every) s.row[i].redo = s.dirty = true; }
        near_goes_on();
        take_in();
        bury();
        if (s.none && !none()) s.rebar = true;               /* the first songs */
        words_go();
        if (s.rebar) bar();
        if (s.reach && !s.moving) {                          /* another deck has come or gone: its songs say so */
            s.reach = false;
            for (int i = 0; i < ROWS; i++) { row_t *r = &s.row[i]; if (r->used && ((r->is.kind == I_SONG && r->far != away(r->id)) || (r->is.kind == I_HEAD && r->far != gone(&r->is.g->term)))) r->redo = s.dirty = true; }
        }
        if (s.dirty) { rows(); lost(); }
        if (s.reveal) reveal();
        const uint32_t g = thumbs_generation();
        if (g != s.thumb_gen) {
            const uint32_t late = thumbs_offered();
            for (int i = 0; i < ROWS; i++) {
                row_t *r = &s.row[i];
                if (!r->used || (!r->wait && late == s.thumb_late)) continue;
                if (r->pic) picture(r); else if (r->bands) bands(r);
            }
            s.thumb_gen = g;
            s.thumb_late = late;
        }
    }
    air_tick(here);
    show_paths();
    ask_next();
    /* A phone makes the tables anew as soon as the library has been quiet, and not when the next heading is opened: that takes a quarter of a second and more */
    if (ui_find_follows && here && !s.busy && s.changed && !s.now.y && lv_tick_elaps(s.changed) > 2000) {
        s.changed = 0;
        if (s.stale && !air_on()) { ask(J_TABLES, NULL, 0); off(); }
    }
}
/* While something is asked: most answers are there within a few ms, and each opened heading in view is a question of its own. Were each waited for until
 * the next on_timer, a page full of them said "Looking..." for half a second and more. A phone does several in one picture */
static void on_soon(lv_timer_t *t)
{
    const uint32_t from = lv_tick_get();
    while (s.busy) {
        if (!atomic_load(&s.done)) {
            if (!ui_find_follows || lv_tick_elaps(from) >= 6) return;
            vTaskDelay(1);
            continue;
        }
        take_answer();
        if (lv_screen_active() == s.scr && s.dirty) { rows(); lost(); }
        ask_next();
        if (!ui_find_follows) return;
    }
    lv_timer_pause(t);
}
static void on_scroll(lv_event_t *e) { (void)e; rows(); lost(); if (ui_find_follows && !s.moving && !s.busy && s.root.there) ask_next(); }
static void on_scroll_begin(lv_event_t *e)
{
    if (s.moving) return;
    s.by_hand = !lv_event_get_param(e);
    if (s.by_hand && !s.keep) s.keep = KEEP_LATE;
}

/* ---- from outside ---- */
void ui_find_keys(void)                                      /* the phone's keyboard is of another height than was thought */
{
    if (!s.pan || !s.keys) return;
    lv_obj_set_pos(s.keys, 0, FH - UI_UP_KEYS);
    lv_obj_set_height(s.keys, UI_UP_KEYS);
    if (!s.list.box) return;
    lv_obj_set_height(s.list.box, FH - UI_UP_KEYS - 4 - lv_obj_get_style_y(s.list.box, 0));
    lv_obj_update_layout(s.list.box);
    up_list_set(&s.list, s.list.n);
}
static void show_pos(void) { for (int i = 0; i < ROWS; i++) if (s.row[i].used && s.row[i].plays) now_plays(&s.row[i]); }
static void near_over(void)                                  /* what the player has is shown again. The list stays where it is */
{
    if (!s.near) return;
    s.near = s.placed = s.ended = s.unfold = false;
    s.song = s.own.song;
    s.pos = s.own.pos;
    s.dur = s.own.dur;
    s.by_hand = s.hunt = true;
    letter();
    for (int i = 0; i < ROWS; i++) if (s.row[i].used) now_plays(&s.row[i]);
}
/* A song was recognized: the ear wiggles, larger for a moment, and is still again. v: from 0 to 1000 */
static void wiggle_step(void *ear, int32_t v)
{
    lv_image_set_rotation(ear, (lv_trigo_sin((int16_t)(v * 4 * 360 / 1000 % 360)) * 280 >> LV_TRIGO_SHIFT) * (1000 - v) / 1000);
    lv_image_set_scale(ear, LV_SCALE_NONE + (lv_trigo_sin((int16_t)(v * 180 / 1000)) * 140 >> LV_TRIGO_SHIFT));
}
static void wiggle(void)
{
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, s.ear_i);
    lv_anim_set_exec_cb(&a, wiggle_step);
    lv_anim_set_values(&a, 0, 1000);
    lv_anim_set_duration(&a, 1200);
    lv_anim_start(&a);
}
void ui_find_heard(const char *title, uint32_t id)
{
    if (!s.scr) return;
    if (!title) { if (s.near) { s.ended = true; s.placed = false; show_pos(); } return; }           /* it stays until another one is heard, or something plays */
    if (!s.near) { s.own.song = s.song; s.own.pos = s.pos; s.own.dur = s.dur; }
    s.near = true;
    wiggle();
    s.placed = s.ended = false;
    s.may.n = 0;
    s.song = id;
    near_long();
    s.pos = 0;
    s.by_hand = false;
    s.hunt = true;
    s.unfold = true;
    letter();
    for (int i = 0; i < ROWS; i++) if (s.row[i].used) now_plays(&s.row[i]);
}
void ui_find_heard_places(const uint32_t *ms, int n, uint32_t heard_ms)
{
    if (!s.scr || !s.near || s.ended) return;
    s.placed = false;                                        /* it may have been, at a place that was wrong */
    s.may.n = n < TD_PLACES ? n : TD_PLACES;
    memcpy(s.may.ms, ms, (size_t)s.may.n * sizeof *ms);
    s.may.heard = heard_ms;
    s.may.at = lv_tick_get();
    show_pos();
}
void ui_find_heard_at(uint32_t ms)
{
    if (!s.scr || !s.near || s.ended) return;
    s.placed = true;
    s.near_at = lv_tick_get() - ms;
    s.pos = ms;
    show_pos();
}
static void near_goes_on(void)
{
    static uint32_t drawn;
    if (may_be() && lv_tick_get() - drawn >= 250) { drawn = lv_tick_get(); show_pos(); }
    if (!s.near || !s.placed) return;
    const uint32_t ms = lv_tick_get() - s.near_at;
    if (ms - s.pos < 250) return;
    s.pos = ms;
    show_pos();
}
void ui_find_now(const char *title, const char *artist, uint32_t id, uint32_t duration_ms)
{
    if (!s.scr) return;
    ui_label(s.title, title ? title : "");
    ui_label(s.who, title ? artist : "");
    s.titled = title != NULL;
    if (!title && s.near) { s.own.song = LIB_NONE; return; }                  /* it was stopped, and the room is still heard */
    near_over();
    s.dur = duration_ms;
    const bool other = id != s.song;
    s.song = title ? id : LIB_NONE;
    if (!other && title) { if (s.follow && !s.by_hand) s.hunt = s.unfold = true; return; }        /* begun again: the list may be elsewhere */
    s.pos = 0;
    letter();
    for (int i = 0; i < ROWS; i++) if (s.row[i].used) now_plays(&s.row[i]);
    s.by_hand = false;
    s.hunt = true;
    s.unfold = title && s.follow;
    s.wanted = false;
    tool_look();
}
void ui_find_playing(bool on, bool waits)
{
    if (!s.scr) return;
    s.playing = on;
    s.waits = waits;
    if (on || waits) near_over();
    if ((on || waits) && s.eared) {                          /* the ear had the list: what plays now comes into view again. Not in another search than its own */
        s.eared = false;
        if (s.follow && (!s.has_from || from_here())) { s.hunt = s.unfold = true; s.by_hand = false; }
    }
    tool_look();
    ui_label(s.play_l, on ? LV_SYMBOL_PAUSE : LV_SYMBOL_PLAY);
}
void ui_find_pos(uint32_t ms)
{
    if (!s.scr) return;
    if (s.near) { s.own.pos = ms; return; }
    s.pos = ms;
    if (lv_screen_active() != s.scr) return;
    letter();
    show_pos();
}
/* On a phone the library is always what one looks at, and never opened anew: so the list takes in what has come by itself, and keeps its place.
 * But not under a finger, nor while one reads further down: then only once one comes back to the app */
bool ui_find_follows;
#define BACK_MS 10000                                        /* back: for so long, as the library is looked through only then */
static void take_in(void)
{
    for (lv_indev_t *i = lv_indev_get_next(NULL); i; i = lv_indev_get_next(i)) if (lv_indev_get_state(i) == LV_INDEV_STATE_PRESSED) { s.in_front = 0; return; }
    if (s.in_front && lv_tick_elaps(s.in_front) > BACK_MS) s.in_front = 0;
    if (!s.news || s.busy || s.moving || s.now.y || air_on()) return;            /* now.y: it is still on its way to its place after the last time, and would lose it */
    const int32_t y = lv_obj_get_scroll_y(s.box);
    if (!s.in_front && !s.decked && y >= HEAD_H) return;
    s.news = s.decked = false;
    again_here();
}
void ui_find_back(void) { if (s.scr) s.in_front = lv_tick_get() | 1; }

/* The next question sees it; the list in view stays as it is, except on a phone (above). But not an empty one: where the card is read anew at each start
 * (a memory stick, whose index isn't kept), the first answer comes before the first song, and "nothing fits" stayed for good. */
static bool by_newest(void) { return !air_on() && s.now.n == 2 && s.now.t[0].kind != s.now.t[1].kind && !s.now.t[0].text && !s.now.t[1].text && (s.now.t[0].kind == FK_ADDED || s.now.t[1].kind == FK_ADDED) && (s.now.t[0].kind == FK_ALBUM || s.now.t[1].kind == FK_ALBUM); }
void ui_find_newest(void)
{
    if (!s.scr) return;
    find_term_t t[FIND_TERMS] = { { FK_ADDED, false, NULL }, { FK_ALBUM, false, NULL } };
    s.stale = true;
    search(t, 2, 0);
    s.newest = lv_tick_get() | 1;
}
void ui_find_reach(void) { s.reach = true; }
void ui_find_library_changed(void)
{
    s.stale = true;
    s.changed = lv_tick_get() | 1;
    lines_changed();
    decks_seen();
    s.news = ui_find_follows || s.decked;
    if (s.newest && lv_tick_elaps(s.newest) < 30000 && s.active && by_newest() && lv_obj_get_scroll_y(s.box) < HEAD_H) { begin(); return; }
    if (s.active && s.root.there && !s.root.songs && !s.root.kids && !s.root.n) begin();
}
/* After a change, and again when it was counted (words_come) */
static void decks_seen(void)
{
    const uint32_t decks = all_of().decks;
    /* a heading for each device: a new one is there at once, wherever one is in the list and on whatever it is shown. That is rare, and the list keeps its place */
    if (decks != s.decks) for (int i = 0; i < s.now.n; i++) s.decked |= s.now.t[i].kind == FK_DECK && !s.now.t[i].text;
    s.decks = decks;
    s.news |= s.decked;
}

static void opened(void)                                     /* what is to be shown is known */
{
    if (s.stale || s.news) { s.news = s.decked = false; again_here(); }
    else redo_all();
}
void ui_find_open(void)
{
    s.active = true;
    s.away = 0;
    shelf_read(NULL);                                        /* another device may have saved one */
    s.rebar = true;
    if (!s.read && !s.reads) { s.reads = lines_do(kept_work, NULL); s.read = !s.reads; }
    if (!s.reads || kept_take()) opened();
    ui_find_modes();
}

/* what the deck has to say while one looks here */
#define PROG_H 40
static void (*s_stop)(void);
static void on_prog_stop(lv_event_t *e) { (void)e; if (s_stop) s_stop(); }
void ui_find_progress(const char *msg, void (*stop)(void))
{
    s_stop = stop;
    if (!s.scr) return;
    if (msg) ui_label(s.prog_l, msg);
    if ((msg != NULL) == (s.prog_h != 0)) return;
    s.prog_h = msg ? PROG_H : 0;
    lv_obj_set_hidden(s.prog, !msg);
    footed();
}

static void note_over(lv_timer_t *t) { lv_timer_pause(t); if (s_note) lv_obj_delete(s_note); s_note = NULL; }
void ui_find_note(const char *msg)
{
    if (s_note) lv_obj_delete(s_note);
    s_note = up_box(s.scr, 8, 0, FW - 16, 40, C_BAR, 6);
    lv_obj_set_style_border_width(s_note, 1, 0);
    lv_obj_set_style_border_color(s_note, C_AMBER3, 0);
    lv_obj_t *l = up_text(s_note, 12, 10, FW - 40, F14, C_AMBER, msg);
    lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_height(l, LV_SIZE_CONTENT);
    lv_obj_update_layout(l);
    const int h = lv_obj_get_height(l) + 22;
    lv_obj_set_height(s_note, h);
    lv_obj_set_y(s_note, FH - foot() - 6 - h);
    static lv_timer_t *t;
    if (!t) t = lv_timer_create(note_over, 5000, NULL);
    lv_timer_resume(t);
    lv_timer_reset(t);
}

lv_obj_t *ui_find_create(void)
{
    lines_init();
    s.song = s.part_of = LIB_NONE;
    s.old = calloc(EARLIER, sizeof *s.old);
    s.px = heap_caps_malloc((ROWS + 4) * PIC * sizeof *s.px, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    s.go = xSemaphoreCreateBinary();
    if (!s.old || !s.px || !s.go || xTaskCreatePinnedToCoreWithCaps(worker, "finder", 16384, NULL, 2, &s.task, 1, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) != pdPASS) return NULL;
    s.scr = lv_obj_create(NULL);
    lv_obj_remove_style_all(s.scr);
    lv_obj_set_style_bg_color(s.scr, C_FACE, 0);
    lv_obj_set_style_bg_opa(s.scr, LV_OPA_COVER, 0);
    lv_obj_set_scrollable(s.scr, false);

    s.box = up_box(s.scr, 0, BAR_H, FW, FH - BAR_H - PLAY_H, C_FACE, 0);
    lv_obj_set_scrollable(s.box, true);
    lv_obj_set_scroll_dir(s.box, LV_DIR_VER);
    lv_obj_add_event_cb(s.box, on_scroll, LV_EVENT_SCROLL, NULL);
    lv_obj_add_event_cb(s.box, on_scroll_begin, LV_EVENT_SCROLL_BEGIN, NULL);
    s.space = up_box(s.box, 0, 0, 1, 1, C_FACE, 0);
    s.head = flex(s.scr, 0, BAR_H, FW, 8);                   /* the filters stay while the list scrolls */
    lv_obj_set_style_pad_all(s.head, 8, 0);

    lv_obj_t *b = up_box(s.scr, 0, 0, FW, BAR_H, C_BAR, 0);
    lv_obj_t *l;
    /* the key of the filters first, with the room the fourth key leaves; the ear at the far end, and the fourth key half way between it and
     * the keys on the left: the gear where there is no deck to go to, else the way to the deck. The same places in every version, but
     * that the two move left where a battery is shown at the far end: bar() */
    const int fourth_x = 329, follow_x = FW - 8 - 68;
#if defined(TD_STORE) || defined(TD_NO_DECK)
    s.fourth = up_button(b, fourth_x, 4, 48, 40, LV_SYMBOL_SETTINGS, &l, on_settings, NULL);
    lv_obj_set_style_text_font(l, &lv_font_montserrat_20, 0);
#else
    s.fourth = up_button(b, fourth_x, 4, 48, 40, "", &l, on_deck, NULL);
    up_tape_icon(s.fourth, NULL);
#endif
    const int fresh_x = 8, fresh_w = 132, back_x = 146, level_x = 234;
    s.back = up_button(b, back_x, 4, 82, 40, LV_SYMBOL_DOWN, &l, on_back, NULL);       /* the earlier ones */
    lv_obj_align(l, LV_ALIGN_CENTER, 14, 0);
    lv_obj_t *undo = lv_image_create(s.back);
    lv_image_set_src(undo, &ui_icons[UI_ICON_UNDO]);
    lv_obj_set_style_image_recolor(undo, C_AMBER, 0);
    lv_obj_set_style_image_recolor_opa(undo, LV_OPA_COVER, 0);
    lv_obj_align(undo, LV_ALIGN_CENTER, -10, 0);
    s.tool[0] = up_button(b, fresh_x, 4, fresh_w, 40, "FILTER", &l, on_add, NULL);
    lv_obj_align(up_funnel(s.tool[0]), LV_ALIGN_CENTER, -32, 0);
    lv_obj_align(l, LV_ALIGN_CENTER, 12, 0);
    s.tool[1] = up_button(b, follow_x, 4, 68, 40, LV_SYMBOL_GPS, &s.follow_l, on_follow, NULL);       /* the list goes along with what plays */
    s.ear_i = lv_image_create(s.tool[1]);
    lv_image_set_src(s.ear_i, &ui_icons[UI_ICON_EAR]);
    lv_obj_set_style_image_recolor_opa(s.ear_i, LV_OPA_COVER, 0);
    lv_obj_align(s.ear_i, LV_ALIGN_CENTER, 0, 0);
    lv_image_set_pivot(s.ear_i, ui_icons[0].header.w / 2, ui_icons[0].header.h);                  /* a cat's: it twitches from where it grows */
    s.tool[2] = up_button(b, level_x, 4, 68, 40, "+/-", NULL, on_level, NULL);

    s.prog = up_box(s.scr, 0, FH - PLAY_H - PROG_H, FW, PROG_H, C_BAR, 0);
    s.prog_l = up_text(s.prog, 12, 12, FW - 72, F14, C_AMBER, "");
    up_button(s.prog, FW - 52, 3, 46, 34, LV_SYMBOL_CLOSE, NULL, on_prog_stop, NULL);
    lv_obj_set_hidden(s.prog, true);
    s.words = up_box(s.scr, 0, FH - PLAY_H, FW, WORDS_BAR + WORDS_H, C_BAR, 0);
    lv_obj_set_style_border_side(s.words, LV_BORDER_SIDE_TOP, 0);
    lv_obj_set_style_border_width(s.words, 2, 0);
    lv_obj_set_style_border_color(s.words, C_AMBER3, 0);
    s.words_l = up_text(s.words, 14, 9, FW - 74, F14, C_MUTED, "");
    lv_label_set_long_mode(s.words_l, LV_LABEL_LONG_MODE_DOTS);
    up_button(s.words, FW - 52, 2, 46, 30, LV_SYMBOL_CLOSE, NULL, on_words_x, NULL);
    s.words_in = up_box(s.words, 0, WORDS_BAR, FW, WORDS_H, C_BAR, 0);
    ui_lyrics_panel_create(s.words_in);
    lv_obj_set_hidden(s.words, true);
    b = up_box(s.scr, 0, FH - PLAY_H, FW, PLAY_H, C_BAR, 0);
    up_button(b, 6, 4, 46, 44, LV_SYMBOL_PREV, NULL, on_key, (void *)(intptr_t)TD_KEY_REW);
    up_button(b, 56, 4, 54, 44, LV_SYMBOL_PLAY, &s.play_l, on_key, (void *)(intptr_t)TD_KEY_TOGGLE);
    up_button(b, 114, 4, 46, 44, LV_SYMBOL_NEXT, NULL, on_key, (void *)(intptr_t)TD_KEY_FF);
    {                                                        /* under the words of what plays, and under the key for its lyrics */
        lv_obj_t *o = up_box(b, 164, 0, FW - PLAY_END - 164, PLAY_H, C_BAR, 0);
        lv_obj_set_clickable(o, true);
#ifdef OUTS
        lv_obj_add_event_cb(o, on_outs, LV_EVENT_PRESSED, NULL);         /* as soon as it is touched */
#endif
    }
    s.words_b = up_button(b, 164, 4, 42, 44, "", NULL, on_words, NULL);      /* the lyrics of what plays */
    { lv_obj_t *o = lv_image_create(s.words_b); lv_image_set_src(o, &ui_icons[UI_ICON_WORDS]); lv_obj_set_style_image_recolor(o, C_AMBER, 0); lv_obj_set_style_image_recolor_opa(o, LV_OPA_COVER, 0); lv_obj_center(o); }
    lv_obj_set_hidden(s.words_b, true);
    s.title = up_text(b, 168, 7, FW - PLAY_END - 168, F14, C_TEXT, "");
    s.who = up_text(b, 168, 28, FW - PLAY_END - 168, F14, C_MUTED, "");
    static lv_anim_t crawl;                                  /* what is too long goes by, and stands still for a while at its beginning */
    lv_anim_init(&crawl);
    lv_anim_set_delay(&crawl, 2000);
    lv_anim_set_repeat_delay(&crawl, 3000);
    lv_anim_set_repeat_count(&crawl, LV_ANIM_REPEAT_INFINITE);
    for (int i = 0; i < 2; i++) {
        lv_obj_t *l = i ? s.who : s.title;
        lv_obj_set_style_anim(l, &crawl, 0);
        lv_obj_set_style_anim_duration(l, lv_anim_speed(30), 0);
        lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_SCROLL_CIRCULAR);
    }
    s.letter = up_button(b, FW - 154, 4, 72, 44, "", &s.letter_l, on_letter, NULL);      /* what sounds like this part */
    lv_obj_align(kind_icon(s.letter, FK_LIKE, NULL, C_AMBER), LV_ALIGN_LEFT_MID, 9, 0);
    lv_obj_set_style_text_font(s.letter_l, F20, 0);
    lv_obj_align(s.letter_l, LV_ALIGN_CENTER, 9, 0);
    s.letter_up = up_text(s.letter, 0, 0, 0, F14, C_AMBER, "");
    lv_obj_align(s.letter_up, LV_ALIGN_CENTER, 25, -7);
    lv_obj_set_hidden(s.letter, true);
    lv_obj_t *m = s.mode_b = up_button(b, FW - 78, 4, 72, 44, "", NULL, on_mode, NULL);
    s.mode_s = up_text(m, 11, 13, 0, F14, C_LINE, LV_SYMBOL_SHUFFLE);
    s.mode_r = up_text(m, 42, 13, 0, F14, C_LINE, LV_SYMBOL_LOOP);
    ui_find_modes();
    shelf_read(NULL);
    begin();
    lv_timer_create(on_timer, 50, NULL);
    s_soon = lv_timer_create(on_soon, 10, NULL);
    return s.scr;
}
