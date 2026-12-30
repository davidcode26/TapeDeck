#include "ui/ui_details.h"
#include "app/psram.h"
#include "ui/ui.h"
#include "ui/ui_delete.h"
#include "ui/ui_name.h"
#include "ui/ui_parts.h"
#include "ui/ui_text.h"
#include "app/app_events.h"
#include "board/board.h"
#include "lib/finder.h"
#include "lib/library.h"
#include "lib/thumbs.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define C_NOTE   lv_color_hex(0xF7F1E1)      /* the paper of ui_delete.c */
#define C_INK    lv_color_hex(0x2B2A33)
#define C_PENCIL lv_color_hex(0x8A7C64)
#define NOTE_W 456
#define NOTE_H 640
#define ROW_H 22
#define COPY_H 32                            /* to be tapped */
#define BTN_W 128
#define ROWS_Y (18 + THUMB_L + 22)
#define SIDE_X (24 + THUMB_L + 14)         /* right of the cover */
#define SIDE_W (NOTE_W - 24 - SIDE_X)
#define VAL_X 96

static struct {
    lv_obj_t   *over, *rows, *text[2], *find[2], *find_l[2];      /* by ui_what_t; text NULL: not shown yet */
    ui_find_t   can[2];
    lv_obj_t   *pic, *no_pic;
    lv_timer_t *look;                        /* until the cover has been read */
    lv_image_dsc_t dsc;
    uint16_t   *px;
    uint32_t    id;
    lib_track_t t;
    int         y;
} s IN_PSRAM;

bool ui_details_shown(void) { return s.over != NULL; }

lv_obj_t *ui_details_button(lv_obj_t *p, int x, int y, int w, int h, lv_color_t c, lv_event_cb_t cb, void *arg)
{
    lv_obj_t *b = up_box(p, x, y, w, h, lv_color_black(), 6);
    lv_obj_set_style_bg_opa(b, LV_OPA_TRANSP, 0);
    lv_obj_set_clickable(b, cb != NULL);
    if (cb) {
        lv_obj_set_style_bg_color(b, c, LV_STATE_PRESSED);
        lv_obj_set_style_bg_opa(b, LV_OPA_30, LV_STATE_PRESSED);
        lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, arg);
    }
    lv_obj_t *ring = up_box(b, 0, 0, 24, 24, lv_color_black(), LV_RADIUS_CIRCLE);
    lv_obj_set_style_bg_opa(ring, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(ring, 2, 0);
    lv_obj_set_style_border_color(ring, c, 0);
    lv_obj_set_clickable(ring, false);
    lv_obj_center(ring);
    lv_obj_center(up_text(ring, 0, 0, 0, &lv_font_montserrat_14, c, "i"));
    return b;
}

static void picture(void)
{
    const int r = s.px ? thumbs_get(s.id, true, s.px) : -1;
    lv_obj_set_hidden(s.pic, r != 1);
    lv_obj_set_hidden(s.no_pic, r == 1);
    ui_label(lv_obj_get_child(s.no_pic, 0), r ? "no cover" : "");
    if (r == 1) lv_obj_invalidate(s.pic);
    if (r) lv_timer_pause(s.look); else lv_timer_resume(s.look);
}
static void on_look(lv_timer_t *t) { (void)t; picture(); }
static void on_gone(lv_event_t *e) { lv_free(lv_event_get_user_data(e)); }       /* nothing draws it any more */
void ui_details_cover(void) { if (s.over) picture(); }

