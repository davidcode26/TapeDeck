#include "ui/ui_parts.h"
#include "ui/ui_dial.h"
#include "ui/ui_browse.h"
#include "ui/ui_delete.h"
#include "ui/ui_details.h"
#include "ui/ui_search.h"
#include "lib/search.h"
#include "ui/ui.h"
#include "app/app_controller.h"
#include "app/app_state.h"
#include "ui/ui_name.h"
#include "ui/ui_scape.h"
#include "ui/ui_text.h"
#include "ui/ui_width.h"
#include "lib/library.h"
#include "lib/playlist.h"
#include "lib/thumbs.h"
#include "rec/recorder.h"      /* TD_TAPE_DIR */
#include "server/decks.h"
#include "server/server.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define C_FACE   lv_color_hex(0x1A191D)
#define C_BAR    lv_color_hex(0x242328)
#define C_LINE   lv_color_hex(0x34333A)
#define C_TEXT   lv_color_hex(0xE9E4DA)
#define C_MUTED  lv_color_hex(0xA8A4AE)
#define C_AMBER  lv_color_hex(0xFFB547)
#define C_AMBER3 lv_color_hex(0xB98535)
#define C_SMOKE  lv_color_hex(0x0E0D10)      /* the tower's plastic */
#define C_POST   lv_color_hex(0x3B3A41)
#define C_PAPER  lv_color_hex(0xF2E8D0)
#define C_INK    lv_color_hex(0x1F2A5C)
#define C_PENCIL lv_color_hex(0x5A5040)
#define C_MANILA lv_color_hex(0xD9BE8A)
#define C_SERVED lv_color_hex(0xCFE0EE)      /* the paper of what is on the music server, not on the card */

#define BROWSE_H 424
#define MAX_SPK  12

/* the carousel: a six-sided rack seen from the front */
#define ROWS     7                           /* tapes on one side */
#define ROW_H    48
#define TOWER_Y  56
#define TOWER_H  (ROWS * ROW_H + 4)
#define FACE_W   (340 + UI_MORE / 2)
#define FACE_R   (294.4f + .4330127f * UI_MORE)                   /* centre to face: FACE_W / 2 / tan 30° */
#define MIDDLE   (UI_W / 2)
#define PITCH    1.0471976f                  /* 60° */
#define FACE_DX  (255 + UI_MORE * 3 / 8)                      /* how far a face moves in one step of the rack */
#define NFACE    4                           /* faces drawn (three can show) */
#define INFO_W   36                          /* the i before it, on the shelf of songs */
#define TAB_W    46                          /* the pull tab at the end of a spine */

#define CASE_ROWS 14                         /* recycled rows of the open case's song list, in two columns: 1 2, 3 4, … */
#define CASE_RH   48
#define CASE_W    (552 + UI_MORE)                     /* right of it: the button for deleting */
#define CASE_CW   ((CASE_W - 6) / 2)

enum { TAB_ARTISTS, TAB_ALBUMS, TAB_GENRES, TAB_SONGS, TAB_PLAYS, TAB_ORIGINS, TAB_TAPES, NTABS };
static const char *const s_views[NTABS] = { "ARTISTS", "ALBUMS", "GENRES", "SONGS", "MOST PLAYED", "ORIGINS", "TAPES" };

#define VIEW_H 46                            /* a line in the list of them: all fit under the bar */

typedef struct {
    lv_obj_t *box, *stripe, *img, *letter, *title, *sub, *tab;
    lv_image_dsc_t dsc;
    uint16_t *px;
    lv_obj_t *info;                          /* on the shelf of songs */
    uint32_t  rep;                           /* the song whose cover it shows */
    bool      waiting;
} spine_t;
typedef struct { lv_obj_t *box, *shade; spine_t s[ROWS]; int32_t face; } face_t;
typedef struct { lv_obj_t *row, *no, *title, *dur, *tab, *info; uint32_t i; } case_row_t;

static struct {
    lv_obj_t *scr, *empty, *tab[NTABS], *views, *view_btn, *view_l, *tower, *letters, *back, *step, *back_l, *all, *all_l;
    face_t    f[NFACE];
    int       view;
    float     pos;                           /* the side facing us; fractions while it turns */
    lib_shelf_t shelf, sub;                  /* the tab's shelf; inside one artist or genre */
    bool      drilled, dirty;
    float     top_pos;                       /* where the shelf was before opening an artist */
    uint32_t  built_for;                     /* library size when the shelf was sorted */
    playlist_t *lists;
    uint32_t  nlists;
    uint32_t  nserved;                       /* the server's playlists, after them */
    lv_obj_t *from, *from_l;                 /* the card, the music server, or both */
    bool      connected;
    /* touch */
    int32_t   x0;
    float     pos0, speed;
    uint32_t  t_last;
    int32_t   x_last;
    bool      moved, down;
    /* an open case */
    bool      bin;                           /* the tabs delete instead */
    lv_obj_t *bin_btn;
    char      cas_from[100];
    lv_obj_t *cas, *cas_img, *cas_letter, *cas_title, *cas_sub, *cas_list, *cas_space, *cas_add_l, *cas_pen, *cas_get, *cas_get_l;
    sub_album_t cas_what;                    /* what the button to download is about; no id and no name: nothing */
    bool      cas_mixed;                     /* songs of several artists: each says whose it is */
    uint32_t  cas_else;                      /* that only other devices have */
    uint32_t  cas_away;                      /* songs of this tape on a server that isn't connected */
    char      cas_tape[64];                  /* the open case is this tape; "" = an album */
    case_row_t cr[CASE_ROWS];
    lv_image_dsc_t cas_dsc;
    uint16_t *cas_px;
    uint32_t *cas_ids, cas_n;
    bool      cas_waiting;
    /* the mix: songs pulled out, in the order they were pulled */
    uint8_t  *in_mix;                        /* one bit per song id: pulled out by itself */
    /* the mix: what was pulled out, in the order it was pulled, each as a pick (lib/pick.h): one song, or all of an artist or a genre,
     * which is whatever that has when it plays */
    pick_t   *picks;
    uint32_t  npicks;
    uint32_t  in_mix_cap;
    /* while the rows on the screen are drawn: the tapes that are on the mix, each read once, to see which of the songs shown they
     * have. Nothing of it is kept after that */
    uint32_t **tape, *ntape;
    /* what the lists show only (lib/pick.h), on every one of them until FILTER is tapped again. One at a time */
    pick_t     filter[SEARCH_FIELDS];        /* a song has to have what each of them says */
    uint32_t   nfilter;
    char       words[SEARCH_FIELDS][SEARCH_WORDS];       /* the blanks, also while it is off: for the next time */
    bool       filtering;
    lv_obj_t  *filter_btn, *filter_l, *funnel;
    int       *served_ix;                    /* TAPES, filtered: which of the server's playlists each row is */
    int        tapes_open;
    bool       no_tapes;
    uint32_t   cas_first;                     /* the case's rows as they were drawn last: scrolling within them draws nothing again */
    bool       cas_drawn;
    lv_obj_t *tray_text, *mix_btn[3], *everything, *everything_l;
    uint32_t  note_until;
    uint32_t  thumb_gen;
    /* speakers */
    lv_obj_t *history;
    lv_obj_t *side, *spk_open, *spk_open_l;
    lv_obj_t *spk_list, *spk_state;
    ui_dial_t dial;
    td_peer_t spk[MAX_SPK];
    lv_obj_t *spk_btn[MAX_SPK], *spk_mark[MAX_SPK];
    bool      scanning, sweeping, tuned;     /* tuned: the needle is at the one just picked */
    bool      picked;
    uint32_t  asked_at, scan_at, done_at;
    const char *say;                         /* while no speaker is there */
    uint8_t   spk_missed[MAX_SPK];           /* scans in a row it wasn't in */
    int       nspk;
    char      spk_name[64];
    bool      spk_connected;
    uint32_t  playing_id;
} b;

static lv_obj_t *mk_label(lv_obj_t *p, int x, int y, int w, const lv_font_t *f, lv_color_t c, const char *s)
{
    lv_obj_t *l = lv_label_create(p);
    lv_obj_set_pos(l, x, y);
    if (w) { lv_obj_set_width(l, w); lv_obj_set_height(l, lv_font_get_line_height(f)); lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_DOTS); }
    lv_obj_set_style_text_font(l, f, 0);
    lv_obj_set_style_text_color(l, c, 0);
    ui_label(l, s);
    return l;
}

static lv_obj_t *mk_box(lv_obj_t *p, int x, int y, int w, int h, lv_color_t bg)
{
    lv_obj_t *o = lv_obj_create(p);
    lv_obj_remove_style_all(o);
    lv_obj_set_pos(o, x, y);
    lv_obj_set_size(o, w, h);
    lv_obj_set_style_bg_color(o, bg, 0);
    lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
    lv_obj_set_scrollable(o, false);
    lv_obj_set_clickable(o, false);
    return o;
}

static lv_obj_t *mk_btn(lv_obj_t *p, int x, int y, int w, int h, const char *text, lv_obj_t **lbl,
                        lv_event_cb_t cb, void *arg)
{
    lv_obj_t *bt = lv_button_create(p);
    lv_obj_set_pos(bt, x, y);
    lv_obj_set_size(bt, w, h);
    lv_obj_set_style_bg_color(bt, C_FACE, 0);
    lv_obj_set_style_bg_color(bt, C_LINE, LV_STATE_PRESSED);
    lv_obj_set_style_bg_color(bt, lv_color_hex(0x3B2E17), LV_STATE_CHECKED);
    lv_obj_set_style_border_width(bt, 1, 0);
    lv_obj_set_style_border_color(bt, C_AMBER3, 0);
    lv_obj_set_style_radius(bt, 4, 0);
    lv_obj_set_style_shadow_width(bt, 0, 0);
    lv_obj_set_style_recolor_opa(bt, LV_OPA_TRANSP, LV_STATE_DISABLED);
    lv_obj_set_style_opa(bt, LV_OPA_50, LV_STATE_DISABLED);
    lv_obj_add_event_cb(bt, cb, LV_EVENT_CLICKED, arg);
    lv_obj_t *l = mk_label(bt, 0, 0, 0, &lv_font_montserrat_14, C_AMBER, text);
    lv_obj_center(l);
    if (lbl) *lbl = l;
    return bt;
}

/* ink colours of cassette brands, picked by name so a tape always looks the same */
static lv_color_t tape_color(const char *name)
{
    static const uint32_t c[] = { 0xE0533D, 0x0F7C8C, 0xD8A12B, 0x7A3FA0, 0x3E8E4E, 0x2D5BA8, 0xC2467A, 0x55606E };
    uint32_t h = 2166136261u;
    while (*name) h = (h ^ (uint8_t)*name++) * 16777619u;
    return lv_color_hex(c[h % 8]);
}

/* the first character of a name, for the label when there is no cover */
static void initial(char out[8], const char *s)
{
    size_t n = 1;
    if (!*s) { strcpy(out, "?"); return; }
    if ((uint8_t)*s >= 0xC0) while (n < 5 && ((uint8_t)s[n] & 0xC0) == 0x80) n++;
    memcpy(out, s, n);
    out[n] = 0;
    if (n == 1 && *out >= 'a' && *out <= 'z') *out -= 32;
}

/* ---- the mix --------------------------------------------------------------------------- */
static bool mix_one(uint32_t id) { return id / 8 < b.in_mix_cap && b.in_mix[id / 8] >> (id % 8) & 1; }      /* by itself */
static void tapes_read(void)
{
    if (b.tapes_open++ || !b.npicks) return;
    b.tape = calloc(b.npicks, sizeof *b.tape);
    b.ntape = calloc(b.npicks, sizeof *b.ntape);
    for (uint32_t k = 0; b.tape && b.ntape && k < b.npicks; k++) b.ntape[k] = pick_list(&b.picks[k], &b.tape[k]);
}
static void tapes_done(void)
{
    if (--b.tapes_open) return;
    for (uint32_t k = 0; b.tape && k < b.npicks; k++) free(b.tape[k]);
    free(b.tape); free(b.ntape);
    b.tape = NULL; b.ntape = NULL;
}
static bool on_tape(uint32_t k, uint32_t id)             /* pick k is a tape, and has this song */
{
    if (!b.tapes_open || !b.tape || !b.ntape) return pick_takes(&b.picks[k], id);      /* nobody has read them: it reads it */
    for (uint32_t i = 0; i < b.ntape[k]; i++) if (b.tape[k][i] == id) return true;
    return false;
}

static bool mix_has(uint32_t id)
{
    bool in = mix_one(id);
    for (uint32_t k = 0; k < b.npicks; k++) {
        const pick_t *p = &b.picks[k];
        if (p->by == PICK_TAPE || p->by == PICK_SERVER_TAPE) {
            if (b.no_tapes) continue;
            if (p->except) { if (on_tape(k, id)) return false; }
            else if (!in) in = on_tape(k, id);
            continue;
        }
        if (p->except) { if (pick_takes(p, id)) return false; }      /* taken out of it */
        else if (!in) in = pick_takes(p, id);
    }
    return in;
}
/* An artist may be spelled another way than when it went on the mix, with The or without; a tape's name is just its name */
static bool called(const pick_t *p, const char *name)
{
    const char *is = p->text ? p->text : "";
    return p->by == PICK_ARTIST || p->by == PICK_GENRE ? library_same_name(is, name) : !strcmp(is, name);
}
/* An artist's or a genre's row shows what the mix says of it, not what its songs are in: on it by its name, or with everything and
 * not taken out of that. 2 or 0, as mix_state */
static int named_state(pick_by_t by, const char *name)
{
    bool every = false;
    for (uint32_t k = 0; k < b.npicks; k++) {
        const pick_t *p = &b.picks[k];
        if (p->by == PICK_ALL && !p->except) every = true;
        if (p->by == by && called(p, name)) return p->except ? 0 : 2;
    }
    return every ? 2 : 0;
}
/* a tape, or the like, is on the mix by its name */
static bool mix_named(pick_by_t by, const char *name)
{
    for (uint32_t k = 0; k < b.npicks; k++) if (b.picks[k].by == by && !b.picks[k].except && called(&b.picks[k], name)) return true;
    return false;
}

