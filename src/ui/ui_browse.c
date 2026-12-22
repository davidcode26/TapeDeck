#include "ui/ui_browse.h"
#include "app/app_state.h"
#include "ui/ui_name.h"
#include "ui/ui_text.h"
#include "lib/library.h"
#include "lib/playlist.h"
#include "lib/thumbs.h"
#include "rec/recorder.h"      /* TD_TAPE_DIR */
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

#define BROWSE_H 424
#define MAX_SPK  12

/* the carousel: a six-sided rack seen from the front */
#define ROWS     7                           /* tapes on one side */
#define ROW_H    48
#define TOWER_Y  56
#define TOWER_H  (ROWS * ROW_H + 4)
#define FACE_W   340
#define FACE_R   294.4f                      /* centre to face: FACE_W / 2 / tan 30° */
#define MIDDLE   400
#define PITCH    1.0471976f                  /* 60° */
#define FACE_DX  255                         /* how far a face moves in one step of the rack */
#define NFACE    4                           /* faces drawn (three can show) */
#define TAB_W    46                          /* the pull tab at the end of a spine */

#define CASE_ROWS 9                          /* recycled rows of the open case's song list */
#define CASE_RH   38

enum { TAB_ARTISTS, TAB_ALBUMS, TAB_GENRES, TAB_SONGS, TAB_TAPES, NTABS };

typedef struct {
    lv_obj_t *box, *stripe, *img, *letter, *title, *sub, *tab;
    lv_image_dsc_t dsc;
    uint16_t *px;
    uint32_t  rep;                           /* the song whose cover it shows */
    bool      waiting;
} spine_t;
typedef struct { lv_obj_t *box, *shade; spine_t s[ROWS]; int32_t face; } face_t;
typedef struct { lv_obj_t *row, *no, *title, *dur, *tab, *pen; uint32_t i; } case_row_t;