static void picture_make(lv_obj_t *note)
{
    s.no_pic = up_box(note, 24, 18, THUMB_L, THUMB_L, C_NOTE, 0);
    lv_obj_set_style_border_width(s.no_pic, 2, 0);
    lv_obj_set_style_border_color(s.no_pic, lv_color_hex(0xC9BBA0), 0);
    lv_obj_center(up_text(s.no_pic, 0, 0, 0, &lv_font_montserrat_14, C_PENCIL, ""));
    s.pic = lv_image_create(note);
    lv_obj_set_pos(s.pic, 24, 18);
    s.px = lv_malloc(THUMB_L * THUMB_L * 2);
    if (s.px) {
        s.dsc = (lv_image_dsc_t){ .header = { .magic = LV_IMAGE_HEADER_MAGIC, .cf = LV_COLOR_FORMAT_RGB565, .w = THUMB_L, .h = THUMB_L, .stride = THUMB_L * 2 },
                                  .data_size = THUMB_L * THUMB_L * 2, .data = (const uint8_t *)s.px };
        lv_image_set_src(s.pic, &s.dsc);
        lv_obj_add_event_cb(s.pic, on_gone, LV_EVENT_DELETE, s.px);
    }
    s.look = lv_timer_create(on_look, 150, NULL);
    picture();
}

static void close_it(void)
{
    if (s.over) { lv_timer_delete(s.look); lv_obj_set_hidden(s.over, true); lv_obj_delete_async(s.over); }
    if (s.over && s.can[UI_ART] == FIND_BUSY) { const int32_t none = -1; td_post(TD_EVT_UI_ART, &none, sizeof none); }
    s.over = s.rows = s.text[0] = s.text[1] = NULL;
}
static void on_close(lv_event_t *e) { (void)e; close_it(); }
static void on_play(lv_event_t *e) { (void)e; const uint32_t id = s.id; close_it(); td_post(TD_EVT_UI_PLAY_TRACK, &id, sizeof id); }
static void on_copy(lv_event_t *e) { const uint32_t id = (uint32_t)(uintptr_t)lv_event_get_user_data(e); close_it(); ui_details_open(id); }
static void on_next(lv_event_t *e)                          /* the song's next file */
{
    (void)e;
    uint32_t *f, at = 0;
    const uint32_t n = library_files(s.id, &f);
    while (at < n && f[at] != s.id) at++;
    const uint32_t id = n ? f[(at + 1) % n] : LIB_NONE;
    free(f);
    if (id == LIB_NONE || id == s.id) return;
    close_it();
    ui_details_open(id);
}
static void deleted(uint32_t id) { if (s.over && s.id == id) close_it(); }
static void on_delete(lv_event_t *e) { (void)e; ui_delete_song(s.id, deleted); }
static void on_name(lv_event_t *e) { (void)e; close_it(); ui_name_song(s.id); }

/* v "": the file doesn't say */
static lv_obj_t *row(const char *what, const char *v, bool wrap)
{
    up_text(s.rows, 0, s.y, VAL_X - 4, &lv_font_montserrat_14, C_PENCIL, what);
    lv_obj_t *l = up_text(s.rows, VAL_X, s.y, NOTE_W - 48 - VAL_X, &lv_font_montserrat_14, *v ? C_INK : C_PENCIL, *v ? v : "none");
    s.y += ROW_H;
    if (!wrap) return l;
    lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_height(l, LV_SIZE_CONTENT);
    return l;
}

static const char *format_name(uint8_t f)
{
    return f == MF_M4A ? "AAC (M4A)" : f == MF_ALAC ? "Apple Lossless (M4A)" : f == MF_UNKNOWN ? "" : finder_format(f);
}

static void sound(char *out, size_t cap, const media_info_t *mi)
{
    int k = snprintf(out, cap, "%s", format_name(s.t.format));
    if (!mi) return;
#define MORE(...) do { if ((size_t)k < cap) k += snprintf(out + k, cap - (size_t)k, "  •  " __VA_ARGS__); } while (0)
    if (mi->kbps) MORE("%u kbps%s", (unsigned)mi->kbps, mi->vbr ? " on average" : "");
    if (mi->bits) MORE("%u bit", mi->bits);
    const uint32_t hz = mi->file_rate ? mi->file_rate : mi->sample_rate;
    char khz[16];
    snprintf(khz, sizeof khz, "%u.%03u", (unsigned)(hz / 1000), (unsigned)(hz % 1000));
    for (size_t n = strlen(khz); n && (khz[n - 1] == '0' || khz[n - 1] == '.'); n--) { const bool dot = khz[n - 1] == '.'; khz[n - 1] = 0; if (dot) break; }
    MORE("%s kHz", khz);
    const unsigned ch = mi->file_channels ? mi->file_channels : mi->channels;
    if (ch <= 2) MORE("%s", ch == 1 ? "mono" : "stereo"); else MORE("%u channels", ch);
#undef MORE
}