/* what the tab on a song's spine or row does now */
static bool all_on(void);
static void tab_look(lv_obj_t *tab, int in)
{
    lv_obj_t *l = lv_obj_get_child(tab, 0);
    /* with ALL on, everything is on the mix: a tab takes its tape out, so it says minus; one that was taken out has a tick, and one
     * with only some of its songs out says plus: a tap puts those back */
    ui_label(l, b.bin ? LV_SYMBOL_TRASH : all_on() ? (in == 2 ? LV_SYMBOL_MINUS : in == 1 ? LV_SYMBOL_PLUS : LV_SYMBOL_OK) : in == 2 ? LV_SYMBOL_OK : in == 1 ? LV_SYMBOL_MINUS : LV_SYMBOL_PLUS);
    lv_obj_set_style_text_color(l, b.bin ? C_PAPER : C_INK, 0);
    /* amber is what was tapped: on the mix, or with ALL on, taken out of it. The tick is amber either way, the untouched row plain */
    const bool lit = all_on() ? in != 2 : in != 0;
    lv_obj_set_style_bg_color(tab, b.bin ? lv_color_hex(0xB3231D) : lit ? C_AMBER : C_MANILA, 0);
}

/* ALL: the whole library is on the mix, or the whole music server, and what is named besides is taken out of it. With the filter on
 * it is all that the filter shows: that pick stands first, and s_all is a copy of it to know it by */
static pick_t *s_all;
static bool all_shown(void) { return s_all && b.npicks && !b.picks[0].except && pick_same(&b.picks[0], s_all); }
static bool all_on(void)
{
    if (all_shown()) return true;
    for (uint32_t k = 0; k < b.npicks; k++) if ((b.picks[k].by == PICK_ALL || b.picks[k].by == PICK_SERVER) && !b.picks[k].except) return true;
    return false;
}
static bool single(const pick_t *p) { return p->by == PICK_TRACK || p->by == PICK_FILE || p->by == PICK_PATH || p->by == PICK_SONGS; }      /* one song */
static uint32_t mix_songs(void) { uint32_t n = 0; for (uint32_t k = 0; k < b.npicks; k++) n += single(&b.picks[k]) && !b.picks[k].except; return n; }
static uint32_t mix_gives(void) { uint32_t n = 0; for (uint32_t k = 0; k < b.npicks; k++) n += !b.picks[k].except; return n; }      /* picks that put something on it */
static pick_t *mix_room(void)                      /* for one more */
{
    pick_t *t = realloc(b.picks, (b.npicks + 1) * sizeof *t);
    if (!t) return NULL;
    b.picks = t;
    return &t[b.npicks];
}
static bool mix_add(uint32_t id)
{
    if (mix_one(id)) return true;
    if (id / 8 >= b.in_mix_cap) {
        uint32_t cap = id / 8 + 1024;
        uint8_t *t = realloc(b.in_mix, cap);
        if (!t) return false;
        memset(t + b.in_mix_cap, 0, cap - b.in_mix_cap);
        b.in_mix = t;
        b.in_mix_cap = cap;
    }
    pick_t *p = mix_room();
    if (!p || !pick_song(p, id)) return false;       /* by what the song is, not by its number here */
    b.npicks++;
    b.in_mix[id / 8] |= (uint8_t)(1u << (id % 8));
    return true;
}

static void mix_clear(void)
{
    if (b.in_mix) memset(b.in_mix, 0, b.in_mix_cap);
    pick_free(b.picks, b.npicks);
    b.picks = NULL;
    b.npicks = 0;
}

/* 0 = none of these songs are in the mix, 1 = some, 2 = all */
static int mix_state(const uint32_t *ids, uint32_t n)
{
    uint32_t in = 0, i = 0;
    b.no_tapes = n > 1;                                     /* an album's row doesn't ask the tapes on the mix: a song's does */
    tapes_read();                                           /* once for all of them, unless whoever draws has */
    for (; i < n; i++) {
        in += mix_has(ids[i]);
        if (in && in <= i) break;
    }
    tapes_done();
    b.no_tapes = false;
    return !in ? 0 : i == n && in == n ? 2 : 1;
}

static void all_look(void);
static void side_show(bool on);

/* The keys of the deck that one wants here. PLAY starts the mix, if there is one and it isn't the tape that is in; it changes to
 * PAUSE while something plays. While something is recorded they rest: here nobody sees what they would stop. */
static bool mix_any(void) { return mix_gives() > 0; }
/* what a pick is called on the tray */
static const char *pick_says(const pick_t *p)
{
    return p->by == PICK_ALL ? "the library" : p->by == PICK_SERVER ? "the music server" : p->by == PICK_TAPE ? playlist_title(p->text ? p->text : "") : p->text ? p->text : "no name";
}

static void tray_lines(bool two)                    /* a long one goes on two small lines */
{
    const lv_font_t *f = two ? &lv_font_montserrat_14 : &lv_font_montserrat_20;
    lv_obj_set_style_text_font(b.tray_text, f, 0);
    lv_obj_set_height(b.tray_text, lv_font_get_line_height(f) * (two ? 2 : 1));
    lv_obj_set_y(b.tray_text, two ? 8 : 14);
}

static bool has_tab(void);
static void tray_refresh(void)
{
    all_look();
    bool on = mix_any();
    tray_lines(false);
    const bool busy = b.note_until != 0 || b.bin;           /* a message needs the room */
    lv_obj_set_hidden(b.mix_btn[1], !on || b.note_until != 0);
    lv_obj_set_hidden(b.everything, busy);
    lv_obj_set_hidden(b.mix_btn[2], busy);
    lv_obj_set_state(b.mix_btn[2], LV_STATE_DISABLED, !b.npicks);
    /* ALL / none: lit while everything is on the mix, and what is tapped is taken out of it */
    const bool every = all_on();
    lv_obj_set_state(b.everything, LV_STATE_CHECKED, every);
    lv_obj_set_style_text_color(b.everything_l, every ? lv_color_hex(0x1F1608) : C_AMBER, 0);
    lv_obj_set_x(b.tray_text, busy ? 16 : 212);
    lv_obj_set_width(b.tray_text, UI_MORE + (busy ? 510 : on ? 320 : 450));
    if (b.note_until) return;
    if (b.bin) {                    /* artists, albums and the like aren't deleted whole: their songs are, inside */
        const bool inside = b.cas && !lv_obj_is_hidden(b.cas);
        ui_label(b.tray_text, inside || has_tab() ? "Tap a  " LV_SYMBOL_TRASH "  to delete" : "Open one: each song in it has a  " LV_SYMBOL_TRASH);
        return;
    }
    char t[160];
    /* "MIX:  everything, without Bjork", "MIX:  all of Pop, Dial Tones + 3 songs, without 2 songs" */
    /* names, not numbers: nobody counts what is on it */
    const uint32_t songs = mix_songs(), gives = mix_gives();
    size_t l;
    if (gives == 1 && b.npicks && b.picks[0].by == PICK_ALL && !b.picks[0].except) l = (size_t)snprintf(t, sizeof t, "MIX:  everything");
    else if (gives == 1 && b.npicks && b.picks[0].by == PICK_SERVER && !b.picks[0].except) l = (size_t)snprintf(t, sizeof t, "MIX:  the music server");
    else if (songs == gives) l = (size_t)snprintf(t, sizeof t, "MIX:  your songs");
    else {
        l = (size_t)snprintf(t, sizeof t, "MIX:  all of ");
        bool more = false;
        for (uint32_t k = 0; k < b.npicks && l < sizeof t - 48; k++) {
            if (single(&b.picks[k]) || b.picks[k].except) continue;
            l += (size_t)snprintf(t + l, sizeof t - 48 - l, "%s%.20s", more ? ", " : "", pick_says(&b.picks[k]));
            more = true;
        }
        if (l > sizeof t - 49) l = sizeof t - 49;
        if (songs) l += (size_t)snprintf(t + l, 24, " + songs");
    }
    bool out = false, less = false;
    for (uint32_t k = 0; k < b.npicks && l < sizeof t - 26; k++) {
        if (!b.picks[k].except) continue;
        if (single(&b.picks[k])) { out = true; continue; }
        l += (size_t)snprintf(t + l, sizeof t - 26 - l, "%s%.20s", less ? ", " : ", without ", b.picks[k].text ? b.picks[k].text : "no name");
        if (l > sizeof t - 27) l = sizeof t - 27;
        less = true;
    }
    if (out && l < sizeof t - 24) snprintf(t + l, 24, "%ssome songs", less ? ", " : ", without ");
    tray_lines(on && strlen(t) > 19);
    ui_label(b.tray_text, on ? t : "MIX:  tap  " LV_SYMBOL_PLUS "  on what goes on it");
}

static void send_list(td_event_id_t ev, const uint32_t *ids, uint32_t n, uint32_t first, bool shuffle)
{
    td_list_req_t r = { .ids = malloc((n ? n : 1) * sizeof *ids), .n = n, .first = first, .shuffle = shuffle };
    if (!r.ids) return;
    if (n) memcpy(r.ids, ids, n * sizeof *ids);
    /* a tape of the card is played by its name: what it has when a song is needed, also after it was changed */
    if (ev == TD_EVT_UI_PLAY_LIST && ids == b.cas_ids && b.cas_tape[0]) snprintf(r.tape, sizeof r.tape, "%s", b.cas_tape);
    if (!n || td_post(ev, &r, sizeof r) != ESP_OK) free(r.ids);      /* else the receiver owns it */
}
/* The mix plays as the view that was looked at last has it: albums in the order of their tracks, an artist's albums one after another,
 * one genre to its end before the next. The tapes have no order of songs: with them it stays as it was */
static int s_mix_by = LIB_BY_ARTIST;
static int mix_order(void)
{
    static const int by[NTABS] = { LIB_BY_ARTIST, LIB_BY_ALBUM, LIB_BY_GENRE, LIB_BY_SONG, LIB_BY_SONG, LIB_BY_ORIGIN, -1 };
    if (by[b.view] >= 0) s_mix_by = by[b.view];
    return s_mix_by;
}
/* the mix goes as its picks: nobody lists its songs */
static void send_mix(td_event_id_t ev, bool shuffle)
{
    td_list_req_t r = { .first = LIB_NONE, .shuffle = shuffle, .mix = true };
    if (b.npicks && !(r.picks = picks_in_order(b.picks, b.npicks, mix_order()))) return;
    r.npicks = b.npicks;
    if ((!r.npicks && ev != TD_EVT_UI_MIX) || td_post(ev, &r, sizeof r) != ESP_OK) pick_free(r.picks, r.npicks);
}
/* if it is what plays, that changes too */
static void mix_changed(void) { send_mix(TD_EVT_UI_MIX, false); }

static void mix_drop(uint32_t k)
{
    pick_drop(&b.picks[k]);
    memmove(&b.picks[k], &b.picks[k + 1], (b.npicks - k - 1) * sizeof *b.picks);
    b.npicks--;
}
static void mix_said(void)
{
    if (!mix_gives()) mix_clear();                          /* nothing is put on it: nothing to take out of, either */
    mix_changed();
    b.note_until = 0;
    tray_refresh();
}

/* All of an artist or of a genre goes on the mix as that, not as its songs of today: whatever it has when it plays. Again: off. in: all
 * of it is on the mix now. If it is there with something wider, such as everything, it is taken out of that; again, and it is back. */
static void mix_toggle_all(pick_by_t by, const char *name, bool in)
{
    uint32_t k = 0;
    while (k < b.npicks && !(b.picks[k].by == by && called(&b.picks[k], name))) k++;
    if (k < b.npicks) mix_drop(k);                          /* it was put on, or taken out: neither any more */
    else {
        pick_t *p = mix_room();
        if (!p || !pick_named(p, by, name, NULL)) return;
        p->except = in;
        b.npicks++;
    }
    mix_said();
}

/* One more on the mix, from somebody who isn't looking at the library (a request by voice): all of an artist, an album or a tape as
 * that, or one song. What is on it already stays as it is */
void ui_browse_mix_add(pick_by_t by, const char *name, uint32_t song)
{
    if (!b.scr) return;
    if (song != LIB_NONE) { if (!mix_add(song)) return; }
    else {
        for (uint32_t k = 0; k < b.npicks; k++) if (b.picks[k].by == by && !b.picks[k].except && called(&b.picks[k], name)) return;
        pick_t *p = mix_room();
        if (!p || !pick_named(p, by, name, NULL)) return;
        b.npicks++;
    }
    mix_said();
}

static void mix_toggle(const uint32_t *ids, uint32_t n)
{
    const bool all = mix_state(ids, n) == 2;
    /* what was said of just these songs, to put them on or to take them out, goes first */
    uint32_t w = 0;
    for (uint32_t k = 0; k < b.npicks; k++) {
        bool goes = false;
        for (uint32_t i = 0; single(&b.picks[k]) && b.picks[k].except != all && i < n && !goes; i++) goes = pick_takes(&b.picks[k], ids[i]);
        if (goes) pick_drop(&b.picks[k]); else b.picks[w++] = b.picks[k];
    }
    b.npicks = w;
    if (all) {
        for (uint32_t i = 0; i < n; i++) if (mix_one(ids[i])) b.in_mix[ids[i] / 8] &= (uint8_t)~(1u << (ids[i] % 8));
        for (uint32_t i = 0; i < n; i++) {                  /* still there, with all of its artist or with everything: out of that */
            pick_t *p = mix_has(ids[i]) ? mix_room() : NULL;
            if (!p || !pick_song(p, ids[i])) continue;
            p->except = true;
            b.npicks++;
        }
    } else {
        bool held = false;
        for (uint32_t i = 0; i < n; i++) {
            if (mix_has(ids[i])) continue;
            mix_add(ids[i]);
            held |= !mix_has(ids[i]);                       /* its artist or genre was taken out */
        }
        if (held) ui_browse_note("Its artist or genre was taken off your mix: put that back first");
    }
    mix_said();
}

/* ---- what is on the shelf ------------------------------------------------------------------ */
/* ---- the items the rack shows: a window over their view --------------------------------------
 * ARTISTS, ALBUMS, GENRES, SONGS and ORIGINS are not listed anywhere. The rack asks for item i, counted from where the view was entered
 * (base: the start, a letter, or where it was before the library changed), and this holds as many as it was opened for: those of the
 * sides that are drawn. An item beside the window is read from the view, forwards or backwards, and one at the other end is dropped.
 * How many there are nobody knows until an end is reached. */
