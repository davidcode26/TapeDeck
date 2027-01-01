#pragma once
/*
 * The radio on the search screen: part of ui_find.c, which includes it. "Add a filter" has two tabs, Songs and Radio. A filter of the
 * radio puts the stations of the world in place of the songs (radio/browse.h): the search for songs is cleared, and what works on
 * songs only is away until "Everything", a filter for songs, or the x of "Radio" brings them back. What was there is kept as a search for
 * songs is: among the earlier ones, and over a restart. The favorites are always there, under a heading of their own between "Radio" and
 * the filters, whatever those are. Without TD_RADIO_FIND there are only songs.
 */
#ifdef TD_RADIO_FIND
#include "app/clock.h"
#include "net/net_wifi.h"
#include "radio/browse.h"
#include "radio/directory.h"
#include "radio/radio.h"

#define AIR_BOX  50                          /* the place for the heart, beside the i */
#define GOES_MS  2000                        /* a favorite that was unchecked is still there for so long */

typedef struct { station_t s; uint32_t gone; } fav_t;       /* gone: when it was unchecked, 0: it wasn't */
static struct {
    bool       on, tab;                      /* tab: the panel shows what the radio has */
    air_view_t v;
    bool       moving, late;                 /* it is scrolled from here, not by hand. late: v.y is where it was, and its headers aren't there yet */
    int        info;                         /* the header whose i is open, AIR_H_. -1: none */
    uint32_t   i_at;                         /* and the heading. UINT32_MAX: none */
    area_t     i_is;
    station_t  i_st;
    int        i_level;                      /* -1: a station */
    int32_t    more;                         /* how high what is under it is */
    int        pick;                         /* one of these is being chosen, SL_. -1: none */
    area_t    *val; int vals;
    uint16_t   hit[SL_GROUPS]; int hits;     /* those that have in them what is typed */
    lv_obj_t  *val_say, *under;
    lv_obj_t  *swiped; int32_t swiped_x;     /* a header that a finger pushes aside. NULL: none */
    bool       pushed;                       /* since the last touch of one: that is no tap */
    /* What scrolls, from the top: "Radio" and "Favorites" (top, AIR_TOP high), the favorites, the filters (mid), then what the directory has.
     * space makes it as high as all of them */
    lv_obj_t  *list, *top, *mid, *space, *favs_say, *favs_arrow;
    lv_obj_t  *head[6];                      /* the headers that divide them, by AIR_H_. NULL: that one isn't there */
    int32_t    mid_h;
    lv_obj_t  *row[UL_ROWS], *i[UL_ROWS], *round[UL_ROWS], *icon[UL_ROWS], *play[UL_ROWS], *name[UL_ROWS], *sub[UL_ROWS], *arrow[UL_ROWS], *box[UL_ROWS], *heart[UL_ROWS];
    uint32_t   at[UL_ROWS];                  /* which row of the list it shows. UINT32_MAX: none */
    uint32_t   rows, from, n_st;             /* rows: with the favorites. After those, n_st are stations, from that one on; the others headings */
    fav_t     *favs;
    int        nfavs;
    uint32_t   nf;                           /* so many of the rows are favorites: the first ones */
    bool       shut;                         /* their heading is closed */
    air_view_t home; bool has_home, home_fav;                /* where home_st was tuned in: these stations; there, or among the favorites */
    station_t  home_st;
    station_t  want; bool seek;              /* this one comes into view as soon as it is in the list */
    bool       hold;                         /* one of the directory's was checked: it stays under the finger */
    uint32_t   seen;
    int        turn;
    const char *why;                         /* it can't work now. NULL: it can */
    char       say[160];
    lv_obj_t  *say_l;
    radio_state_t was;
    station_t  now;                          /* what is tuned in */
} air IN_PSRAM;
#define AIR_TOP (2 * HEAD_H)
enum { AIR_H_RADIO, AIR_H_NAME, AIR_H_COUNTRY, AIR_H_STATE, AIR_H_GENRE };

static bool air_on(void) { return air.on; }
static void air_sync(void);
static const char *air_why(void)
{
#ifdef TD_NET                                /* the apps: their network comes on when it is asked for, and not before. Without internet the list says so (browse_say) */
    return NULL;
#endif
    bool own;
    if (!net_is_on(&own)) return "Radio needs a Wi-Fi network with internet";
    if (own) return "Radio needs internet. This deck is a Wi-Fi network of its own now: join yours in the settings";
    if (!clock_is_set()) return clock_zone_known() ? "Waiting for the time from the internet" : "The clock isn't set: pick a time zone in the settings first";
    return NULL;
}

/* ---- favorites ---- */
static void air_keep(const station_t *t) { td_post(TD_EVT_UI_SAVE_STATION, t, sizeof *t); }
static void favs_go(bool all)                /* those that were unchecked long enough */
{
    int to = 0;
    for (int i = 0; i < air.nfavs; i++) {
        fav_t *f = &air.favs[i];
        if (f->gone && (all || lv_tick_elaps(f->gone) >= GOES_MS)) { if (saved_find(&f->s) >= 0) air_keep(&f->s); continue; }
        if (to != i) air.favs[to] = *f;
        to++;
    }
    if (to == air.nfavs) return;
    air.nfavs = to;
    if (!all) air_sync();
}
static void favs_read(void)
{
    const int n = saved_count();
    fav_t *f = n ? heap_caps_calloc((size_t)n, sizeof *f, MALLOC_CAP_SPIRAM) : NULL;
    int k = 0;
    for (int i = 0; f && i < n; i++) {
        if (!saved_get(i, &f[k].s)) continue;
        for (int j = 0; j < air.nfavs; j++) if (station_same(&air.favs[j].s, &f[k].s)) f[k].gone = air.favs[j].gone;
        k++;
    }
    heap_caps_free(air.favs);
    air.favs = f;
    air.nfavs = k;
}
static void favs_drop(void) { favs_go(true); heap_caps_free(air.favs); air.favs = NULL; air.nfavs = 0; }

/* ---- rows ---- */
static station_t *air_station(uint32_t i, browse_row_t *r)   /* NULL: a heading, or nothing */
{
    if (i < air.nf) { memset(r, 0, sizeof *r); r->level = -1; r->deep = 1; r->station = air.favs[i].s; return &r->station; }
    return browse_row(i - air.nf, r) && r->level < 0 ? &r->station : NULL;
}
static bool air_plays(const station_t *t) { return air.was != RADIO_OFF && station_same(&air.now, t); }
static void air_check(int row, bool on)
{
    lv_image_set_src(air.heart[row], &ui_icons[on ? UI_ICON_LOVED : UI_ICON_HEART]);
    lv_obj_set_style_image_recolor(air.heart[row], on ? C_AMBER : C_MUTED, 0);
}
/* As the songs' list has it (make_head, make_song): headings in boxes of HEAD_H, stations of ROW_H, each level 8 further in. What stands
 * where songs have their play key is the icon of the kind; a station has the play key */
