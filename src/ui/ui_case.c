#include "ui/ui_case.h"
#include "ui/ui_parts.h"
#include "ui/ui_stripes.h"
#include "ui/ui_text.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

LV_FONT_DECLARE(ui_marker_40)
LV_FONT_DECLARE(ui_marker_28)
LV_FONT_DECLARE(ui_marker_22)

#define F14 &lv_font_montserrat_14
#define F20 &lv_font_montserrat_20
#define C_PAPER lv_color_hex(0xF2E8D0)
#define C_INK   lv_color_hex(0x1F2A5C)
#define C_INK2  lv_color_hex(0x3A4373)
#define C_RULE  lv_color_hex(0xC9BBA0)
#define C_SMALL lv_color_hex(0x6A5F49)
#define C_EDGE  lv_color_hex(0x35343A)       /* clear plastic with the dark deck behind it */

#define CASE_X  20
#define CASE_Y  8
#define CASE_W  (760 + UI_MORE)
#define CASE_H  408
#define RIM     10
#define SPINE_W 58
#define COVER_X 72
#define PAPER_X (COVER_X + ART_L)
#define PAPER_W (CASE_W - RIM - PAPER_X)
#define STRIP_Y 420
#define REELS_W 116
#define PHOTO   320                          /* covers up to this size are taped on as a photo, not blown up */

#define LOCK_PX   12                         /* then it is a swipe, and which way is settled */
#define FAR_PX    130                        /* a slow swipe counts from here, */
#define FLICK_PX  40                         /* a quick one from here */
#define FLICK_MS  250
#define VOL_PX    22                         /* one step of the volume */
#define SLIDE_MS  180
#define ART_MS    1200                       /* how long a new song's case waits for its cover */
#define SIGN_MS   550                        /* a sign stays, */
#define FADE_MS   300                        /* and goes */
#define COLUMN    150                        /* the volume's */
#define GIVE_UP_MS 2500                      /* no other song came: the same case comes back */

typedef enum { REST, DRAG, OUT, AWAY, IN } move_t;
static struct {
    lv_obj_t *scr, *img, *strip, *reel[2], *time, *len, *bar, *fill, *text;
    lv_timer_t *timer;
    void (*put_away)(void), (*volume)(int), (*pause)(void);
    bool (*song)(int);
    artwork_t *art;
    char title[160], artist[160], album[160], track[24];
    bool heard;
    lv_draw_buf_t *pic;                      /* the whole case, drawn once: moving it is copying */
    move_t   move;
    int      dir;                            /* where the case went: -1 left, 1 right */
    uint32_t away_at;
    bool     stale, song_new;                /* what is on the picture is no longer so; it is another song */
    uint32_t due_at;
    lv_point_t from;
    uint32_t down_at;
    int      axis, vol_y;                    /* 0 not settled, 1 sideways, 2 up and down */
    bool     can_next, stopped, turning;
    uint32_t turn;                           /* degrees */
    char     vol[24];
    uint32_t vol_at, hint_at;
    lv_obj_t *cue, *vsign, *vfill, *vicon, *vnum;       /* large signs of what a swipe did */
    int      cue_dir, level;                 /* 1 the next song; the height of the column */
    bool     held;                           /* a finger is on the volume: its sign stays */
} k;