#define SHOWN 40                                 /* songs of an item that a row looks at */
#define NO_FACE INT32_MIN
typedef struct { pick_row_t r; uint32_t *ids, nids; } item_t;
static struct {
    pick_rows_t *v;
    lib_by_t by;
    item_t  *it;
    uint32_t cap, n;                             /* room for so many; so many are held, from w0 on */
    int32_t  w0, base, lo, hi;                   /* lo, hi: nothing is before lo, nothing from hi on, once that is known */
    bool     lo_known, hi_known, keep, moved;    /* moved: the items have other numbers than when the sides were filled */
    lib_at_t anchor;                             /* where item `base` begins */
} w;

static bool lazy(void) { return w.v && !b.drilled && b.view != TAB_TAPES; }
static void win_empty(void)
{
    for (uint32_t i = 0; i < w.n; i++) free(w.it[i].ids);
    w.n = 0;
    w.w0 = w.base;
    w.lo_known = w.hi_known = false;
}
static void win_close(void)
{
    win_empty();
    pick_rows_free(w.v);
    free(w.it);
    w.v = NULL;
    w.it = NULL;
}
static item_t *item(int32_t i)
{
    pick_row_t r;
    if (!w.v || (w.lo_known && i < w.lo) || (w.hi_known && i >= w.hi)) return NULL;
    while (i >= w.w0 + (int32_t)w.n) {                       /* further on */
        pick_rows_seek(w.v, w.n ? w.it[w.n - 1].r.end : w.anchor);
        if (!pick_rows_next(w.v, &r)) { w.hi = w.w0 + (int32_t)w.n; w.hi_known = true; return NULL; }
        if (w.n == w.cap) { free(w.it[0].ids); memmove(w.it, w.it + 1, (w.cap - 1) * sizeof *w.it); w.n--; w.w0++; }
        w.it[w.n++] = (item_t){ .r = r };
    }
    while (i < w.w0) {                                       /* further back */
        pick_rows_seek(w.v, w.n ? w.it[0].r.at : w.anchor);
        if (!pick_rows_prev(w.v, &r)) {
            /* the first of all: it goes to the top of its side, and the others move up with it */
            const int32_t d = w.w0 - (w.w0 >= 0 ? w.w0 / ROWS : -((-w.w0 + ROWS - 1) / ROWS)) * ROWS;
            w.w0 -= d; w.base -= d; w.hi -= d;
            w.lo = w.w0;
            w.lo_known = true;
            w.moved |= d != 0;
            return d ? item(i) : NULL;
        }
        if (w.n == w.cap) free(w.it[--w.n].ids);
        memmove(w.it + 1, w.it, w.n * sizeof *w.it);
        w.it[0] = (item_t){ .r = r };
        w.n++;
        w.w0--;
    }
    return &w.it[i - w.w0];
}
/* cap: as many items as are drawn at once. keep: the item that faces us stays where it is, if it is still there */
static void win_open(lib_by_t by, const pick_t *filter, uint32_t nfilter, uint32_t cap, bool keep, int32_t at)
{
    const item_t *it = keep && w.v && w.by == by ? item(at) : NULL;
    const uint32_t song = it ? it->r.song : LIB_NONE;
    win_close();
    w.by = by;
    w.cap = cap;
    w.it = calloc(cap, sizeof *w.it);
    if (!w.it || !(w.v = pick_rows(by, filter, nfilter))) { free(w.it); w.it = NULL; return; }
    const bool there = song != LIB_NONE && pick_rows_song(w.v, song);
    if (!there) pick_rows_letter(w.v, 0);
    w.anchor = pick_rows_tell(w.v);
    w.base = there ? at : 0;
    win_empty();
    if (!there) { w.lo = 0; w.lo_known = true; }
}
static void win_letter(char c)
{
    if (!w.v) return;
    pick_rows_letter(w.v, c);
    w.anchor = pick_rows_tell(w.v);
    w.base = 0;
    win_empty();
    if (!c) { w.lo = 0; w.lo_known = true; }
}

static const lib_shelf_t *shelf(void) { return b.drilled ? &b.sub : &b.shelf; }
static bool singles(void) { return b.view != TAB_TAPES && (shelf()->by == LIB_BY_SONG || shelf()->by == LIB_BY_PLAYS); }      /* each item is a song */
static uint32_t n_items(void) { return b.view == TAB_TAPES ? b.nlists + b.nserved : shelf()->ng; }      /* not of a view: see there() */
static bool there(int32_t i) { return lazy() ? item(i) != NULL : i >= 0 && (uint32_t)i < n_items(); }
static bool any(void) { return lazy() ? item(w.n ? w.w0 : w.base) || item(w.base - 1) : n_items() != 0; }
/* the songs of an item a row looks at (SHOWN at most of a view's), and how many it has */
static const uint32_t *item_shown(int32_t i, uint32_t *n, uint32_t *songs)
{
    if (!lazy()) { const uint32_t *ids = library_shelf_songs(shelf(), (uint32_t)i, n); *songs = *n; return ids; }
    item_t *it = item(i);
    if (!it->ids && (it->ids = malloc((it->r.n < SHOWN ? it->r.n : SHOWN) * sizeof *it->ids))) it->nids = pick_rows_songs(w.v, &it->r, it->ids, SHOWN);
    *songs = it->r.n;
    *n = it->ids && it->nids ? it->nids : 1;
    return it->ids && it->nids ? it->ids : &it->r.song;
}
/* all of them. mine: free them */
static uint32_t *item_all(int32_t i, uint32_t *n, bool *mine)
{
    *mine = lazy();
    if (!*mine) return (uint32_t *)(uintptr_t)library_shelf_songs(shelf(), (uint32_t)i, n);
    item_t *it = item(i);
    uint32_t *ids = it ? malloc(it->r.n * sizeof *ids) : NULL;
    *n = ids ? pick_rows_songs(w.v, &it->r, ids, it->r.n) : 0;
    if (!*n) { free(ids); return NULL; }
    return ids;
}
static const char *item_name(int32_t i, char *out)
{
    if (!lazy()) return library_shelf_name(shelf(), (uint32_t)i, out);
    const item_t *it = item(i);
    return it ? library_item_name(w.by, it->r.song, out) : "";
}
static bool served_tape(uint32_t i) { return b.view == TAB_TAPES && i >= b.nlists; }
static int served_ix(uint32_t i) { return b.served_ix ? b.served_ix[i - b.nlists] : (int)(i - b.nlists); }

/* all of them are on another Tape Deck that isn't here now */
static bool out_of_reach(const uint32_t *ids, uint32_t n)
{
    for (uint32_t i = 0; i < n; i++) if (!library_lent(ids[i]) || decks_reach(ids[i])) return false;
    return n != 0;
}
static void fade(lv_obj_t *o, bool pale) { lv_obj_set_style_opa(o, pale ? LV_OPA_50 : LV_OPA_COVER, 0); }

/* 0: all of them are on the card, 1: some, 2: none */
static const char *sign_of(const uint32_t *ids, uint32_t n)         /* some of the server's among them: that one */
{
    const char *s = "";
    for (uint32_t i = 0; i < n; i++) if (library_served(ids[i])) { s = up_sign(ids[i]); if (!library_lent(ids[i])) break; }
    return s;
}
static int served_of(const uint32_t *ids, uint32_t n)
{
    uint32_t k = 0;
    for (uint32_t i = 0; i < n; i++) k += library_served(ids[i]);
    return !k ? 0 : k < n ? 1 : 2;
}

/* sides of the rack: at least six, so a short shelf leaves gaps instead of repeating */
static int32_t n_faces(void)
{
    int32_t n = (int32_t)((n_items() + ROWS - 1) / ROWS);
    return n < 6 ? 6 : n;
}

static int32_t wrap(int32_t v, int32_t n) { v %= n; return v < 0 ? v + n : v; }
static int32_t face_of(int32_t v) { return lazy() ? v : wrap(v, n_faces()); }      /* a view isn't a ring: its sides have the numbers they have */
static int32_t side_of(int32_t i) { return i >= 0 ? i / ROWS : -((-i + ROWS - 1) / ROWS); }

/* It never comes to rest at one of the gaps: that looks as if everything was gone. The nearest side with something on it. */
static int32_t rests(int32_t to)
{
    if (lazy()) {
        if (item(to * ROWS)) return to;
        if (w.hi_known && w.lo_known && w.hi <= w.lo) return side_of(w.base);
        if (w.hi_known && to * ROWS >= w.hi) return side_of(w.hi - 1);
        return w.lo_known && to * ROWS + ROWS - 1 < w.lo ? side_of(w.lo) : to;
    }
    const int32_t faces = n_faces(), at = wrap(to, faces), last = n_items() ? (int32_t)((n_items() - 1) / ROWS) : 0;
    return at <= last ? to : at - last <= faces - at ? to - (at - last) : to + (faces - at);
}

/* Songs and albums can be put on the mix, tapes and songs deleted. An artist or an album is opened to delete from it. */
static bool has_tab(void) { return b.bin ? b.view == TAB_TAPES || singles() : true; }       /* a tape goes on the mix as well, by its name */

static void spine_thumb(spine_t *s)
{
    int r = s->rep == LIB_NONE ? -1 : thumbs_get(s->rep, false, s->px);
    s->waiting = r == 0;
    lv_obj_set_hidden(s->img, r != 1);
    lv_obj_set_hidden(s->letter, r == 1);
    if (r == 1) lv_obj_invalidate(s->img);
}

static void spine_fill(spine_t *s, int32_t at)
{
    const uint32_t i = (uint32_t)at;
    const bool is = there(at);
    lv_obj_set_hidden(s->box, !is);
    s->waiting = false;
    if (!is) return;
    char title[160], sub[160], ini[8];
    const char *name;
    uint32_t n = 0, songs = 0;
    const uint32_t *ids = NULL;
    int in = 0;
    bool now = false;
    s->rep = LIB_NONE;
    int from = 0;
    char tape[64] = "";
    if (served_tape(i)) {
        sv_tape(served_ix(i), tape, sizeof tape);
        name = tape;
        from = 2;
        snprintf(title, sizeof title, "%s", name);
        snprintf(sub, sizeof sub, "On the music server");
        in = mix_named(PICK_SERVER_TAPE, tape) ? 2 : 0;
    } else if (b.view == TAB_TAPES) {
        name = b.lists[i].name;
        in = !b.bin && mix_named(PICK_TAPE, name) ? 2 : 0;
        const char *label = playlist_title(name);
        snprintf(title, sizeof title, "%s", label);
        if (label != name) snprintf(sub, sizeof sub, "%.*s", (int)(label - name - 1), name);       /* "Tape 07" */
        else snprintf(sub, sizeof sub, "%s", !strstr(name, "Tape ") ? "Your mix" : "Recorded");
        name = label;
    } else {
        const lib_shelf_t *sh = shelf();
        ids = item_shown(at, &n, &songs);
        name = item_name(at, LIB_ROOM);
        s->rep = ids[0];
        for (uint32_t k = 1; k < n && k < 40 && !*library_text(s->rep, LIB_ALBUM); k++) s->rep = ids[k];
        static const char *const none[] = { "Unknown Artist", "Loose songs", "No genre", "Untitled" };
        now = singles() && ids[0] == b.playing_id;
        snprintf(title, sizeof title, "%s%s", now ? LV_SYMBOL_PLAY " " : "", *name ? name : none[sh->by]);
        if (singles() || sh->by == LIB_BY_ALBUM) {
            const char *ar = library_text(ids[0], LIB_ARTIST);
            bool mixed = library_text(ids[n - 1], LIB_ARTIST) != ar || library_text(ids[n / 2], LIB_ARTIST) != ar;
            snprintf(sub, sizeof sub, "%s", mixed ? "Various artists" : ar);
            lib_track_t t;
            if (sh->by == LIB_BY_PLAYS && library_get(ids[0], &t)) snprintf(sub, sizeof sub, "%u play%s  •  %s", (unsigned)t.plays, t.plays == 1 ? "" : "s", ar);
        } else {
            snprintf(sub, sizeof sub, "%u song%s", (unsigned)songs, songs == 1 ? "" : "s");
        }
        char whole[LIB_TITLE_MAX];
        if (!b.drilled && (b.view == TAB_ARTISTS || b.view == TAB_GENRES)) in = named_state(b.view == TAB_ARTISTS ? PICK_ARTIST : PICK_GENRE, item_name(at, whole));
        else in = mix_state(ids, n);
        from = served_of(ids, n);
    }
    if (from) {
        char t[sizeof sub];
        snprintf(t, sizeof t, "%s%.140s", ids ? sign_of(ids, n) : LV_SYMBOL_WIFI "  ", sub);
        memcpy(sub, t, sizeof sub);
    }
    lv_obj_set_style_bg_color(s->box, from == 2 ? C_SERVED : C_PAPER, 0);
    const bool far = ids && out_of_reach(ids, n);
    fade(s->title, far);
    fade(s->sub, far);
    fade(s->img, far);
    initial(ini, name);
    lv_color_t c = tape_color(name);
    ui_label(s->title, title);
    ui_label(s->sub, sub);
    ui_label(s->letter, ini);
    lv_obj_set_style_text_color(s->title, now ? lv_color_hex(0xB3231D) : C_INK, 0);
    lv_obj_set_style_bg_color(s->stripe, c, 0);
    lv_obj_set_style_bg_color(s->letter, c, 0);
    const bool song = singles();
    lv_obj_set_hidden(s->info, !song);
    lv_obj_set_width(s->title, FACE_W - 12 - 58 - TAB_W - 4 - (song ? INFO_W : 0));
    lv_obj_set_hidden(s->tab, !has_tab() || (b.bin && from == 2));      /* the server's aren't ours to delete */
    tab_look(s->tab, in);
    lv_obj_set_x(s->box, in ? 10 : 4);                       /* pulled out of the rack a little */
    spine_thumb(s);
}

