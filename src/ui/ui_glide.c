/*
 * LVGL slows a thrown list by a share of whole pixels with every picture, so it stops early, and otherwise at 60 pictures a second than at
 * 30. This does what a UIScrollView does, by the clock. Its numbers were measured on one (iOS 18, December 2026), to 0.2 points:
 *   it coasts:         the speed falls by 0.2 % each ms, UIScrollView's "normal" deceleration, and it ends below 10 points a second
 *   it meets the end:  a spring that is just not swinging, 10.9 a second
 *   it is pulled over: a finger x beyond the end takes it x * 0.55 / (1 + x * 0.55 / height) there
 * LVGL still finds what is scrolled, and scrolls it under the finger.
 */
#include "ui/ui_glide.h"
#include "src/core/lv_obj_scroll_private.h"
#include "src/indev/lv_indev_private.h"
#include "src/misc/lv_timer_private.h"
#include <math.h>

#define KEEPS   0.998f                      /* of its speed, each ms */
#define ENDS    0.012f                      /* pixels a ms */
#define SPRING  0.0109f                     /* 1/ms */
#define BACK    0.0085f                     /* let go beyond the end, it comes back at this share of the way each ms */
#define PULL    0.55f
#define PAST    50                          /* ms: the finger's speed is that of its last ones */
#define POINTS  16
#define LOOKS   8                           /* so many of them are looked at */

static struct {
    lv_indev_read_cb_t read;
    lv_timer_cb_t turn;
    lv_obj_t *o;                            /* dragged or coasting */
    bool hor, drag, caught;
    float at, v;                            /* where it is, or would be if there were no end; pixels a ms */
    int32_t set, finger;                    /* where it was put; where the finger was */
    uint32_t t;
    struct { int32_t x, y; uint32_t t; } p[POINTS];
    unsigned n;
} g;

static int32_t place(void) { return g.hor ? lv_obj_get_scroll_x(g.o) : lv_obj_get_scroll_y(g.o); }
static int32_t most(void)
{
    const int32_t m = g.hor ? lv_obj_get_scroll_left(g.o) + lv_obj_get_scroll_right(g.o) : lv_obj_get_scroll_top(g.o) + lv_obj_get_scroll_bottom(g.o);
    return m > 0 ? m : 0;
}
static float beyond(float at, float m) { return at < 0 ? at : at > m ? at - m : 0; }
static float size(void) { const int32_t d = g.hor ? lv_obj_get_width(g.o) : lv_obj_get_height(g.o); return d > 1 ? (float)d : 1; }
static float pulled(float x) { const float d = size(), b = fabsf(x) * PULL; return copysignf(b * d / (d + b), x); }
static float unpulled(float b) { const float d = size(), a = fminf(fabsf(b), d * 0.9f); return copysignf(a * d / (PULL * (d - a)), b); }

static void on_gone(lv_event_t *e) { (void)e; g.o = NULL; }
static void take(lv_obj_t *o)
{
    if (g.o == o) return;
    if (g.o) lv_obj_remove_event_cb(g.o, on_gone);
    g.o = o;
    if (o) lv_obj_add_event_cb(o, on_gone, LV_EVENT_DELETE, NULL);
}
static void put(float to)                   /* it may be gone afterwards: its list hears of it */
{
    const int32_t by = place() - (int32_t)lroundf(to);
    if (by) lv_obj_scroll_by_raw(g.o, g.hor ? by : 0, g.hor ? 0 : by);
    if (g.o) g.set = place();
}
static void stop(void)
{
    lv_obj_t *o = g.o;
    if (!o) return;
    const float m = (float)most();
    if (beyond((float)place(), m) != 0) put(place() < 0 ? 0 : m);
    take(NULL);
    if (lv_obj_is_valid(o)) lv_obj_send_event(o, LV_EVENT_SCROLL_END, NULL);
}

#define P(i) g.p[(i) % POINTS]
static float between(unsigned from, unsigned to)
{
    const uint32_t ms = P(to).t - P(from).t;
    return ms ? (float)(g.hor ? P(from).x - P(to).x : P(from).y - P(to).y) / (float)ms : 0;
}
static float speed(uint32_t now)            /* of the finger that lets go */
{
    if (g.n < 2) return 0;
    const unsigned last = g.n - 1;
    unsigned to = last, from;
    while (to && last - to < LOOKS - 1 && P(to).x == P(to - 1).x && P(to).y == P(to - 1).y) to--;      /* since then it rested */
    if (now - P(to).t > PAST) return 0;
    for (from = to; from && last - from < LOOKS - 1 && P(to).t - P(from).t < PAST; ) from--;
    float v = between(from, to);
    /* The boards look 30 times a second. The finger was gone for a part of the last step, so the one before it may tell more */
    if (to >= 2 && last - to < LOOKS - 2 && P(to).t - P(to - 1).t > 20) {
        const float a = between(to - 1, to), b = between(to - 2, to - 1);
        v = a * b > 0 && fabsf(b) > fabsf(a) ? b : a;
    }
    return v;
}