static struct {
    lv_obj_t *scr, *empty, *tab[NTABS], *tower, *letters, *back, *back_l;
    face_t    f[NFACE];
    int       view;
    float     pos;                           /* the side facing us; fractions while it turns */
    lib_shelf_t shelf, sub;                  /* the tab's shelf; inside one artist or genre */
    bool      drilled, dirty;
    float     top_pos;                       /* where the shelf was before opening an artist */
    uint32_t  built_for;                     /* library size when the shelf was sorted */
    playlist_t *lists;
    uint32_t  nlists;
    /* touch */
    int32_t   x0;
    float     pos0, speed;
    uint32_t  t_last;
    int32_t   x_last;
    bool      moved, down;
    /* an open case */
    lv_obj_t *cas, *cas_img, *cas_letter, *cas_title, *cas_sub, *cas_list, *cas_space, *cas_add_l, *cas_pen;
    char      cas_tape[64];                  /* the open case is this tape; "" = an album */
    case_row_t cr[CASE_ROWS];
    lv_image_dsc_t cas_dsc;
    uint16_t *cas_px;
    uint32_t *cas_ids, cas_n;
    bool      cas_waiting;
    /* the mix: songs pulled out, in the order they were pulled */
    uint32_t *mix, nmix, mix_cap;
    uint8_t  *in_mix;                        /* one bit per song id */
    uint32_t  in_mix_cap;
    lv_obj_t *tray_text, *mix_btn[4];
    uint32_t  note_until;
    uint32_t  thumb_gen;
    /* speakers */
    lv_obj_t *shuffle, *shuffle_l, *repeat, *repeat_l, *history;
    lv_obj_t *side, *spk_open, *spk_open_l;
    lv_obj_t *spk_list, *spk_state, *scan_btn;
    lv_obj_t *dial, *needle;
    td_peer_t spk[MAX_SPK];
    lv_obj_t *spk_btn[MAX_SPK], *spk_mark[MAX_SPK];
    bool      scanning;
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

static void fmt_dur(char *o, size_t n, uint32_t ms)
{
    uint32_t s = (ms + 500) / 1000;
    snprintf(o, n, "%lu:%02lu", (unsigned long)(s / 60), (unsigned long)(s % 60));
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
static bool mix_has(uint32_t id) { return id / 8 < b.in_mix_cap && b.in_mix[id / 8] >> (id % 8) & 1; }

static bool mix_add(uint32_t id)
{
    if (mix_has(id)) return true;
    if (id / 8 >= b.in_mix_cap) {
        uint32_t cap = id / 8 + 1024;
        uint8_t *t = realloc(b.in_mix, cap);
        if (!t) return false;
        memset(t + b.in_mix_cap, 0, cap - b.in_mix_cap);
        b.in_mix = t;
        b.in_mix_cap = cap;
    }
    if (b.nmix == b.mix_cap) {
        uint32_t cap = b.mix_cap ? b.mix_cap * 2 : 64;
        uint32_t *t = realloc(b.mix, cap * sizeof *t);
        if (!t) return false;
        b.mix = t;
        b.mix_cap = cap;
    }
    b.mix[b.nmix++] = id;
    b.in_mix[id / 8] |= (uint8_t)(1u << (id % 8));
    return true;
}

static void mix_clear(void)
{
    b.nmix = 0;
    if (b.in_mix) memset(b.in_mix, 0, b.in_mix_cap);
}

/* 0 = none of these songs are in the mix, 1 = some, 2 = all */
static int mix_state(const uint32_t *ids, uint32_t n)
{
    uint32_t in = 0;
    for (uint32_t i = 0; i < n; i++) {
        in += mix_has(ids[i]);
        if (in && in <= i) return 1;
    }
    return !in ? 0 : in == n ? 2 : 1;
}

static void tray_refresh(void)
{
    bool on = b.nmix > 0;
    for (int i = 0; i < 4; i++) lv_obj_set_hidden(b.mix_btn[i], !on);
    lv_obj_set_hidden(b.shuffle, on);
    lv_obj_set_hidden(b.repeat, on);
    lv_obj_set_hidden(b.history, on);
    lv_obj_set_width(b.tray_text, on ? 250 : 378);
    if (b.note_until) return;
    char t[64];
    snprintf(t, sizeof t, "YOUR MIX:  %u song%s", (unsigned)b.nmix, b.nmix == 1 ? "" : "s");
    ui_label(b.tray_text, on ? t : "Pull tapes out with  " LV_SYMBOL_PLUS "  to make a mix");
}

static void mix_toggle(const uint32_t *ids, uint32_t n)
{
    if (mix_state(ids, n) == 2) {
        for (uint32_t i = 0; i < n; i++) b.in_mix[ids[i] / 8] &= (uint8_t)~(1u << (ids[i] % 8));
        uint32_t k = 0;
        for (uint32_t i = 0; i < b.nmix; i++) if (mix_has(b.mix[i])) b.mix[k++] = b.mix[i];
        b.nmix = k;
    } else {
        for (uint32_t i = 0; i < n; i++) if (!mix_add(ids[i])) break;
    }
    b.note_until = 0;
    tray_refresh();
}

static void send_list(td_event_id_t ev, const uint32_t *ids, uint32_t n, uint32_t first, bool shuffle)
{
    td_list_req_t r = { .ids = malloc((n ? n : 1) * sizeof *ids), .n = n, .first = first, .shuffle = shuffle };
    if (!r.ids) return;
    memcpy(r.ids, ids, n * sizeof *ids);
    if (!n || td_post(ev, &r, sizeof r) != ESP_OK) free(r.ids);      /* else the receiver owns it */
}

/* ---- what is on the shelf ------------------------------------------------------------------ */
static const lib_shelf_t *shelf(void) { return b.drilled ? &b.sub : &b.shelf; }
static uint32_t n_items(void) { return b.view == TAB_TAPES ? b.nlists : shelf()->ng; }

/* sides of the rack: at least six, so a short shelf leaves gaps instead of repeating */
static int32_t n_faces(void)
{
    int32_t n = (int32_t)((n_items() + ROWS - 1) / ROWS);
    return n < 6 ? 6 : n;
}

static int32_t wrap(int32_t v, int32_t n) { v %= n; return v < 0 ? v + n : v; }

static void spine_thumb(spine_t *s)
{
    int r = s->rep == LIB_NONE ? -1 : thumbs_get(s->rep, false, s->px);
    s->waiting = r == 0;
    lv_obj_set_hidden(s->img, r != 1);
    lv_obj_set_hidden(s->letter, r == 1);
    if (r == 1) lv_obj_invalidate(s->img);
}

static void spine_fill(spine_t *s, uint32_t i)
{
    bool there = i < n_items();
    lv_obj_set_hidden(s->box, !there);
    s->waiting = false;
    if (!there) return;
    char title[160], sub[160], ini[8];
    const char *name;
    uint32_t n = 0;
    const uint32_t *ids = NULL;
    int in = 0;
    bool now = false;
    s->rep = LIB_NONE;
    if (b.view == TAB_TAPES) {
        name = b.lists[i].name;
        const char *label = playlist_title(name);
        snprintf(title, sizeof title, "%s", label);
        if (label != name) snprintf(sub, sizeof sub, "%.*s", (int)(label - name - 1), name);       /* "Tape 07" */
        else snprintf(sub, sizeof sub, "%s", strncmp(name, "Tape ", 5) ? "Your mix" : "Recorded");
        name = label;
    } else {
        const lib_shelf_t *sh = shelf();
        ids = library_shelf_songs(sh, i, &n);
        name = library_shelf_name(sh, i);
        s->rep = ids[0];
        for (uint32_t k = 1; k < n && k < 40 && !*library_text(s->rep, LIB_ALBUM); k++) s->rep = ids[k];
        static const char *const none[] = { "Unknown Artist", "Loose songs", "No genre", "Untitled" };
        now = sh->by == LIB_BY_SONG && ids[0] == b.playing_id;
        snprintf(title, sizeof title, "%s%s", now ? LV_SYMBOL_PLAY " " : "", *name ? name : none[sh->by]);
        if (sh->by == LIB_BY_SONG || sh->by == LIB_BY_ALBUM) {
            const char *ar = library_text(ids[0], LIB_ARTIST);
            bool mixed = library_text(ids[n - 1], LIB_ARTIST) != ar || library_text(ids[n / 2], LIB_ARTIST) != ar;
            snprintf(sub, sizeof sub, "%s", mixed ? "Various artists" : ar);
        } else {
            snprintf(sub, sizeof sub, "%u song%s", (unsigned)n, n == 1 ? "" : "s");
        }
        in = mix_state(ids, n);
    }
    initial(ini, name);
    lv_color_t c = tape_color(name);
    ui_label(s->title, title);
    ui_label(s->sub, sub);
    ui_label(s->letter, ini);
    lv_obj_set_style_text_color(s->title, now ? lv_color_hex(0xB3231D) : C_INK, 0);
    lv_obj_set_style_bg_color(s->stripe, c, 0);
    lv_obj_set_style_bg_color(s->letter, c, 0);
    lv_obj_set_hidden(s->tab, b.view == TAB_TAPES);
    ui_label(lv_obj_get_child(s->tab, 0), in == 2 ? LV_SYMBOL_OK : in == 1 ? LV_SYMBOL_MINUS : LV_SYMBOL_PLUS);
    lv_obj_set_style_bg_color(s->tab, in ? C_AMBER : C_MANILA, 0);
    lv_obj_set_x(s->box, in ? 10 : 4);                       /* pulled out of the rack a little */
    spine_thumb(s);
}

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
        if (!seen) { f->face = -1; continue; }
        int32_t face = wrap(base + j, faces);
        if (f->face != face) {
            f->face = face;
            for (uint32_t r = 0; r < ROWS; r++) spine_fill(&f->s[r], (uint32_t)face * ROWS + r);
        }
        lv_obj_set_pos(f->box, MIDDLE + (int32_t)lroundf(FACE_R * sinf(th)) - w / 2, 0);
        lv_obj_set_width(f->box, w);
        lv_obj_set_style_bg_opa(f->shade, (lv_opa_t)(190 * (1 - c)), 0);
    }
}