static int32_t air_y(uint32_t i)             /* where row i begins */
{
    const int32_t more = i > air.i_at ? air.more : 0;
    if (i < air.nf) return AIR_TOP + (int32_t)i * ROW_H + more;
    const uint32_t k = i - air.nf, before = k < air.from ? 0 : k - air.from < air.n_st ? k - air.from : air.n_st;
    return AIR_TOP + (int32_t)air.nf * ROW_H + air.mid_h + (int32_t)(k - before) * HEAD_H + (int32_t)before * ROW_H + more;
}
static uint32_t air_at(int32_t y)            /* and which one is there */
{
    if (y <= AIR_TOP) return 0;
    if (air.i_at < air.rows) {
        const int32_t is = air_y(air.i_at);
        if (y >= is && y < is + (air.i_level < 0 ? ROW_H : HEAD_H) + air.more) return air.i_at;
        if (y >= is) y -= air.more;
    }
    y -= AIR_TOP;
    if (y < (int32_t)air.nf * ROW_H) return (uint32_t)(y / ROW_H);
    y -= (int32_t)air.nf * ROW_H + air.mid_h;
    if (y < 0) return air.nf;                /* the filters are there */
    const int32_t a = (int32_t)air.from * HEAD_H, b = a + (int32_t)air.n_st * ROW_H;
    return air.nf + (y < a ? (uint32_t)(y / HEAD_H) : y < b ? air.from + (uint32_t)((y - a) / ROW_H) : air.from + air.n_st + (uint32_t)((y - b) / HEAD_H));
}
static void air_fill(int row, uint32_t i)
{
    static browse_row_t r IN_PSRAM;
    char b[200], t[200];
    const station_t *st = air_station(i, &r);
    const int x = 8 + 8 * r.deep, w = FW - 16 - 8 * r.deep;
    lv_obj_set_pos(air.row[row], x, air_y(i));
    lv_obj_set_size(air.row[row], w, (st ? ROW_H : HEAD_H) + (i == air.i_at ? air.more : 0) - 4);
    lv_obj_set_y(air.round[row], (st ? 5 : 9) + (THUMB_S - 30) / 2);
    lv_obj_set_hidden(air.icon[row], st != NULL);
    lv_obj_set_hidden(air.play[row], !st);
    lv_obj_set_hidden(air.arrow[row], st != NULL);
    lv_obj_set_hidden(air.box[row], !st);
    lv_obj_set_pos(air.i[row], w - 46, st ? 6 : 10);
    { const lv_color_t c = i == air.i_at ? C_AMBER : C_MUTED;
      lv_obj_t *ring = lv_obj_get_child(air.i[row], 0);
      lv_obj_set_style_border_color(ring, c, 0);
      lv_obj_set_style_text_color(lv_obj_get_child(ring, 0), c, 0); }
    if (i == air.i_at) lv_obj_set_pos(air.under, x + 12, air_y(i) + (st ? ROW_H : HEAD_H) - 2);
    lv_obj_set_y(air.name[row], st ? 5 : 9);
    lv_obj_set_y(air.sub[row], st ? 31 : 37);
    lv_obj_set_width(air.name[row], w - 60 - (st ? 98 : 74));
    lv_obj_set_width(air.sub[row], w - 60 - (st ? 98 : 74));
    lv_obj_set_style_bg_color(air.row[row], !st ? C_BAR : air_plays(st) ? C_PLAYS : C_ROW, 0);
    lv_obj_set_state(air.row[row], LV_STATE_CHECKED, st && air_plays(st));
    lv_obj_set_style_opa(air.row[row], st && air.why ? LV_OPA_40 : LV_OPA_COVER, 0);
    if (!st) {
        const sl_by_t by = air.v.by[r.level < 0 ? 0 : r.level];
        lv_obj_set_x(air.arrow[row], w - 70);
        ui_label(air.arrow[row], r.open ? LV_SYMBOL_UP : LV_SYMBOL_DOWN);
        lv_obj_set_style_text_color(air.arrow[row], r.open ? C_AMBER : C_MUTED, 0);
        lv_image_set_src(air.icon[row], &ui_icons[by == SL_GENRE ? UI_ICON_GENRE : UI_ICON_WORLD]);      /* that of the header it belongs to */
        ui_text(t, sizeof t, strcmp(r.area.name, SL_NONE) ? r.area.name : by == SL_STATE ? "No state given" : "No genre given");
        ui_label(air.name[row], t);
        snprintf(b, sizeof b, "%u %s", (unsigned)r.area.n, r.area.n == 1 ? "station" : "stations");
        ui_label(air.sub[row], r.area.n ? b : "");
        return;
    }
    lv_obj_set_x(air.box[row], w - 46 - AIR_BOX);
    ui_text(t, sizeof t, st->name);
    ui_label(air.name[row], t);
    const bool fav = i < air.nf;
    bool state = !fav && air.v.in.state[0];  /* the headings say it */
    for (int k = 0; k < air.v.n && !fav; k++) state |= air.v.by[k] == SL_STATE;
    size_t n = (size_t)snprintf(b, sizeof b, "%s", st->codec);
    if (st->kbps) n += (size_t)snprintf(b + n, sizeof b - n, " %u", st->kbps);
    if (st->place[0] && !state) n += (size_t)snprintf(b + n, sizeof b - n, "%s%s", n ? "  -  " : "", st->place);
    if (st->tags[0]) {
        n += (size_t)snprintf(b + n, sizeof b - n, "%s", n ? "  -  " : "");
        for (const char *p = st->tags; *p && n < sizeof b - 3; p++) { b[n++] = *p; if (*p == ',' && p[1] != ' ') b[n++] = ' '; }
        b[n] = 0;
    }
    ui_text(t, sizeof t, b);
    ui_label(air.sub[row], t);
    air_check(row, fav ? !air.favs[i].gone : saved_find(st) >= 0);
}
static void air_to(int32_t y) { const bool was = air.moving; air.moving = true; lv_obj_scroll_to_y(air.list, y, LV_ANIM_OFF); air.moving = was; }
static void air_lay(bool all)                /* the rows that are in view. all: also those that are there already */
{
    const uint32_t first = air_at(lv_obj_get_scroll_y(air.list));
    for (uint32_t k = 0; k < UL_ROWS; k++) {
        const uint32_t i = first + k;
        const int row = (int)(i % UL_ROWS);
        const uint32_t is = i < air.rows ? i : UINT32_MAX;
        if (!all && air.at[row] == is) continue;
        if ((air.at[row] == UINT32_MAX) != (is == UINT32_MAX)) lv_obj_set_hidden(air.row[row], is == UINT32_MAX);
        air.at[row] = is;
        if (is != UINT32_MAX) air_fill(row, i);
    }
}
/* How far it is scrolled is kept without the favorites, which may be others when it is there again. Among them: as if at their heading */
static int32_t air_rel(int32_t y) { const int32_t f = (int32_t)air.nf * ROW_H; return y > AIR_TOP + f ? y - f : y < AIR_TOP ? y : AIR_TOP; }
static int32_t air_unrel(int32_t y) { return y > AIR_TOP ? y + (int32_t)air.nf * ROW_H : y; }
static int32_t air_high(void) { return FH - BAR_H - foot(); }                /* the list */
static bool air_many(void) { return air.nf && AIR_TOP + (int32_t)air.nf * ROW_H > air_high() / 2; }       /* they take most of what is in view */
static bool air_find(const station_t *t, uint32_t *at)       /* in which row it is: rather where it was tuned in */
{
    static browse_row_t r IN_PSRAM;
    const bool first = !(air.has_home && !air.home_fav && station_same(&air.home_st, t));
    for (int go = 0; go < 2; go++) {
        const bool favs = go ? !first : first;
        const uint32_t from = favs ? 0 : air.nf + air.from, n = favs ? air.nf : air.n_st;
        for (uint32_t i = 0; i < n; i++) { const station_t *is = air_station(from + i, &r); if (is && station_same(is, t)) { *at = from + i; return true; } }
    }
    return false;
}
static void air_sync(void)                   /* there are other rows, or they are higher up */
{
    const uint32_t nf = air.on && !air.shut ? (uint32_t)air.nfavs : 0;
    const int32_t was = lv_obj_get_scroll_y(air.list), by = ((int32_t)nf - (int32_t)air.nf) * ROW_H;
    /* more or fewer favorites: what is under them stays where it is, if they are out of view or one was checked there */
    const bool stays = by && !air.late && (air.hold || was > AIR_TOP + (int32_t)air.nf * ROW_H + (air.i_at < air.nf ? air.more : 0));
    if (air.i_at != UINT32_MAX && air.i_at >= air.nf) air.i_at += nf - air.nf;
    air.nf = nf;
    if (by) air.hold = false;
    if (!air.on) { air.rows = air.from = air.n_st = 0; }
    else air.rows = nf + browse_shape(&air.from, &air.n_st);
    if (air.i_at != UINT32_MAX) {            /* it stays only while it is where it was */
        static browse_row_t r IN_PSRAM;
        const station_t *st = air_station(air.i_at, &r);
        if (air.i_level < 0 ? !st || !station_same(st, &air.i_st) : st || r.level != air.i_level || strcmp(r.area.name, air.i_is.name)) air.i_at = UINT32_MAX;
    }
    lv_obj_set_hidden(air.under, air.i_at == UINT32_MAX);
    lv_obj_set_y(air.mid, AIR_TOP + (int32_t)nf * ROW_H + (air.i_at < nf ? air.more : 0));
    if (air.favs_say) {
        char b[80];
        if (air.nfavs) snprintf(b, sizeof b, "%d %s", air.nfavs, air.nfavs == 1 ? "station" : "stations");
        else snprintf(b, sizeof b, "Check the box beside a station, and it is here");
        ui_label(air.favs_say, b);
        ui_label(air.favs_arrow, !air.nfavs ? "" : air.shut ? LV_SYMBOL_DOWN : LV_SYMBOL_UP);
        lv_obj_set_style_text_color(air.favs_arrow, air.shut ? C_MUTED : C_AMBER, 0);
    }
    /* high enough for what was filtered to begin at the top, over a list of any length, where many favorites are before it */
    const int32_t high = lv_obj_get_height(air.list), below = air_y(air.rows) + 4, least = air_many() ? air_unrel(AIR_TOP + 1) + high : 0;
    lv_obj_set_height(air.space, below > least ? below : least);
    lv_obj_update_layout(air.list);
    const int32_t end = (below > least ? below : least) - high, most = end > 0 ? end : 0;
    if (air.v.y && !air.late && air.on && most >= air_unrel(air.v.y)) { air_to(air_unrel(air.v.y)); air.v.y = 0; }        /* where it was left, as soon as the list is long enough */
    else if (stays) air_to(was + by < 0 ? 0 : was + by < most ? was + by : most);
    else if (lv_obj_get_scroll_y(air.list) > most) air_to(most);
    uint32_t at;
    if (air.seek && !air.late && air.on && air_find(&air.want, &at)) {
        const int32_t y = air_y(at) - (high - ROW_H) / 3;
        air.seek = false;
        air.v.y = 0;
        air_to(y < 0 ? 0 : y < most ? y : most);
    }
    air_lay(true);
}
static void on_air_scroll(lv_event_t *e)
{
    (void)e;
    if (!air.moving) { air.v.y = 0; air.seek = false; if (!s.keep) s.keep = KEEP_LATE; }       /* by hand: it stays there */
    air_lay(false);
}
static air_view_t air_left(void);
static void on_air_row(lv_event_t *e)
{
    static browse_row_t r IN_PSRAM;
    const int row = (int)(intptr_t)lv_event_get_user_data(e);
    const uint32_t i = air.at[row];
    if (i == UINT32_MAX) return;
    const station_t *st = air_station(i, &r);
    if (st) {
        if (air.why) ui_find_note(air.why);
        else if (!air_plays(st) || air.was != RADIO_ON) {
            air.home = air_left();
            air.has_home = true;
            air.home_fav = i < air.nf;
            air.home_st = *st;
            td_post(TD_EVT_UI_TUNE, st, sizeof *st);
        }
        return;
    }
    air.v.y = 0;
    air.seek = false;
    const int32_t off = air_y(i) - lv_obj_get_scroll_y(air.list);
    air.i_at = UINT32_MAX;
    const int32_t to = browse_tap(i - air.nf);
    if (to < 0) return;
    air.seen = browse_changes();
    air.rows = air.nf + browse_shape(&air.from, &air.n_st);
    const int32_t y = air_y(air.nf + (uint32_t)to) - off;             /* under the finger it stays */
    if (y < lv_obj_get_scroll_y(air.list)) air_to(y > 0 ? y : 0);
    air_sync();
    s.keep = KEEP_SOON;
}
static void on_air_check(lv_event_t *e)
{
    static browse_row_t r IN_PSRAM;
    const int row = (int)(intptr_t)lv_event_get_user_data(e);
    const uint32_t i = air.at[row];
    const station_t *st = i == UINT32_MAX ? NULL : air_station(i, &r);
    if (!st) return;
    if (i < air.nf) {
        const uint32_t now = lv_tick_get();
        air.favs[i].gone = air.favs[i].gone ? 0 : now ? now : 1;
        air_check(row, !air.favs[i].gone);
        return;
    }
    const bool full = saved_find(st) < 0 && saved_count() >= ST_SAVED;
    if (!full) air_check(row, lv_image_get_src(air.heart[row]) == &ui_icons[UI_ICON_HEART]);              /* at once; the card may take a moment */
    air.hold = true;
    air_keep(st);
}
static void on_air_favs(lv_event_t *e)       /* their heading: closed or open */
{
    (void)e;
    if (!air.nfavs) return;
    if (air.i_at < air.nf) air.i_at = UINT32_MAX;
    air.shut = !air.shut;
    air_sync();
    s.keep = KEEP_SOON;
}
static void on_air_only(lv_event_t *e);
static void on_air_tag(lv_event_t *e);
static void on_air_i(lv_event_t *e)          /* the i of a heading */
{
    static browse_row_t r IN_PSRAM;
    const uint32_t i = air.at[(int)(intptr_t)lv_event_get_user_data(e)];
    if (i == UINT32_MAX) return;
    const station_t *st = air_station(i, &r);
    const uint32_t was = air.i_at;
    if (was != UINT32_MAX && was < i && lv_obj_get_scroll_y(air.list) >= air.more) air_to(lv_obj_get_scroll_y(air.list) - air.more);      /* the one above it closes */
    air.i_at = was == i ? UINT32_MAX : i;
    air.i_is = r.area;
    air.i_level = st ? -1 : r.level;
    if (st) air.i_st = *st;
    if (air.i_at != UINT32_MAX) {
        lv_obj_clean(air.under);
        const int32_t w = FW - 16 - 8 * r.deep - 24;
        lv_obj_set_width(air.under, w);
        if (!st) word(air.under, 34, "ONLY THIS", false, on_air_only, NULL);
        else {                               /* its kinds of music: a tap shows all stations of that one */
            char b[sizeof st->tags], t[sizeof st->tags * 2];
            snprintf(b, sizeof b, "%s", st->tags);
            int k = 0;
            for (char *p = b, *g; (g = strsep(&p, ","));) {
                while (*g == ' ') g++;
                if (!*g) continue;
                ui_text(t, sizeof t, g);
                lv_obj_t *o = word(air.under, 34, t, air.v.in.genre[0] && !strcasecmp(g, air.v.in.genre), on_air_tag, (void *)(intptr_t)(g - b));
                if (lv_obj_get_width(o) > w) lv_obj_set_width(o, w);
                k++;
            }
            if (!k) up_text(air.under, 0, 0, 0, F14, C_MUTED, "Nothing is said about its music");
        }
        lv_obj_update_layout(air.under);
        air.more = lv_obj_get_height(air.under) + 10;
    }
    air_sync();
}
static void air_list(void)
{
    if (air.list) return;
    air.info = air.pick = -1;
    air.i_at = UINT32_MAX;
    lv_obj_t *l = air.list = up_box(s.scr, 0, BAR_H, FW, 100, C_FACE, 0);
    lv_obj_set_scrollable(l, true);
    lv_obj_set_clickable(l, true);
    lv_obj_set_scroll_dir(l, LV_DIR_VER);
    lv_obj_add_event_cb(l, on_air_scroll, LV_EVENT_SCROLL, NULL);
    lv_obj_move_to_index(l, lv_obj_get_index(s.box) + 1);    /* under all that is over the songs, too */
    air.space = up_box(l, 0, 0, 1, 1, C_FACE, 0);
    air.top = up_box(l, 0, 0, FW, AIR_TOP, C_FACE, 0);
    air.mid = up_box(l, 0, AIR_TOP, FW, 1, C_FACE, 0);
    for (int i = 0; i < UL_ROWS; i++) {
        lv_obj_t *o = air.row[i] = up_box(l, 8, 0, FW - 16, HEAD_H - 4, C_BAR, 6);
        air.at[i] = UINT32_MAX;
        lv_obj_set_hidden(o, true);
        lv_obj_set_clickable(o, true);
        lv_obj_set_style_outline_width(o, 2, LV_STATE_CHECKED);              /* what plays, as a song */
        lv_obj_set_style_outline_color(o, C_AMBER, LV_STATE_CHECKED);
        lv_obj_add_event_cb(o, on_air_row, LV_EVENT_CLICKED, (void *)(intptr_t)i);
        lv_obj_t *c = air.round[i] = up_box(o, 6 + (THUMB_S - 30) / 2, 0, 30, 30, C_FACE, 15);
        air.icon[i] = lv_image_create(c);
        lv_image_set_src(air.icon[i], &ui_icons[UI_ICON_WORLD]);
        lv_obj_set_style_image_recolor(air.icon[i], C_AMBER, 0);
        lv_obj_set_style_image_recolor_opa(air.icon[i], LV_OPA_COVER, 0);
        lv_obj_center(air.icon[i]);
        air.play[i] = up_box(c, 0, 0, 30, 30, C_FACE, 15);
        lv_obj_set_style_bg_opa(air.play[i], LV_OPA_TRANSP, 0);
        play_sign(air.play[i], 0, C_AMBER, LV_OPA_COVER);
        air.name[i] = up_text(o, 60, 5, 300, F20, C_TEXT, "");
        air.sub[i] = up_text(o, 60, 31, 300, F14, C_MUTED, "");
        air.arrow[i] = up_text(o, 0, 24, 0, F14, C_MUTED, "");
        air.i[i] = ui_details_button(o, 0, 10, 44, 44, C_MUTED, on_air_i, (void *)(intptr_t)i);
        air.box[i] = up_box(o, 0, 0, AIR_BOX, ROW_H - 4, C_ROW, 0);
        lv_obj_set_style_bg_opa(air.box[i], LV_OPA_TRANSP, 0);
        lv_obj_set_clickable(air.box[i], true);
        lv_obj_add_event_cb(air.box[i], on_air_check, LV_EVENT_CLICKED, (void *)(intptr_t)i);
        air.heart[i] = lv_image_create(air.box[i]);
        lv_image_set_src(air.heart[i], &ui_icons[UI_ICON_HEART]);
        lv_obj_set_style_image_recolor(air.heart[i], C_MUTED, 0);
        lv_obj_set_style_image_recolor_opa(air.heart[i], LV_OPA_COVER, 0);
        lv_obj_center(air.heart[i]);
    }
    air.under = flex(l, 0, 0, 100, 8);
    lv_obj_set_hidden(air.under, true);
}