static void turn_cb(void *var, int32_t v);
/* puts the sides of the rack where b.pos says; fills a side when it comes round */
static void rack_place(void)
{
    int32_t base = (int32_t)floorf(b.pos), faces = n_faces();
    for (int32_t j = -1; j < NFACE - 1; j++) {
        face_t *f = &b.f[wrap(base + j, NFACE)];
        float th = ((float)(base + j) - b.pos) * PITCH, c = cosf(th);
        int32_t w = (int32_t)lroundf(FACE_W * c);
        bool seen = w > 6 && th > -1.6f && th < 1.6f;
        lv_obj_set_hidden(f->box, !seen);
        if (!seen) { f->face = NO_FACE; continue; }
        int32_t face = lazy() ? base + j : wrap(base + j, faces);
        if (f->face != face) {
            f->face = face;
            tapes_read();                                   /* the tapes on the mix once for the rows of this side */
            for (uint32_t r = 0; r < ROWS; r++) spine_fill(&f->s[r], face * ROWS + (int32_t)r);
            tapes_done();
        }
        lv_obj_set_pos(f->box, MIDDLE + (int32_t)lroundf(FACE_R * sinf(th)) - w / 2, 0);
        lv_obj_set_width(f->box, w);
        lv_obj_set_style_bg_opa(f->shade, (lv_opa_t)(190 * (1 - c)), 0);
    }
    if (w.moved) {                                          /* once more, by their new numbers */
        w.moved = false;
        for (int i = 0; i < NFACE; i++) b.f[i].face = NO_FACE;
        if (!b.down && !lv_anim_get(&b.pos, turn_cb)) b.pos = (float)rests((int32_t)lroundf(b.pos));      /* the side in front may be empty now */
        rack_place();
    }
}

static void rack_refill(void)
{
    for (int i = 0; i < NFACE; i++) b.f[i].face = NO_FACE;
    rack_place();
    bool none = !any();
    lv_obj_set_hidden(b.empty, !none);
    if (none && library_shown() == LIB_SERVER) ui_label(b.empty, sv_state(SV_LIBRARY) == SV_BUSY ? "The server's songs are on their way..." : b.view == TAB_TAPES ? "The music server has no playlists." : "Nothing has come from the music server.\nMUSIC SERVERS under RADIO shows how it goes.");
    else if (none && b.filtering) ui_label(b.empty, "Nothing here has that.\nTap the filter at the top to see everything again.");
    else if (none) ui_label(b.empty, b.view == TAB_TAPES ? "No tapes yet.\nRecording makes one, and so does saving a mix."
        : b.view == TAB_PLAYS && library_count() ? "Nothing has been played yet.\nA song counts after 30 seconds."
        : "No songs yet.\nPress REC, connect your phone to \"Tape Deck\" and play something,\n"
          "or copy music to TapeDeck/Library on the SD card from a computer.");
    lv_obj_set_hidden(b.letters, b.view == TAB_TAPES || b.view == TAB_PLAYS || b.view == TAB_ORIGINS || b.drilled || none);
}

static void turn_cb(void *var, int32_t v)
{
    (void)var;
    b.pos = (float)v / 256.0f;
    rack_place();
}

static void turn_done(lv_anim_t *a)
{
    (void)a;
    b.pos = (float)face_of((int32_t)lroundf(b.pos));
    rack_place();
}

/* turns the rack until side `to` faces us */
static void turn_to(int32_t to)
{
    to = rests(to);
    float d = fabsf((float)to - b.pos);
    lv_anim_delete(&b.pos, turn_cb);
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, &b.pos);
    lv_anim_set_exec_cb(&a, turn_cb);
    lv_anim_set_values(&a, (int32_t)(b.pos * 256), to * 256);
    lv_anim_set_duration(&a, (uint32_t)(260 + 130 * (d > 8 ? 8 : d)));
    lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
    lv_anim_set_completed_cb(&a, turn_done);
    lv_anim_start(&a);
}

/* far away: skip most of the way and turn in the last two sides */
static void spin_to_item(uint32_t i)
{
    int32_t face = (int32_t)(i / ROWS), at = (int32_t)lroundf(b.pos);
    if (face == at) { turn_to(face); return; }
    if (face > at + 2) b.pos = (float)(face - 2);
    else if (face < at - 2) b.pos = (float)(face + 2);
    turn_to(face);
}

/* The songs that have what every blank of the filter says, as they come from its view. malloc'd; returns how many */
static uint32_t filter_ids(uint32_t **out)
{
    uint32_t *ids = NULL, n = 0, cap = 0, id;
    pick_view_t *v = b.nfilter ? pick_view(&b.filter[0], false) : NULL;
    while (v && pick_view_next(v, &id)) {
        bool all = true;
        for (uint32_t k = 1; k < b.nfilter && all; k++) all = pick_takes(&b.filter[k], id);
        if (!all) continue;
        if (n == cap) { uint32_t *t = realloc(ids, (cap = cap ? cap * 2 : 256) * sizeof *t); if (!t) break; ids = t; }
        ids[n++] = id;
    }
    pick_view_free(v);
    *out = ids;
    return n;
}

/* What the lists show, as one pick: everything, the server's, or what the filter takes. p: zeroed */
static bool shown_pick(pick_t *p)
{
    if (!b.filtering) return pick_named(p, library_shown() == LIB_SERVER ? PICK_SERVER : PICK_ALL, NULL, NULL);
    if (b.nfilter == 1) {                                   /* the filter itself, which takes what it takes when it plays */
        pick_t *c = pick_copy(b.filter, 1);
        if (!c) return false;
        *p = *c;
        free(c);
        return true;
    }
    p->by = PICK_SONGS;                                     /* several blanks: a song has to have them all, which no one pick says. Its songs of now */
    return (p->n = filter_ids(&p->ids)) != 0;
}
/* a song of a view: it plays, and on through what the lists show */
static void play_shown(uint32_t first)
{
    td_list_req_t r = { .first = first };
    pick_t *p = calloc(1, sizeof *p);
    if (!p || !shown_pick(p)) { free(p); return; }
    r.picks = p;
    r.npicks = 1;
    if (td_post(TD_EVT_UI_PLAY_LIST, &r, sizeof r) != ESP_OK) pick_free(p, 1);
}

static void shelf_build(void)
{
    static const lib_by_t by[] = { LIB_BY_ARTIST, LIB_BY_ALBUM, LIB_BY_GENRE, LIB_BY_SONG, LIB_BY_PLAYS, LIB_BY_ORIGIN };
    b.dirty = false;
    const bool keep = w.keep;
    w.keep = false;
    if (b.view == TAB_TAPES || b.view == TAB_PLAYS) win_close();
    if (b.view == TAB_TAPES) {
        free(b.lists);
        b.lists = NULL;
        b.nlists = library_shown() & LIB_CARD ? playlist_list(TD_TAPE_DIR, &b.lists) : 0;
        b.nserved = library_shown() & LIB_SERVER ? (uint32_t)sv_tape_count() : 0;
        free(b.served_ix);
        b.served_ix = NULL;
        if (b.filtering) {                                  /* tapes have a name and nothing else: those whose name has the words */
            char words[2 * SEARCH_WORDS + 2] = "";            /* what was asked of titles, and of anything */
            for (uint32_t k = 0; k < b.nfilter; k++)
                if (b.filter[k].by == PICK_TITLE || b.filter[k].by == PICK_ANY) snprintf(words + strlen(words), sizeof words - strlen(words), "%s ", b.filter[k].text);
            uint32_t w = 0;
            for (uint32_t i = 0; i < b.nlists; i++) if (search_same(playlist_title(b.lists[i].name), words)) b.lists[w++] = b.lists[i];
            b.nlists = w;
            if (b.nserved && (b.served_ix = malloc(b.nserved * sizeof *b.served_ix))) {
                char name[64];
                w = 0;
                for (uint32_t i = 0; i < b.nserved; i++) if (sv_tape((int)i, name, sizeof name) && search_same(name, words)) b.served_ix[w++] = (int)i;
                b.nserved = w;
            } else b.nserved = 0;
        }
        return;
    }
    library_shelf_free(&b.shelf);
    if (b.view != TAB_PLAYS) {                               /* not listed: a view that the rack goes through, with the filter if one is on */
        memset(&b.shelf, 0, sizeof b.shelf);
        b.shelf.by = by[b.view];
        win_open(by[b.view], b.filter, b.filtering ? b.nfilter : 0, NFACE * ROWS, keep, (int32_t)lroundf(b.pos) * ROWS);
        b.built_for = library_count();
        return;
    }
    if (b.filtering) {                                      /* the songs the filter takes, as they come from its view; sorted onto this shelf */
        uint32_t *ids = NULL;
        const uint32_t n = filter_ids(&ids);
        memset(&b.shelf, 0, sizeof b.shelf);
        b.shelf.by = by[b.view];
        if (n) library_shelf(by[b.view], ids, n, &b.shelf);
        free(ids);
        b.built_for = library_count();
        return;
    }
    library_shelf_shown(by[b.view], &b.shelf);
    b.built_for = library_count();
}

static void top_look(void) { }                           /* the top left is DECK: a case and a shelf inside another have their own way back */

/* ADD ALL: the albums of an artist or a genre, at once */
static void all_look(void)
{
    if (!b.all) return;
    lv_obj_set_hidden(b.all, !b.drilled || b.bin);
    if (b.drilled) ui_label(b.all_l, mix_state(b.sub.ids, b.sub.n) == 2 ? LV_SYMBOL_OK "  IN YOUR MIX" : LV_SYMBOL_PLUS "  ADD ALL");
}

static void back_refresh(const char *name)
{
    top_look();
    all_look();
    lv_obj_set_hidden(b.back, !b.drilled);
    if (!b.drilled) return;
    char t[150];
    snprintf(t, sizeof t, LV_SYMBOL_LEFT "  %s", name);
    ui_label(b.back_l, t);
}

/* ---- an open case --------------------------------------------------------------------------- */
static void case_rows(void)
{
    int32_t y = lv_obj_get_scroll_y(b.cas_list);
    uint32_t first = y > 0 ? (uint32_t)(y / CASE_RH) * 2 : 0;
    b.cas_first = first;
    b.cas_drawn = true;
    tapes_read();
    for (uint32_t k = 0; k < CASE_ROWS; k++) {
        case_row_t *r = &b.cr[k];
        r->i = first + k;
        bool there = r->i < b.cas_n;
        lv_obj_set_hidden(r->row, !there);
        if (!there) continue;
        lv_obj_set_pos(r->row, r->i & 1 ? CASE_W - CASE_CW : 0, (int32_t)(r->i / 2 * CASE_RH));
        uint32_t id = b.cas_ids[r->i];
        lib_track_t t;
        if (!library_get(id, &t)) { ui_label(r->title, "(gone)"); ui_label(r->dur, ""); lv_obj_set_style_bg_color(r->row, C_PAPER, 0); lv_obj_set_hidden(r->info, true); continue; }
        lv_obj_set_hidden(r->info, false);
        char no[8], d[16], title[170];
        snprintf(no, sizeof no, "%u", (unsigned)(r->i + 1));
        snprintf(title, sizeof title, "%s%s", t.title, t.partial ? "  (partial)" : "");
        ui_clock(d, sizeof d, t.duration_ms + 500);
        bool now = id == b.playing_id;
        char line[sizeof d + sizeof t.artist + 24];
        snprintf(line, sizeof line, "%s%s%s%s", up_sign(id), d, b.cas_mixed ? "  ·  " : "", b.cas_mixed ? t.artist : "");
        ui_label(r->no, now ? LV_SYMBOL_PLAY : no);
        ui_label(r->title, title);
        ui_label(r->dur, line);
        lv_obj_set_style_bg_color(r->row, t.served ? C_SERVED : C_PAPER, 0);
        fade(r->title, out_of_reach(&id, 1));
        fade(r->dur, out_of_reach(&id, 1));
        lv_obj_set_hidden(r->tab, b.bin && t.served);
        lv_obj_set_style_text_color(r->title, now ? lv_color_hex(0xB3231D) : C_INK, 0);
        bool in = mix_has(id);
        tab_look(r->tab, in ? 2 : 0);
    }
    ui_label(b.cas_add_l, mix_state(b.cas_ids, b.cas_n) == 2 ? LV_SYMBOL_OK "  IN YOUR MIX" : LV_SYMBOL_PLUS "  ADD TO MIX");
    tapes_done();
}

static void case_cover(void)
{
    int r = b.cas_n ? thumbs_get(b.cas_ids[0], true, b.cas_px) : -1;
    b.cas_waiting = r == 0;
    lv_obj_set_hidden(b.cas_img, r != 1);
    lv_obj_set_hidden(b.cas_letter, r == 1);
    if (r == 1) lv_obj_invalidate(b.cas_img);
}

static bool on_server(void)                 /* any song of the open case */
{
    for (uint32_t i = 0; i < b.cas_n; i++) if (library_served(b.cas_ids[i]) && !library_lent(b.cas_ids[i])) return true;
    return false;
}

/* the button that copies what is on the server to the card */
static void case_get(void)
{
    const bool can = (b.cas_what.id[0] || b.cas_what.name[0]) && (b.cas_away || on_server());
    lv_obj_set_hidden(b.cas_get, !can);
    lv_obj_set_width(b.cas_title, CASE_W - (can ? 224 : 84));
    lv_obj_set_width(b.cas_sub, CASE_W - (can ? 224 : 84));
    if (!can) return;
    const get_state_t g = sv_get_state(&b.cas_what, NULL);
    get_info_t i;
    char t[40] = LV_SYMBOL_DOWNLOAD "  DOWNLOAD";
    sv_get_info(&i);
    if (g == GET_WAITING) snprintf(t, sizeof t, "WAITING");
    else if (g == GET_RUNNING) snprintf(t, sizeof t, LV_SYMBOL_DOWNLOAD "  %u OF %u", i.no, i.of);
    else if (g == GET_DONE && b.cas_what.id[0]) snprintf(t, sizeof t, LV_SYMBOL_OK "  ON THE CARD");
    else if (g == GET_FAILED) snprintf(t, sizeof t, LV_SYMBOL_REFRESH "  AGAIN");
    ui_label(b.cas_get_l, t);
}

static void on_case_get(lv_event_t *e)
{
    (void)e;
    const get_state_t g = sv_get_state(&b.cas_what, NULL);
    if (!sv_connected()) ui_browse_note("Connect to the music server first: RADIO, MUSIC SERVERS");
    else if (g == GET_WAITING || g == GET_RUNNING) ui_browse_note("Under way. RADIO, MUSIC SERVERS can stop it");
    else if (!sv_get(&b.cas_what, NULL)) ui_browse_note("Too much is waiting to be copied already");
    case_get();
}