static void rack_refill(void)
{
    for (int i = 0; i < NFACE; i++) b.f[i].face = -1;
    rack_place();
    bool none = !n_items();
    lv_obj_set_hidden(b.empty, !none);
    if (none) ui_label(b.empty, b.view == TAB_TAPES ? "No tapes yet.\nRecording makes one, and so does saving a mix."
        : "No songs yet.\nPress REC, connect your phone to \"Tape Deck\" and play something,\n"
          "or copy music to TapeDeck/Library on the SD card from a computer.");
    lv_obj_set_hidden(b.letters, b.view == TAB_TAPES || b.drilled || none);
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
    b.pos = (float)wrap((int32_t)lroundf(b.pos), n_faces());
    rack_place();
}

/* turns the rack until side `to` faces us */
static void turn_to(int32_t to)
{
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

static void shelf_build(void)
{
    static const lib_by_t by[] = { LIB_BY_ARTIST, LIB_BY_ALBUM, LIB_BY_GENRE, LIB_BY_SONG };
    b.dirty = false;
    if (b.view == TAB_TAPES) {
        free(b.lists);
        b.nlists = playlist_list(TD_TAPE_DIR, &b.lists);
        return;
    }
    library_shelf_free(&b.shelf);
    library_shelf(by[b.view], NULL, 0, &b.shelf);
    b.built_for = library_count();
}

static void back_refresh(const char *name)
{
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
    uint32_t first = y > 0 ? (uint32_t)(y / CASE_RH) : 0;
    for (uint32_t k = 0; k < CASE_ROWS; k++) {
        case_row_t *r = &b.cr[k];
        r->i = first + k;
        bool there = r->i < b.cas_n;
        lv_obj_set_hidden(r->row, !there);
        if (!there) continue;
        lv_obj_set_y(r->row, (int32_t)(r->i * CASE_RH));
        uint32_t id = b.cas_ids[r->i];
        lib_track_t t;
        if (!library_get(id, &t)) { ui_label(r->title, "(gone)"); lv_obj_set_hidden(r->pen, true); continue; }
        lv_obj_set_hidden(r->pen, !t.ours);
        lv_obj_set_width(r->title, t.ours ? 306 : 350);
        char no[8], d[16], title[170];
        snprintf(no, sizeof no, "%u", (unsigned)(r->i + 1));
        snprintf(title, sizeof title, "%s%s", t.title, t.partial ? "  (partial)" : "");
        fmt_dur(d, sizeof d, t.duration_ms);
        bool now = id == b.playing_id;
        ui_label(r->no, now ? LV_SYMBOL_PLAY : no);
        ui_label(r->title, title);
        ui_label(r->dur, d);
        lv_obj_set_style_text_color(r->title, now ? lv_color_hex(0xB3231D) : C_INK, 0);
        bool in = mix_has(id);
        ui_label(lv_obj_get_child(r->tab, 0), in ? LV_SYMBOL_OK : LV_SYMBOL_PLUS);
        lv_obj_set_style_bg_color(r->tab, in ? C_AMBER : C_MANILA, 0);
    }
    ui_label(b.cas_add_l, mix_state(b.cas_ids, b.cas_n) == 2 ? LV_SYMBOL_OK "  IN YOUR MIX" : LV_SYMBOL_PLUS "  ADD TO MIX");
}

static void case_cover(void)
{
    int r = b.cas_n ? thumbs_get(b.cas_ids[0], true, b.cas_px) : -1;
    b.cas_waiting = r == 0;
    lv_obj_set_hidden(b.cas_img, r != 1);
    lv_obj_set_hidden(b.cas_letter, r == 1);
    if (r == 1) lv_obj_invalidate(b.cas_img);
}

static void case_open(const uint32_t *ids, uint32_t n, const char *title, const char *sub)
{
    uint32_t *t = malloc((n ? n : 1) * sizeof *t);
    if (!t) return;
    memcpy(t, ids, n * sizeof *t);
    free(b.cas_ids);
    b.cas_ids = t;
    b.cas_n = n;
    b.cas_tape[0] = 0;                                      /* open_item says so if it is one */
    lv_obj_set_hidden(b.cas_pen, true);
    char ini[8], s[200];
    initial(ini, title);
    ui_label(b.cas_title, title);
    snprintf(s, sizeof s, "%s%s%u song%s", sub, *sub ? "  ·  " : "", (unsigned)n, n == 1 ? "" : "s");
    ui_label(b.cas_sub, s);
    ui_label(b.cas_letter, ini);
    lv_obj_set_style_bg_color(b.cas_letter, tape_color(title), 0);
    lv_obj_set_height(b.cas_space, (int32_t)(n * CASE_RH));
    lv_obj_set_hidden(b.cas, false);
    lv_obj_update_layout(b.cas);
    lv_obj_scroll_to_y(b.cas_list, 0, LV_ANIM_OFF);
    case_rows();
    case_cover();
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
}

static void case_open_album(const uint32_t *ids, uint32_t n)
{
    const char *al = library_text(ids[0], LIB_ALBUM), *ar = library_text(ids[0], LIB_ARTIST);
    bool mixed = library_text(ids[n - 1], LIB_ARTIST) != ar || library_text(ids[n / 2], LIB_ARTIST) != ar;
    case_open(ids, n, *al ? al : "Loose songs", mixed ? "Various artists" : ar);
}

static void on_case_row(lv_event_t *e)
{
    case_row_t *r = lv_event_get_user_data(e);
    if (r->i < b.cas_n) send_list(TD_EVT_UI_PLAY_LIST, b.cas_ids, b.cas_n, b.cas_ids[r->i], false);
}

static void on_case_tab(lv_event_t *e)
{
    case_row_t *r = lv_event_get_user_data(e);
    if (r->i >= b.cas_n) return;
    mix_toggle(&b.cas_ids[r->i], 1);
    case_rows();
}

static void on_case_pen(lv_event_t *e) { (void)e; if (b.cas_tape[0]) ui_name_tape(b.cas_tape); }
static void on_row_pen(lv_event_t *e)
{
    const case_row_t *r = lv_event_get_user_data(e);
    if (r->i < b.cas_n) ui_name_song(b.cas_ids[r->i]);
}
static void on_case_scroll(lv_event_t *e) { (void)e; case_rows(); }
static void on_case_play(lv_event_t *e)
{
    send_list(TD_EVT_UI_PLAY_LIST, b.cas_ids, b.cas_n, LIB_NONE, (bool)(uintptr_t)lv_event_get_user_data(e));
}
static void on_case_add(lv_event_t *e) { (void)e; if (b.cas_n) mix_toggle(b.cas_ids, b.cas_n); case_rows(); }

static void case_close(void)
{
    if (lv_obj_is_hidden(b.cas)) return;
    lv_obj_set_hidden(b.cas, true);
    b.cas_waiting = false;
    rack_refill();                                          /* the mix may have changed */
}
static void on_case_close(lv_event_t *e) { (void)e; case_close(); }

/* ---- touching the rack ------------------------------------------------------------------------ */
static void open_item(uint32_t i)
{
    uint32_t n;
    if (b.view == TAB_TAPES) {
        uint32_t *ids;
        n = playlist_load(TD_TAPE_DIR, b.lists[i].name, &ids);
        if (n) tape_open(ids, n, b.lists[i].name);
        else ui_browse_note("Nothing on this tape is in the library any more");
        free(ids);
        return;
    }
    const lib_shelf_t *sh = shelf();
    const uint32_t *ids = library_shelf_songs(sh, i, &n);
    if (sh->by == LIB_BY_SONG) {                            /* a single: play on through the shelf */
        send_list(TD_EVT_UI_PLAY_LIST, sh->ids, sh->n, ids[0], false);
        return;
    }
    if (sh->by == LIB_BY_ALBUM) { case_open_album(ids, n); return; }
    library_shelf_free(&b.sub);
    if (!library_shelf(LIB_BY_ALBUM, ids, n, &b.sub)) return;
    if (b.sub.ng == 1) { case_open_album(b.sub.ids, b.sub.n); return; }
    const char *name = library_shelf_name(&b.shelf, i);
    b.top_pos = b.pos;
    b.drilled = true;
    b.pos = 0;
    back_refresh(*name ? name : "No genre");
    rack_refill();
}

static void on_back(lv_event_t *e)
{
    (void)e;
    lv_anim_delete(&b.pos, turn_cb);
    b.drilled = false;
    b.pos = (float)wrap((int32_t)b.top_pos, n_faces());
    back_refresh("");
    rack_refill();
}

static void rack_tap(int32_t x, int32_t y)
{
    int32_t dx = x - MIDDLE, at = (int32_t)lroundf(b.pos);
    if (dx < -FACE_W / 2 || dx > FACE_W / 2) { turn_to(at + (dx < 0 ? -1 : 1)); return; }
    int32_t row = (y - TOWER_Y) / ROW_H;
    if (row < 0 || row >= ROWS) return;
    uint32_t i = (uint32_t)(wrap(at, n_faces()) * ROWS + row);
    if (i >= n_items()) return;
    if (b.view != TAB_TAPES && dx > FACE_W / 2 - TAB_W - 8) {
        uint32_t n;
        const uint32_t *ids = library_shelf_songs(shelf(), i, &n);
        mix_toggle(ids, n);
        rack_refill();
    } else {
        open_item(i);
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
    if (i == last || !n_items()) return;
    last = i;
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
    shelf_build();
    back_refresh("");
    rack_refill();
}

static void on_tab(lv_event_t *e) { show_view((int)(intptr_t)lv_event_get_user_data(e)); }

/* ---- keeping up ----------------------------------------------------------------------------------- */
static void on_timer(lv_timer_t *t)
{
    (void)t;
    if (b.note_until && (int32_t)(lv_tick_get() - b.note_until) > 0) { b.note_until = 0; tray_refresh(); }
    if (lv_screen_active() != b.scr) return;
    if (b.dirty && !b.down && !b.drilled && lv_obj_is_hidden(b.cas) && !lv_anim_get(&b.pos, turn_cb)) ui_browse_reload();
    uint32_t g = thumbs_generation();
    if (g == b.thumb_gen) return;
    b.thumb_gen = g;
    for (int i = 0; i < NFACE; i++)
        for (int r = 0; r < ROWS; r++) if (b.f[i].face >= 0 && b.f[i].s[r].waiting) spine_thumb(&b.f[i].s[r]);
    if (b.cas_waiting) case_cover();
}

void ui_browse_reload(void)
{
    if (!b.scr) return;
    bool idle = !b.down && !b.drilled && lv_obj_is_hidden(b.cas) && !lv_anim_get(&b.pos, turn_cb);
    if (!idle) {                                            /* not under someone's finger */
        b.dirty = true;
        if (!lv_obj_is_hidden(b.cas)) case_rows();
        return;
    }
    lib_status_t st;
    library_status(&st);
    uint32_t n = library_count();
    /* sorting a big shelf takes a moment: while a scan adds songs, only when it has grown noticeably */
    if (st.scanning && b.built_for > 2000 && n >= b.built_for && n < b.built_for + b.built_for / 5) return;
    shelf_build();
    b.pos = (float)wrap((int32_t)b.pos, n_faces());
    rack_refill();
}

void ui_browse_mark_playing(uint32_t id)
{
    b.playing_id = id;
    if (!b.scr) return;
    if (b.view == TAB_SONGS && !b.down) rack_refill();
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
    ui_label(b.tray_text, msg);
    if (b.view == TAB_TAPES) ui_browse_reload();            /* a mix was saved */
}

/* ---- the mix tray, shuffle and repeat ---------------------------------------------------------------- */
static bool    s_shuffle;
static uint8_t s_repeat;

static void on_mix_go(lv_event_t *e) { send_list(TD_EVT_UI_PLAY_LIST, b.mix, b.nmix, LIB_NONE, (bool)(uintptr_t)lv_event_get_user_data(e)); }
static void on_mix_save(lv_event_t *e) { (void)e; send_list(TD_EVT_UI_SAVE_LIST, b.mix, b.nmix, LIB_NONE, false); }
static void on_mix_clear(lv_event_t *e)
{
    (void)e;
    mix_clear();
    b.note_until = 0;
    tray_refresh();
    rack_refill();
    if (!lv_obj_is_hidden(b.cas)) case_rows();
}
static void on_shuffle(lv_event_t *e) { (void)e; bool v = !s_shuffle; td_post(TD_EVT_UI_SHUFFLE, &v, sizeof v); }
static void on_repeat(lv_event_t *e)  { (void)e; uint8_t v = (uint8_t)((s_repeat + 1) % 3); td_post(TD_EVT_UI_REPEAT, &v, sizeof v); }
static void on_history(lv_event_t *e) { (void)e; td_post(TD_EVT_UI_HISTORY, NULL, 0); }
static void on_deck(lv_event_t *e)    { (void)e; td_post(TD_EVT_UI_DECK, NULL, 0); }

void ui_browse_set_modes(bool shuffle, uint8_t repeat)
{
    s_shuffle = shuffle;
    s_repeat = repeat;
    if (!b.scr) return;
    lv_obj_set_state(b.shuffle, LV_STATE_CHECKED, shuffle);
    ui_label(b.shuffle_l, shuffle ? LV_SYMBOL_SHUFFLE "  SHUFFLE ON" : LV_SYMBOL_SHUFFLE "  SHUFFLE");
    lv_obj_set_state(b.repeat, LV_STATE_CHECKED, repeat != 0);
    ui_label(b.repeat_l, repeat == 2 ? LV_SYMBOL_LOOP "  REPEAT ONE" : repeat == 1 ? LV_SYMBOL_LOOP "  REPEAT ALL"
                                                                                             : LV_SYMBOL_LOOP "  REPEAT");
}

static void side_show(bool on)
{
    lv_obj_set_hidden(b.side, !on);
    lv_obj_set_state(b.spk_open, LV_STATE_CHECKED, on);
}
static void on_side(lv_event_t *e) { (void)e; side_show(lv_obj_is_hidden(b.side)); }

/* ---- speakers: an FM tuning dial ------------------------------------------------------------ */
#define DIAL_W   232
#define DIAL_H   78
#define DIAL_X0  10                    /* x of 88 MHz inside the dial */
#define DIAL_X1  (DIAL_W - 10)         /* x of 108 MHz */
#define C_DIAL   lv_color_hex(0x2B1F0E)
#define C_NEEDLE lv_color_hex(0xFF3B30)

/* every speaker gets a station of its own, stable across scans: 88.1 … 107.9 MHz, odd tenths */
static uint16_t station_tenths(const uint8_t bda[6])
{
    uint32_t h = 2166136261u;
    for (int i = 0; i < 6; i++) h = (h ^ bda[i]) * 16777619u;
    return (uint16_t)(881 + 2 * (h % 100));
}

static int32_t station_x(uint16_t tenths) { return DIAL_X0 + (int32_t)(tenths - 880) * (DIAL_X1 - DIAL_X0) / 200; }

static void needle_x(void *obj, int32_t x) { lv_obj_set_x(obj, x); }

static void needle_park(int32_t x)
{
    lv_anim_delete(b.needle, needle_x);
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, b.needle);
    lv_anim_set_exec_cb(&a, needle_x);
    lv_anim_set_values(&a, lv_obj_get_x(b.needle), x - 1);
    lv_anim_set_duration(&a, 450);
    lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
    lv_anim_start(&a);
}

static void needle_sweep(bool on)
{
    lv_anim_delete(b.needle, needle_x);
    if (!on) return;
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, b.needle);
    lv_anim_set_exec_cb(&a, needle_x);
    lv_anim_set_values(&a, DIAL_X0 - 1, DIAL_X1 - 1);
    lv_anim_set_duration(&a, 2400);
    lv_anim_set_reverse_duration(&a, 2400);
    lv_anim_set_repeat_count(&a, LV_ANIM_REPEAT_INFINITE);
    lv_anim_set_path_cb(&a, lv_anim_path_ease_in_out);
    lv_anim_start(&a);
}