/* ---- on and off ---- */
static void air_say(void)
{
    char b[sizeof air.say];
    if (air.why) snprintf(b, sizeof b, "%s", air.why);
    else browse_say(b, sizeof b);
    if (!strcmp(b, air.say)) return;
    const bool alike = !strncmp(b, air.say, 12);             /* only the count has changed: it is as high as it was */
    strcpy(air.say, b);
    if (alike && air.say_l && !s.rebar) ui_label(air.say_l, b); else s.rebar = true;
}
/* ---- as it was left ---- */
static air_view_t air_next(void)             /* the same filters, to be changed; nothing open. Of the songs there is nothing to go on from */
{
    air_view_t v = air.on ? air.v : (air_view_t){ 0 };
    v.opened = v.y = 0;
    return v;
}
static air_view_t air_left(void)             /* what is there now, with what is open and how far it is scrolled */
{
    air_view_t v = air.v;
    v.opened = browse_open(v.open);
    if (!v.y) v.y = air_rel(lv_obj_get_scroll_y(air.list));
    return v;
}
static bool air_same(const air_view_t *a, const air_view_t *b)
{
    return a->n == b->n && !memcmp(a->by, b->by, (size_t)a->n * sizeof *a->by) && !strcasecmp(a->name, b->name) && !strcmp(a->in.code, b->in.code) && !strcasecmp(a->in.state, b->in.state) && !strcasecmp(a->in.genre, b->in.genre);
}
static void air_remember(void)               /* among the earlier searches */
{
    air_view_t *v = heap_caps_malloc(sizeof *v, MALLOC_CAP_SPIRAM);
    if (!v) return;
    *v = air_left();
    earlier(&(search_t){ .air = v });
}
static void air_go(const air_view_t *to)     /* these stations, from the start or as they were */
{
    const air_view_t v = *to;
    if (!air.on) search(NULL, 0, 0);         /* what was searched for is among the earlier ones */
    else if (!air_same(&air.v, &v)) air_remember();
    air_list();
    air.v = v;
    air.seek = false;
    air.on = air.late = true;
    air.info = -1;
    air.i_at = UINT32_MAX;
    air.why = air_why();
    static browse_t b IN_PSRAM;
    b.n = v.n;
    memcpy(b.by, v.by, sizeof b.by);
    memcpy(b.name, v.name, sizeof b.name);
    b.in = v.in;
    memcpy(b.open, v.open, sizeof b.open);
    b.opened = v.opened;
    browse_by(&b);
    favs_read();
    lv_obj_set_hidden(s.box, true);
    lv_obj_set_hidden(air.list, false);
    air_to(0);
    air_sync();
    if (!air.v.y && air_many()) air.v.y = AIR_TOP + 1;       /* what was asked for is in view, and the favorites over it */
    air.seen = 0;
    s.rebar = true;
    s.keep = KEEP_SOON;
    air_say();
}
static lv_obj_t *air_header(int h) { return air.on ? air.head[h] : NULL; }
static bool air_there(void) { return s.titled && s.song == LIB_NONE && !radio_is_song(); }          /* a station plays, or is paused */
/* To that station: in this list, else in the one it was tuned in from, else among the favorites, which are over any list. One that came
 * another way is asked for by its name */