static void case_count(void)
{
    char s[240], away[60] = "", other[60] = "";
    if (b.cas_away) snprintf(away, sizeof away, sv_connected() && sv_state(SV_LIBRARY) == SV_FINE ? "  ·  %u not on this server" : "  ·  %u more on a server", (unsigned)b.cas_away);
    if (b.cas_else) snprintf(other, sizeof other, "  ·  %u on another Tape Deck", (unsigned)b.cas_else);
    snprintf(s, sizeof s, "%s%s%s%u song%s%s%s", sign_of(b.cas_ids, b.cas_n), b.cas_from, b.cas_from[0] ? "  ·  " : "", (unsigned)b.cas_n, b.cas_n == 1 ? "" : "s", away, other);
    ui_label(b.cas_sub, s);
    case_get();
    lv_obj_set_height(b.cas_space, (int32_t)((b.cas_n + 1) / 2 * CASE_RH));
}

static void case_open(const uint32_t *ids, uint32_t n, const char *title, const char *sub)
{
    uint32_t *t = malloc((n ? n : 1) * sizeof *t);
    if (!t) return;
    uint32_t k = 0;
    for (uint32_t i = 0; i < n; i++) if (library_has(ids[i])) t[k++] = ids[i];      /* the shelf may be from before one was deleted */
    free(b.cas_ids);
    b.cas_ids = t;
    b.cas_n = k;
    b.cas_tape[0] = 0;                                      /* open_item says so if it is one */
    b.cas_mixed = false;
    for (uint32_t i = 1; i < k && !b.cas_mixed; i++) b.cas_mixed = strcmp(library_text(t[i], LIB_ARTIST), library_text(t[0], LIB_ARTIST)) != 0;
    b.cas_away = b.cas_else = 0;
    memset(&b.cas_what, 0, sizeof b.cas_what);
    lv_obj_set_hidden(b.cas_pen, true);
    char ini[8];
    initial(ini, title);
    ui_label(b.cas_title, title);
    snprintf(b.cas_from, sizeof b.cas_from, "%s", sub);
    case_count();
    ui_label(b.cas_letter, ini);
    lv_obj_set_style_bg_color(b.cas_letter, tape_color(title), 0);
    lv_obj_set_hidden(b.cas, false);
    if (b.bin) tray_refresh();          /* the hint says where the bins are */
    lv_obj_update_layout(b.cas);
    lv_obj_scroll_to_y(b.cas_list, 0, LV_ANIM_OFF);
    case_rows();
    case_cover();
    top_look();
}

/* how many of its songs are on a server that isn't connected, or no longer has them */
static uint32_t tape_away(const char *name)
{
    char **p;
    const uint32_t n = playlist_served(TD_TAPE_DIR, name, &p);
    uint32_t k = 0;
    for (uint32_t i = 0; i < n; i++) k += library_find(p[i]) == LIB_NONE;
    playlist_paths_free(p, n);
    return k;
}

static void tape_open(const uint32_t *ids, uint32_t n, const char *name)
{
    const char *label = playlist_title(name);
    char no[24] = "", tape[sizeof b.cas_tape];
    if (label != name) snprintf(no, sizeof no, "%.*s", (int)(label - name - 1), name);
    snprintf(tape, sizeof tape, "%s", name);
    case_open(ids, n, label, no);
    memcpy(b.cas_tape, tape, sizeof tape);
    lv_obj_set_hidden(b.cas_pen, false);
    b.cas_away = tape_away(tape);
    b.cas_else = playlist_elsewhere(TD_TAPE_DIR, tape);
    b.cas_what.list = true;                                 /* without an id: a tape of the card */
    memcpy(b.cas_what.name, tape, sizeof tape);
    case_count();
}

/* its songs may be on the card by now */
static void tape_again(void)
{
    if (!b.cas_tape[0] || (!b.cas_away && !b.cas_else && !served_of(b.cas_ids, b.cas_n))) return;
    uint32_t *ids;
    const uint32_t n = playlist_load(TD_TAPE_DIR, b.cas_tape, &ids);
    if (!n) { free(ids); return; }
    if (n != b.cas_n || memcmp(ids, b.cas_ids, n * sizeof *ids)) {
        free(b.cas_ids);
        b.cas_ids = ids;
        b.cas_n = n;
        case_cover();
    } else free(ids);
    b.cas_away = tape_away(b.cas_tape);
    b.cas_else = playlist_elsewhere(TD_TAPE_DIR, b.cas_tape);
    case_count();
}

static void case_close(void);
static void case_open_album(const uint32_t *ids, uint32_t n)
{
    const char *al = library_text(ids[0], LIB_ALBUM), *ar = library_text(ids[0], LIB_ARTIST);
    bool mixed = library_text(ids[n - 1], LIB_ARTIST) != ar || library_text(ids[n / 2], LIB_ARTIST) != ar;
    case_open(ids, n, *al ? al : "Loose songs", mixed ? "Various artists" : ar);
    for (uint32_t i = 0; i < b.cas_n && *al; i++) {
        if (!library_served(b.cas_ids[i]) || library_lent(b.cas_ids[i])) continue;
        char path[LIB_PATH_MAX];
        const char *p = library_path(b.cas_ids[i], path) + sizeof LIB_SERVED - 1;      /* "<album>/<song>" */
        const size_t k = strcspn(p, "/");
        if (k >= sizeof b.cas_what.id || (k == 1 && *p == '-')) break;                      /* it doesn't say which album */
        memcpy(b.cas_what.id, p, k);
        snprintf(b.cas_what.name, sizeof b.cas_what.name, "%s", al);
        snprintf(b.cas_what.artist, sizeof b.cas_what.artist, "%s", ar);
        break;
    }
    case_get();
}

static void on_case_row(lv_event_t *e)
{
    case_row_t *r = lv_event_get_user_data(e);
    if (r->i < b.cas_n) send_list(TD_EVT_UI_PLAY_LIST, b.cas_ids, b.cas_n, b.cas_ids[r->i], false);
}

/* it leaves the screen before it leaves the card */
static void song_deleted(uint32_t id)
{
    if (mix_has(id)) mix_toggle(&id, 1);
    uint32_t k = 0;
    for (uint32_t i = 0; i < b.cas_n; i++) if (b.cas_ids[i] != id) b.cas_ids[k++] = b.cas_ids[i];
    b.dirty = true;
    if (k == b.cas_n) return;
    b.cas_n = k;
    if (lv_obj_is_hidden(b.cas)) return;
    if (!k) { case_close(); return; }
    case_count();
    case_rows();
    case_cover();
}

static void on_case_tab(lv_event_t *e)
{
    case_row_t *r = lv_event_get_user_data(e);
    if (r->i >= b.cas_n) return;
    if (b.bin) { ui_delete_song(b.cas_ids[r->i], song_deleted); return; }        /* its button isn't there for a served one */
    mix_toggle(&b.cas_ids[r->i], 1);
    case_rows();
}

static void on_case_pen(lv_event_t *e) { (void)e; if (b.cas_tape[0]) ui_name_tape(b.cas_tape); }
static void on_row_info(lv_event_t *e)
{
    const case_row_t *r = lv_event_get_user_data(e);
    if (r->i < b.cas_n) ui_details_open(b.cas_ids[r->i]);
}
#ifdef TD_SEND                              /* the iPhone app: a long press on a song hands its file to other apps */
void TD_SEND(uint32_t id);
static void on_held(lv_event_t *e)
{
    const case_row_t *r = lv_event_get_user_data(e);
    if (r->i >= b.cas_n) return;
    lv_indev_wait_release(lv_indev_active());       /* and doesn't play it */
    TD_SEND(b.cas_ids[r->i]);
}
#endif
static void on_case_scroll(lv_event_t *e)
{
    (void)e;
    const int32_t y = lv_obj_get_scroll_y(b.cas_list);
    if (b.cas_drawn && b.cas_first == (y > 0 ? (uint32_t)(y / CASE_RH) * 2 : 0)) return;       /* the same rows: what they showed still holds */
    case_rows();
}
static void on_case_shuffle(lv_event_t *e)          /* in its order: a tap on its first song */
{
    (void)e;
    send_list(TD_EVT_UI_PLAY_LIST, b.cas_ids, b.cas_n, LIB_NONE, true);
}
static void on_case_add(lv_event_t *e) { (void)e; if (b.cas_n) mix_toggle(b.cas_ids, b.cas_n); case_rows(); }

static void case_close(void)
{
    if (lv_obj_is_hidden(b.cas)) return;
    lv_obj_set_hidden(b.cas, true);
    if (b.bin) tray_refresh();          /* the hint says where the bins are */
    top_look();
    b.cas_waiting = false;
    rack_refill();                                          /* the mix may have changed */
}
static void on_case_close(lv_event_t *e) { (void)e; case_close(); }

/* ---- touching the rack ------------------------------------------------------------------------ */
static void open_item(int32_t at)
{
    const uint32_t i = (uint32_t)at;
    uint32_t n;
    if (served_tape(i)) {
        char name[64];
        uint32_t *ids = NULL;
        n = sv_tape(served_ix(i), name, sizeof name) ? sv_tape_songs(served_ix(i), &ids) : 0;
        if (n) { case_open(ids, n, name, "On the music server"); sv_tape_get(served_ix(i), &b.cas_what); case_get(); }
        free(ids);
        return;
    }
    if (b.view == TAB_TAPES) {
        uint32_t *ids;
        n = playlist_load(TD_TAPE_DIR, b.lists[i].name, &ids);
        if (n) tape_open(ids, n, b.lists[i].name);
        else ui_browse_note(!tape_away(b.lists[i].name) ? playlist_elsewhere(TD_TAPE_DIR, b.lists[i].name) ? "Its songs are on another Tape Deck" : "Nothing on this tape is in the library any more" : sv_connected() ? "The music server doesn't have these songs" : "These songs are on a music server: connect to play them");
        free(ids);
        return;
    }
    const lib_shelf_t *sh = shelf();
    bool mine;
    uint32_t *ids = item_all(at, &n, &mine);
    if (!ids) return;
    if (singles()) {                                        /* a single: play on through what is shown */
        if (lazy()) play_shown(ids[0]); else send_list(TD_EVT_UI_PLAY_LIST, sh->ids, sh->n, ids[0], false);
        if (mine) free(ids);
        return;
    }
    if (sh->by == LIB_BY_ALBUM) { case_open_album(ids, n); if (mine) free(ids); return; }
    char whole[LIB_TITLE_MAX];
    const char *name = item_name(at, whole);
    library_shelf_free(&b.sub);
    const bool ok = library_shelf(LIB_BY_ALBUM, ids, n, &b.sub);
    if (mine) free(ids);
    if (!ok) return;
    if (b.sub.ng == 1) { case_open_album(b.sub.ids, b.sub.n); return; }
    b.top_pos = b.pos;
    b.drilled = true;
    b.pos = 0;
    back_refresh(*name ? name : "No genre");
    rack_refill();
}

static void rack_back(void)
{
    lv_anim_delete(&b.pos, turn_cb);
    b.drilled = false;
    b.pos = (float)face_of(rests((int32_t)b.top_pos));
    back_refresh("");
    rack_refill();
}

static void on_back(lv_event_t *e) { (void)e; rack_back(); }
static void on_all(lv_event_t *e) { (void)e; if (b.drilled) { mix_toggle(b.sub.ids, b.sub.n); rack_refill(); } }

static void rack_tap(int32_t x, int32_t y)
{
    int32_t dx = x - MIDDLE, at = (int32_t)lroundf(b.pos);
    if (dx < -FACE_W / 2 || dx > FACE_W / 2) { turn_to(at + (dx < 0 ? -1 : 1)); return; }
    int32_t row = (y - TOWER_Y) / ROW_H;
    if (row < 0 || row >= ROWS) return;
    const int32_t ix = face_of(at) * ROWS + row;
    if (!there(ix)) return;
    const uint32_t i = (uint32_t)ix;
    if (has_tab() && !(b.bin && served_tape(i)) && dx > FACE_W / 2 - TAB_W - 8) {
        if (b.view == TAB_TAPES && b.bin) { ui_delete_tape(b.lists[i].name); return; }
        if (b.view == TAB_TAPES) {                           /* on the mix as that tape: what it has when it plays, in its order. Again: off */
            char tape[64] = "";
            if (served_tape(i)) sv_tape(served_ix(i), tape, sizeof tape);
            mix_toggle_all(served_tape(i) ? PICK_SERVER_TAPE : PICK_TAPE, served_tape(i) ? tape : b.lists[i].name, false);
            rack_refill();
            return;
        }
        uint32_t n, songs;
        const uint32_t *ids = item_shown(ix, &n, &songs);
        if (b.bin && library_served(ids[0])) return;
        if (b.bin) { ui_delete_song(ids[0], song_deleted); return; }
        char name[LIB_TITLE_MAX];
        if (!b.drilled && (b.view == TAB_ARTISTS || b.view == TAB_GENRES)) mix_toggle_all(b.view == TAB_ARTISTS ? PICK_ARTIST : PICK_GENRE, item_name(ix, name), named_state(b.view == TAB_ARTISTS ? PICK_ARTIST : PICK_GENRE, item_name(ix, name)) == 2);
        else { bool mine; uint32_t *all = item_all(ix, &n, &mine); if (all) mix_toggle(all, n); if (mine) free(all); }
        rack_refill();
    } else if (singles() && dx > FACE_W / 2 - TAB_W - 8 - INFO_W && dx <= FACE_W / 2 - TAB_W - 8) {
        uint32_t n, songs;
        ui_details_open(*item_shown(ix, &n, &songs));
    } else {
        open_item(ix);
    }
}