static void build_dial(lv_obj_t *p, int x, int y)
{
    b.dial = mk_box(p, x, y, DIAL_W, DIAL_H, C_DIAL);
    lv_obj_set_style_radius(b.dial, 6, 0);
    lv_obj_set_style_border_width(b.dial, 1, 0);
    lv_obj_set_style_border_color(b.dial, lv_color_hex(0x4A3518), 0);
    lv_obj_set_style_shadow_width(b.dial, 14, 0);                  /* warm backlight glow */
    lv_obj_set_style_shadow_color(b.dial, lv_color_hex(0xFFB547), 0);
    lv_obj_set_style_shadow_opa(b.dial, LV_OPA_20, 0);
    mk_label(b.dial, 6, 4, 0, &lv_font_montserrat_14, C_AMBER3, "FM");
    lv_obj_t *mhz = mk_label(b.dial, DIAL_W - 40, 4, 34, &lv_font_montserrat_14, C_AMBER3, "MHz");
    lv_obj_set_style_text_align(mhz, LV_TEXT_ALIGN_RIGHT, 0);
    for (int f = 88; f <= 108; f++) {
        int32_t tx = station_x((uint16_t)(f * 10));
        bool major = (f % 4) == 0;
        lv_obj_t *t = mk_box(b.dial, tx, major ? 40 : 46, 1, major ? 14 : 8, C_AMBER3);
        (void)t;
        if (major) {
            char n[8];
            snprintf(n, sizeof n, "%d", f);
            lv_obj_t *l = mk_label(b.dial, tx - 14, 56, 28, &lv_font_montserrat_14, C_AMBER, n);
            lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
        }
    }
    b.needle = mk_box(b.dial, DIAL_X0 - 1, 6, 3, DIAL_H - 12, C_NEEDLE);
    lv_obj_set_style_shadow_width(b.needle, 6, 0);
    lv_obj_set_style_shadow_color(b.needle, C_NEEDLE, 0);
}