static void air_show(void)
{
    uint32_t at;
    radio_station(&air.want);
    const bool home = air.has_home && station_same(&air.home_st, &air.want), fav = saved_find(&air.want) >= 0;
    if (home ? air.home_fav : fav) air.shut = false;
    if (air.on) air_sync();
    if (!air.on || !air_find(&air.want, &at)) {
        air_view_t v = home ? air.home : (air_view_t){ 0 };
        if (!home && !fav) {
            snprintf(v.name, sizeof v.name, "%s", air.want.name);
            for (size_t n = strlen(v.name); n == sizeof v.name - 1 && n && (v.name[n - 1] & 0x80); n--) { const bool lead = (v.name[n - 1] & 0xC0) == 0xC0; v.name[n - 1] = 0; if (lead) break; }      /* no half letter at its end */
        }
        air_go(&v);
    }
    air.seek = true;
    air.seen = 0;
    if (!air.late) air_sync();
}
static void air_off(void)
{
    if (!air.on) return;
    air_remember();
    air.seek = false;
    air.on = false;
    air.v = (air_view_t){ 0 };
    favs_drop();
    browse_over();
    air_sync();
    lv_obj_set_hidden(air.list, true);
    lv_obj_set_hidden(s.box, false);
    s.rebar = true;
    s.keep = KEEP_SOON;
}
/* In find.tsv: R, how far it was scrolled, 2 if the favorites are closed (1: a list of only those, of an earlier version), what divides them as digits, the country, its name, the state, the
 * genre, a part of the names; then what is open, each a code and a name. Nothing of the directory has a tab in it (station_list.c) */