static void on_rack(lv_event_t *e)
{
    lv_event_code_t code = lv_event_get_code(e);
    lv_point_t p;
    lv_indev_get_point(lv_event_get_indev(e), &p);
    if (code == LV_EVENT_PRESSED) {
        b.moved = lv_anim_get(&b.pos, turn_cb) != NULL;     /* a touch on a spinning rack only stops it */
        lv_anim_delete(&b.pos, turn_cb);
        b.x0 = b.x_last = p.x;
        b.pos0 = b.pos;
        b.speed = 0;
        b.t_last = lv_tick_get();
        b.down = true;
    } else if (code == LV_EVENT_PRESSING && b.down) {
        if (!b.moved && LV_ABS(p.x - b.x0) < 12) return;
        if (!b.moved) { b.moved = true; b.x0 = p.x; }       /* no jump when the drag begins */
        b.pos = b.pos0 - (float)(p.x - b.x0) / FACE_DX;
        uint32_t dt = lv_tick_elaps(b.t_last);
        if (dt >= 15) {
            b.speed = 0.6f * b.speed + 0.4f * (float)(b.x_last - p.x) / FACE_DX / (float)dt;     /* sides per ms */
            b.t_last = lv_tick_get();
            b.x_last = p.x;
        }
        rack_place();
    } else if ((code == LV_EVENT_RELEASED || code == LV_EVENT_PRESS_LOST) && b.down) {
        b.down = false;
        if (!b.moved) { if (code == LV_EVENT_RELEASED) rack_tap(p.x, p.y); return; }
        if (lv_tick_elaps(b.t_last) > 100) b.speed = 0;     /* held still before letting go */
        float go = b.speed * 600;                           /* a flick coasts on */
        turn_to((int32_t)lroundf(b.pos + (go > 12 ? 12 : go < -12 ? -12 : go)));
    }
}

/* the turntable's rim: tap or slide along the letters */
static void on_letters(lv_event_t *e)
{
    lv_point_t p;
    lv_area_t a;
    static int last = -1;
    if (lv_event_get_code(e) == LV_EVENT_PRESSED) last = -1;
    lv_indev_get_point(lv_event_get_indev(e), &p);
    lv_obj_get_coords(b.letters, &a);
    int i = (int)((p.x - a.x1 - 8) * 27 / (lv_area_get_width(&a) - 16));
    if (i < 0) i = 0;
    if (i > 26) i = 26;
    if (i == last || !any()) return;
    last = i;
    if (lazy()) {                                           /* the view is entered at the letter: no side has a number that says where */
        lv_anim_delete(&b.pos, turn_cb);
        win_letter(i ? (char)('A' + i - 1) : 0);
        b.pos = (float)rests(0);
        rack_refill();
        return;
    }
    spin_to_item(library_shelf_letter(shelf(), i ? (char)('A' + i - 1) : '#'));
}

static void show_view(int view)
{
    lv_anim_delete(&b.pos, turn_cb);
    case_close();
    b.view = view;
    b.drilled = false;
    b.pos = 0;
    for (int i = 0; i < NTABS; i++) lv_obj_set_state(b.tab[i], LV_STATE_CHECKED, i == view);
    ui_label(b.view_l, s_views[view]);
    lv_obj_set_hidden(b.views, true);
    shelf_build();
    back_refresh("");
    rack_refill();
    if (b.bin) tray_refresh();          /* another list: the bins may be elsewhere */
    const int was = s_mix_by;
    if (b.npicks && mix_order() != was) mix_changed();      /* the mix plays in this view's order from now on */
}


/* ---- the filter: what the lists show only ---- */
/* A funnel, which the symbols of the font don't have: drawn here once, 18 by 18, as how much of each dot is covered. It takes the
 * colour it is given (image_recolor) */
#define FUNNEL 18
static const lv_image_dsc_t *funnel_pic(void)
{
    static uint8_t px[FUNNEL * FUNNEL];
    static lv_image_dsc_t d;
    if (d.data) return &d;
    for (int y = 0; y < FUNNEL; y++) {
        /* a rim, the cone below it down to the neck, then the spout, cut slanted at its end */
        const float half = y < 2 ? 8.5f : y < 10 ? 8.5f - (float)(y - 2) * 0.875f : 1.6f;
        for (int x = 0; x < FUNNEL; x++) {
            const float dx = fabsf((float)x + 0.5f - FUNNEL / 2.0f), in = half - dx + 0.5f;
            const bool cut = y >= 15 && x + 0.5f > FUNNEL / 2.0f + 1.6f - (float)(y - 14) * 1.1f;
            px[y * FUNNEL + x] = cut || in <= 0 ? 0 : in >= 1 ? 255 : (uint8_t)(in * 255);
        }
    }
    d = (lv_image_dsc_t){ .header = { .magic = LV_IMAGE_HEADER_MAGIC, .cf = LV_COLOR_FORMAT_A8, .w = FUNNEL, .h = FUNNEL, .stride = FUNNEL }, .data_size = sizeof px, .data = px };
    return &d;
}

static void filter_look(void)
{
    char t[SEARCH_FIELDS * (SEARCH_WORDS + 16)] = "";      /* Artist: "Orbital" · Album: "Blue" */
    for (uint32_t k = 0; k < b.nfilter && b.filtering; k++)
        for (int i = 0; i < SEARCH_FIELDS; i++)
            if (ui_search_by(i) == (pick_by_t)b.filter[k].by) snprintf(t + strlen(t), sizeof t - strlen(t), "%s%s: \"%s\"", k ? "  \xC2\xB7  " : "", ui_search_name(i), b.filter[k].text);
    lv_obj_set_height(b.filter_l, lv_font_get_line_height(&lv_font_montserrat_14) * (b.filtering ? 2 : 1));
    ui_label(b.filter_l, b.filtering ? t : "FILTER");
    lv_obj_set_style_image_recolor(b.funnel, b.filtering ? lv_color_hex(0x1F1608) : C_AMBER, 0);
    lv_obj_set_style_bg_color(b.filter_btn, b.filtering ? C_AMBER : C_FACE, 0);              /* the other way round while it is on */
    lv_obj_set_style_text_color(b.filter_l, b.filtering ? lv_color_hex(0x1F1608) : C_AMBER, 0);
    lv_obj_align(b.filter_l, LV_ALIGN_LEFT_MID, 32, 0);
}
static void filter_set(bool on)
{
    b.filtering = on && b.nfilter;
    filter_look();
    show_view(b.view);                                      /* from its start, and out of whatever was open */
}
static void on_filter_words(const char (*words)[SEARCH_WORDS])
{
    for (uint32_t k = 0; k < b.nfilter; k++) pick_drop(&b.filter[k]);
    b.nfilter = 0;
    memcpy(b.words, words, sizeof b.words);
    for (int i = 0; i < SEARCH_FIELDS; i++) {
        if (!words[i][0] || !pick_named(&b.filter[b.nfilter], ui_search_by(i), words[i], NULL)) continue;
        b.filter[b.nfilter++].part = true;
    }
    filter_set(true);
}
static void on_find(lv_event_t *e) { (void)e; ui_show_find(); }        /* by what the songs sound like */
static void on_search(lv_event_t *e)
{
    (void)e;
    lv_obj_set_hidden(b.views, true);
    side_show(false);
    if (b.filtering) { filter_set(false); return; }         /* again: off. The words stay for the next time */
    ui_search_open(b.scr, b.words, on_filter_words);
}

/* ---- the music server's songs, among those of the card ---- */
static void from_look(void)
{
    static const char *const icon[] = { [LIB_CARD] = LV_SYMBOL_SD_CARD, [LIB_SERVER] = LV_SYMBOL_WIFI, [LIB_BOTH] = LV_SYMBOL_SD_CARD "\n" LV_SYMBOL_WIFI };
    lv_obj_set_hidden(b.from, !b.connected);
    ui_label(b.from_l, icon[library_shown()]);
}

static void on_from(lv_event_t *e)
{
    (void)e;
    const lib_from_t now = library_shown(), next = now == LIB_BOTH ? LIB_SERVER : now == LIB_SERVER ? LIB_CARD : LIB_BOTH;
    library_show(next);
    from_look();
    show_view(b.view);
    ui_browse_note(next == LIB_BOTH ? "The card and the server" : next == LIB_SERVER ? "Only the music server" : "Only the card");
}

void ui_browse_server(void)
{
    if (!b.scr) return;
    if (!lv_obj_is_hidden(b.cas)) case_get();               /* how far it is */
    if (b.connected == sv_connected()) return;
    b.connected = !b.connected;
    library_show(LIB_BOTH);
    from_look();
    if (b.connected) return;                                /* its songs come by and by: ui_browse_reload. Those on the mix stay there for the next time */
    if (b.drilled || (!lv_obj_is_hidden(b.cas) && served_of(b.cas_ids, b.cas_n))) show_view(b.view);
    else ui_browse_reload();
}

/* ---- keeping up ----------------------------------------------------------------------------------- */
void ui_browse_covers(void)
{
    if (!b.scr) return;
    for (int i = 0; i < NFACE; i++)
        for (int r = 0; r < ROWS; r++) if (b.f[i].face != NO_FACE && lv_obj_is_hidden(b.f[i].s[r].img) && !lv_obj_is_hidden(b.f[i].s[r].box)) spine_thumb(&b.f[i].s[r]);
    if (!lv_obj_is_hidden(b.cas)) case_cover();
}

static void look_around(void);
static void on_timer(lv_timer_t *t)
{
    (void)t;
    if (b.note_until && (int32_t)(lv_tick_get() - b.note_until) > 0) { b.note_until = 0; tray_refresh(); }
    look_around();
    if (lv_screen_active() != b.scr) return;
    if (b.dirty && !b.down && !b.drilled && lv_obj_is_hidden(b.cas) && !lv_anim_get(&b.pos, turn_cb)) ui_browse_reload();
    uint32_t g = thumbs_generation();
    if (g == b.thumb_gen) return;
    b.thumb_gen = g;
    for (int i = 0; i < NFACE; i++)
        for (int r = 0; r < ROWS; r++) if (b.f[i].face != NO_FACE && b.f[i].s[r].waiting) spine_thumb(&b.f[i].s[r]);
    if (b.cas_waiting) case_cover();
}

void ui_browse_reload(void)
{
    if (!b.scr) return;
    bool idle = !b.down && !b.drilled && lv_obj_is_hidden(b.cas) && !lv_anim_get(&b.pos, turn_cb);
    if (!idle) {                                            /* not under someone's finger */
        b.dirty = true;
        if (!lv_obj_is_hidden(b.cas)) { tape_again(); case_rows(); }
        return;
    }
    lib_status_t st;
    library_status(&st);
    uint32_t n = library_count();
    /* sorting a big shelf takes a moment: while a scan adds songs, only when it has grown noticeably */
    if (st.scanning && b.built_for > 2000 && n >= b.built_for && n < b.built_for + b.built_for / 5) return;
    w.keep = true;
    shelf_build();
    b.pos = (float)face_of(rests((int32_t)lroundf(b.pos)));
    rack_refill();
}

void ui_browse_mark_playing(uint32_t id)
{
    b.playing_id = id;
    if (!b.scr) return;
    if (singles() && !b.down) rack_refill();
    if (!lv_obj_is_hidden(b.cas)) case_rows();
}

void ui_browse_tape_named(const char *old, const char *name)
{
    if (!b.scr) return;
    if (!lv_obj_is_hidden(b.cas) && !strcmp(b.cas_tape, old)) {
        uint32_t *ids = b.cas_ids;                          /* the same songs under another name */
        const uint32_t n = b.cas_n;
        const int32_t y = lv_obj_get_scroll_y(b.cas_list);
        b.cas_ids = NULL;
        tape_open(ids, n, name);
        free(ids);
        lv_obj_scroll_to_y(b.cas_list, y, LV_ANIM_OFF);
    }
    if (b.view == TAB_TAPES) ui_browse_reload();
}

void ui_browse_note(const char *msg)
{
    if (!b.scr) return;
    b.note_until = lv_tick_get() + 4000;
    if (!b.note_until) b.note_until = 1;
    tray_refresh();
    ui_label(b.tray_text, msg);
    if (b.view == TAB_TAPES) ui_browse_reload();            /* a mix was saved */
}

/* ---- the mix tray, shuffle and repeat ---------------------------------------------------------------- */

/* As a tape it is a list: the songs it has now */
static void on_mix_save(lv_event_t *e)
{
    (void)e;
    uint32_t *ids = NULL, n = 0, cap = 0, id;
    picks_view_t *v = b.npicks ? picks_view(b.picks, b.npicks, false) : NULL;
    while (v && picks_view_next(v, &id)) {
        if (n == cap) { uint32_t *t = realloc(ids, (cap = cap ? cap * 2 : 256) * sizeof *t); if (!t) break; ids = t; }
        ids[n++] = id;
    }
    picks_view_free(v);
    if (n) send_list(TD_EVT_UI_SAVE_LIST, ids, n, LIB_NONE, false);
    free(ids);
}
/* ALL / none turns the mix inside out. To ALL: everything is on it, as that (whatever the library has when it plays), and what was
 * on it is taken out. To none: only what was taken out is on it. Looking at the music server only, everything is all of the server's */
static void on_everything(lv_event_t *e)
{
    (void)e;
    const bool was = all_on(), shown = all_shown();
    uint32_t w = 0;
    for (uint32_t k = 0; k < b.npicks; k++) {
        pick_t *p = &b.picks[k];
        if (p->by == PICK_ALL || p->by == PICK_SERVER || (shown && !k)) { pick_drop(p); continue; }
        p->except = !p->except;
        b.picks[w++] = *p;
    }
    b.npicks = w;
    if (b.in_mix) memset(b.in_mix, 0, b.in_mix_cap);        /* the picks say which songs are on it by themselves */
    if (!was) {
        pick_t *p = mix_room();
        if (!p) return;
        memmove(b.picks + 1, b.picks, b.npicks * sizeof *b.picks);
        memset(&b.picks[0], 0, sizeof *b.picks);
        if (!shown_pick(&b.picks[0])) { memmove(b.picks, b.picks + 1, b.npicks * sizeof *b.picks); return; }      /* with the filter on: all that it shows */
        b.npicks++;
    }
    pick_free(s_all, s_all ? 1 : 0);
    s_all = !was && b.filtering ? pick_copy(&b.picks[0], 1) : NULL;
    if (!mix_gives()) mix_clear();
    mix_changed();
    b.note_until = 0;
    tray_refresh();
    rack_refill();
    if (!lv_obj_is_hidden(b.cas)) case_rows();
}
static void on_mix_clear(lv_event_t *e)
{
    (void)e;
    mix_clear();
    mix_changed();
    b.note_until = 0;
    tray_refresh();
    rack_refill();
    if (!lv_obj_is_hidden(b.cas)) case_rows();
}
static void on_history(lv_event_t *e) { (void)e; td_post(TD_EVT_UI_HISTORY, NULL, 0); }
static void on_deck(lv_event_t *e)    { (void)e; td_post(TD_EVT_UI_DECK, NULL, 0); }
static void on_views(lv_event_t *e) { (void)e; lv_obj_set_hidden(b.views, !lv_obj_is_hidden(b.views)); }     /* the button, and beside the list */
static void on_scape(lv_event_t *e) { on_views(e); ui_scape_make(); }
static void on_tab(lv_event_t *e)
{
    show_view((int)(intptr_t)lv_event_get_user_data(e));
}