/* ---- the picture of the case -------------------------------------------------------- */
/* The largest of three sizes in which the text fits its place. */
static void marker(lv_obj_t *p, int x, int y, int w, int h, lv_color_t c, const char *s, const lv_font_t *const *fonts, int n)
{
    char t[400];
    ui_text(t, sizeof t, s);
    int i = 0;
    for (; i < n - 1; i++) {
        lv_point_t size;
        lv_text_get_size(&size, t, fonts[i], 0, 0, w, LV_TEXT_FLAG_NONE);
        bool fits = size.y <= h;
        /* a word wider than the place would be broken in the middle */
        for (const char *q = t; fits && *q;) {
            const size_t len = strcspn(q, " ");
            char word[64];
            snprintf(word, sizeof word, "%.*s", (int)(len < sizeof word ? len : sizeof word - 1), q);
            lv_text_get_size(&size, word, fonts[i], 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
            fits = size.x <= w;
            q += len;
            while (*q == ' ') q++;
        }
        if (fits) break;
    }
    lv_obj_t *l = up_text(p, x, y, w, fonts[i], c, s);
    lv_obj_set_height(l, h / lv_font_get_line_height(fonts[i]) * lv_font_get_line_height(fonts[i]));
}

static void image_of(lv_image_dsc_t *d, const uint16_t *px, uint32_t w, uint32_t h)
{
    memset(d, 0, sizeof *d);
    d->header.magic = LV_IMAGE_HEADER_MAGIC;
    d->header.cf = LV_COLOR_FORMAT_RGB565;
    d->header.w = w;
    d->header.h = h;
    d->header.stride = w * 2;
    d->data = (const uint8_t *)px;
    d->data_size = w * h * 2;
}

static void spine(lv_obj_t *c, const stripes_t *st)
{
    lv_obj_t *s = up_box(c, RIM, RIM, SPINE_W, ART_L, C_PAPER, 0);
    ui_stripes_set(ui_stripes_create(s, 0, 0, SPINE_W, 30), st);
    char t[330], line[400];
    snprintf(t, sizeof t, "%s%s%s", k.title, k.artist[0] ? " - " : "", k.artist);
    ui_text(line, sizeof line, t);
    lv_point_t size;
    lv_text_get_size(&size, line, &ui_marker_22, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
    if (size.x > 330) ui_text(line, sizeof line, k.title);            /* rather the whole title than half a name */
    lv_obj_t *l = up_text(s, 0, 0, 330, &ui_marker_22, C_INK, line);
    /* turned a quarter round its own top left corner, reading downwards */
    const int h = lv_font_get_line_height(&ui_marker_22);
    lv_obj_set_pos(l, (SPINE_W + h) / 2, 44);
    lv_obj_set_style_transform_pivot_x(l, 0, 0);
    lv_obj_set_style_transform_pivot_y(l, 0, 0);
    lv_obj_set_style_transform_rotation(l, 900, 0);
}

static bool full(void) { return k.art && LV_MAX(k.art->w, k.art->h) > PHOTO; }

static void cover(lv_obj_t *c, lv_image_dsc_t *d)
{
    lv_obj_t *f = up_box(c, COVER_X, RIM, ART_L, ART_L, C_PAPER, 0);
    if (!full()) lv_obj_set_style_bg_opa(f, LV_OPA_TRANSP, 0);          /* the insert goes on below it */
    if (!k.art) return;
    const int w = k.art->w, h = k.art->h, most = LV_MAX(w, h);
    image_of(d, k.art->px, k.art->w, k.art->h);
    if (full()) {
        lv_obj_t *i = lv_image_create(f);
        lv_image_set_src(i, d);
        if (most < ART_L) lv_image_set_scale(i, (uint32_t)((LV_SCALE_NONE * ART_L + most - 1) / most));
        lv_obj_center(i);
        return;
    }
    /* small ones come from phones: a photo, held by a piece of tape */
    lv_obj_t *p = up_box(f, (ART_L - w) / 2 - 10, (ART_L - h) / 2 - 26, w + 20, h + 42, lv_color_hex(0xFFFDF6), 0);
    lv_obj_set_style_border_width(p, 1, 0);
    lv_obj_set_style_border_color(p, C_RULE, 0);
    lv_obj_t *i = lv_image_create(p);
    lv_image_set_src(i, d);
    lv_obj_set_pos(i, 9, 9);
    lv_obj_set_style_transform_pivot_x(p, w / 2 + 10, 0);
    lv_obj_set_style_transform_pivot_y(p, h / 2 + 21, 0);
    lv_obj_set_style_transform_rotation(p, -30, 0);
    lv_obj_t *tape = up_box(f, ART_L / 2 - 42, (ART_L - h) / 2 - 38, 76, 24, lv_color_hex(0xFBF6D8), 0);
    lv_obj_set_style_bg_opa(tape, LV_OPA_80, 0);
    lv_obj_set_style_transform_rotation(tape, -70, 0);
}

static void insert(lv_obj_t *c, const stripes_t *st)
{
    static const lv_font_t *const big[] = { &ui_marker_40, &ui_marker_28, &ui_marker_22 }, *const small[] = { &ui_marker_28, &ui_marker_22 };
    if (!full()) up_box(c, COVER_X, RIM, ART_L, ART_L, C_PAPER, 0);
    const int from = full() ? PAPER_X : COVER_X;
    lv_obj_t *p = up_box(c, PAPER_X, RIM, PAPER_W, ART_L, C_PAPER, 0);
    const int w = PAPER_W - 34;
    lv_obj_t *side = up_box(p, 20, 18, 32, 32, C_PAPER, 4);
    lv_obj_set_style_border_width(side, 2, 0);
    lv_obj_set_style_border_color(side, C_INK, 0);
    lv_obj_center(k.heard ? up_mic(side, C_INK, C_PAPER) : up_text(side, 0, 0, 0, &ui_marker_22, C_INK, "A"));
    lv_obj_t *no = up_text(p, 70, 26, PAPER_W - 88, F14, C_SMALL, k.track);
    lv_obj_set_style_text_align(no, LV_TEXT_ALIGN_RIGHT, 0);
    marker(p, 20, 66, w, 100, C_INK, k.title, big, 3);
    up_box(p, 20, 172, w, 1, C_RULE, 0);
    marker(p, 20, 179, w, 33, C_INK2, k.artist, small, 2);
    up_box(p, 20, 218, w, 1, C_RULE, 0);
    marker(p, 20, 225, w, 54, C_INK2, k.album, small + 1, 1);
    ui_stripes_set(ui_stripes_create(c, from, RIM + 290, PAPER_X + PAPER_W - from, 36), st);
    up_text(p, 20, 346, 0, F14, C_SMALL, "TAPE DECK");
}

/* The lid's plastic: two bands of light falling across it. Put into the finished picture, so it costs nothing later. */
static void shine(lv_draw_buf_t *b)
{
    for (int y = 3; y < CASE_H - 3; y++) {
        uint16_t *row = (uint16_t *)lv_draw_buf_goto_xy(b, 0, (uint32_t)y);
        for (int x = 3; x < CASE_W - 3; x++) {
            const int t = x + y * 2 / 5;
            int a = t < 250 ? 46 - t * 34 / 250 : t >= 430 && t < 540 ? 26 - (t - 430) * 18 / 110 : 0;
            if (!a) continue;
            a = a * 4 + ((x ^ y) & 1) * 2 + (y & 1);                      /* 16 bit colour is coarse: a little grain hides the steps */
            const uint16_t c = row[x];
            const int r = c >> 11, g = c >> 5 & 63, bl = c & 31;
            row[x] = (uint16_t)((r + ((31 - r) * a >> 10)) << 11 | (g + ((63 - g) * a >> 10)) << 5 | (bl + ((31 - bl) * a >> 10)));
        }
    }
}

static bool draw_case(void)
{
    const stripes_t *st = k.art ? &k.art->stripes : NULL;
    lv_image_dsc_t dsc;
    lv_obj_t *away = lv_obj_create(NULL), *c = up_box(away, 0, 0, CASE_W, CASE_H, C_FACE, 0);       /* never shown itself */
    lv_obj_t *body = up_box(c, 0, 0, CASE_W, CASE_H, C_EDGE, 9);
    lv_obj_set_style_border_width(body, 2, 0);
    lv_obj_set_style_border_color(body, lv_color_hex(0x77767C), 0);
    spine(c, st);
    insert(c, st);
    cover(c, &dsc);
    up_box(c, RIM + SPINE_W, 2, 2, CASE_H - 4, lv_color_hex(0x1B1A1E), 0);          /* the fold, */
    up_box(c, RIM + SPINE_W + 2, 2, 2, CASE_H - 4, lv_color_hex(0x9A999E), 0);
    for (int i = 0; i < 2; i++) {                                                  /* and the hinges */
        lv_obj_t *h = up_box(c, RIM + SPINE_W - 6, i ? CASE_H - 52 : 30, 16, 22, lv_color_hex(0xCFCCC6), 3);
        lv_obj_set_style_bg_opa(h, LV_OPA_70, 0);
        lv_obj_set_style_border_width(h, 1, 0);
        lv_obj_set_style_border_color(h, lv_color_hex(0xEFEDE8), 0);
    }
    lv_image_set_src(k.img, NULL);
    if (k.pic) { lv_draw_buf_destroy(k.pic); k.pic = NULL; }
    k.pic = lv_snapshot_take(c, LV_COLOR_FORMAT_RGB565);
    if (k.art) lv_image_cache_drop(&dsc);
    lv_obj_delete(away);
    k.stale = k.song_new = false;
    if (!k.pic) return false;
    shine(k.pic);
    lv_image_set_src(k.img, k.pic);
    return true;
}

/* ---- the signs: what a swipe did ------------------------------------------------------ */
static void sign_opa(void *o, int32_t v) { lv_obj_set_style_opa(o, (lv_opa_t)v, 0); }
static void sign_gone(lv_anim_t *a) { lv_obj_set_hidden(a->var, true); }
static void sign_x(void *o, int32_t x) { lv_obj_set_style_translate_x(o, x, 0); }

static void sign_hide(lv_obj_t *o) { lv_anim_delete(o, NULL); lv_obj_set_hidden(o, true); }

static void sign_fade(lv_obj_t *o)
{
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, o);
    lv_anim_set_exec_cb(&a, sign_opa);
    lv_anim_set_values(&a, LV_OPA_COVER, LV_OPA_TRANSP);
    lv_anim_set_delay(&a, SIGN_MS);
    lv_anim_set_duration(&a, FADE_MS);
    lv_anim_set_completed_cb(&a, sign_gone);
    lv_anim_start(&a);
}

static void sign_show(lv_obj_t *o)
{
    lv_anim_delete(o, NULL);
    sign_opa(o, LV_OPA_COVER);
    lv_obj_set_hidden(o, false);
}

/* as on the keys: a triangle against a bar */
static void cue_draw(lv_event_t *e)
{
    lv_obj_t *o = lv_event_get_current_target_obj(e);
    lv_layer_t *l = lv_event_get_layer(e);
    const lv_opa_t opa = lv_obj_get_style_opa_recursive(o, LV_PART_MAIN);
    lv_area_t in;
    lv_obj_get_coords(o, &in);
    const int cx = (in.x1 + in.x2 + 1) / 2, cy = (in.y1 + in.y2 + 1) / 2, d = k.cue_dir;
    lv_draw_triangle_dsc_t t;
    lv_draw_triangle_dsc_init(&t);
    t.p[0].x = t.p[1].x = cx - d * 36;
    t.p[0].y = cy - 38;
    t.p[1].y = cy + 38;
    t.p[2].x = cx + d * 24;
    t.p[2].y = cy;
    t.color = C_AMBER;
    t.opa = opa;
    lv_draw_triangle(l, &t);
    lv_draw_rect_dsc_t r;
    lv_draw_rect_dsc_init(&r);
    r.bg_color = C_AMBER;
    r.bg_opa = opa;
    r.radius = 2;
    const int bx = d > 0 ? cx + 25 : cx - 36;
    const lv_area_t bar = { bx, cy - 38, bx + 11, cy + 37 };
    lv_draw_rect(l, &r, &bar);
}

static void show_cue(int dir)
{
    k.cue_dir = dir;
    sign_hide(k.vsign);
    sign_show(k.cue);
    lv_obj_invalidate(k.cue);
    lv_anim_t a;                                             /* it comes from where the finger did */
    lv_anim_init(&a);
    lv_anim_set_var(&a, k.cue);
    lv_anim_set_exec_cb(&a, sign_x);
    lv_anim_set_values(&a, dir * 40, 0);
    lv_anim_set_duration(&a, SLIDE_MS);
    lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
    lv_anim_start(&a);
    sign_fade(k.cue);
}

static void column_to(void *o, int32_t h)
{
    k.level = h;
    lv_obj_set_height(o, h);
    lv_obj_set_y(o, COLUMN - h);
}

static void show_volume(int percent)
{
    const bool was = !lv_obj_is_hidden(k.vsign);
    const int to = LV_CLAMP(0, percent, 100) * COLUMN / 100;
    char b[8];
    sign_hide(k.cue);
    sign_show(k.vsign);
    snprintf(b, sizeof b, "%d", percent);
    ui_label(k.vnum, b);
    ui_label(k.vicon, percent <= 0 ? LV_SYMBOL_MUTE : percent < 50 ? LV_SYMBOL_VOLUME_MID : LV_SYMBOL_VOLUME_MAX);
    lv_anim_delete(k.vfill, column_to);
    if (!was) column_to(k.vfill, to);
    else {                                                   /* from step to step it glides */
        lv_anim_t a;
        lv_anim_init(&a);
        lv_anim_set_var(&a, k.vfill);
        lv_anim_set_exec_cb(&a, column_to);
        lv_anim_set_values(&a, k.level, to);
        lv_anim_set_duration(&a, 120);
        lv_anim_start(&a);
    }
    if (!k.held) sign_fade(k.vsign);
}

static lv_obj_t *sign(int w, int h)
{
    lv_obj_t *o = up_box(k.scr, (UI_W - w) / 2, CASE_Y + (CASE_H - h) / 2, w, h, lv_color_hex(0x0B0A0C), 18);
    lv_obj_set_style_bg_opa(o, LV_OPA_80, 0);
    lv_obj_set_clickable(o, false);
    lv_obj_set_hidden(o, true);
    return o;
}

/* ---- moving it ------------------------------------------------------------------------- */
static void at_x(void *o, int32_t x) { lv_obj_set_x(o, CASE_X + x); }
static int  where(void) { return lv_obj_get_x(k.img) - CASE_X; }

static void arrived(lv_anim_t *a)
{
    (void)a;
    if (k.move == OUT) { k.move = AWAY; k.away_at = lv_tick_get(); }
    else k.move = REST;
}

static void slide(int to, move_t m)
{
    k.move = m;
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, k.img);
    lv_anim_set_exec_cb(&a, at_x);
    lv_anim_set_values(&a, where(), to);
    lv_anim_set_duration(&a, SLIDE_MS);
    lv_anim_set_path_cb(&a, m == OUT ? lv_anim_path_ease_in : lv_anim_path_ease_out);
    lv_anim_set_completed_cb(&a, arrived);
    lv_anim_start(&a);
}