/* how it came here first; else what this file says of itself */
static void origin_row(const media_info_t *mi, const lib_origin_t *o)
{
    static const char *const how[FROM_KINDS] = { "", "Radio", "Music server", "Bluetooth", "Imported", "Live", "Made by the deck", "Karaoke" };
    const uint8_t k = o && o->what ? o->what : s.t.from < FROM_KINDS ? s.t.from : 0;
    const char *of = o && o->from[0] ? o->from : mi->source;
    char b[200], when[24] = "";
    if (o) { snprintf(when, sizeof when, "%s", o->when); if (strlen(when) > 10) when[10] = 0; }
    if (!k && !of[0]) return;
    snprintf(b, sizeof b, "%s%s%s%s%s", how[k], k && of[0] ? ": " : "", of, when[0] ? ",  " : "", when);
    row("ORIGIN", b, false);
}

static int length(char *b, size_t cap, const lib_track_t *t)
{
    int k = (int)strlen(ui_clock(b, cap, t->duration_ms));
    if (t->size && t->size < 1000000) k += snprintf(b + k, cap - (size_t)k, "  •  %u KB", (unsigned)(t->size / 1000));
    else if (t->size) k += snprintf(b + k, cap - (size_t)k, "  •  %u.%u MB", (unsigned)(t->size / 1000000), (unsigned)(t->size / 100000 % 10));
    return k;
}

/* The other files of this recording, found by their sound or their ID. A tap opens one */
static void copies(void)
{
    uint32_t *f;
    const uint32_t n = library_files(s.id, &f);
    lib_track_t *t = n > 1 ? malloc(sizeof *t) : NULL;
    bool first = true;
    for (uint32_t i = 0; t && i < n; i++) {
        if (f[i] == s.id || !library_get(f[i], t)) continue;
        char b[320];
        const bool other = strcmp(t->title, s.t.title) != 0;                  /* it is called something else there */
        int k = snprintf(b, sizeof b, "%s%s%s  •  %s  •  ", other ? t->title : "", other ? "  •  " : "", t->album[0] ? t->album : "No album", t->served ? library_lent(f[i]) ? "Another Tape Deck" : "Music server" : format_name(t->format));
        if (k < (int)sizeof b - 40) length(b + k, sizeof b - (size_t)k, t);
        const int w = NOTE_W - 48;
        lv_obj_t *r = up_box(s.rows, 0, s.y, w, COPY_H, C_PENCIL, 4);
        lv_obj_set_style_bg_opa(r, LV_OPA_TRANSP, 0);
        lv_obj_set_style_bg_opa(r, LV_OPA_30, LV_STATE_PRESSED);
        lv_obj_set_clickable(r, true);
        lv_obj_add_event_cb(r, on_copy, LV_EVENT_CLICKED, (void *)(uintptr_t)f[i]);
        if (first) up_text(r, 0, 8, VAL_X - 4, &lv_font_montserrat_14, C_PENCIL, "COPIES");
        up_text(r, VAL_X, 8, w - VAL_X - 24, &lv_font_montserrat_14, C_INK, b);
        up_text(r, w - 18, 8, 16, &lv_font_montserrat_14, C_PENCIL, LV_SYMBOL_RIGHT);
        first = false;
        s.y += COPY_H;
    }
    free(t);
    free(f);
}