void ui_browse_set_modes(bool shuffle, uint8_t repeat) { (void)shuffle; (void)repeat; }      /* they are the deck's keys now */

static void on_bin(lv_event_t *e)
{
    (void)e;
    b.bin = !b.bin;
    lv_obj_set_style_bg_color(b.bin_btn, b.bin ? lv_color_hex(0xB3231D) : C_FACE, 0);
    b.note_until = 0;
    tray_refresh();
    rack_refill();
    if (!lv_obj_is_hidden(b.cas)) case_rows();
}

static void side_show(bool on)
{
    lv_obj_set_hidden(b.side, !on);
    lv_obj_set_hidden(b.spk_open, !on);                     /* its button shows only with the dial, to put that away: speakers are the deck's */
    lv_obj_set_state(b.spk_open, LV_STATE_CHECKED, on);
}
void ui_browse_speakers_show(void) { if (b.scr) side_show(true); }
/* the same list as on the deck; while the dial is open, away with that */
static void on_side(lv_event_t *e)
{
    (void)e;
    if (lv_obj_is_hidden(b.side)) td_post(TD_EVT_UI_SPEAKERS, NULL, 0); else side_show(false);
}
void ui_browse_set_output(const char *text) { if (b.scr) ui_label(b.spk_open_l, text); }

/* ---- speakers: an FM tuning dial ------------------------------------------------------------ */
/* the deck's own speaker and a USB one: no Bluetooth, no station */
static bool wired(const td_peer_t *p)
{
    static const uint8_t none[5];
    return !memcmp(p->bda, none, sizeof none);
}
static uint16_t station(const td_peer_t *p) { return wired(p) ? 0 : ui_dial_station(p->bda, sizeof p->bda); }

static void on_speaker(lv_event_t *e)
{
    int i = (int)(intptr_t)lv_event_get_user_data(e);
    if (i >= b.nspk) return;
    ui_dial_park(&b.dial, station(&b.spk[i]));
    b.sweeping = false;
    b.tuned = b.picked = true;
    td_post(TD_EVT_UI_CONNECT_SPEAKER, &b.spk[i], sizeof b.spk[i]);
}

static void spk_state_text(void)
{
    char s[120], more[160];
    const uint8_t out = app_settings()->output;
    const char *icon = out == OUT_USB ? LV_SYMBOL_USB : out == OUT_BOARD ? LV_SYMBOL_VOLUME_MAX : b.spk_connected ? LV_SYMBOL_BLUETOOTH : LV_SYMBOL_REFRESH;
    if (b.spk_name[0]) snprintf(s, sizeof s, "%s %s%s", icon, b.spk_name, b.spk_connected ? "" : out == OUT_USB ? "  unplugged" : "  tuning in…");
    else snprintf(s, sizeof s, "%s", b.say ? b.say : "No speaker yet");
    const bool busy = b.spk_connected && out == OUT_BT && app_state_get() == DECK_PLAYING;
    snprintf(more, sizeof more, "%s%s", s, busy ? "\nPause the tape to look for others" : "");
    ui_label(b.spk_state, more);
}

bool ui_browse_speakers_open(void) { return b.scr && !lv_obj_is_hidden(b.side) && lv_screen_active() == b.scr; }

/* It scans for as long as the dial is there to be seen. Several times a second. */
static void look_around(void)
{
    const bool open = ui_browse_speakers_open() && !ui_is_dark();
    if (b.scanning && lv_tick_elaps(b.scan_at) > 15000) ui_browse_scan_done();                    /* nobody said so */
    if (open != b.scanning && lv_tick_elaps(b.asked_at) > 1000 && (!open || lv_tick_elaps(b.done_at) > 1000)) {
        b.asked_at = lv_tick_get();
        td_post(TD_EVT_UI_SCAN, &open, sizeof open);
    }
    const bool sweep = !b.tuned && (b.scanning || (open && b.sweeping && lv_tick_elaps(b.done_at) < 1500));
    if (sweep != b.sweeping) {
        b.sweeping = sweep;
        if (sweep) ui_dial_sweep(&b.dial, true);
        else if (!b.tuned) {
            int at = -1;
            for (int i = 0; i < b.nspk; i++) if (b.spk_name[0] && !strcmp(b.spk[i].name, b.spk_name)) at = i;
            ui_dial_park(&b.dial, at >= 0 ? station(&b.spk[at]) : 0);
        }
    }
    if (open) spk_state_text();
}

void ui_browse_scanning(void)
{
    b.scanning = true;
    b.tuned = false;
    b.scan_at = lv_tick_get();
    if (!b.nspk) b.say = "Scanning the dial…";
}

static void speakers_wipe(void)
{
    for (int i = 0; i < b.nspk; i++) { lv_obj_delete(b.spk_btn[i]); if (b.spk_mark[i]) lv_obj_delete(b.spk_mark[i]); }
    b.nspk = 0;
}

void ui_browse_speakers_clear(bool scanning)
{
    if (!b.scr) return;
    speakers_wipe();
    if (scanning) ui_browse_scanning();
    spk_state_text();
}

/* 0..4 bars from RSSI (dBm; 0 = unknown, e.g. a remembered speaker) */
static int bars(int8_t rssi)
{
    if (rssi == 0 || rssi == -127) return 2;
    return rssi > -55 ? 4 : rssi > -67 ? 3 : rssi > -78 ? 2 : 1;
}

void ui_browse_speaker_found(const td_peer_t *p)
{
    if (!b.scr) return;
    char name[110], dev[72];
    for (int i = 0; i < b.nspk; i++) if (!memcmp(b.spk[i].bda, p->bda, 6)) {
        b.spk_missed[i] = 0;
        if (b.spk[i].name[0] || !p->name[0]) return;
        snprintf(b.spk[i].name, sizeof b.spk[i].name, "%s", p->name);          /* the name came later */
        snprintf(name, sizeof name, "%u  %s", station(p), p->name);
        ui_label(lv_obj_get_child(b.spk_btn[i], 0), name);
        return;
    }
    if (b.nspk >= MAX_SPK) return;
    int i = b.nspk++;
    b.spk[i] = *p;
    b.spk_missed[i] = 0;
    const uint16_t st = station(p);
    if (p->name[0]) snprintf(dev, sizeof dev, "%s", p->name);
    else snprintf(dev, sizeof dev, "%02X:%02X:%02X:%02X:%02X:%02X", p->bda[0], p->bda[1], p->bda[2], p->bda[3], p->bda[4], p->bda[5]);
    if (st) snprintf(name, sizeof name, "%u  %s", st, dev);
    else snprintf(name, sizeof name, "%s", dev);

    /* station marker on the dial (tap it, too) */
    b.spk_mark[i] = !st ? NULL : ui_dial_mark(&b.dial, st, on_speaker, (void *)(intptr_t)i);

    /* in two columns: station + name, signal bars on the right */
    lv_obj_t *bt = mk_btn(b.spk_list, i % 2 * 254, i / 2 * 50, 250, 44, "", NULL, on_speaker, (void *)(intptr_t)i);
    lv_obj_set_style_border_color(bt, C_LINE, 0);
    lv_obj_t *l = lv_obj_get_child(bt, 0);
    ui_label(l, name);
    lv_obj_set_style_pad_all(bt, 0, 0);
    lv_obj_set_width(l, 188);
    lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_align(l, LV_ALIGN_LEFT_MID, 10, 0);
    int n = bars(p->rssi);
    for (int k = 0; k < 4; k++) {
        lv_obj_t *bar = mk_box(bt, 0, 0, 5, 6 + k * 5, k < n ? C_AMBER : C_LINE);
        lv_obj_align(bar, LV_ALIGN_BOTTOM_RIGHT, -10 - (3 - k) * 8, -12);
    }
    b.spk_btn[i] = bt;
}

static bool stays(int i)
{
    return wired(&b.spk[i]) || (b.spk_name[0] && !strcmp(b.spk[i].name, b.spk_name)) || b.spk_missed[i] < 3;
}

void ui_browse_scan_done(void)
{
    if (!b.scr || !b.scanning) return;
    b.scanning = false;
    b.done_at = lv_tick_get();
    if (lv_tick_elaps(b.scan_at) > 8000) {                  /* a whole one: who wasn't in this one and the one before has gone */
        bool all = true;
        for (int i = 0; i < b.nspk; i++) { b.spk_missed[i]++; all &= stays(i); }
        if (!all) {
            const int n = b.nspk;
            uint32_t keep = 0;
            for (int i = 0; i < n; i++) if (stays(i)) keep |= 1u << i;
            speakers_wipe();
            for (int i = 0; i < n; i++) {
                if (!(keep & 1u << i)) continue;
                const td_peer_t p = b.spk[i];
                const uint8_t missed = b.spk_missed[i];
                ui_browse_speaker_found(&p);
                b.spk_missed[b.nspk - 1] = missed;
            }
        }
    }
    b.say = b.nspk ? "Tap a station to tune in" : "Nothing on the dial: is the speaker in pairing mode?";
    spk_state_text();
}

void ui_browse_set_speaker(const char *name, bool connected)
{
    snprintf(b.spk_name, sizeof b.spk_name, "%s", name ? name : "");
    bool was = b.spk_connected;
    b.spk_connected = connected && name;
    if (!b.scr) return;
    if (b.spk_connected && (!was || b.picked)) side_show(false);         /* tuned in: back to the tapes */
    if (b.spk_connected || !name) b.picked = b.tuned = false;
    spk_state_text();
    for (int i = 0; i < b.nspk; i++)
        lv_obj_set_style_border_color(b.spk_btn[i], name && !strcmp(b.spk[i].name, name) ? C_AMBER : C_LINE, 0);
}

/* ---- build ------------------------------------------------------------------------------------ */
static void image_of(lv_image_dsc_t *d, uint16_t *px, uint32_t side)
{
    memset(d, 0, sizeof *d);
    d->header.magic = LV_IMAGE_HEADER_MAGIC;
    d->header.cf = LV_COLOR_FORMAT_RGB565;
    d->header.w = d->header.h = side;
    d->header.stride = side * 2;
    d->data = (const uint8_t *)px;
    d->data_size = side * side * 2;
}

static lv_obj_t *mk_letter(lv_obj_t *p, int x, int y, int side, const lv_font_t *f)
{
    lv_obj_t *l = mk_label(p, x, y, side, f, C_PAPER, "");
    int pad = (side - lv_font_get_line_height(f)) / 2;
    lv_obj_set_height(l, side);
    lv_obj_set_style_pad_top(l, pad, 0);
    lv_obj_set_style_bg_opa(l, LV_OPA_COVER, 0);
    lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
    return l;
}

static lv_obj_t *mk_tab(lv_obj_t *p, int x, int y, int w, int h)
{
    lv_obj_t *t = mk_box(p, x, y, w, h, C_MANILA);
    lv_obj_set_style_radius(t, 5, 0);
    lv_obj_center(mk_label(t, 0, 0, 0, &lv_font_montserrat_20, C_INK, LV_SYMBOL_PLUS));
    return t;
}