static void leave(int dir) { k.dir = dir; slide(dir * UI_W, OUT); }

static bool due(void) { return k.stale && (int32_t)(lv_tick_get() - k.due_at) >= 0; }

static void step(void)
{
    if (k.move == REST && due()) {
        if (k.song_new) leave(-1);                                  /* the next song began by itself */
        else if (!draw_case()) k.put_away();                        /* the same one: its cover came later */
    } else if (k.move == AWAY) {
        const bool other = due();
        if (!other && lv_tick_elaps(k.away_at) < GIVE_UP_MS) return;
        if (other && !draw_case()) { k.put_away(); return; }
        at_x(k.img, (other ? -k.dir : k.dir) * UI_W);
        slide(0, IN);
    }
}

/* ---- the strip below: reels, time, what comes next --------------------------------------- */
#define REEL 34
static void reel_draw(lv_event_t *e)
{
    lv_obj_t *o = lv_event_get_current_target_obj(e);
    lv_layer_t *l = lv_event_get_layer(e);
    lv_area_t in;
    lv_obj_get_coords(o, &in);
    const int cx = in.x1 + REEL / 2, cy = in.y1 + REEL / 2;
    lv_draw_arc_dsc_t a;
    lv_draw_arc_dsc_init(&a);
    a.center.x = cx;
    a.center.y = cy;
    a.radius = 16;
    a.width = 5;
    a.start_angle = 0;
    a.end_angle = 360;
    a.color = C_TEXT;
    lv_draw_arc(l, &a);
    lv_draw_line_dsc_t d;
    lv_draw_line_dsc_init(&d);
    d.color = C_TEXT;
    d.width = 3;
    for (int i = 0; i < 6; i++) {
        const int16_t at = (int16_t)((360 - k.turn + (uint32_t)i * 60) % 360);
        const int32_t s = lv_trigo_sin(at), c = lv_trigo_cos(at);
        d.p1.x = cx + (12 * c >> LV_TRIGO_SHIFT);
        d.p1.y = cy + (12 * s >> LV_TRIGO_SHIFT);
        d.p2.x = cx + (7 * c >> LV_TRIGO_SHIFT);
        d.p2.y = cy + (7 * s >> LV_TRIGO_SHIFT);
        lv_draw_line(l, &d);
    }
}