static void fill(const media_info_t *mi, const lib_origin_t *origin, bool failed)
{
    const lib_track_t *t = &s.t;
    char b[200];
    lv_obj_clean(s.rows);
    s.text[0] = s.text[1] = NULL;
    s.y = 0;
    row("ALBUM", mi ? mi->album : t->album, false);
    b[0] = 0;
    if (t->track_no) snprintf(b, sizeof b, t->track_total ? "%u of %u" : "%u", t->track_no, t->track_total);
    row("TRACK", b, false);
    row("GENRE", mi ? mi->genre : t->genre, false);
    if (mi) {
        snprintf(b, sizeof b, "%s", mi->date);
        if (strlen(b) > 10) { if (t->ours && b[10] == 'T') { b[10] = ' '; b[16] = 0; } else b[10] = 0; }     /* 2026-12-22T20:55:11 */
        row(t->ours ? "RECORDED" : "DATE", b, false);
        origin_row(mi, origin);
    }
    if (t->place[0] && !t->served) row("PLACE", t->place, false);
    if (t->plays) { snprintf(b, sizeof b, "%u time%s", (unsigned)t->plays, t->plays == 1 ? "" : "s"); row("PLAYED", b, false); }
    if (t->partial) row("NOTE", "Only a part of the song", false);
    sound(b, sizeof b, mi);
    row("FORMAT", b, false);
    length(b, sizeof b, t);
    row("LENGTH", b, false);
    copies();
    if (mi) {
        s.text[UI_ART] = row("COVER", mi->has_cover ? "In the file" : "", false);
        s.text[UI_WORDS] = row("LYRICS", "", false);
    }
    if (t->served) row("FILE", library_lent(s.id) ? "On another Tape Deck of the group" : "On the music server", false);
    else if (failed) row("FILE", "It can't be read", false);
    else if (t->path[0]) {                                   /* it comes with the rest, from the card */
        const char *p = strstr(t->path, "/Library/");
        row("FILE", p ? p + 1 : t->path, true);
    }
}

static lv_obj_t *key(lv_obj_t *note, int x, int y, int w, const char *t, lv_obj_t **l, lv_event_cb_t cb, void *arg)
{
    lv_obj_t *b = up_button(note, x, y, w, 42, t, l, cb, arg);
    lv_obj_set_style_bg_color(b, C_INK, 0);
    lv_obj_set_style_bg_color(b, C_PENCIL, LV_STATE_DISABLED);
    lv_obj_set_style_border_width(b, 0, 0);
    lv_obj_set_style_text_color(*l, C_NOTE, 0);
    return b;
}

/* the buttons at the bottom, two rows of three; CLOSE is the last */
static lv_obj_t *button(lv_obj_t *note, int at, const char *t, lv_obj_t **l, lv_event_cb_t cb, void *arg) { return key(note, 24 + at % 3 * (BTN_W + 12), NOTE_H - 110 + at / 3 * 50, BTN_W, t, l, cb, arg); }

static void on_find(lv_event_t *e)
{
    td_post((ui_what_t)(intptr_t)lv_event_get_user_data(e) == UI_ART ? TD_EVT_UI_FIND_ART : TD_EVT_UI_FIND_WORDS, &s.id, sizeof s.id);
}

void ui_details_find(uint32_t id, ui_what_t what, ui_find_t find, const char *text)
{
    board_display_lock(0);
    if (s.over && s.id == id) {
        s.can[what] = find;
        lv_obj_set_hidden(s.find[what], find == FIND_CANT);
        lv_obj_set_state(s.find[what], LV_STATE_DISABLED, find == FIND_BUSY);
        ui_label(s.find_l[what], find == FIND_BUSY ? "SEARCHING" : what == UI_ART ? "FIND ART" : "FIND LYRICS");
        if (text && s.text[what]) { ui_label(s.text[what], text); lv_obj_set_style_text_color(s.text[what], C_INK, 0); }
    }
    board_display_unlock();
}

