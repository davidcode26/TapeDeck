#include "ui/ui_width.h"
#include "ui/ui_glide.h"
#include "ui/ui_history.h"
#include "ui/ui_name.h"
#include "ui/ui_text.h"
#include "app/app_state.h"
#include "app/clock.h"
#include "lib/history.h"
#include "ui/ui_parts.h"
#include "server/decks.h"
#include "lib/library.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define C_FACE   lv_color_hex(0x1A191D)
#define C_BAR    lv_color_hex(0x242328)
#define C_LINE   lv_color_hex(0x34333A)
#define C_TEXT   lv_color_hex(0xE9E4DA)
#define C_AMBER  lv_color_hex(0xFFB547)
#define C_AMBER3 lv_color_hex(0xB98535)
#define C_SERVED lv_color_hex(0xCFE0EE)      /* of a server or another Tape Deck */
#define C_PAPER  lv_color_hex(0xF7F1E1)
#define C_EDGE   lv_color_hex(0xD8CDB4)      /* the pages underneath */
#define C_RULE   lv_color_hex(0xBFD0DE)      /* ruled lines */
#define C_INK    lv_color_hex(0x1F2A5C)
#define C_PENCIL lv_color_hex(0x5A5040)
#define C_FADED  lv_color_hex(0x9A9080)
#define C_BINDER lv_color_hex(0xB3231D)
#define C_REC    lv_color_hex(0xD2352C)
#define C_MARKER lv_color_hex(0xFFE066)      /* highlighter */
#define C_LEATHER lv_color_hex(0x5C2E1B)
#define C_STITCH lv_color_hex(0xB07B4F)

#define CELL_W   64
#define CELL_H   44
#define CAL_W    (12 + 7 * CELL_W)
#define CAL_H    374
#define BOOK_Y   458                         /* the diary, below the calendar */
#define PAGE_W   (UI_UP_W - 32)
#define ROW_H    48
#define DIARY_H   (UI_UP_H - BOOK_Y - 6 - 20 - 62)
#define LINES    (DIARY_H / ROW_H)            /* of the list, in view */
#ifdef TD_ANY_WIDTH
#define ROWS     13                          /* recycled diary lines: LINES and two more */
#else
#define ROWS     8
#endif
#define YEAR_MIN 2025
#define YEAR_MAX 2099

static const char *const MONTHS[] = { "January", "February", "March", "April", "May", "June", "July", "August",
                                      "September", "October", "November", "December" };
static const char *const DAYS[] = { "Sunday", "Monday", "Tuesday", "Wednesday", "Thursday", "Friday", "Saturday" };

typedef struct { lv_obj_t *box, *num, *mark, *hours, *dot; } cell_t;
typedef struct { lv_obj_t *row, *time, *title, *sub, *rec, *rec_l, *pen; uint32_t i, id; } line_t;     /* pen: names the recording; i: of the day's entries */

static struct {
    lv_obj_t *scr, *onoff, *onoff_l, *back_tape, *back_l;
    bool      library;                       /* opened from there */
    lv_obj_t *month_l, *year_l, *total, *extra, *extra_l, *circle;
    cell_t    c[42];
    lv_obj_t *day_l, *sum_l, *list, *space, *blank, *play, *recent, *recent_l;
    line_t    r[ROWS];
    hist_month_t m, loose;                   /* the month on the wall; the entries without a date */
    int       year, month, day;              /* day 0: showing the loose entries */
    bool      latest;                        /* RECENT: the last of the day on top */
    uint32_t  gen;
    uint32_t  playing;                       /* library id */
    struct { bool on, nearby; uint32_t id, at; char title[TD_META_STR], artist[TD_META_STR]; } now;      /* at: seconds since midnight */
} h = { .playing = LIB_NONE };

/* ---- small parts ----------------------------------------------------------------------------- */
static lv_obj_t *box(lv_obj_t *p, int x, int y, int w, int ht, lv_color_t bg, int radius)
{
    lv_obj_t *o = lv_obj_create(p);
    lv_obj_remove_style_all(o);
    lv_obj_set_pos(o, x, y);
    lv_obj_set_size(o, w, ht);
    lv_obj_set_style_bg_color(o, bg, 0);
    lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(o, radius, 0);
    lv_obj_set_scrollable(o, false);
    lv_obj_set_clickable(o, false);
    return o;
}

static lv_obj_t *text(lv_obj_t *p, int x, int y, int w, const lv_font_t *f, lv_color_t c, lv_text_align_t al, const char *s)
{
    lv_obj_t *l = lv_label_create(p);
    lv_obj_set_pos(l, x, y);
    if (w) { lv_obj_set_width(l, w); lv_obj_set_height(l, lv_font_get_line_height(f)); lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_DOTS); }
    lv_obj_set_style_text_font(l, f, 0);
    lv_obj_set_style_text_color(l, c, 0);
    lv_obj_set_style_text_align(l, al, 0);
    ui_label(l, s);
    return l;
}

static lv_obj_t *button(lv_obj_t *p, int x, int y, int w, int ht, lv_color_t bg, lv_color_t fg, const lv_font_t *f,
                        const char *s, lv_obj_t **lbl, lv_event_cb_t cb, void *arg)
{
    lv_obj_t *b = box(p, x, y, w, ht, bg, 4);
    lv_obj_set_clickable(b, true);
    lv_obj_set_style_opa(b, LV_OPA_60, LV_STATE_PRESSED);
    lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, arg);
    lv_obj_t *l = text(b, 0, 0, 0, f, fg, LV_TEXT_ALIGN_CENTER, s);
    lv_obj_center(l);
    if (lbl) *lbl = l;
    return b;
}