static void build_rack(void)
{
    /* top cap, sides, turntable */
    lv_obj_t *cap = mk_box(b.scr, 72, 50, 656 + UI_MORE, 8, C_POST);
    lv_obj_set_style_radius(cap, 4, 0);
    b.tower = mk_box(b.scr, 0, TOWER_Y, UI_W, TOWER_H, C_FACE);
    for (int i = 0; i < NFACE; i++) {
        face_t *f = &b.f[i];
        f->face = NO_FACE;
        f->box = mk_box(b.tower, 0, 0, FACE_W, TOWER_H, C_SMOKE);
        lv_obj_set_style_border_width(f->box, 2, 0);
        lv_obj_set_style_border_color(f->box, C_POST, 0);
        lv_obj_set_style_border_side(f->box, LV_BORDER_SIDE_LEFT | LV_BORDER_SIDE_RIGHT, 0);
        for (int r = 0; r < ROWS; r++) {
            spine_t *s = &f->s[r];
            s->px = lv_malloc(THUMB_S * THUMB_S * 2);
            LV_ASSERT_MALLOC(s->px);
            memset(s->px, 0, THUMB_S * THUMB_S * 2);
            image_of(&s->dsc, s->px, THUMB_S);
            s->box = mk_box(f->box, 4, 3 + r * ROW_H, FACE_W - 12, ROW_H - 4, C_PAPER);
            lv_obj_set_style_radius(s->box, 2, 0);
            s->stripe = mk_box(s->box, THUMB_S, 0, 6, ROW_H - 4, C_AMBER);
            s->letter = mk_letter(s->box, 0, 0, THUMB_S, &lv_font_montserrat_28);
            s->img = lv_image_create(s->box);
            lv_image_set_src(s->img, &s->dsc);
            s->title = mk_label(s->box, 58, 2, FACE_W - 12 - 58 - TAB_W - 4, &lv_font_montserrat_20, C_INK, "");
            s->sub = mk_label(s->box, 58, 26, FACE_W - 12 - 58 - TAB_W - 4, up_font_14(), C_PENCIL, "");
            s->info = ui_details_button(s->box, FACE_W - 12 - TAB_W - INFO_W + 2, 0, INFO_W, ROW_H - 4, C_PENCIL, NULL, NULL);     /* rack_tap() */
            s->tab = mk_tab(s->box, FACE_W - 12 - TAB_W + 2, 4, TAB_W - 6, ROW_H - 12);
        }
        f->shade = mk_box(f->box, -2, 0, FACE_W, TOWER_H, lv_color_black());
        lv_obj_set_style_bg_opa(f->shade, LV_OPA_TRANSP, 0);
    }
    b.empty = mk_label(b.tower, 120, 110, 560 + UI_MORE, &lv_font_montserrat_20, C_MUTED, "");
    lv_label_set_long_mode(b.empty, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_height(b.empty, LV_SIZE_CONTENT);
    lv_obj_set_style_text_align(b.empty, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_clickable(b.tower, true);
    lv_obj_add_event_cb(b.tower, on_rack, LV_EVENT_ALL, NULL);

    lv_obj_t *base = mk_box(b.scr, 40, TOWER_Y + TOWER_H, 720 + UI_MORE, 26, C_POST);
    lv_obj_set_style_radius(base, 13, 0);
    b.letters = mk_box(base, 0, 0, 720 + UI_MORE, 26, C_POST);
    lv_obj_set_style_radius(b.letters, 13, 0);
    lv_obj_set_clickable(b.letters, true);
    lv_obj_set_ext_click_area(b.letters, 6);
    lv_obj_add_event_cb(b.letters, on_letters, LV_EVENT_PRESSED, NULL);
    lv_obj_add_event_cb(b.letters, on_letters, LV_EVENT_PRESSING, NULL);
    for (int i = 0; i < 27; i++) {
        const char t[2] = { i ? (char)('A' + i - 1) : '#', 0 };
        lv_obj_t *l = mk_label(b.letters, 8 + i * (704 + UI_MORE) / 27, 5, (704 + UI_MORE) / 27, &lv_font_montserrat_14, C_AMBER, t);
        lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
    }

    /* the sticker that leads back from one artist's or genre's albums */
    b.back = mk_btn(b.scr, 250 + UI_MORE / 2, 394, 300, 30, "", &b.back_l, on_back, NULL);
    b.all = mk_btn(b.scr, 558 + UI_MORE / 2, 394, 160, 30, "", &b.all_l, on_all, NULL);
    lv_obj_set_hidden(b.all, true);
    lv_obj_set_style_bg_color(b.back, C_AMBER, 0);
    lv_obj_set_style_text_color(b.back_l, C_FACE, 0);
    lv_obj_set_width(b.back_l, 276);
    lv_obj_set_height(b.back_l, 17);
    lv_obj_set_style_text_align(b.back_l, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_long_mode(b.back_l, LV_LABEL_LONG_MODE_DOTS);
}

/* a case taken out of the rack: cover on the left, the J-card with its songs on the right */
static void build_case(void)
{
    b.cas = mk_box(b.scr, 8, 54, 748 + UI_MORE, 366, C_SMOKE);
    lv_obj_set_clickable(b.cas, true);
    lv_obj_set_style_radius(b.cas, 8, 0);
    lv_obj_set_style_border_width(b.cas, 2, 0);
    lv_obj_set_style_border_color(b.cas, C_POST, 0);
    b.cas_px = lv_malloc(THUMB_L * THUMB_L * 2);
    LV_ASSERT_MALLOC(b.cas_px);
    memset(b.cas_px, 0, THUMB_L * THUMB_L * 2);
    image_of(&b.cas_dsc, b.cas_px, THUMB_L);
    b.cas_letter = mk_letter(b.cas, 20, 14, THUMB_L, &lv_font_montserrat_40);
    b.cas_img = lv_image_create(b.cas);
    lv_obj_set_pos(b.cas_img, 20, 14);
    lv_image_set_src(b.cas_img, &b.cas_dsc);
    mk_btn(b.cas, 14, 170, 156, 42, LV_SYMBOL_SHUFFLE "  SHUFFLE", NULL, on_case_shuffle, NULL);
    mk_btn(b.cas, 14, 217, 156, 42, "", &b.cas_add_l, on_case_add, NULL);
    mk_btn(b.cas, 14, 311, 156, 42, LV_SYMBOL_LEFT "  BACK TO RACK", NULL, on_case_close, NULL);

    lv_obj_t *card = mk_box(b.cas, 184, 8, CASE_W, 346, C_PAPER);
    lv_obj_set_style_radius(card, 3, 0);
    mk_box(card, 0, 0, CASE_W, 6, lv_color_hex(0xE0533D));
    mk_box(card, 0, 6, CASE_W, 4, lv_color_hex(0xF29A3A));
    b.cas_title = mk_label(card, 14, 15, CASE_W - 84, &lv_font_montserrat_20, C_INK, "");
    b.cas_pen = mk_btn(card, CASE_W - 58, 14, 46, 42, LV_SYMBOL_EDIT, NULL, on_case_pen, NULL);
    b.cas_get = mk_btn(card, CASE_W - 206, 14, 142, 42, "", &b.cas_get_l, on_case_get, NULL);
    b.cas_sub = mk_label(card, 14, 40, CASE_W - 84, up_font_14(), C_PENCIL, "");
    b.cas_list = mk_box(card, 0, 62, CASE_W, 284, C_PAPER);
    lv_obj_set_scrollable(b.cas_list, true);
    lv_obj_set_clickable(b.cas_list, true);
    lv_obj_set_scroll_dir(b.cas_list, LV_DIR_VER);
    lv_obj_add_event_cb(b.cas_list, on_case_scroll, LV_EVENT_SCROLL, NULL);
    b.cas_space = mk_box(b.cas_list, 0, 0, 1, 1, C_PAPER);
    for (int i = 0; i < CASE_ROWS; i++) {
        case_row_t *r = &b.cr[i];
        r->row = mk_box(b.cas_list, 0, 0, CASE_CW, CASE_RH, C_PAPER);
        lv_obj_set_clickable(r->row, true);
        lv_obj_set_style_bg_color(r->row, C_MANILA, LV_STATE_PRESSED);
        lv_obj_set_style_border_width(r->row, 1, 0);
        lv_obj_set_style_border_side(r->row, LV_BORDER_SIDE_BOTTOM, 0);
        lv_obj_set_style_border_color(r->row, lv_color_hex(0xC9BBA0), 0);
        lv_obj_add_event_cb(r->row, on_case_row, LV_EVENT_CLICKED, r);
#ifdef TD_SEND
        lv_obj_add_event_cb(r->row, on_held, LV_EVENT_LONG_PRESSED, r);
#endif
        r->no = mk_label(r->row, 12, 27, 40, &lv_font_montserrat_14, C_PENCIL, "");
        r->title = mk_label(r->row, 12, 4, CASE_CW - 100, &lv_font_montserrat_20, C_INK, "");
        r->dur = mk_label(r->row, 54, 27, CASE_CW - 54 - 90, up_font_14(), C_PENCIL, "");
        r->info = ui_details_button(r->row, CASE_CW - 90, 0, 40, CASE_RH - 1, C_PENCIL, on_row_info, r);
        r->tab = mk_tab(r->row, CASE_CW - 48, 4, 42, CASE_RH - 10);
        lv_obj_set_clickable(r->tab, true);
        lv_obj_set_ext_click_area(r->tab, 6);
        lv_obj_add_event_cb(r->tab, on_case_tab, LV_EVENT_CLICKED, r);
    }
    lv_obj_set_hidden(b.cas, true);
}

lv_obj_t *ui_browse_create(void)
{
    b.playing_id = LIB_NONE;
    b.scr = lv_obj_create(NULL);
    lv_obj_set_style_bg_color(b.scr, C_FACE, 0);
    lv_obj_set_scrollable(b.scr, false);

    build_rack();
    b.from = mk_btn(b.scr, 3, 376, 34, 46, "", &b.from_l, on_from, NULL);          /* an open case lies over it */
    lv_obj_set_style_text_align(b.from_l, LV_TEXT_ALIGN_CENTER, 0);
    build_case();

    lv_obj_t *bar = mk_box(b.scr, 0, 0, UI_W, 48, C_BAR);
    { lv_obj_t *l; up_tape_icon(mk_btn(bar, 8, 4, 104, 40, "DECK", &l, on_deck, NULL), l); }
    b.view_btn = mk_btn(bar, 118, 4, 160, 40, "", &b.view_l, on_views, NULL);
    lv_obj_align(b.view_l, LV_ALIGN_LEFT_MID, 14, 0);
    lv_obj_align(mk_label(b.view_btn, 0, 0, 0, &lv_font_montserrat_14, C_AMBER, LV_SYMBOL_DOWN), LV_ALIGN_RIGHT_MID, -7, 0);
    lv_obj_set_style_pad_all(b.view_btn, 0, 0);
    b.filter_btn = mk_btn(bar, 402, 4, 354 + UI_MORE, 40, "FILTER", &b.filter_l, on_search, NULL);      /* right of it: the battery */
    mk_btn(bar, 284, 4, 112, 40, "SEARCH", NULL, on_find, NULL);
    b.funnel = lv_image_create(b.filter_btn);
    lv_image_set_src(b.funnel, funnel_pic());
    lv_obj_set_style_image_recolor(b.funnel, C_AMBER, 0);
    lv_obj_set_style_image_recolor_opa(b.funnel, LV_OPA_COVER, 0);
    lv_obj_align(b.funnel, LV_ALIGN_LEFT_MID, 8, 0);
    lv_obj_set_style_pad_all(b.filter_btn, 0, 0);
    lv_obj_set_width(b.filter_l, 316 + UI_MORE);
    lv_label_set_long_mode(b.filter_l, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_height(b.filter_l, lv_font_get_line_height(&lv_font_montserrat_14));
    lv_obj_align(b.filter_l, LV_ALIGN_LEFT_MID, 32, 0);
    b.spk_open = mk_btn(bar, 578, 4, 178 + UI_MORE, 40, "", &b.spk_open_l, on_side, NULL);     /* the speakers are picked on the deck: this one doesn't show */
    lv_obj_set_hidden(b.spk_open, true);
    lv_obj_set_style_pad_all(b.spk_open, 0, 0);
    lv_obj_set_width(b.spk_open_l, 128 + UI_MORE);
    lv_obj_align(b.spk_open_l, LV_ALIGN_LEFT_MID, 28, 0);
    lv_obj_align(mk_label(b.spk_open, 0, 0, 0, &lv_font_montserrat_14, C_AMBER, LV_SYMBOL_VOLUME_MAX), LV_ALIGN_LEFT_MID, 7, 0);
    lv_obj_align(mk_label(b.spk_open, 0, 0, 0, &lv_font_montserrat_14, C_AMBER, LV_SYMBOL_DOWN), LV_ALIGN_RIGHT_MID, -7, 0);
    lv_obj_set_height(b.spk_open_l, 17);
    lv_label_set_long_mode(b.spk_open_l, LV_LABEL_LONG_MODE_DOTS);

    b.bin_btn = mk_btn(b.scr, UI_W - 37, 376, 34, 46, LV_SYMBOL_TRASH, NULL, on_bin, NULL);

    /* the mix */
    lv_obj_t *tray = mk_box(b.scr, 0, 428, UI_W, 52, C_BAR);
    b.tray_text = mk_label(tray, 16, 14, 450 + UI_MORE, &lv_font_montserrat_20, C_TEXT, "");
    b.everything = mk_btn(tray, 12, 6, 102, 40, "ALL / none", &b.everything_l, on_everything, NULL);
    lv_obj_set_style_bg_color(b.everything, C_AMBER, LV_STATE_CHECKED);
    b.mix_btn[2] = mk_btn(tray, 120, 6, 84, 40, LV_SYMBOL_CLOSE "  CLEAR", NULL, on_mix_clear, NULL);
    b.mix_btn[1] = mk_btn(tray, 540 + UI_MORE, 6, 124, 40, LV_SYMBOL_SAVE "  SAVE TAPE", NULL, on_mix_save, NULL);
    b.history = mk_btn(tray, 670 + UI_MORE, 6, 118, 40, LV_SYMBOL_LIST "  HISTORY", NULL, on_history, NULL);

    /* speakers: a drawer over the right two thirds */
    lv_obj_t *side = b.side = mk_box(b.scr, 264 + UI_MORE, 52, 528, BROWSE_H, lv_color_hex(0x0B0A0C));
    lv_obj_set_clickable(side, true);
    lv_obj_set_style_radius(side, 8, 0);
    lv_obj_set_style_border_width(side, 1, 0);
    lv_obj_set_style_border_color(side, C_AMBER3, 0);
    b.spk_state = mk_label(side, 12, 8, 504, &lv_font_montserrat_14, C_AMBER, "");
    lv_label_set_long_mode(b.spk_state, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_height(b.spk_state, 36);
    ui_dial_build(&b.dial, side, 12, 48, 504, "Bluetooth");
    b.spk_list = mk_box(side, 12, 136, 504, BROWSE_H - 136 - 8, lv_color_hex(0x0B0A0C));
    lv_obj_set_scrollable(b.spk_list, true);
    lv_obj_set_clickable(b.spk_list, true);
    side_show(false);

    /* what the rack is sorted by: a list under its button. All around it closes it */
    b.views = mk_box(b.scr, 0, 48, UI_W, 432, C_BAR);
    lv_obj_set_style_bg_opa(b.views, LV_OPA_TRANSP, 0);
    lv_obj_set_clickable(b.views, true);
    lv_obj_add_event_cb(b.views, on_views, LV_EVENT_CLICKED, NULL);
    lv_obj_t *l = mk_box(b.views, 118, 0, 228, (NTABS + 1) * VIEW_H + 8, C_BAR);
    lv_obj_set_style_radius(l, 6, 0);
    lv_obj_set_style_border_width(l, 1, 0);
    lv_obj_set_style_border_color(l, C_AMBER3, 0);
    lv_obj_set_clickable(l, true);
    for (int i = 0; i < NTABS; i++) b.tab[i] = mk_btn(l, 3, 3 + VIEW_H * i, 220, VIEW_H - 4, s_views[i], NULL, on_tab, (void *)(intptr_t)i);
    mk_btn(l, 3, 7 + VIEW_H * NTABS, 220, VIEW_H - 4, LV_SYMBOL_PLUS "  NEW SOUNDSCAPE", NULL, on_scape, NULL);
    lv_obj_set_hidden(b.views, true);

    spk_state_text();
    tray_refresh();
    b.connected = sv_connected();
    from_look();
    show_view(TAB_ALBUMS);
    lv_timer_create(on_timer, 150, NULL);
    return b.scr;
}