static void timer_cb(lv_timer_t *t)
{
    (void)t;
    step();
    if (!k.turning || !k.pic) return;
    k.turn = (k.turn + 7) % 60;                                       /* after a sixth of a turn it looks the same */
    for (int i = 0; i < 2; i++) lv_obj_invalidate(k.reel[i]);
}

static const char *clock_of(char *b, size_t n, uint32_t ms)
{
    const unsigned s = (unsigned)(ms / 1000);
    if (s < 86400) return ui_clock(b, n, ms);
    snprintf(b, n, "%ud %u:%02u", s / 86400, s / 3600 % 24, s / 60 % 60);       /* there is little room */
    return b;
}

void ui_case_now(const case_now_t *n)
{
    char b[200];
    k.can_next = n->can_next && !n->stopped;
    k.stopped = n->stopped;
    k.turning = n->turning;
    const lv_font_t *f = n->duration_ms >= 86400000u ? &lv_font_montserrat_14 : F20;
    lv_obj_set_style_text_font(k.time, f, 0);
    lv_obj_set_style_text_font(k.len, f, 0);
    const bool known = n->pos_ms != UINT32_MAX;
    ui_label(k.time, known ? clock_of(b, sizeof b, n->pos_ms) : "-:--");
    ui_label(k.len, n->duration_ms ? clock_of(b, sizeof b, n->duration_ms) : "");
    const int full = lv_obj_get_width(k.bar);
    lv_obj_set_width(k.fill, known && n->duration_ms ? (int)((uint64_t)full * LV_MIN(n->pos_ms, n->duration_ms) / n->duration_ms) : 0);
    lv_color_t c = C_AMBER3;
    if (n->say) { snprintf(b, sizeof b, "%s", n->say); c = C_AMBER; }
    else if (k.vol[0] && lv_tick_elaps(k.vol_at) < 1500) { snprintf(b, sizeof b, "%s", k.vol); c = C_AMBER; }
    else if (n->stopped && k.hint_at && lv_tick_elaps(k.hint_at) < 6000) snprintf(b, sizeof b, "Up, down: volume\nTap: deck  \xE2\x80\xA2  Tap reels: play");
    else if (k.hint_at && lv_tick_elaps(k.hint_at) < 6000) snprintf(b, sizeof b, "Swipe: songs  \xE2\x80\xA2  Up, down: volume\nTap: deck  \xE2\x80\xA2  Tap reels: pause");
    else if (n->stopped) { snprintf(b, sizeof b, "STOPPED"); c = C_AMBER; }
    else if (n->paused) { snprintf(b, sizeof b, "PAUSED"); c = C_AMBER; }
    else if (n->next) snprintf(b, sizeof b, "NEXT\n%s", n->next);
    else snprintf(b, sizeof b, "NEXT\nEnd of the tape");
    ui_label(k.text, b);
    lv_obj_set_style_text_color(k.text, c, 0);
}