static lv_obj_t *deck_button(lv_obj_t *p, int x, int y, int w, int ht, const char *s, lv_obj_t **lbl, lv_event_cb_t cb, void *arg)
{
    lv_obj_t *b = button(p, x, y, w, ht, C_FACE, C_AMBER, &lv_font_montserrat_14, s, lbl, cb, arg);
    lv_obj_set_style_border_width(b, 1, 0);
    lv_obj_set_style_border_color(b, C_AMBER3, 0);
    return b;
}

static void clock_time(char *o, size_t n, uint32_t s)
{
    unsigned hh = s / 3600, mm = s / 60 % 60;
    snprintf(o, n, "%u:%02u %s", (hh + 11) % 12 + 1, mm, hh < 12 ? "AM" : "PM");
}

static void how_long(char *o, size_t n, uint32_t s)
{
    unsigned m = (s + 30) / 60;
    if (m < 60) snprintf(o, n, "%u min", m);
    else if (m < 6000) snprintf(o, n, "%u h %02u min", m / 60, m % 60);
    else snprintf(o, n, "%u h", (m + 30) / 60);
}

static bool today(struct tm *t)
{
    time_t now = time(NULL);
    return clock_is_set() && localtime_r(&now, t);
}

#ifndef TD_NO_DECK                          /* a board without the history screen: only the clock's page below is left */
/* ---- the diary ----------------------------------------------------------------------------------- */
static const hist_month_t *page(uint32_t *first, uint32_t *n)
{
    const hist_month_t *m = h.day ? &h.m : &h.loose;
    int d = h.day ? h.day : 1;
    *first = m->first[d];
    *n = m->first[d + 1] - m->first[d];
    return m;
}

/* song k of what came together: its file, or else another copy of it, which may be on another Tape Deck */
static uint32_t song_of(const hist_month_t *m, uint32_t i, uint32_t k)
{
    char p[400];
    history_song_path(m, i, k, p, sizeof p);
    const uint32_t id = library_find_any(p);
    return id != LIB_NONE ? id : library_find_track(history_song_text(m, i, k, HIST_TRACK));
}

static uint32_t library_id(const hist_month_t *m, uint32_t i)
{
    for (uint32_t k = 0; k < m->e[i].songs; k++) {           /* any of those that came together */
        const uint32_t id = song_of(m, i, k);
        if (id != LIB_NONE) return id;
    }
    return library_find_song(history_text(m, i, HIST_ARTIST), history_text(m, i, HIST_TITLE));
}

/* It came that day, and was played here. Not when it was only heard nearby: that would look as if hearing it had added it */
static bool is_new(const hist_entry_t *e) { return e->fresh && !(e->kind & HIST_NEARBY); }

/* The page has one line more than what is written down: the last one, what is on now */
static bool has_now(void)
{
    struct tm t;
    return h.now.on && h.day && app_settings()->history && today(&t) && t.tm_year + 1900 == h.year && t.tm_mon + 1 == h.month && t.tm_mday == h.day;
}

static void now_line(line_t *r)
{
    char t[16], sub[TD_META_STR + 40];
    lv_obj_set_hidden(r->pen, true);
    lv_obj_set_hidden(r->rec, true);
    lv_obj_set_width(r->title, PAGE_W - 94);
    lv_obj_set_width(r->sub, PAGE_W - 94);
    clock_time(t, sizeof t, h.now.at);
    ui_label(r->time, t);
    ui_label(r->title, h.now.title);
    snprintf(sub, sizeof sub, "%s%s%s", h.now.nearby ? "Nearby now" : "Playing now", *h.now.artist ? "  \xE2\x80\xA2  " : "", h.now.artist);
    ui_label(r->sub, sub);
    lv_obj_set_style_text_color(r->title, C_REC, 0);
}

static uint32_t page_lines(uint32_t n) { return n < (uint32_t)LINES ? (uint32_t)LINES : n; }          /* rule the page to the bottom */

/* On blue paper, as in the library: it is on another Tape Deck or a music server. Paler: and that isn't here now */
static void paper(line_t *r, uint32_t id)
{
    const bool served = id != LIB_NONE && library_served(id), pale = served && library_lent(id) && !decks_reach(id);
    lv_obj_set_style_bg_color(r->row, served ? C_SERVED : C_PAPER, 0);
    lv_obj_set_style_opa(r->title, pale ? LV_OPA_50 : LV_OPA_COVER, 0);
    lv_obj_set_style_opa(r->sub, pale ? LV_OPA_50 : LV_OPA_COVER, 0);
}