static void on_scan(lv_event_t *e) { (void)e; td_post(TD_EVT_UI_SCAN, NULL, 0); }

static void on_speaker(lv_event_t *e)
{
    int i = (int)(intptr_t)lv_event_get_user_data(e);
    if (i >= b.nspk) return;
    needle_park(station_x(station_tenths(b.spk[i].bda)));
    td_post(TD_EVT_UI_CONNECT_SPEAKER, &b.spk[i], sizeof b.spk[i]);
}

static void spk_state_text(const char *extra)
{
    char s[120];
    const uint8_t out = app_settings()->output;
    const char *icon = out == OUT_USB ? LV_SYMBOL_USB : out == OUT_BOARD ? LV_SYMBOL_VOLUME_MAX : b.spk_connected ? LV_SYMBOL_BLUETOOTH : LV_SYMBOL_REFRESH;
    if (b.spk_name[0]) snprintf(s, sizeof s, "%s %s%s", icon, b.spk_name, b.spk_connected ? "" : out == OUT_USB ? "  unplugged" : "  tuning in…");
    else snprintf(s, sizeof s, "%s", extra ? extra : "No speaker yet");
    ui_label(b.spk_state, s);
    ui_label(b.spk_open_l, b.spk_name[0] ? s : LV_SYMBOL_BLUETOOTH "  PICK A SPEAKER");
}