void ui_case_volume(int percent)
{
    snprintf(k.vol, sizeof k.vol, "VOLUME  %d %%", percent);
    k.vol_at = lv_tick_get();
    if (!ui_case_is_open()) return;
    show_volume(percent);
    ui_label(k.text, k.vol);
    lv_obj_set_style_text_color(k.text, C_AMBER, 0);
}

/* ---- the finger ------------------------------------------------------------------------- */
static void touch_cb(lv_event_t *e)
{
    const lv_event_code_t code = lv_event_get_code(e);
    lv_point_t p;
    lv_indev_get_point(lv_indev_active(), &p);
    if (code == LV_EVENT_PRESSED) {
        k.from = p;
        k.down_at = lv_tick_get();
        k.axis = 0;
        k.held = false;
        return;
    }
    const int dx = p.x - k.from.x, dy = p.y - k.from.y;
    if (code == LV_EVENT_PRESSING) {
        if (!k.axis && (LV_ABS(dx) >= LOCK_PX || LV_ABS(dy) >= LOCK_PX)) {
            k.axis = LV_ABS(dx) >= LV_ABS(dy) ? 1 : 2;
            k.vol_y = p.y;
        }
        if (k.axis == 1 && (k.move == REST || k.move == DRAG)) {
            k.move = DRAG;
            at_x(k.img, k.stopped || (dx < 0 && !k.can_next) ? dx / 4 : dx);       /* nothing follows: it holds back */
        }
        if (k.axis == 2) {
            k.held = true;
            for (; k.vol_y - p.y >= VOL_PX; k.vol_y -= VOL_PX) k.volume(1);
            for (; p.y - k.vol_y >= VOL_PX; k.vol_y += VOL_PX) k.volume(-1);
        }
        return;
    }
    /* let go, or the finger was taken away from us */
    if (k.held && !lv_obj_is_hidden(k.vsign)) sign_fade(k.vsign);
    k.held = false;
    if (k.move == DRAG) {
        const bool far = LV_ABS(dx) >= FAR_PX || (LV_ABS(dx) >= FLICK_PX && lv_tick_elaps(k.down_at) < FLICK_MS);
        const bool counts = code == LV_EVENT_RELEASED && far && !k.stopped && (dx > 0 || k.can_next);
        if (counts) show_cue(dx < 0 ? 1 : -1);               /* also back to the beginning of this song */
        if (counts && k.song(dx < 0 ? 1 : -1)) leave(dx < 0 ? -1 : 1);
        else slide(0, IN);
    } else if (code == LV_EVENT_RELEASED && !k.axis) {
        if (k.from.y >= STRIP_Y && k.from.x < UI_W / 2) k.pause();
        else k.put_away();
    }
}