static void diary_lines(void)
{
    uint32_t first, n;
    const hist_month_t *m = page(&first, &n);
    const uint32_t written = n;
    n += has_now();
    int32_t y = lv_obj_get_scroll_y(h.list);
    uint32_t top = y > 0 ? (uint32_t)(y / ROW_H) : 0;
    for (uint32_t k = 0; k < ROWS; k++) {
        line_t *r = &h.r[k];
        const uint32_t at = top + k;
        const bool there = at < n, ruled = at < page_lines(n);
        r->i = there && h.latest ? n - 1 - at : at;
        lv_obj_set_hidden(r->row, !ruled);                  /* below the end it would make the page longer, and so on for ever */
        lv_obj_set_y(r->row, ruled ? (int32_t)(at * ROW_H) : 0);
        lv_obj_set_hidden(r->time, !there);
        lv_obj_set_hidden(r->title, !there);
        lv_obj_set_hidden(r->sub, !there);
        if (there && r->i == written) { r->id = LIB_NONE; paper(r, h.now.id); now_line(r); continue; }
        const uint32_t id = r->id = there ? library_id(m, first + r->i) : LIB_NONE;
        paper(r, id);
        const bool added = there && m->e[first + r->i].kind == HIST_ADDED, pen = there && !added && ui_name_can(id);
        lv_obj_set_hidden(r->pen, !pen);
        lv_obj_set_width(r->title, PAGE_W - (pen ? 136 : 94));
        lv_obj_set_width(r->sub, PAGE_W - (pen ? 136 : 94));
        const bool blue = added || (there && is_new(&m->e[first + r->i]));    /* what came that day, also where it was played */
        lv_obj_set_hidden(r->rec, !there || !(blue || m->e[first + r->i].kind & HIST_RECORDED));
        if (!there) continue;                               /* an empty ruled line */
        const hist_entry_t *e = &m->e[first + r->i];
        lv_obj_set_x(r->rec, blue ? 12 : 32);
        lv_obj_set_width(r->rec, blue ? 62 : 42);
        lv_obj_set_style_bg_color(r->rec, blue ? C_INK : C_REC, 0);
        ui_label(r->rec_l, blue ? "ADDED" : "REC");
        char t[16] = "";
        if (h.day) clock_time(t, sizeof t, e->at);
        ui_label(r->time, t);
        /* our own recordings may have been named since it was written down */
        const char *of = history_added_of(m, first + r->i);
        const bool several = e->songs > 1;
        ui_label(r->title, several ? of : pen ? library_title(id, LIB_ROOM) : history_text(m, first + r->i, HIST_TITLE));
        const char *place = pen ? library_text(id, LIB_PLACE) : "";
        char sub[220];
        const char *artist = history_text(m, first + r->i, HIST_ARTIST);
        if (several) snprintf(sub, sizeof sub, "%s%u songs%s%s", up_sign(id), (unsigned)e->songs, history_same_artist(m, first + r->i) ? "  \xE2\x80\xA2  " : "", history_same_artist(m, first + r->i) ? artist : "");
        else snprintf(sub, sizeof sub, "%s%s%s%s%s", up_sign(id), e->kind & HIST_NEARBY ? "Nearby  \xE2\x80\xA2  " : "", artist, *place ? "  \xE2\x80\xA2  " : "", place);
        ui_label(r->sub, sub);
        /* songs no longer in the library have faded */
        lv_obj_set_style_text_color(r->title, id == LIB_NONE ? C_FADED : id == h.playing && !added ? C_REC : C_INK, 0);
    }
}

static void diary_show(void)
{
    uint32_t first, n, heard = 0, songs = 0, taped = 0, added = 0;
    char b[120], d[24];
    const hist_month_t *m = page(&first, &n);
    for (uint32_t i = first; i < first + n; i++) {
        if (m->e[i].kind & HIST_RECORDED) taped++;
        if (m->e[i].kind & HIST_ADDED) added += m->e[i].songs;
        if (m->e[i].kind & HIST_HEARD) { songs++; heard += m->e[i].secs; }
    }
    if (h.day) snprintf(b, sizeof b, "%s, %s %d", DAYS[hist_weekday(h.year, h.month, h.day)], MONTHS[h.month - 1], h.day);
    else snprintf(b, sizeof b, "Before the clock was set");
    ui_label(h.day_l, b);
    how_long(d, sizeof d, heard);
    int k = 0;
    b[0] = 0;
    if (songs) k = snprintf(b, sizeof b, "%u song%s, %s", (unsigned)songs, songs == 1 ? "" : "s", d);
    if (taped) k += snprintf(b + k, sizeof b - (size_t)k, "%s%u %s", k ? (songs && taped && added ? " • " : "  •  ") : "", (unsigned)taped, songs && added ? "rec" : "recorded");
    if (added) snprintf(b + k, sizeof b - (size_t)k, "%s%u added", k ? (songs && taped && added ? " • " : "  •  ") : "", (unsigned)added);
    ui_label(h.sum_l, b);
    n += has_now();
    lv_obj_set_hidden(h.blank, n > 0);
    lv_obj_set_hidden(h.play, !songs && !taped);
    lv_obj_set_hidden(h.recent, n < 2);
    lv_obj_set_style_bg_color(h.recent, h.latest ? C_MARKER : C_PAPER, 0);
    lv_obj_set_style_text_color(h.recent_l, h.latest ? C_INK : C_PENCIL, 0);
    lv_obj_set_height(h.space, (int32_t)(page_lines(n) * ROW_H));
    lv_obj_update_layout(h.list);
    lv_obj_scroll_to_y(h.list, 0, LV_ANIM_OFF);
    diary_lines();
}

static void on_scroll(lv_event_t *e) { (void)e; diary_lines(); }
static void on_recent(lv_event_t *e) { (void)e; h.latest = !h.latest; diary_show(); }

static void play_these(td_list_req_t *r)
{
    if (!r->n) ui_label(h.sum_l, "None are in the library now");
    if (!r->n || td_post(TD_EVT_UI_PLAY_LIST, r, sizeof *r) != ESP_OK) free(r->ids);
}