void ui_browse_speakers_clear(bool scanning)
{
    if (!b.scr) return;
    for (int i = 0; i < b.nspk; i++) { lv_obj_delete(b.spk_btn[i]); lv_obj_delete(b.spk_mark[i]); }
    b.nspk = 0;
    b.scanning = scanning;
    lv_obj_set_state(b.scan_btn, LV_STATE_DISABLED, scanning);
    needle_sweep(scanning);
    if (scanning && !b.spk_connected) side_show(true);
    if (!b.spk_connected) spk_state_text(scanning ? "Scanning the dial…" : NULL);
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
    for (int i = 0; i < b.nspk; i++) if (!memcmp(b.spk[i].bda, p->bda, 6)) return;
    if (b.nspk >= MAX_SPK) return;
    int i = b.nspk++;
    b.spk[i] = *p;
    uint16_t st = station_tenths(p->bda);
    char name[110], dev[72];
    if (p->name[0]) snprintf(dev, sizeof dev, "%s", p->name);
    else snprintf(dev, sizeof dev, "%02X:%02X:%02X:%02X:%02X:%02X", p->bda[0], p->bda[1], p->bda[2], p->bda[3], p->bda[4], p->bda[5]);
    snprintf(name, sizeof name, "%u.%u  %s", st / 10, st % 10, dev);

    /* station marker on the dial (tap it, too) */
    lv_obj_t *m = mk_box(b.dial, station_x(st) - 5, 22, 11, 14, C_AMBER);
    lv_obj_set_style_radius(m, 2, 0);
    lv_obj_set_clickable(m, true);
    lv_obj_set_ext_click_area(m, 8);
    lv_obj_add_event_cb(m, on_speaker, LV_EVENT_CLICKED, (void *)(intptr_t)i);
    lv_obj_move_foreground(b.needle);
    b.spk_mark[i] = m;

    /* list row: station + name, signal bars on the right */
    lv_obj_t *bt = mk_btn(b.spk_list, 0, i * 50, 232, 44, "", NULL, on_speaker, (void *)(intptr_t)i);
    lv_obj_set_style_border_color(bt, C_LINE, 0);
    lv_obj_t *l = lv_obj_get_child(bt, 0);
    ui_label(l, name);
    lv_obj_set_style_pad_all(bt, 0, 0);
    lv_obj_set_width(l, 170);
    lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_align(l, LV_ALIGN_LEFT_MID, 10, 0);
    int n = bars(p->rssi);
    for (int k = 0; k < 4; k++) {
        lv_obj_t *bar = mk_box(bt, 0, 0, 5, 6 + k * 5, k < n ? C_AMBER : C_LINE);
        lv_obj_align(bar, LV_ALIGN_BOTTOM_RIGHT, -10 - (3 - k) * 8, -12);
    }
    b.spk_btn[i] = bt;
}