/* ---- outside ----------------------------------------------------------------------------- */
static void gone_cb(lv_event_t *e)
{
    (void)e;
    if (ui_case_is_open()) return;
    lv_timer_pause(k.timer);
    lv_anim_delete(k.img, at_x);
    k.move = REST;
    k.held = false;
    sign_hide(k.cue);
    sign_hide(k.vsign);
    lv_image_set_src(k.img, NULL);
    if (k.pic) lv_draw_buf_destroy(k.pic);
    k.pic = NULL;
}

lv_obj_t *ui_case_create(void (*put_away)(void), bool (*song)(int), void (*volume)(int), void (*pause)(void))
{
    k.put_away = put_away;
    k.song = song;
    k.volume = volume;
    k.pause = pause;
    k.scr = lv_obj_create(NULL);
    lv_obj_set_style_bg_color(k.scr, C_FACE, 0);
    lv_obj_set_scrollable(k.scr, false);
    lv_obj_set_clickable(k.scr, true);
    const lv_event_code_t want[] = { LV_EVENT_PRESSED, LV_EVENT_PRESSING, LV_EVENT_RELEASED, LV_EVENT_PRESS_LOST };
    for (int i = 0; i < 4; i++) lv_obj_add_event_cb(k.scr, touch_cb, want[i], NULL);
    lv_obj_add_event_cb(k.scr, gone_cb, LV_EVENT_SCREEN_UNLOADED, NULL);
    k.img = lv_image_create(k.scr);
    lv_obj_set_pos(k.img, CASE_X, CASE_Y);
    lv_obj_set_clickable(k.img, false);

    lv_obj_t *w = up_box(k.scr, CASE_X, STRIP_Y + 8, REELS_W, 44, lv_color_hex(0x3B2A20), 22);
    lv_obj_set_style_border_width(w, 2, 0);
    lv_obj_set_style_border_color(w, lv_color_hex(0x55535A), 0);
    for (int i = 0; i < 2; i++) {
        k.reel[i] = up_box(w, i ? REELS_W - REEL - 7 : 3, 3, REEL, REEL, lv_color_hex(0x15141A), LV_RADIUS_CIRCLE);
        lv_obj_add_event_cb(k.reel[i], reel_draw, LV_EVENT_DRAW_MAIN_END, NULL);
    }
    k.time = up_text(k.scr, 146, STRIP_Y + 19, 76, F20, C_AMBER, "");
    lv_obj_set_style_text_align(k.time, LV_TEXT_ALIGN_RIGHT, 0);
    k.bar = up_box(k.scr, 234, STRIP_Y + 27, 190 + UI_MORE, 6, lv_color_hex(0x3A2A10), 3);
    k.fill = up_box(k.bar, 0, 0, 0, 6, C_AMBER, 3);
    k.len = up_text(k.scr, 436 + UI_MORE, STRIP_Y + 19, 76, F20, C_AMBER3, "");
    k.text = up_text(k.scr, 520 + UI_MORE, STRIP_Y + 13, 260, F14, C_AMBER3, "");
    lv_obj_set_height(k.text, 2 * lv_font_get_line_height(F14));
    k.cue = sign(150, 130);
    lv_obj_add_event_cb(k.cue, cue_draw, LV_EVENT_DRAW_MAIN_END, NULL);
    k.vsign = sign(100, 250);
    k.vnum = up_text(k.vsign, 0, 12, 100, &lv_font_montserrat_28, C_AMBER, "");
    lv_obj_set_style_text_align(k.vnum, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_t *col = up_box(k.vsign, 36, 52, 28, COLUMN, lv_color_hex(0x3A2A10), 6);
    k.vfill = up_box(col, 0, 0, 28, 0, C_AMBER, 6);
    k.vicon = up_text(k.vsign, 0, 211, 100, &lv_font_montserrat_28, C_AMBER, "");
    lv_obj_set_style_text_align(k.vicon, LV_TEXT_ALIGN_CENTER, 0);
    k.timer = lv_timer_create(timer_cb, 50, NULL);
    lv_timer_pause(k.timer);
    return k.scr;
}

void ui_case_set_art(artwork_t *a)
{
    if (a || k.art) k.stale = true;
    artwork_free(k.art);
    k.art = a;
    k.due_at = lv_tick_get();                                         /* nothing more to wait for */
}

void ui_case_set_label(const case_label_t *l)
{
    if (!strcmp(k.title, l->title) && !strcmp(k.artist, l->artist) && !strcmp(k.album, l->album) && !strcmp(k.track, l->track) && k.heard == l->heard) return;
    snprintf(k.title, sizeof k.title, "%s", l->title);
    snprintf(k.artist, sizeof k.artist, "%s", l->artist);
    snprintf(k.album, sizeof k.album, "%s", l->album);
    snprintf(k.track, sizeof k.track, "%s", l->track);
    k.heard = l->heard;
    k.stale = k.song_new = true;
    k.due_at = lv_tick_get() + ART_MS;                                /* its cover is on its way */
}

bool ui_case_ready(void)   { return k.art != NULL; }
bool ui_case_is_open(void) { return k.scr && lv_screen_active() == k.scr; }

bool ui_case_open(void)
{
    k.move = REST;
    at_x(k.img, 0);
    if (!draw_case()) return false;
    k.vol[0] = 0;
    k.hint_at = lv_tick_get();
    if (!k.hint_at) k.hint_at = 1;
    lv_timer_resume(k.timer);
    return true;
}