/* what was added together, which isn't part of the day's music: nobody has heard it yet */
static int by_place(const void *a, const void *b)
{
    return library_order(*(const uint32_t *)a, *(const uint32_t *)b);
}
static void play_added(const hist_month_t *m, uint32_t i, uint32_t start)        /* start: a library id, or LIB_NONE */
{
    const uint32_t n = m->e[i].songs;
    td_list_req_t r = { .ids = malloc(n * sizeof(uint32_t)), .first = start };
    if (!r.ids) return;
    for (uint32_t k = 0; k < n; k++) {
        uint32_t id = song_of(m, i, k);
        if (id == LIB_NONE && !*history_song_text(m, i, k, HIST_TRACK))          /* written before there were IDs: by its name */
            id = library_find_song(history_song_text(m, i, k, HIST_ARTIST), history_song_text(m, i, k, HIST_TITLE));
        if (id != LIB_NONE) r.ids[r.n++] = id;
    }
    if (!r.n && (r.ids[0] = library_id(m, i)) != LIB_NONE) r.n = 1;               /* what its line shows as here can be played */
    /* an album was written down as its files were found; a playlist keeps its order */
    const char *of = history_added_of(m, i);
    bool album = *of;
    for (uint32_t k = 0; k < r.n && album; k++) album = !strcmp(library_text(r.ids[k], LIB_ALBUM), of);
    if (album && r.n) {
        qsort(r.ids, r.n, sizeof *r.ids, by_place);
        uint32_t w = 1;                                      /* two copies there may be one song here */
        for (uint32_t k = 1; k < r.n; k++) if (r.ids[k] != r.ids[w - 1]) r.ids[w++] = r.ids[k];
        r.n = w;
    }
    play_these(&r);
}

/* what the song of line i was added with, if it was that day and not alone; else UINT32_MAX */
static uint32_t came_with(const hist_month_t *m, uint32_t first, uint32_t n, uint32_t i)
{
    const uint32_t id = library_id(m, first + i);
    if (!is_new(&m->e[first + i]) || id == LIB_NONE) return UINT32_MAX;
    for (uint32_t a = first; a < first + n; a++) {
        if (m->e[a].kind != HIST_ADDED || m->e[a].songs < 2) continue;
        for (uint32_t k = 0; k < m->e[a].songs; k++) if (song_of(m, a, k) == id) return a;
    }
    return UINT32_MAX;
}

/* plays the day in the order it was heard, also when it is shown the other way round: an album must not run backwards. From the
 * tapped song on; each song once */
static void play_from(uint32_t start)
{
    uint32_t first, n;
    const hist_month_t *m = page(&first, &n);
    td_list_req_t r = { .ids = malloc((n ? n : 1) * sizeof(uint32_t)), .first = LIB_NONE };
    if (!r.ids) return;
    for (uint32_t i = 0; i < n; i++) {
        if (m->e[first + i].kind == HIST_ADDED) continue;
        uint32_t id = library_id(m, first + i), k = 0;
        if (i == start) {
            if (id == LIB_NONE) { free(r.ids); ui_label(h.sum_l, "That song isn't in the library now"); return; }
            r.first = id;
        }
        while (k < r.n && r.ids[k] != id) k++;
        if (id != LIB_NONE && k == r.n) r.ids[r.n++] = id;
    }
    play_these(&r);
}

static void on_line(lv_event_t *e)
{
    const line_t *r = lv_event_get_user_data(e);
    uint32_t first, n;
    const hist_month_t *m = page(&first, &n);
    if (r->i == n && has_now()) {                            /* it is on: to the deck. What plays in the room can be played here */
        if (!h.now.nearby) td_post(TD_EVT_UI_DECK, NULL, 0);
        else if (h.now.id != LIB_NONE) td_post(TD_EVT_UI_PLAY_TRACK, &h.now.id, sizeof h.now.id);
        return;
    }
    if (r->i >= n) return;
    if (m->e[first + r->i].kind == HIST_ADDED) { play_added(m, first + r->i, LIB_NONE); return; }
    const uint32_t with = came_with(m, first, n, r->i);      /* it says ADDED as well: on with its album, not with the day */
    if (with != UINT32_MAX) play_added(m, with, library_id(m, first + r->i)); else play_from(r->i);
}
static void on_pen(lv_event_t *e) { ui_name_song(((const line_t *)lv_event_get_user_data(e))->id); }
static void on_play(lv_event_t *e) { (void)e; play_from(UINT32_MAX); }

/* ---- the calendar ------------------------------------------------------------------------------------ */
static void place_circle(void)
{
    lv_obj_set_hidden(h.circle, !h.day);
    if (!h.day) return;
    lv_obj_t *c = h.c[hist_weekday(h.year, h.month, 1) + h.day - 1].box;
    lv_obj_set_pos(h.circle, lv_obj_get_x_aligned(c) + 1, lv_obj_get_y_aligned(c) - 2);
}

static void calendar_show(void)
{
    char b[80], d[24];
    ui_label(h.month_l, MONTHS[h.month - 1]);
    snprintf(b, sizeof b, "%d", h.year);
    ui_label(h.year_l, b);
    struct tm t;
    bool now = today(&t) && t.tm_year + 1900 == h.year && t.tm_mon + 1 == h.month;
    int lead = hist_weekday(h.year, h.month, 1), len = hist_days_in(h.year, h.month);
    uint32_t sum = 0;
    for (int i = 0; i < 42; i++) {
        cell_t *c = &h.c[i];
        int day = i - lead + 1;
        bool in = day >= 1 && day <= len;
        lv_obj_set_hidden(c->box, !in);
        if (!in) continue;
        uint32_t s = h.m.heard[day];
        sum += s;
        snprintf(b, sizeof b, "%d", day);
        ui_label(c->num, b);
        lv_obj_set_style_text_color(c->num, now && day == t.tm_mday ? C_BINDER : i % 7 == 0 ? lv_color_hex(0x8C3A34) : C_INK, 0);
        /* highlighter: the longer the stroke, the longer the listening; 8 hours fill the day */
        int w = s ? (int)(8 + (uint64_t)(CELL_W - 16) * (s > 28800 ? 28800 : s) / 28800) : 0;
        lv_obj_set_hidden(c->mark, !w);
        lv_obj_set_width(c->mark, w);
        if (s >= 3570) snprintf(b, sizeof b, "%u h", (unsigned)((s + 1800) / 3600));
        else if (s) snprintf(b, sizeof b, "%u m", (unsigned)((s + 59) / 60));
        else b[0] = 0;
        ui_label(c->hours, b);
        lv_obj_set_hidden(c->dot, !h.m.recorded[day] && !h.m.added[day]);
        lv_obj_set_style_bg_color(c->dot, h.m.recorded[day] ? C_REC : C_INK, 0);
    }
    how_long(d, sizeof d, sum);
    if (sum) snprintf(b, sizeof b, "%s of music this month", d);
    else snprintf(b, sizeof b, h.m.n ? "Nothing played this month" : "Nothing written down this month");
    ui_label(h.total, b);
    bool set = clock_is_set();
    lv_obj_set_hidden(h.extra, set && !history_has_undated());
    ui_label(h.extra_l, set ? "UNDATED" : "SET CLOCK");
    place_circle();
}