static bool air_write(FILE *f, const air_view_t *v)
{
    char by[BROWSE_LEVELS + 1] = "";
    for (int i = 0; i < v->n; i++) { by[i] = (char)('0' + v->by[i]); by[i + 1] = 0; }
    fprintf(f, "R\t%d\t%d\t%s\t%s\t%s\t%s\t%s\t%s", (int)v->y, air.shut ? 2 : 0, by, v->in.code, v->country, v->in.state, v->in.genre, v->name);
    for (int i = 0; i < v->opened; i++) fprintf(f, "\t%s\t%s", v->open[i].code, v->open[i].name);
    return fputc('\n', f) != EOF;
}
static bool air_read(char *l, air_view_t *v) /* after "R\t". false: that isn't one */
{
    char *w[9 + 2 * BROWSE_LEVELS];
    int n = 0;
    while (l && n < (int)(sizeof w / sizeof *w)) w[n++] = strsep(&l, "\t");
    if (n < 8 || *w[1] == '1') return false;
    air.shut = *w[1] == '2';
    *v = (air_view_t){ 0 };
    v->y = atoi(w[0]) > 0 ? atoi(w[0]) : 0;
    for (const char *p = w[2]; *p; p++) { if (v->n == BROWSE_LEVELS || *p < '0' || *p > '0' + SL_GENRE) return false; v->by[v->n++] = (sl_by_t)(*p - '0'); }
    snprintf(v->in.code, sizeof v->in.code, "%s", w[3]);
    snprintf(v->country, sizeof v->country, "%s", w[4]);
    snprintf(v->in.state, sizeof v->in.state, "%s", w[5]);
    snprintf(v->in.genre, sizeof v->in.genre, "%s", w[6]);
    snprintf(v->name, sizeof v->name, "%s", w[7]);
    for (int i = 8; i + 1 < n && v->opened < v->n; i += 2, v->opened++) {
        snprintf(v->open[v->opened].code, sizeof v->open->code, "%s", w[i]);
        snprintf(v->open[v->opened].name, sizeof v->open->name, "%s", w[i + 1]);
    }
    return true;
}
static const char *air_none(const char *name, sl_by_t by) { return strcmp(name, SL_NONE) ? name : by == SL_STATE ? "No state given" : "No genre given"; }
static int32_t air_line(lv_obj_t *p, int32_t x, int32_t mid, int32_t end, const air_view_t *v)       /* as terms_line, for the earlier ones */
{
    struct { int icon; const char *t; } w[5 + BROWSE_LEVELS];
    int n = 0;
    const bool plain = !v->n && !v->name[0] && !v->in.code[0] && !v->in.genre[0];
    w[n].icon = UI_ICON_RADIO; w[n++].t = plain ? "Popular" : "";
    if (v->name[0]) { w[n].icon = UI_ICON_NAME; w[n++].t = v->name; }
    if (v->in.code[0]) { w[n].icon = UI_ICON_WORLD; w[n++].t = v->country; }
    if (v->in.state[0]) { w[n].icon = UI_ICON_WORLD; w[n++].t = air_none(v->in.state, SL_STATE); }
    if (v->in.genre[0]) { w[n].icon = UI_ICON_GENRE; w[n++].t = air_none(v->in.genre, SL_GENRE); }
    for (int i = 0; i < v->n; i++) {
        if (v->by[i] == SL_STATE && i && v->by[i - 1] == SL_COUNTRY) continue;
        w[n].icon = v->by[i] == SL_GENRE ? UI_ICON_GENRE : UI_ICON_WORLD;
        w[n++].t = v->by[i] == SL_GENRE ? "Genres" : v->by[i] == SL_STATE ? "States" : "Location";
    }
    for (int i = 0; i < n && x + 24 < end; i++) {
        char b[BROWSE_NAME * 2];
        lv_obj_t *o = lv_image_create(p);
        lv_image_set_src(o, &ui_icons[w[i].icon]);
        lv_obj_set_style_image_recolor(o, C_AMBER, 0);
        lv_obj_set_style_image_recolor_opa(o, LV_OPA_COVER, 0);
        lv_obj_set_pos(o, x, mid - ui_icons[0].header.h / 2);
        x += 24;
        ui_text(b, sizeof b, w[i].t);
        if (*b) {
            lv_point_t size;
            lv_text_get_size(&size, b, F14, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
            const int32_t room = size.x + 2 < end - x ? size.x + 2 : end - x;
            if (room > 12) up_text(p, x, mid - lv_font_get_line_height(F14) / 2, room, F14, C_AMBER, b);
            x += room;
        }
        x += *b ? 12 : 4;
    }
    return x - 12;
}

/* ---- the filters ---- */
static void air_drop(air_view_t *v, sl_by_t by)              /* it doesn't divide them any more. A country takes its states along */
{
    int n = 0;
    for (int k = 0; k < v->n; k++) if (v->by[k] != by && !(by == SL_COUNTRY && v->by[k] == SL_STATE)) v->by[n++] = v->by[k];
    v->n = n;
}
static void air_group(air_view_t *v, sl_by_t by)             /* it divides them, in place of one value of it: Location before the others */
{
    air_drop(v, by);
    if (by == SL_GENRE) { v->in.genre[0] = 0; if (v->n < BROWSE_LEVELS) v->by[v->n++] = by; return; }
    v->in.state[0] = 0;
    if (by == SL_COUNTRY) v->in.code[0] = v->country[0] = 0;
    const int more = by == SL_COUNTRY ? 2 : 1;
    if (v->n + more > BROWSE_LEVELS) v->n = BROWSE_LEVELS - more;
    memmove(v->by + more, v->by, (size_t)v->n * sizeof *v->by);
    v->by[0] = by;
    if (more == 2) v->by[1] = SL_STATE;
    v->n += more;
}
static void air_gone(int h)                  /* a header goes */
{
    if (h == AIR_H_RADIO) { air_off(); return; }
    air_view_t v = air_next();
    if (h == AIR_H_NAME) v.name[0] = 0;
    if (h == AIR_H_GENRE) { v.in.genre[0] = 0; air_drop(&v, SL_GENRE); }
    if (h == AIR_H_STATE) { v.in.state[0] = 0; air_drop(&v, SL_STATE); }
    if (h == AIR_H_COUNTRY) { v.in = (sl_where_t){ .genre = "" }; memcpy(v.in.genre, air.v.in.genre, sizeof v.in.genre); v.country[0] = 0; air_drop(&v, SL_COUNTRY); }
    air_go(&v);
}
static void on_air_only(lv_event_t *e)       /* under a heading's i: only this, and what it stands in */
{
    (void)e;
    air_view_t v = air_next();
    if (air.i_at == UINT32_MAX || air.i_at < air.nf || !browse_only(air.i_at - air.nf, &v.in, v.country, sizeof v.country)) return;
    const int in = air.i_level + 1;
    v.n -= in;
    memmove(v.by, v.by + in, (size_t)v.n * sizeof *v.by);
    air_go(&v);
}

static void air_kind(const char *genre)      /* only stations of this kind of music, among those that are chosen already */
{
    air_view_t v = air_next();
    snprintf(v.in.genre, sizeof v.in.genre, "%s", genre);
    air_drop(&v, SL_GENRE);
    air_go(&v);
}
static void on_air_tag(lv_event_t *e)        /* under a station's i */
{
    const size_t from = (size_t)(intptr_t)lv_event_get_user_data(e);
    char b[48];
    if (from >= sizeof air.i_st.tags) return;
    snprintf(b, sizeof b, "%.*s", (int)strcspn(air.i_st.tags + from, ","), air.i_st.tags + from);
    if (air.i_at >= air.nf) { air_kind(b); return; }
    air_view_t v = { 0 };                    /* a favorite's: it isn't of what is filtered, so of all there are */
    snprintf(v.in.genre, sizeof v.in.genre, "%s", b);
    air_go(&v);
}

/* ---- one country, state or kind of music, chosen from all ---- */
/* The directory names only the most usual kinds, but knows the stations of any: what is typed is one, too, and comes first */
static bool air_typed(char *out, size_t cap)
{
    if (air.pick != SL_GENRE || !s.field) return false;
    const char *t = lv_textarea_get_text(s.field);
    while (*t == ' ') t++;
    size_t n = strlen(t);
    while (n && t[n - 1] == ' ') n--;
    if (!n || n >= cap || memchr(t, ',', n)) return false;
    memcpy(out, t, n);
    out[n] = 0;
    for (int i = 0; i < air.vals; i++) if (!strcasecmp(air.val[i].name, out)) return false;         /* it is in the list */
    return true;
}
static void on_air_filters(lv_event_t *e) { on_add(e); }
static void on_air_name(lv_event_t *e);
static const char *air_now(int by) { return !air.on ? "" : by == SL_COUNTRY ? air.v.country : by == SL_STATE ? air.v.in.state : air.v.in.genre; }
static bool air_among(const char *in, const char *t) { const size_t n = strlen(t); for (; *in; in++) if (!strncasecmp(in, t, n)) return true; return !n; }
static void fill_air_value(int r, uint32_t i)
{
    char b[100], t[200], own[48];
    if (air_typed(own, sizeof own) && !i--) {
        snprintf(b, sizeof b, "Tagged \"%s\"", own);
        ui_text(t, sizeof t, b);
        ui_label(s.l_name[r], t);
        lv_obj_set_style_text_color(s.l_name[r], C_TEXT, 0);
        ui_label(s.l_sub[r], "");
        return;
    }
    if (i >= (uint32_t)air.hits) return;
    const area_t *a = &air.val[air.hit[i]];
    const bool on = !strcasecmp(a->name, air_now(air.pick));
    snprintf(b, sizeof b, "%s%s", on ? LV_SYMBOL_OK "  " : "", air_none(a->name, (sl_by_t)air.pick));
    ui_text(t, sizeof t, b);
    ui_label(s.l_name[r], t);
    lv_obj_set_style_text_color(s.l_name[r], on ? C_AMBER : C_TEXT, 0);
    snprintf(b, sizeof b, "%u", (unsigned)a->n);
    ui_label(s.l_sub[r], b);
}
static void air_vals(bool anew)              /* what fits of them. anew: ask what there is, too */
{
    if (air.pick < 0 || !s.field) return;
    if (anew) { air.vals = air.val ? browse_values(air.val, SL_GROUPS) : 0; }
    const char *t = lv_textarea_get_text(s.field);
    air.hits = 0;
    for (int i = 0; i < air.vals; i++) if (air_among(air_none(air.val[i].name, (sl_by_t)air.pick), t)) air.hit[air.hits++] = (uint16_t)i;
    char b[160] = "", own[48];
    const bool typed = air_typed(own, sizeof own);
    if (typed) { }                           /* there is something in the list */
    else if (air.vals < 0) { browse_say(b, sizeof b); if (!*b) snprintf(b, sizeof b, "Looking..."); }
    else if (!air.hits) snprintf(b, sizeof b, "Nothing found");
    ui_label(air.val_say, b);
    up_list_set(&s.list, (uint32_t)air.hits + typed);
}
static void air_take(uint32_t i)
{
    char own[48];
    if (air_typed(own, sizeof own) && !i--) { pan_close(); air_kind(own); return; }
    if (i >= (uint32_t)air.hits) return;
    const area_t a = air.val[air.hit[i]];
    const sl_by_t by = (sl_by_t)air.pick;
    air_view_t v = air_next();
    pan_close();
    if (by == SL_COUNTRY) {
        if (strcmp(v.in.code, a.code)) v.in.state[0] = 0;
        memcpy(v.in.code, a.code, sizeof v.in.code);
        memcpy(v.country, a.name, sizeof v.country);
        int n = 0;                           /* its states still divide it */
        for (int k = 0; k < v.n; k++) if (v.by[k] != SL_COUNTRY) v.by[n++] = v.by[k];
        v.n = n;
    } else { memcpy(by == SL_STATE ? v.in.state : v.in.genre, a.name, sizeof v.in.state); air_drop(&v, by); }
    air_go(&v);
}
static void on_air_value(lv_event_t *e) { air_take(s.list.at[(int)(intptr_t)lv_event_get_user_data(e)]); }
static void on_air_typed(lv_event_t *e) { (void)e; air_vals(false); }
static void on_air_first(lv_event_t *e) { (void)e; if (*lv_textarea_get_text(s.field)) air_take(0); }        /* the check mark of the keyboard */
static void on_air_way(lv_event_t *e)
{
    const int by = air.pick;
    const bool group = lv_event_get_user_data(e) != NULL;
    air_view_t v = air_next();
    pan_close();
    if (group) { air_group(&v, (sl_by_t)by); air_go(&v); hint(HINT_AIR + AIR_H_COUNTRY + by); } else air_gone(AIR_H_COUNTRY + by);
}
static lv_obj_t *air_field(int y, uint32_t max, const char *says, lv_event_cb_t enter)
{
    lv_obj_t *f = s.field = up_field(s.pan, 14, y, FW - 28, 42, max);
    lv_textarea_set_placeholder_text(f, says);
    s.keys = up_keys(s.pan, FH - UI_UP_KEYS, UI_UP_KEYS);
    lv_obj_set_width(s.keys, FW);
    lv_keyboard_set_textarea(s.keys, f);
    lv_obj_set_style_pad_right(f, 44, 0);
    lv_obj_t *none = lv_label_create(touch(s.pan, FW - 14 - 44, y, 44, 42, on_empty));
    lv_label_set_text(none, LV_SYMBOL_CLOSE);
    lv_obj_set_style_text_color(none, lv_color_hex(0x8A7C64), 0);
    lv_obj_center(none);
    lv_obj_add_event_cb(f, enter, LV_EVENT_READY, NULL);
    lv_obj_add_event_cb(s.keys, on_pan_close, LV_EVENT_CANCEL, NULL);
    return f;
}
static void air_pick(sl_by_t by)
{
    if (air_why()) { ui_find_note(air_why()); return; }
    pan_open(by == SL_COUNTRY ? "Location" : by == SL_STATE ? "States" : "Genres");
    up_button(s.pan, FW - 130 - 90, 4, 82, 40, "BACK", NULL, on_air_filters, NULL);
    air.pick = by;
    air.vals = -1;
    air.val = heap_caps_malloc(SL_GROUPS * sizeof *air.val, MALLOC_CAP_SPIRAM);
    lv_obj_t *w = flex(s.pan, 14, 52, FW - 28, 8);
    if (*air_now(by)) word(w, 40, LV_SYMBOL_LIST "  GROUP BY", false, on_air_way, (void *)1);
    word(w, 40, LV_SYMBOL_CLOSE "  REMOVE", false, on_air_way, NULL);
    lv_obj_update_layout(w);
    const int y = 60 + lv_obj_get_height(w), ly = y + 48, lh = FH - UI_UP_KEYS - 4 - ly;
    lv_obj_add_event_cb(air_field(y, 40, "Name", on_air_first), on_air_typed, LV_EVENT_VALUE_CHANGED, NULL);
    up_list_init(&s.list, s.pan, 14, ly, FW - 28, lh, lh / 14 > 44 ? lh / 14 : 44, fill_air_value);
    for (int r = 0; r < UL_ROWS; r++) {
        s.l_name[r] = up_text(s.list.row[r], 10, 9, FW - 110, F20, C_TEXT, "");
        s.l_sub[r] = up_text(s.list.row[r], FW - 90, 13, 50, F14, C_MUTED, "");
        lv_obj_set_clickable(s.list.row[r], true);
        lv_obj_add_event_cb(s.list.row[r], on_air_value, LV_EVENT_CLICKED, (void *)(intptr_t)r);
    }
    up_list_set(&s.list, 0);
    air.val_say = up_text(s.pan, 24, ly + 10, FW - 48, F14, C_MUTED, "");
    browse_want(by);
    air_vals(true);
}

/* A header, as over the songs. Radio is as Songs is: it divides nothing, and its x brings the songs back. Those under it are what was added:
 * they have a funnel, and an i with what can be done with them, as those over the songs */
static void air_edit(int h) { if (h == AIR_H_NAME) on_air_name(NULL); else if (h >= AIR_H_COUNTRY) air_pick((sl_by_t)(h - AIR_H_COUNTRY)); else on_add(NULL); }
static void on_air_head(lv_event_t *e) { if (!air.pushed) air_edit((int)(intptr_t)lv_event_get_user_data(e)); }
static void on_air_head_key(lv_event_t *e) { air_edit((int)(intptr_t)lv_event_get_user_data(e)); }           /* under its i */
static void on_air_gone(lv_event_t *e) { air_gone((int)(intptr_t)lv_event_get_user_data(e)); }
static void on_air_push(lv_event_t *e)       /* sideways, far enough: out of the list, as those over the songs (on_hold) */
{
    static lv_point_t at_first;
    const lv_event_code_t c = lv_event_get_code(e);
    lv_obj_t *o = lv_obj_get_parent(lv_event_get_current_target_obj(e));
    lv_point_t p;
    lv_indev_get_point(lv_indev_active(), &p);
    if (c == LV_EVENT_PRESSED) { air.pushed = false; at_first = p; return; }
    if (c == LV_EVENT_PRESSING && !air.swiped && !lv_indev_get_scroll_obj(lv_indev_active())) {
        const int32_t dx = LV_ABS(p.x - at_first.x), dy = LV_ABS(p.y - at_first.y);
        if (dx > 14 && dx > 2 * dy) { air.swiped = o; air.pushed = true; lv_obj_set_scrollable(air.list, false); lv_anim_delete(o, slide); }
    }
    if (!air.swiped) return;
    if (c == LV_EVENT_PRESSING) {
        air.swiped_x = p.x - at_first.x;
        lv_obj_set_style_translate_x(o, air.swiped_x, 0);
        lv_obj_set_style_opa(o, LV_ABS(air.swiped_x) > FAR ? LV_OPA_40 : LV_OPA_COVER, 0);
        return;
    }
    air.swiped = NULL;
    lv_obj_set_scrollable(air.list, true);
    lv_obj_set_style_opa(o, LV_OPA_COVER, 0);
    if (c == LV_EVENT_RELEASED && LV_ABS(air.swiped_x) > FAR) { air_gone((int)(intptr_t)lv_event_get_user_data(e)); return; }
    lv_anim_t a;                             /* back to its place */
    lv_anim_init(&a);
    lv_anim_set_var(&a, o);
    lv_anim_set_exec_cb(&a, slide);
    lv_anim_set_values(&a, air.swiped_x, 0);
    lv_anim_set_duration(&a, 160);
    lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
    lv_anim_start(&a);
}
static void on_air_info(lv_event_t *e) { const int h = (int)(intptr_t)lv_event_get_user_data(e); air.info = air.info == h ? -1 : h; s.rebar = true; }
static lv_obj_t *air_touch(lv_obj_t *p, int x, int y, int w, int h, lv_event_cb_t cb, int arg)
{
    lv_obj_t *o = touch(p, x, y, w, h, cb);
    lv_obj_remove_event_cb(o, cb);
    lv_obj_add_event_cb(o, cb, LV_EVENT_CLICKED, (void *)(intptr_t)arg);
    return o;
}
static void air_head(lv_obj_t *in, int32_t *y, int h, const char *name, const char *says, int icon, bool value)        /* value: a filter, orange; else it divides them */
{
    const bool top = h == AIR_H_RADIO, info = air.info == h;
    lv_obj_t *o = up_box(in, 8, *y, FW - 16, HEAD_H - 4 + (info ? 44 : 0), C_BAR, 0);
    if (!value) air.head[h] = o;
    *y += HEAD_H + (info ? 44 : 0);
    lv_obj_set_style_bg_opa(o, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_side(o, LV_BORDER_SIDE_BOTTOM, 0);
    lv_obj_set_style_border_width(o, 2, 0);
    lv_obj_set_style_border_color(o, C_AMBER3, 0);
    lv_obj_t *n = air_touch(o, 0, 0, FW - 16 - 56, HEAD_H - 8, on_air_head, h);
    if (!top) for (int k = 0; k < 4; k++) lv_obj_add_event_cb(n, on_air_push, (lv_event_code_t[]){ LV_EVENT_PRESSED, LV_EVENT_PRESSING, LV_EVENT_RELEASED, LV_EVENT_PRESS_LOST }[k], (void *)(intptr_t)h);
    lv_obj_t *c = up_box(n, 6 + (THUMB_S - 30) / 2, 9 + (THUMB_S - 30) / 2, 30, 30, C_FACE, 15);
    lv_obj_t *i = lv_image_create(c);
    lv_image_set_src(i, &ui_icons[icon]);
    lv_obj_set_style_image_recolor(i, C_AMBER, 0);
    lv_obj_set_style_image_recolor_opa(i, LV_OPA_COVER, 0);
    lv_obj_center(i);
    if (!top) { lv_obj_t *f = up_funnel(n); lv_obj_update_layout(f); lv_obj_align(f, LV_ALIGN_TOP_LEFT, 60, 9 + lv_font_get_line_height(F20) / 2 - lv_obj_get_height(f) / 2); }
    char t[BROWSE_NAME * 2];
    ui_text(t, sizeof t, name);
    up_text(n, top ? 60 : 86, 9, FW - 16 - 56 - (top ? 60 : 86), F20, value ? C_AMBER : C_TEXT, t);
    up_text(n, 60, 37, FW - 16 - 56 - 60, F14, C_MUTED, says);
    if (top) { lv_obj_center(up_text(air_touch(o, FW - 16 - 52, 2, 52, HEAD_H - 10, on_air_gone, h), 0, 0, 0, F14, C_AMBER, LV_SYMBOL_CLOSE)); return; }
    ui_details_button(o, FW - 16 - 46, 10, 44, 44, info ? C_AMBER : C_MUTED, on_air_info, (void *)(intptr_t)h);
    if (!info) return;
    lv_obj_t *f = flex(o, 12, HEAD_H - 2, FW - 16 - 24, 8);
    word(f, 34, h == AIR_H_NAME ? "Change..." : h == AIR_H_COUNTRY ? "Filter Locations by..." : h == AIR_H_STATE ? "Filter States by..." : "Filter Genres by...", false, on_air_head_key, (void *)(intptr_t)h);
    word(f, 34, LV_SYMBOL_CLOSE "  REMOVE", false, on_air_gone, (void *)(intptr_t)h);
}
static void air_favs_head(void)              /* a heading as those of the list, always there */
{
    lv_obj_t *o = air_touch(air.top, 8, HEAD_H, FW - 16, HEAD_H - 4, on_air_favs, 0);
    lv_obj_set_style_bg_color(o, C_BAR, 0);
    lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(o, 6, 0);
    lv_obj_t *c = up_box(o, 6 + (THUMB_S - 30) / 2, 9 + (THUMB_S - 30) / 2, 30, 30, C_FACE, 15);
    lv_obj_t *i = lv_image_create(c);
    lv_image_set_src(i, &ui_icons[UI_ICON_HEART]);
    lv_obj_set_style_image_recolor(i, C_AMBER, 0);
    lv_obj_set_style_image_recolor_opa(i, LV_OPA_COVER, 0);
    lv_obj_center(i);
    up_text(o, 60, 9, FW - 16 - 60 - 40, F20, C_TEXT, "Favorites");
    air.favs_say = up_text(o, 60, 37, FW - 16 - 60 - 40, F14, C_MUTED, "");
    air.favs_arrow = up_text(o, FW - 16 - 34, 24, 0, F14, C_MUTED, "");
}
static bool air_bar(void)                    /* the headers over the stations: they scroll with them. true: no filters for songs are over the list */
{
    if (!air.on) return false;
    const int32_t was = air.mid_h;
    int32_t h = 0;
    if (air.swiped) { air.swiped = NULL; lv_obj_set_scrollable(air.list, true); }      /* it is made anew under the finger */
    lv_obj_clean(air.top);
    lv_obj_clean(air.mid);
    memset(air.head, 0, sizeof air.head);
    air.mid_h = 0;
    const air_view_t *v = &air.v;
    const bool fits = v->name[0] || v->in.code[0] || v->in.genre[0];
    air_head(air.top, &h, AIR_H_RADIO, "Radio", fits ? "The stations that fit" : v->n ? "All stations" : "The 1,000 most popular stations", UI_ICON_RADIO, false);
    air_favs_head();
    if (v->name[0]) air_head(air.mid, &air.mid_h, AIR_H_NAME, v->name, "Stations with this in their names", UI_ICON_NAME, true);
    if (v->in.code[0]) air_head(air.mid, &air.mid_h, AIR_H_COUNTRY, v->country, "Stations of this country", UI_ICON_WORLD, true);
    if (v->in.state[0]) air_head(air.mid, &air.mid_h, AIR_H_STATE, air_none(v->in.state, SL_STATE), "Stations of this state", UI_ICON_WORLD, true);
    if (v->in.genre[0]) air_head(air.mid, &air.mid_h, AIR_H_GENRE, air_none(v->in.genre, SL_GENRE), "Stations of this kind of music", UI_ICON_GENRE, true);
    for (int i = 0; i < v->n; i++) {
        if (v->by[i] == SL_COUNTRY) air_head(air.mid, &air.mid_h, AIR_H_COUNTRY, "Location", "Countries, then their states", UI_ICON_WORLD, false);
        else if (v->by[i] == SL_GENRE) air_head(air.mid, &air.mid_h, AIR_H_GENRE, "Genres", "Kinds of music", UI_ICON_GENRE, false);
        else if (!i || v->by[i - 1] != SL_COUNTRY) air_head(air.mid, &air.mid_h, AIR_H_STATE, "States", "The states of this country", UI_ICON_WORLD, false);
    }
    air.say_l = up_text(air.mid, 22, air.mid_h + 8, 0, F14, C_MUTED, air.say);
    lv_label_set_long_mode(air.say_l, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_width(air.say_l, FW - 44);
    lv_obj_set_height(air.say_l, LV_SIZE_CONTENT);
    lv_obj_set_hidden(air.say_l, !air.say[0]);
    if (air.say[0]) { lv_obj_update_layout(air.say_l); air.mid_h += lv_obj_get_height(air.say_l) + 18; }
    lv_obj_set_height(air.mid, air.mid_h);
    const int32_t y = lv_obj_get_scroll_y(air.list), over = lv_obj_get_y(air.mid);        /* what is in view stays where it is */
    const bool goes = air.late || air.v.y;
    air.late = false;
    air_sync();
    if (!goes && y > over + was) air_to(y + air.mid_h - was > 0 ? y + air.mid_h - was : 0);
    return true;
}

/* What stations are called: typed, and asked of the directory with the check mark */
static void on_air_named(lv_event_t *e)
{
    (void)e;
    char b[BROWSE_NAME], *p = b;
    snprintf(b, sizeof b, "%s", lv_textarea_get_text(s.field));
    for (char *q = b + strlen(b); q > b && ((q[-1] & 0xC0) == 0x80 || (q[-1] & 0xC0) == 0xC0) && strlen(b) == sizeof b - 1; ) *--q = 0;       /* no half letter at its end */
    while (*p == ' ') p++;
    for (size_t n = strlen(p); n && p[n - 1] == ' ';) p[--n] = 0;
    air_view_t v = air_next();
    if (!*p && !v.name[0]) return;
    snprintf(v.name, sizeof v.name, "%s", p);
    pan_close();
    air_go(&v);
}
static void on_air_name(lv_event_t *e)
{
    (void)e;
    if (air_why()) return;
    pan_open("Name");
    up_button(s.pan, FW - 130 - 90, 4, 82, 40, "BACK", NULL, on_air_filters, NULL);
    air_field(60, BROWSE_NAME - 1, "Part of a station's name", on_air_named);
    if (air.on && *air.v.name) lv_textarea_set_text(s.field, air.v.name);
    lv_obj_t *l = up_text(s.pan, 14, 114, FW - 28, F14, C_MUTED, "The check mark on the keyboard asks the station directory for all stations with this in their names");
    lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_height(l, LV_SIZE_CONTENT);
}

enum { AIR_POPULAR = 10, AIR_NAME };
static void on_air_kind(lv_event_t *e)
{
    const int k = (int)(intptr_t)lv_event_get_user_data(e);
    if (air_why()) return;                   /* it is gray */
    if (k == AIR_NAME) { on_air_name(e); return; }
    air_view_t v = air_next();
    pan_close();
    if (k == AIR_POPULAR) v = (air_view_t){ 0 };
    else {
        bool is = false;
        for (int i = 0; i < v.n; i++) is |= (int)v.by[i] == k;
        if (is) air_drop(&v, (sl_by_t)k); else { air_group(&v, (sl_by_t)k); hint(HINT_AIR + AIR_H_COUNTRY + k); }        /* as over the songs: a tap on it chooses one */
    }
    air_go(&v);
}
static void add_panel(void);
static void on_air_tab(lv_event_t *e) { air.tab = (int)(intptr_t)lv_event_get_user_data(e); add_panel(); }
static bool air_panel(void)                  /* the tabs, and what is under the radio's. false: under that for songs */
{
    static const char *const tab[] = { "Songs", "Radio" };
    lv_obj_t *l;
    for (int i = 0; i < 2; i++) up_lit(up_button(s.pan, 14 + i * ((FW - 20) / 2), 56, (FW - 36) / 2, 44, tab[i], &l, on_air_tab, (void *)(intptr_t)i), l, air.tab == i);
    if (!air.tab) return false;
    static const struct { const char *name; int is, icon; } what[] = { { "Location", SL_COUNTRY, FK_PATH }, { "Name", AIR_NAME, FK_TITLE }, { "Genre", SL_GENRE, FK_GENRE }, { "Popular", AIR_POPULAR, FK_PLAYS } };
    air.why = air_why();
    lv_obj_t *o = pan_flow(112, FH - 112);
    for (size_t i = 0; i < sizeof what / sizeof *what; i++) {
        bool on = air.on && (what[i].is == AIR_NAME ? *air.v.name != 0 : what[i].is == AIR_POPULAR && !air.v.n && !*air.v.name && !air.v.in.code[0] && !air.v.in.genre[0]);
        on |= air.on && ((what[i].is == SL_GENRE && air.v.in.genre[0]) || (what[i].is == SL_COUNTRY && air.v.in.code[0]));
        for (int k = 0; air.on && k < air.v.n; k++) on |= (int)air.v.by[k] == what[i].is;
        lv_obj_t *w = kind_word(o, 56, what[i].icon, NULL, what[i].name, on, on_air_kind, (void *)(intptr_t)what[i].is);
        lv_obj_set_width(w, (FW - 28 - 16) / 3);
        const int pic = what[i].is == AIR_NAME ? UI_ICON_NAME : what[i].is == SL_COUNTRY ? UI_ICON_WORLD : -1;
        if (pic >= 0) lv_image_set_src(lv_obj_get_child(w, 1), &ui_icons[pic]);
        lv_obj_set_state(w, LV_STATE_DISABLED, air.why != NULL);
        if (air.why) lv_obj_set_style_opa(w, LV_OPA_40, 0);
    }
    if (air.why) {
        l = up_text(o, 0, 0, 0, F14, C_AMBER, air.why);
        lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_WRAP);
        lv_obj_set_width(l, FW - 28);
        lv_obj_set_height(l, LV_SIZE_CONTENT);
        lv_obj_set_flex_in_new_track(l, true);
    }
    return true;
}
static void air_pan_gone(void)
{
    air.tab = false;
    if (air.pick < 0 || !air.val_say) return;
    air.pick = -1;
    air.val_say = NULL;
    heap_caps_free(air.val);
    air.val = NULL;
    air.vals = air.hits = 0;
    browse_want(-1);
}

static void air_tick(bool here)              /* 20 times a second */
{
    if (air.on) favs_go(false);
    if (!here || (!air.on && !air.tab)) return;
    if (++air.turn >= 10) {
        air.turn = 0;
        const char *why = air_why();
        if (why != air.why && s.pan && air.tab) { air.why = why; add_panel(); }
        static station_t now IN_PSRAM;
        const radio_state_t was = radio_is_song() ? RADIO_OFF : radio_state();
        if (was != RADIO_OFF) radio_station(&now);
        if (air.on && (why != air.why || was != air.was || (was != RADIO_OFF && !station_same(&now, &air.now)))) { air.why = why; air.was = was; air.now = now; air.seen = 0; }
    }
    if (!air.on) return;
    const int32_t h = air_high();
    if (lv_obj_get_style_height(air.list, 0) != h) { lv_obj_set_height(air.list, h); air.seen = 0; }
    const uint32_t c = browse_changes();
    if (c != air.seen) { air.seen = c; air_sync(); air_vals(true); }
    air_say();
}
void ui_find_stations_changed(void)          /* a favorite was saved, or couldn't be */
{
    if (!air.on) return;
    favs_read();
    air_sync();
    air.hold = false;
}
#else
static bool air_on(void) { return false; }
static bool air_bar(void) { return false; }
static void air_go(const air_view_t *v) { (void)v; }
static air_view_t air_left(void) { return (air_view_t){ 0 }; }
static bool air_same(const air_view_t *a, const air_view_t *b) { (void)a; (void)b; return true; }
static bool air_write(FILE *f, const air_view_t *v) { (void)f; (void)v; return true; }
static bool air_read(char *l, air_view_t *v) { (void)l; (void)v; return false; }
static int32_t air_line(lv_obj_t *p, int32_t x, int32_t mid, int32_t end, const air_view_t *v) { (void)p; (void)mid; (void)end; (void)v; return x; }
static void air_off(void) { }
static bool air_there(void) { return false; }
static lv_obj_t *air_header(int h) { (void)h; return NULL; }
static void air_show(void) { }
static void air_pan_gone(void) { }
static void air_tick(bool here) { (void)here; }
void ui_find_stations_changed(void) { }
#endif