void ui_browse_scan_done(void)
{
    if (!b.scr) return;
    b.scanning = false;
    lv_obj_set_state(b.scan_btn, LV_STATE_DISABLED, false);
    needle_sweep(false);
    int at = -1;
    for (int i = 0; i < b.nspk; i++) if (b.spk_name[0] && !strcmp(b.spk[i].name, b.spk_name)) at = i;
    needle_park(at >= 0 ? station_x(station_tenths(b.spk[at].bda)) : DIAL_X0);
    if (!b.spk_connected) spk_state_text(b.nspk ? "Tap a station to tune in" : "Nothing on the dial: is the speaker in pairing mode?");
}

void ui_browse_set_speaker(const char *name, bool connected)
{
    snprintf(b.spk_name, sizeof b.spk_name, "%s", name ? name : "");
    bool was = b.spk_connected;
    b.spk_connected = connected && name;
    if (!b.scr) return;
    if (b.spk_connected && !was) side_show(false);         /* tuned in: back to the tapes */
    spk_state_text(NULL);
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
    lv_obj_t *cap = mk_box(b.scr, 72, 50, 656, 8, C_POST);
    lv_obj_set_style_radius(cap, 4, 0);
    b.tower = mk_box(b.scr, 0, TOWER_Y, 800, TOWER_H, C_FACE);
    for (int i = 0; i < NFACE; i++) {
        face_t *f = &b.f[i];
        f->face = -1;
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
            s->sub = mk_label(s->box, 58, 26, FACE_W - 12 - 58 - TAB_W - 4, &lv_font_montserrat_14, C_PENCIL, "");
            s->tab = mk_tab(s->box, FACE_W - 12 - TAB_W + 2, 4, TAB_W - 6, ROW_H - 12);
        }
        f->shade = mk_box(f->box, -2, 0, FACE_W, TOWER_H, lv_color_black());
        lv_obj_set_style_bg_opa(f->shade, LV_OPA_TRANSP, 0);
    }
    b.empty = mk_label(b.tower, 120, 110, 560, &lv_font_montserrat_20, C_MUTED, "");
    lv_label_set_long_mode(b.empty, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_height(b.empty, LV_SIZE_CONTENT);
    lv_obj_set_style_text_align(b.empty, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_clickable(b.tower, true);
    lv_obj_add_event_cb(b.tower, on_rack, LV_EVENT_ALL, NULL);

    lv_obj_t *base = mk_box(b.scr, 40, TOWER_Y + TOWER_H, 720, 26, C_POST);
    lv_obj_set_style_radius(base, 13, 0);
    b.letters = mk_box(base, 0, 0, 720, 26, C_POST);
    lv_obj_set_style_radius(b.letters, 13, 0);
    lv_obj_set_clickable(b.letters, true);
    lv_obj_set_ext_click_area(b.letters, 6);
    lv_obj_add_event_cb(b.letters, on_letters, LV_EVENT_PRESSED, NULL);
    lv_obj_add_event_cb(b.letters, on_letters, LV_EVENT_PRESSING, NULL);
    for (int i = 0; i < 27; i++) {
        const char t[2] = { i ? (char)('A' + i - 1) : '#', 0 };
        lv_obj_t *l = mk_label(b.letters, 8 + i * 704 / 27, 5, 704 / 27, &lv_font_montserrat_14, C_AMBER, t);
        lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
    }

    /* the sticker that leads back from one artist's or genre's albums */
    b.back = mk_btn(b.scr, 250, 394, 300, 30, "", &b.back_l, on_back, NULL);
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
    b.cas = mk_box(b.scr, 40, 54, 720, 366, C_SMOKE);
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
    mk_btn(b.cas, 14, 170, 156, 42, LV_SYMBOL_PLAY "  PLAY", NULL, on_case_play, (void *)0);
    mk_btn(b.cas, 14, 217, 156, 42, LV_SYMBOL_SHUFFLE "  SHUFFLE", NULL, on_case_play, (void *)1);
    mk_btn(b.cas, 14, 264, 156, 42, "", &b.cas_add_l, on_case_add, NULL);
    mk_btn(b.cas, 14, 311, 156, 42, LV_SYMBOL_CLOSE "  PUT BACK", NULL, on_case_close, NULL);

    lv_obj_t *card = mk_box(b.cas, 184, 8, 524, 346, C_PAPER);
    lv_obj_set_style_radius(card, 3, 0);
    mk_box(card, 0, 0, 524, 6, lv_color_hex(0xE0533D));
    mk_box(card, 0, 6, 524, 4, lv_color_hex(0xF29A3A));
    b.cas_title = mk_label(card, 14, 15, 440, &lv_font_montserrat_20, C_INK, "");
    b.cas_pen = mk_btn(card, 466, 14, 46, 42, LV_SYMBOL_EDIT, NULL, on_case_pen, NULL);
    b.cas_sub = mk_label(card, 14, 40, 440, &lv_font_montserrat_14, C_PENCIL, "");
    b.cas_list = mk_box(card, 0, 62, 524, 284, C_PAPER);
    lv_obj_set_scrollable(b.cas_list, true);
    lv_obj_set_clickable(b.cas_list, true);
    lv_obj_set_scroll_dir(b.cas_list, LV_DIR_VER);
    lv_obj_add_event_cb(b.cas_list, on_case_scroll, LV_EVENT_SCROLL, NULL);
    b.cas_space = mk_box(b.cas_list, 0, 0, 1, 1, C_PAPER);
    for (int i = 0; i < CASE_ROWS; i++) {
        case_row_t *r = &b.cr[i];
        r->row = mk_box(b.cas_list, 0, 0, 524, CASE_RH, C_PAPER);
        lv_obj_set_clickable(r->row, true);
        lv_obj_set_style_bg_color(r->row, C_MANILA, LV_STATE_PRESSED);
        lv_obj_set_style_border_width(r->row, 1, 0);
        lv_obj_set_style_border_side(r->row, LV_BORDER_SIDE_BOTTOM, 0);
        lv_obj_set_style_border_color(r->row, lv_color_hex(0xC9BBA0), 0);
        lv_obj_add_event_cb(r->row, on_case_row, LV_EVENT_CLICKED, r);
        r->no = mk_label(r->row, 6, 11, 34, &lv_font_montserrat_14, C_PENCIL, "");
        lv_obj_set_style_text_align(r->no, LV_TEXT_ALIGN_RIGHT, 0);
        r->title = mk_label(r->row, 50, 7, 350, &lv_font_montserrat_20, C_INK, "");
        r->dur = mk_label(r->row, 402, 11, 52, &lv_font_montserrat_14, C_PENCIL, "");
        lv_obj_set_style_text_align(r->dur, LV_TEXT_ALIGN_RIGHT, 0);
        r->pen = mk_box(r->row, 360, 0, 44, CASE_RH - 1, C_PAPER);
        lv_obj_set_style_bg_color(r->pen, C_MANILA, LV_STATE_PRESSED);
        lv_obj_set_clickable(r->pen, true);
        lv_obj_add_event_cb(r->pen, on_row_pen, LV_EVENT_CLICKED, r);
        lv_obj_center(mk_label(r->pen, 0, 0, 0, &lv_font_montserrat_20, C_PENCIL, LV_SYMBOL_EDIT));
        r->tab = mk_tab(r->row, 468, 3, 42, CASE_RH - 8);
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
    build_case();

    lv_obj_t *bar = mk_box(b.scr, 0, 0, 800, 48, C_BAR);
    mk_btn(bar, 8, 8, 84, 32, LV_SYMBOL_LEFT "  DECK", NULL, on_deck, NULL);
    static const struct { const char *t; int x, w; } tabs[NTABS] = {
        { "ARTISTS", 104, 84 }, { "ALBUMS", 190, 80 }, { "GENRES", 272, 80 }, { "SONGS", 354, 74 }, { "TAPES", 430, 72 } };
    for (int i = 0; i < NTABS; i++) b.tab[i] = mk_btn(bar, tabs[i].x, 8, tabs[i].w, 32, tabs[i].t, NULL, on_tab, (void *)(intptr_t)i);
    b.spk_open = mk_btn(bar, 514, 8, 192, 32, "", &b.spk_open_l, on_side, NULL);     /* right of it: the battery */
    lv_obj_set_width(b.spk_open_l, 172);
    lv_obj_set_height(b.spk_open_l, 17);
    lv_label_set_long_mode(b.spk_open_l, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_style_text_align(b.spk_open_l, LV_TEXT_ALIGN_CENTER, 0);

    /* the mix */
    lv_obj_t *tray = mk_box(b.scr, 0, 428, 800, 52, C_BAR);
    b.tray_text = mk_label(tray, 16, 14, 450, &lv_font_montserrat_20, C_TEXT, "");
    b.mix_btn[0] = mk_btn(tray, 276, 6, 104, 40, LV_SYMBOL_PLAY "  PLAY", NULL, on_mix_go, (void *)0);
    b.mix_btn[1] = mk_btn(tray, 388, 6, 124, 40, LV_SYMBOL_SHUFFLE "  SHUFFLE", NULL, on_mix_go, (void *)1);
    b.mix_btn[2] = mk_btn(tray, 520, 6, 124, 40, LV_SYMBOL_SAVE "  SAVE TAPE", NULL, on_mix_save, NULL);
    b.mix_btn[3] = mk_btn(tray, 652, 6, 140, 40, LV_SYMBOL_CLOSE "  PUT ALL BACK", NULL, on_mix_clear, NULL);
    b.shuffle = mk_btn(tray, 526, 6, 130, 40, "", &b.shuffle_l, on_shuffle, NULL);
    b.repeat = mk_btn(tray, 662, 6, 130, 40, "", &b.repeat_l, on_repeat, NULL);
    b.history = mk_btn(tray, 402, 6, 118, 40, LV_SYMBOL_LIST "  HISTORY", NULL, on_history, NULL);

    /* speakers: a drawer over the right side */
    lv_obj_t *side = b.side = mk_box(b.scr, 536, 52, 256, BROWSE_H, lv_color_hex(0x0B0A0C));
    lv_obj_set_clickable(side, true);
    lv_obj_set_style_radius(side, 8, 0);
    lv_obj_set_style_border_width(side, 1, 0);
    lv_obj_set_style_border_color(side, C_AMBER3, 0);
    b.spk_state = mk_label(side, 12, 8, 232, &lv_font_montserrat_14, C_AMBER, "");
    lv_label_set_long_mode(b.spk_state, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_height(b.spk_state, 36);
    build_dial(side, 12, 48);
    b.spk_list = mk_box(side, 12, 136, 232, BROWSE_H - 136 - 58, lv_color_hex(0x0B0A0C));
    lv_obj_set_scrollable(b.spk_list, true);
    lv_obj_set_clickable(b.spk_list, true);
    b.scan_btn = mk_btn(side, 12, BROWSE_H - 52, 232, 40, LV_SYMBOL_REFRESH "  SCAN THE DIAL", NULL, on_scan, NULL);
    side_show(false);

    ui_browse_set_modes(s_shuffle, s_repeat);
    spk_state_text(NULL);
    tray_refresh();
    show_view(TAB_ALBUMS);
    lv_timer_create(on_timer, 150, NULL);
    return b.scr;
}