static void go(int year, int month, int day)
{
    if (year < YEAR_MIN) { year = YEAR_MIN; month = 1; }
    if (year > YEAR_MAX) { year = YEAR_MAX; month = 12; }
    h.gen = history_generation();
    if (year != h.m.year || month != h.m.month || !h.m.year) history_month_free(&h.m);
    hist_month_t m;
    if (history_month(year, month, &m)) { history_month_free(&h.m); h.m = m; }
    h.year = year;
    h.month = month;
    if (day > hist_days_in(year, month)) day = hist_days_in(year, month);
    h.day = day;
    calendar_show();
    diary_show();
}

/* the day to land on: today, or the month's last day with something on it */
static int good_day(int year, int month)
{
    struct tm t;
    if (today(&t) && t.tm_year + 1900 == year && t.tm_mon + 1 == month) return t.tm_mday;
    return h.m.n ? h.m.e[h.m.n - 1].day : 1;
}

/* today begins with what was just heard, any other day with its morning */
static void turn_to(int day)
{
    struct tm t;
    h.day = day;
    h.latest = day && today(&t) && t.tm_year + 1900 == h.year && t.tm_mon + 1 == h.month && t.tm_mday == day;
    place_circle();
    diary_show();
}

static void on_turn(lv_event_t *e)
{
    int v = h.year * 12 + h.month - 1 + (int)(intptr_t)lv_event_get_user_data(e);
    go(v / 12, v % 12 + 1, 1);
    turn_to(good_day(h.year, h.month));
}

static void on_day(lv_event_t *e)
{
    turn_to((int)(intptr_t)lv_event_get_user_data(e) - hist_weekday(h.year, h.month, 1) + 1);
}

static void on_extra(lv_event_t *e)
{
    (void)e;
    if (!clock_is_set()) { ui_clock_open(h.scr); return; }
    history_month_free(&h.loose);
    if (!history_month(0, 0, &h.loose)) return;
    turn_to(0);
}

/* ---- top bar ------------------------------------------------------------------------------------------- */
static void on_back(lv_event_t *e)
{
    (void)e;
    const deck_state_t st = app_state_get();                 /* while it records there is no library */
    td_post(h.library && st != DECK_REC_STANDBY && st != DECK_RECORDING && st != DECK_REC_PAUSED ? TD_EVT_UI_FIND : TD_EVT_UI_DECK, NULL, 0);
}

static void on_onoff(lv_event_t *e)
{
    (void)e;
    td_setting_change_t c = { TD_SET_HISTORY, !app_settings()->history };
    td_post(TD_EVT_UI_SETTING, &c, sizeof c);
}

void ui_history_refresh(void)
{
    if (!h.scr) return;
    bool on = app_settings()->history;
    ui_label(h.onoff_l, on ? LV_SYMBOL_EDIT "  WRITING: ON" : LV_SYMBOL_EDIT "  WRITING: OFF");
    lv_obj_set_style_text_color(h.onoff_l, on ? C_AMBER : lv_color_hex(0xA8A4AE), 0);
    if (h.year && lv_screen_active() == h.scr) ui_history_open(h.library);
}

static void on_timer(lv_timer_t *t)
{
    (void)t;
    if (lv_screen_active() != h.scr || h.gen == history_generation() || (lv_obj_is_scrolling(h.list) || ui_glides(h.list))) return;
    int32_t y = lv_obj_get_scroll_y(h.list);
    uint32_t first, was, n;
    page(&first, &was);
    if (!h.day) {
        history_month_free(&h.loose);
        if (!history_month(0, 0, &h.loose)) history_month_free(&h.loose);
    }
    go(h.year, h.month, h.day);
    page(&first, &n);
    if (h.latest && y > 0 && n > was) y += (int32_t)((n - was) * ROW_H);      /* new ones came in above */
    lv_obj_scroll_to_y(h.list, y, LV_ANIM_OFF);             /* stay on the line being read */
}

void ui_history_mark_playing(uint32_t id)
{
    h.playing = id;
    if (h.scr && h.year && lv_screen_active() == h.scr) diary_lines();
}