/* What the finger does, before LVGL gets to know */
static void on_read(lv_indev_t *i, lv_indev_data_t *d)
{
    g.read(i, d);
    if (!d->timestamp) d->timestamp = lv_tick_get();
    const bool was = i->state == LV_INDEV_STATE_PRESSED;
    if (d->state == LV_INDEV_STATE_PRESSED) {
        if (!was) { g.n = 0; g.caught = g.o != NULL; }
        while (g.n && (int32_t)(g.p[(g.n - 1) % POINTS].t - d->timestamp) > 0) g.n--;      /* on a page over the Wi-Fi it seemed to rest: this one was still on its way */
        if (!g.n || g.p[(g.n - 1) % POINTS].t != d->timestamp) {
            g.p[g.n % POINTS].x = d->point.x; g.p[g.n % POINTS].y = d->point.y; g.p[g.n % POINTS].t = d->timestamp;
            g.n++;
        }
    } else if (was && i->pointer.scroll_obj) {              /* let go: the rest is done here, and LVGL takes it for no scrolling, and no tap */
        const bool same = g.o == i->pointer.scroll_obj;
        if (!same) stop();
        take(i->pointer.scroll_obj);
        g.hor = i->pointer.scroll_dir == LV_DIR_HOR;
        g.drag = false;
        g.at = (float)(g.set = place());
        g.v = speed(d->timestamp);
        const float x = beyond(g.at, (float)most()), back = -x * BACK;
        if (x > 0 ? g.v > back : x < 0 && g.v < back) g.v = back;
        g.t = lv_tick_get();
        i->pointer.scroll_obj = NULL;
        i->pointer.scroll_dir = LV_DIR_NONE;
        i->pointer.pressed = 0;
    }
}

static void coast(void)
{
    const float m = (float)most();
    if (lv_obj_is_scrolling(g.o)) { take(NULL); return; }                   /* the program scrolls it to somewhere */
    g.at += (float)(place() - g.set);                                       /* something came in above */
    uint32_t ms = lv_tick_elaps(g.t);
    g.t += ms;
    for (ms = ms > 1000 ? 1000 : ms; ms; ms--) {
        const float x = beyond(g.at, m);
        if (x == 0) g.v *= KEEPS;
        else g.v -= SPRING * (SPRING * x + 2 * g.v);
        g.at += g.v;
    }
    const float x = beyond(g.at, m);
    if (x == 0 ? fabsf(g.v) < ENDS : fabsf(x) < 0.5f && fabsf(g.v) < ENDS) { stop(); return; }
    put(g.at);
}

static void on_turn(lv_timer_t *t)
{
    lv_indev_t *i = lv_timer_get_user_data(t);
    const int32_t before = g.o ? place() : 0;
    g.turn(t);
    lv_obj_t *o = i->pointer.scroll_obj;
    if (i->state == LV_INDEV_STATE_PRESSED && o) {
        const bool hor = i->pointer.scroll_dir == LV_DIR_HOR;
        const int32_t finger = hor ? i->pointer.act_point.x : i->pointer.act_point.y;
        if (g.o != o || !g.drag) {
            if (g.o != o) stop();
            take(o);
            g.hor = hor;
            g.drag = true;
            const float m = (float)most(), x = beyond((float)place(), m);
            const bool in = beyond((float)(place() + (hor ? i->pointer.vect.x : i->pointer.vect.y)), m) == 0;      /* before this first step */
            g.at = (float)place() - x + (in ? x : unpulled(x));
            put(g.at - beyond(g.at, m) + pulled(beyond(g.at, m)));
        } else {
            g.at += (float)(before - g.set) - (float)(finger - g.finger);
            const float x = beyond(g.at, (float)most());
            if (x != 0 || beyond((float)place(), (float)most()) != 0) put(g.at - x + pulled(x));
            else g.set = place();
        }
        g.finger = finger;
        return;
    }
    if (g.drag) { g.drag = false; take(NULL); }             /* LVGL gave it up: the page went */
    if (!g.o) return;
    if (g.caught) {                                         /* a touch on what coasts stops it, and is no tap. Beside it, it is one */
        g.caught = false;
        lv_obj_t *on = i->pointer.act_obj;
        while (on && on != g.o) on = lv_obj_get_parent(on);
        if (on) {
            i->pointer.pressed = 0;
            if (beyond((float)place(), (float)most()) == 0) { stop(); return; }
        }
    }
    coast();
}

void ui_glide_start(lv_indev_t *i)
{
    if (!i || g.read) return;
    lv_timer_t *t = lv_indev_get_read_timer(i);
    g.read = lv_indev_get_read_cb(i);
    lv_indev_set_read_cb(i, on_read);
    g.turn = t->timer_cb;
    lv_timer_set_cb(t, on_turn);
}
bool ui_glides(const lv_obj_t *list) { return g.o == list && list; }