void ui_details_open(uint32_t id)
{
    if (s.over || !library_get(id, &s.t)) return;
    s.id = id;
    s.over = up_box(lv_layer_top(), 0, 0, UI_UP_W, UI_UP_H, lv_color_black(), 0);
    lv_obj_move_to_index(s.over, 0);                         /* under the dark screen */
    lv_obj_set_style_bg_opa(s.over, LV_OPA_60, 0);
    lv_obj_set_clickable(s.over, true);
    lv_obj_add_event_cb(s.over, on_close, LV_EVENT_CLICKED, NULL);       /* beside the note puts it away, too */
    lv_obj_t *note = up_box(s.over, (UI_UP_W - NOTE_W) / 2, (UI_UP_H - NOTE_H) / 2, NOTE_W, NOTE_H, C_NOTE, 4);
    lv_obj_set_clickable(note, true);
    /* a song with several files: the note is about one of them, with a key for the next, and one to play just this one */
    uint32_t *f, nf = library_files(id, &f), nth = 0;
    while (nth < nf && f[nth] != id) nth++;
    free(f);
    if (nf > 1) {
        char b[40];
        lv_obj_t *l;
        snprintf(b, sizeof b, "FILE %u OF %u  " LV_SYMBOL_RIGHT, (unsigned)(nth + 1), (unsigned)nf);
        key(note, SIDE_X, 18 + THUMB_L - 42, SIDE_W - 98, b, &l, on_next, NULL);
        key(note, NOTE_W - 24 - 90, 18 + THUMB_L - 42, 90, LV_SYMBOL_PLAY "  PLAY", &l, on_play, NULL);
    }
    lv_obj_t *name = up_text(note, SIDE_X, 18, SIDE_W, &lv_font_montserrat_20, C_INK, s.t.title);
    lv_obj_set_height(name, 2 * lv_font_get_line_height(&lv_font_montserrat_20));
    up_text(note, SIDE_X, 70, SIDE_W, &lv_font_montserrat_14, C_PENCIL, s.t.artist[0] ? s.t.artist : "Unknown Artist");
    up_box(note, 24, ROWS_Y - 11, NOTE_W - 48, 1, lv_color_hex(0xC9BBA0), 0);
    s.rows = up_box(note, 24, ROWS_Y, NOTE_W - 48, NOTE_H - 120 - ROWS_Y, C_NOTE, 0);
    lv_obj_set_scrollable(s.rows, true);                     /* a song with many files */
    lv_obj_set_scroll_dir(s.rows, LV_DIR_VER);
    lv_obj_set_clickable(s.rows, true);
    picture_make(note);
    lv_obj_t *l;
    int at = 0;
    if (ui_name_can(id)) button(note, at++, LV_SYMBOL_EDIT "  NAME IT", &l, on_name, NULL);
    s.find[UI_ART] = button(note, at++, "FIND ART", &s.find_l[UI_ART], on_find, (void *)(intptr_t)UI_ART);
    s.find[UI_WORDS] = button(note, at++, "FIND LYRICS", &s.find_l[UI_WORDS], on_find, (void *)(intptr_t)UI_WORDS);
    for (int i = 0; i < 2; i++) { lv_obj_set_hidden(s.find[i], true); s.can[i] = FIND_CANT; }      /* until the song has been looked at */
    if (!s.t.served) lv_obj_set_style_bg_color(button(note, at, LV_SYMBOL_TRASH "  DELETE", &l, on_delete, NULL), lv_color_hex(0xB3231D), 0);
    button(note, 5, "CLOSE", &l, on_close, NULL);
    fill(NULL, NULL, false);
    if (!s.t.served) td_post(TD_EVT_UI_DETAILS, &id, sizeof id);
}

void ui_details_read(uint32_t id, const media_info_t *mi, const lib_origin_t *origin)
{
    char path[LIB_PATH_MAX];
    library_path(id, path);
    board_display_lock(0);
    if (s.over && s.id == id) {                              /* it may be closed again, or another's */
        if (!s.t.served) snprintf(s.t.path, sizeof s.t.path, "%s", path);
        fill(mi, origin, !mi);
    }
    board_display_unlock();
}