void ui_history_now(const char *title, const char *artist, uint32_t id, bool nearby)
{
    if (!title && h.now.nearby != nearby) return;
    const bool had = has_now();
    /* the radio says it again when it knows more about it: that is still the same song */
    const bool same = title && h.now.on && id == LIB_NONE && h.now.id == id && !strcmp(title, h.now.title) && !strcmp(artist, h.now.artist);
    h.now.on = title != NULL;
    h.now.nearby = nearby;
    if (title && !same) {
        struct tm t;
        h.now.id = id;
        h.now.at = today(&t) ? (uint32_t)(t.tm_hour * 3600 + t.tm_min * 60 + t.tm_sec) : 0;
        snprintf(h.now.title, sizeof h.now.title, "%s", title);
        snprintf(h.now.artist, sizeof h.now.artist, "%s", artist);
    }
    if (!h.scr || !h.year || lv_screen_active() != h.scr) return;
    const int more = (int)has_now() - (int)had;
    if (!more || (lv_obj_is_scrolling(h.list) || ui_glides(h.list))) { diary_lines(); return; }
    int32_t y = lv_obj_get_scroll_y(h.list);
    diary_show();
    if (h.latest && y > 0) y += more * ROW_H;                /* it is the one on top */
    lv_obj_scroll_to_y(h.list, y > 0 ? y : 0, LV_ANIM_OFF);
    diary_lines();
}

void ui_history_names_changed(void) { if (h.scr && h.year && lv_screen_active() == h.scr) diary_lines(); }

void ui_history_open(bool library)
{
    h.library = library;
    ui_label(h.back_l, library ? LV_SYMBOL_LEFT "  LIBRARY" : "DECK");
    lv_obj_set_hidden(h.back_tape, library);
    lv_obj_set_style_translate_x(h.back_l, library ? 0 : 15, 0);
    struct tm t;
    int y0, m0, y = 2026, m = 1;
    if (today(&t)) { y = t.tm_year + 1900; m = t.tm_mon + 1; }
    else if (!history_range(&y0, &m0, &y, &m)) { y = 2026; m = 1; }
    go(y, m, 1);
    int day = good_day(h.year, h.month);
    if (!clock_is_set() && history_has_undated()) {
        history_month_free(&h.loose);
        if (history_month(0, 0, &h.loose)) day = 0;
    }
    turn_to(day);
}

/* ---- build ------------------------------------------------------------------------------------------------- */
static void build_calendar(void)
{
    for (int i = 2; i; i--) box(h.scr, 7 + i * 3, 68 + i * 3, CAL_W, CAL_H, i == 2 ? lv_color_hex(0xBDB197) : C_EDGE, 3);
    lv_obj_t *p = box(h.scr, 7, 68, CAL_W, CAL_H, C_PAPER, 3);
    lv_obj_t *head = box(p, 0, 0, CAL_W, 54, C_BINDER, 3);
    button(head, 2, 10, 44, 42, C_BINDER, C_PAPER, &lv_font_montserrat_20, LV_SYMBOL_PREV, NULL, on_turn, (void *)-12);
    button(head, 48, 10, 44, 42, C_BINDER, C_PAPER, &lv_font_montserrat_20, LV_SYMBOL_LEFT, NULL, on_turn, (void *)-1);
    button(head, CAL_W - 92, 10, 44, 42, C_BINDER, C_PAPER, &lv_font_montserrat_20, LV_SYMBOL_RIGHT, NULL, on_turn, (void *)1);
    button(head, CAL_W - 46, 10, 44, 42, C_BINDER, C_PAPER, &lv_font_montserrat_20, LV_SYMBOL_NEXT, NULL, on_turn, (void *)12);
    h.month_l = text(head, 104, 14, 176, &lv_font_montserrat_28, C_PAPER, LV_TEXT_ALIGN_CENTER, "");
    h.year_l = text(head, 286, 20, 62, &lv_font_montserrat_20, lv_color_hex(0xF3C9BF), LV_TEXT_ALIGN_LEFT, "");
    /* the wire binding */
    for (int i = 0; i < 18; i++) {
        box(h.scr, 29 + i * 24, 72, 8, 8, lv_color_hex(0x3A0F0D), LV_RADIUS_CIRCLE);
        lv_obj_t *w = box(h.scr, 31 + i * 24, 54, 4, 23, lv_color_hex(0xC9C7CE), 2);
        lv_obj_set_style_border_width(w, 1, 0);
        lv_obj_set_style_border_side(w, LV_BORDER_SIDE_RIGHT, 0);
        lv_obj_set_style_border_color(w, lv_color_hex(0x77757E), 0);
    }
    for (int i = 0; i < 7; i++) {
        char d[4];
        snprintf(d, sizeof d, "%.3s", DAYS[i]);
        text(p, 6 + i * CELL_W, 58, CELL_W, &lv_font_montserrat_14, i ? C_PENCIL : lv_color_hex(0x8C3A34), LV_TEXT_ALIGN_CENTER, d);
    }
    for (int i = 0; i < 42; i++) {
        cell_t *c = &h.c[i];
        c->box = box(p, 6 + i % 7 * CELL_W, 77 + i / 7 * CELL_H, CELL_W, CELL_H, C_PAPER, 0);
        lv_obj_set_style_border_width(c->box, 1, 0);
        lv_obj_set_style_border_side(c->box, LV_BORDER_SIDE_TOP, 0);
        lv_obj_set_style_border_color(c->box, C_EDGE, 0);
        lv_obj_set_clickable(c->box, true);
        lv_obj_add_event_cb(c->box, on_day, LV_EVENT_CLICKED, (void *)(intptr_t)i);
        c->mark = box(c->box, 7, 26, 10, 16, C_MARKER, 3);
        c->num = text(c->box, 0, 3, CELL_W, &lv_font_montserrat_20, C_INK, LV_TEXT_ALIGN_CENTER, "");
        c->hours = text(c->box, 0, 26, CELL_W, &lv_font_montserrat_14, C_PENCIL, LV_TEXT_ALIGN_CENTER, "");
        c->dot = box(c->box, CELL_W - 13, 7, 7, 7, lv_color_hex(0xFF3B30), LV_RADIUS_CIRCLE);
    }
    h.circle = box(p, 0, 0, CELL_W - 2, CELL_H + 2, C_PAPER, 23);        /* red pen */
    lv_obj_set_style_bg_opa(h.circle, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(h.circle, 3, 0);
    lv_obj_set_style_border_color(h.circle, lv_color_hex(0xD2352C), 0);
    h.total = text(p, 14, 348, 320, &lv_font_montserrat_14, C_PENCIL, LV_TEXT_ALIGN_LEFT, "");
    h.extra = button(p, CAL_W - 114, 343, 108, 28, C_MARKER, C_INK, &lv_font_montserrat_14, "", &h.extra_l, on_extra, NULL);
}

static void build_diary(void)
{
    lv_obj_t *cover = box(h.scr, 6, BOOK_Y, PAGE_W + 20, UI_UP_H - BOOK_Y - 6, C_LEATHER, 10);
    lv_obj_t *st = box(cover, 4, 4, PAGE_W + 12, DIARY_H + 74, C_LEATHER, 8);             /* stitching */
    lv_obj_set_style_border_width(st, 1, 0);
    lv_obj_set_style_border_color(st, C_STITCH, 0);
    box(cover, 13, 13, PAGE_W, DIARY_H + 62, C_EDGE, 3);
    lv_obj_t *p = box(cover, 10, 10, PAGE_W, DIARY_H + 62, C_PAPER, 3);
    h.day_l = text(p, 14, 10, PAGE_W - 188, &lv_font_montserrat_20, C_INK, LV_TEXT_ALIGN_LEFT, "");
    h.sum_l = text(p, 14, 36, PAGE_W - 188, &lv_font_montserrat_14, C_PENCIL, LV_TEXT_ALIGN_LEFT, "");
    box(p, 0, 58, PAGE_W, 2, lv_color_hex(0xE58A84), 0);

    h.list = box(p, 0, 60, PAGE_W, DIARY_H, C_PAPER, 0);
    lv_obj_set_scrollable(h.list, true);
    lv_obj_set_clickable(h.list, true);
    lv_obj_set_scroll_dir(h.list, LV_DIR_VER);
    lv_obj_add_event_cb(h.list, on_scroll, LV_EVENT_SCROLL, NULL);
    h.space = box(h.list, 0, 0, 1, 1, C_PAPER, 0);
    for (int i = 0; i < ROWS; i++) {
        line_t *r = &h.r[i];
        r->row = box(h.list, 0, 0, PAGE_W, ROW_H, C_PAPER, 0);
        lv_obj_set_style_bg_color(r->row, lv_color_hex(0xEDE3CA), LV_STATE_PRESSED);
        lv_obj_set_style_border_width(r->row, 1, 0);
        lv_obj_set_style_border_side(r->row, LV_BORDER_SIDE_BOTTOM, 0);
        lv_obj_set_style_border_color(r->row, C_RULE, 0);
        lv_obj_set_clickable(r->row, true);
        lv_obj_add_event_cb(r->row, on_line, LV_EVENT_CLICKED, r);
        box(r->row, 78, 0, 1, ROW_H, lv_color_hex(0xE58A84), 0);        /* margin line */
        r->time = text(r->row, 4, 6, 70, &lv_font_montserrat_14, C_PENCIL, LV_TEXT_ALIGN_RIGHT, "");
        r->rec = box(r->row, 32, 26, 42, 17, C_REC, 3);
        r->rec_l = text(r->rec, 0, 0, 0, &lv_font_montserrat_14, C_PAPER, LV_TEXT_ALIGN_CENTER, "REC");
        lv_obj_center(r->rec_l);
        r->title = text(r->row, 86, 3, PAGE_W - 94, &lv_font_montserrat_20, C_INK, LV_TEXT_ALIGN_LEFT, "");
        r->sub = text(r->row, 86, 27, PAGE_W - 94, up_font_14(), C_PENCIL, LV_TEXT_ALIGN_LEFT, "");
        r->pen = box(r->row, PAGE_W - 46, 0, 46, ROW_H - 1, C_PAPER, 0);
        lv_obj_set_style_bg_color(r->pen, C_MARKER, LV_STATE_PRESSED);
        lv_obj_set_clickable(r->pen, true);
        lv_obj_add_event_cb(r->pen, on_pen, LV_EVENT_CLICKED, r);
        lv_obj_center(text(r->pen, 0, 0, 0, &lv_font_montserrat_20, C_PENCIL, LV_TEXT_ALIGN_CENTER, LV_SYMBOL_EDIT));
    }
    h.blank = text(p, 86, 74, PAGE_W - 94, &lv_font_montserrat_20, C_FADED, LV_TEXT_ALIGN_LEFT, "Nothing written");
    h.play = button(p, PAGE_W - 168, 11, 72, 38, C_INK, C_PAPER, &lv_font_montserrat_14, LV_SYMBOL_PLAY "  DAY", NULL, on_play, NULL);
    h.recent = button(p, PAGE_W - 90, 11, 80, 38, C_PAPER, C_PENCIL, &lv_font_montserrat_14, "RECENT", &h.recent_l, on_recent, NULL);
    lv_obj_set_style_border_width(h.recent, 1, 0);
    lv_obj_set_style_border_color(h.recent, C_FADED, 0);
}

lv_obj_t *ui_history_create(void)
{
    h.scr = lv_obj_create(NULL);
    lv_obj_set_style_bg_color(h.scr, C_FACE, 0);
    lv_obj_set_scrollable(h.scr, false);
    lv_obj_t *bar = box(h.scr, 0, 0, UI_UP_W, 48, C_BAR, 0);
    h.back_tape = up_tape_icon(deck_button(bar, 8, 8, 104, 32, "DECK", &h.back_l, on_back, NULL), h.back_l);
    text(bar, 128, 12, 0, &lv_font_montserrat_20, C_TEXT, LV_TEXT_ALIGN_LEFT, "HISTORY");
    h.onoff = deck_button(bar, 280, 8, 150, 32, "", &h.onoff_l, on_onoff, NULL);
    build_calendar();
    build_diary();

    ui_history_refresh();
    lv_timer_create(on_timer, 1000, NULL);
    return h.scr;
}

#endif
/* ---- setting the clock: a little block calendar ---------------------------------------------------------------- */
static struct { lv_obj_t *over, *val[5]; int v[5]; } k;          /* month, day, year, hour, minute */

static void clock_vals(void)
{
    int len = hist_days_in(k.v[2], k.v[0]);
    if (k.v[1] > len) k.v[1] = len;
    char b[16];
    snprintf(b, sizeof b, "%.3s", MONTHS[k.v[0] - 1]);                              ui_label(k.val[0], b);
    snprintf(b, sizeof b, "%d", k.v[1]);                                            ui_label(k.val[1], b);
    snprintf(b, sizeof b, "%d", k.v[2]);                                            ui_label(k.val[2], b);
    snprintf(b, sizeof b, "%d %s", (k.v[3] + 11) % 12 + 1, k.v[3] < 12 ? "AM" : "PM"); ui_label(k.val[3], b);
    snprintf(b, sizeof b, ":%02d", k.v[4]);                                         ui_label(k.val[4], b);
}

static void on_step(lv_event_t *e)
{
    int a = (int)(intptr_t)lv_event_get_user_data(e), i = a / 2, d = a % 2 ? -1 : 1;
    const int lo[] = { 1, 1, YEAR_MIN, 0, 0 }, hi[] = { 12, hist_days_in(k.v[2], k.v[0]), YEAR_MAX, 23, 59 };
    k.v[i] += d;
    if (k.v[i] > hi[i]) k.v[i] = lo[i];
    if (k.v[i] < lo[i]) k.v[i] = hi[i];
    clock_vals();
}

static void clock_close(void) { lv_obj_delete_async(k.over); k.over = NULL; }
static void on_cancel(lv_event_t *e) { (void)e; if (k.over) clock_close(); }
static void on_set(lv_event_t *e)
{
    (void)e;
    if (!k.over) return;
    struct tm t = { .tm_mon = k.v[0] - 1, .tm_mday = k.v[1], .tm_year = k.v[2] - 1900, .tm_hour = k.v[3], .tm_min = k.v[4] };
    int64_t s = mktime(&t);
    td_post(TD_EVT_UI_SET_CLOCK, &s, sizeof s);
    clock_close();
}

void ui_clock_open(lv_obj_t *screen)
{
    if (k.over) return;
    struct tm t = { .tm_year = 126, .tm_mon = 0, .tm_mday = 1, .tm_hour = 12 };
    today(&t);
    k.v[0] = t.tm_mon + 1; k.v[1] = t.tm_mday; k.v[2] = t.tm_year + 1900; k.v[3] = t.tm_hour; k.v[4] = t.tm_min;
    k.over = box(screen, 0, 0, UI_UP_W, UI_UP_H, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(k.over, LV_OPA_60, 0);
    lv_obj_set_clickable(k.over, true);
    lv_obj_t *p = box(k.over, 8, (UI_UP_H - 320) / 2, 464, 320, C_LEATHER, 10);
    text(p, 0, 16, 464, &lv_font_montserrat_20, C_PAPER, LV_TEXT_ALIGN_CENTER, "What day is it?");
    static const int xs[] = { 10, 102, 170, 262, 374 }, ws[] = { 88, 64, 88, 108, 80 };
    for (int i = 0; i < 5; i++) {
        const int x = xs[i], w = ws[i];
        lv_obj_t *up = button(p, x, 52, w, 48, C_LEATHER, C_PAPER, &lv_font_montserrat_28, LV_SYMBOL_UP, NULL, on_step, (void *)(intptr_t)(i * 2));
        lv_obj_t *c = box(p, x, 104, w, 76, C_PAPER, 4);
        box(c, 0, 38, w, 1, C_EDGE, 0);
        k.val[i] = text(c, 0, 22, w, &lv_font_montserrat_28, C_INK, LV_TEXT_ALIGN_CENTER, "");
        lv_obj_t *dn = button(p, x, 184, w, 48, C_LEATHER, C_PAPER, &lv_font_montserrat_28, LV_SYMBOL_DOWN, NULL, on_step, (void *)(intptr_t)(i * 2 + 1));
        lv_obj_add_event_cb(up, on_step, LV_EVENT_LONG_PRESSED_REPEAT, (void *)(intptr_t)(i * 2));
        lv_obj_add_event_cb(dn, on_step, LV_EVENT_LONG_PRESSED_REPEAT, (void *)(intptr_t)(i * 2 + 1));
    }
    button(p, 52, 252, 170, 48, C_STITCH, C_PAPER, &lv_font_montserrat_20, "CANCEL", NULL, on_cancel, NULL);
    button(p, 242, 252, 170, 48, C_BINDER, C_PAPER, &lv_font_montserrat_20, "SET", NULL, on_set, NULL);
    clock_vals();
}
